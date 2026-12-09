#!/usr/bin/env node

"use strict";
const http = require("http");
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");

const PORT = +(process.env.UMBRA_RELAY_PORT || 8840);
const DATA = path.resolve(process.env.UMBRA_RELAY_DATA || path.join(__dirname, "data"));
const KEEP_EVENTS = 2000, KEEP_DAYS = 30, MAX_BLOB = 16 * 1024, MAX_BODY = 24 * 1024, MAX_FAMILIES = 5000, MAX_INVITES = 5;
const INVITE_TTL = 15 * 60 * 1000, MAX_WAIT = 25;
const HEX32 = /^[0-9a-f]{32}$/, HEX64 = /^[0-9a-f]{64}$/, B64 = /^[A-Za-z0-9+/]+={0,2}$/;

fs.mkdirSync(path.join(DATA, "families"), { recursive: true, mode: 0o700 });
fs.mkdirSync(path.join(DATA, "invites"), { recursive: true, mode: 0o700 });

const sha256 = s => crypto.createHash("sha256").update(s).digest("hex");
const same = (a, b) => a.length === b.length && crypto.timingSafeEqual(Buffer.from(a), Buffer.from(b));

const buckets = new Map();
function allow(key, perMinute) {
  const now = Date.now(), b = buckets.get(key) || { n: 0, t: now };
  if (now - b.t > 60000) { b.n = 0; b.t = now; }
  b.n++; buckets.set(key, b);
  return b.n <= perMinute;
}
setInterval(() => { const now = Date.now(); for (const [k, b] of buckets) if (now - b.t > 120000) buckets.delete(k); }, 60000).unref();

const families = new Map();
function famDir(id) { return path.join(DATA, "families", id); }
function load(id) {
  if (families.has(id)) return families.get(id);
  let meta;
  try { meta = JSON.parse(fs.readFileSync(path.join(famDir(id), "meta.json"), "utf8")); } catch { return null; }
  const events = [];
  try {
    for (const line of fs.readFileSync(path.join(famDir(id), "events.jsonl"), "utf8").split("\n"))
      if (line) { try { events.push(JSON.parse(line)); } catch {} }
  } catch {}
  const f = { meta, events, waiters: new Set() };
  families.set(id, f);
  return f;
}
function persist(id, f) {
  const dir = famDir(id);
  fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
  fs.writeFileSync(path.join(dir, "meta.json.tmp"), JSON.stringify(f.meta), { mode: 0o600 });
  fs.renameSync(path.join(dir, "meta.json.tmp"), path.join(dir, "meta.json"));
}
function trim(id, f) {
  const cutoff = Date.now() - KEEP_DAYS * 86400000;
  const before = f.events.length;
  f.events = f.events.filter(e => e.t >= cutoff).slice(-KEEP_EVENTS);
  if (f.events.length !== before || f.rewrite) {
    const tmp = path.join(famDir(id), "events.jsonl.tmp");
    fs.writeFileSync(tmp, f.events.map(e => JSON.stringify(e)).join("\n") + (f.events.length ? "\n" : ""), { mode: 0o600 });
    fs.renameSync(tmp, path.join(famDir(id), "events.jsonl"));
    f.rewrite = false;
  }
}
function authed(req, f) {
  const m = /^Bearer ([0-9a-f]{64})$/.exec(req.headers.authorization || "");
  return !!m && same(sha256(m[1]), f.meta.auth);
}

function send(res, status, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(status, { "Content-Type": "application/json", "Cache-Control": "no-store", "Content-Length": Buffer.byteLength(body) });
  res.end(body);
}
function readBody(req) {
  return new Promise((resolve, reject) => {
    let size = 0; const chunks = [];
    req.on("data", c => { size += c.length; if (size > MAX_BODY) { if (size - c.length <= MAX_BODY) reject(Object.assign(new Error("too large"), { status: 413 })); } else chunks.push(c); });
    req.on("end", () => { if (size > MAX_BODY) return; try { resolve(chunks.length ? JSON.parse(Buffer.concat(chunks).toString("utf8")) : {}); } catch { reject(new Error("bad json")); } });
    req.on("error", reject);
  });
}
const goodBlob = b => typeof b === "string" && b.length > 0 && b.length <= MAX_BLOB && B64.test(b);
const clientIp = req => req.headers["x-real-ip"] || req.socket.remoteAddress || "?";

async function handle(req, res) {
  const url = new URL(req.url, "http://relay");
  const parts = url.pathname.split("/").filter(Boolean);
  const ip = clientIp(req);
  if (!allow("ip:" + ip, 600)) return send(res, 429, { error: "slow down" });

  if (req.method === "GET" && url.pathname === "/v1/health") return send(res, 200, { ok: true });

  if (parts[0] === "v1" && parts[1] === "families" && HEX32.test(parts[2] || "")) {
    const id = parts[2];
    if (parts.length === 3 && req.method === "POST") {
      const m = /^Bearer ([0-9a-f]{64})$/.exec(req.headers.authorization || "");
      if (!m) return send(res, 401, { error: "token" });
      if (!allow("create:" + ip, 10)) return send(res, 429, { error: "slow down" });
      let f = load(id);
      if (f) return same(sha256(m[1]), f.meta.auth) ? send(res, 200, { ok: true }) : send(res, 409, { error: "taken" });
      if (fs.readdirSync(path.join(DATA, "families")).length >= MAX_FAMILIES) return send(res, 507, { error: "full" });
      f = { meta: { auth: sha256(m[1]), created: Date.now() }, events: [], waiters: new Set() };
      persist(id, f); families.set(id, f);
      return send(res, 201, { ok: true });
    }
    const f = load(id);
    if (!f || !authed(req, f)) return send(res, 404, { error: "unknown" });
    if (parts[3] !== "events" || parts.length !== 4) return send(res, 404, { error: "unknown" });
    if (req.method === "POST") {
      if (!allow("post:" + id, 240)) return send(res, 429, { error: "slow down" });
      let body; try { body = await readBody(req); } catch (e) { return send(res, e.status || 400, { error: e.status ? "too large" : "body" }); }
      if (!goodBlob(body.blob)) return send(res, 400, { error: "blob" });
      const seq = (f.events.length ? f.events[f.events.length - 1].seq : f.meta.lastSeq || 0) + 1;
      const e = { seq, t: Date.now(), blob: body.blob };
      f.events.push(e); f.meta.lastSeq = seq;
      fs.appendFileSync(path.join(famDir(id), "events.jsonl"), JSON.stringify(e) + "\n", { mode: 0o600 });
      persist(id, f);
      if (f.events.length > KEEP_EVENTS + 200) { f.rewrite = true; trim(id, f); }
      for (const w of f.waiters) w();
      return send(res, 200, { seq });
    }
    if (req.method === "GET") {
      const after = Math.max(0, parseInt(url.searchParams.get("after") || "0", 10) || 0);
      const wait = Math.min(MAX_WAIT, Math.max(0, parseInt(url.searchParams.get("wait") || "0", 10) || 0));
      const reply = () => {
        const list = f.events.filter(e => e.seq > after).slice(0, 200);
        send(res, 200, { events: list, last: f.meta.lastSeq || 0 });
      };
      if (wait === 0 || f.events.some(e => e.seq > after)) return reply();
      let done = false;
      const finish = () => { if (done) return; done = true; clearTimeout(timer); f.waiters.delete(finish); reply(); };
      const timer = setTimeout(finish, wait * 1000);
      f.waiters.add(finish);
      req.on("close", () => { if (!done) { done = true; clearTimeout(timer); f.waiters.delete(finish); } });
      return;
    }
    return send(res, 405, { error: "method" });
  }

  if (parts[0] === "v1" && parts[1] === "invites" && HEX64.test(parts[2] || "") && parts.length === 3) {
    const file = path.join(DATA, "invites", parts[2] + ".json");
    if (req.method === "POST") {
      const fid = req.headers["x-umbra-family"] || "";
      const f = HEX32.test(fid) ? load(fid) : null;
      if (!f || !authed(req, f)) return send(res, 404, { error: "unknown" });
      let body; try { body = await readBody(req); } catch (e) { return send(res, e.status || 400, { error: e.status ? "too large" : "body" }); }
      if (!goodBlob(body.blob)) return send(res, 400, { error: "blob" });
      const now = Date.now();
      f.invites = (f.invites || []).filter(i => i.until > now);
      if (f.invites.length >= MAX_INVITES) return send(res, 429, { error: "too many invites" });
      f.invites.push({ until: now + INVITE_TTL });
      fs.writeFileSync(file, JSON.stringify({ blob: body.blob, until: now + INVITE_TTL }), { mode: 0o600 });
      return send(res, 200, { ok: true, until: now + INVITE_TTL });
    }
    if (req.method === "GET") {
      if (!allow("invite:" + ip, 10)) return send(res, 429, { error: "slow down" });
      let inv; try { inv = JSON.parse(fs.readFileSync(file, "utf8")); } catch { return send(res, 404, { error: "unknown" }); }
      try { fs.unlinkSync(file); } catch {}
      if (inv.until < Date.now()) return send(res, 404, { error: "expired" });
      return send(res, 200, { blob: inv.blob });
    }
    return send(res, 405, { error: "method" });
  }
  send(res, 404, { error: "unknown" });
}

setInterval(() => {
  const now = Date.now();
  for (const n of fs.readdirSync(path.join(DATA, "invites"))) {
    const p = path.join(DATA, "invites", n);
    try { if (JSON.parse(fs.readFileSync(p, "utf8")).until < now) fs.unlinkSync(p); } catch { try { fs.unlinkSync(p); } catch {} }
  }
  for (const [id, f] of families) { trim(id, f); if (!f.waiters.size) families.delete(id); }
  for (const id of fs.readdirSync(path.join(DATA, "families"))) {
    if (!HEX32.test(id) || families.has(id)) continue;
    try {
      const meta = JSON.parse(fs.readFileSync(path.join(famDir(id), "meta.json"), "utf8"));
      if (!meta.lastSeq && now - meta.created > 86400000) fs.rmSync(famDir(id), { recursive: true, force: true });
    } catch {}
  }
}, 3600000).unref();

const server = http.createServer((req, res) => { handle(req, res).catch(() => { if (!res.headersSent) send(res, 500, { error: "server" }); }); });
server.headersTimeout = 30000;
server.requestTimeout = 40000;
server.keepAliveTimeout = 30000;
server.listen(PORT, process.env.UMBRA_RELAY_HOST || "127.0.0.1", () => console.log(`umbra relay on ${server.address().address}:${PORT}, data in ${DATA}`));
