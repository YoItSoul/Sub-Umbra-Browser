
static const wchar_t* kRelayUrl = L"https://sync-umbra.studioblack.dev";
static JVal g_family;
static bool g_famLoaded = false, g_famStarted = false, g_famSending = false, g_famTray = false;
static vault::ProtectedKey g_famSign;
static std::atomic<int> g_famGen{0};
static std::wstring g_famStatus;

static std::wstring FamilyPath() { return g_dataDir + L"\\family.json"; }
static JVal& Fam() {
    if (!g_famLoaded) {
        g_famLoaded = true;
        if (!LoadJson(FamilyPath(), g_family) || g_family.t != JVal::Obj) g_family = JVal::O();
    }
    return g_family;
}
static JVal* FamMut(JVal& o, const std::wstring& k) { for (auto& kv : o.o) if (kv.first == k) return &kv.second; return nullptr; }
static bool FamOn() { return !Fam().str(L"id").empty(); }
static bool FamParent() { return FamOn() && Fam().str(L"role") == L"parent"; }
static void FamSave() { if (FamOn()) WriteFileAtomic(FamilyPath(), ToUtf8(Fam().dump())); }

static std::string FamHex(const uint8_t* p, size_t n) {
    static const char* h = "0123456789abcdef";
    std::string s; for (size_t i = 0; i < n; ++i) { s += h[p[i] >> 4]; s += h[p[i] & 15]; }
    return s;
}
static std::wstring FamRandomId(size_t bytes) { uc::Bytes b = uc::Random(bytes); return FromUtf8(FamHex(b.data(), b.size())); }
static bool FamBytes(const std::wstring& b64, uc::Bytes& out, size_t n) { return uc::UnB64(ToUtf8(b64), out) && out.size() == n; }
static std::wstring FamB64(const uint8_t* p, size_t n) { return FromUtf8(uc::B64(p, n)); }

static std::wstring FamToken() {
    uc::Bytes key; if (!FamBytes(Fam().str(L"key"), key, 32)) return L"";
    uint8_t t[32]; uc::Kdf(key.data(), 32, "umbra relay token", nullptr, 0, t, 32);
    std::wstring s = FromUtf8(FamHex(t, 32));
    uc::Wipe(t, 32); uc::Wipe(key);
    return s;
}
static std::string FamAad() { return "umbra-family-v1|" + ToUtf8(Fam().str(L"id")); }
static std::wstring FamRelayDefault() {
    wchar_t v[512];
    if (g_dev && GetEnvironmentVariableW(L"UMBRA_TEST_RELAY", v, 512)) return v;
    return kRelayUrl;
}
static std::wstring FamRelay() { std::wstring r = Fam().str(L"relay"); return r.empty() ? FamRelayDefault() : r; }
static std::wstring FamProxy() { return KidMode() ? L"" : g_settings.str(L"proxy"); }
static std::wstring FamDefaultName() {
    wchar_t user[257] = L"", pc[MAX_COMPUTERNAME_LENGTH + 1] = L"";
    DWORD n = 257, m = MAX_COMPUTERNAME_LENGTH + 1;
    GetUserNameW(user, &n); GetComputerNameW(pc, &m);
    std::wstring s = user; if (*pc) s += (s.empty() ? L"" : L" on ") + std::wstring(pc);
    return s.empty() ? L"This computer" : s;
}

static int FamHttp(const std::wstring& url, const wchar_t* method, const std::wstring& headers, const std::string& body,
                   std::string& out, const std::wstring& proxy, DWORD receiveMs) {
    if (!proxy.empty() && Lower(proxy).find(L"socks") != std::wstring::npos) return -1;
    URL_COMPONENTS parts{}; parts.dwStructSize = sizeof parts;
    wchar_t host[256] = L"", path[2048] = L"";
    parts.lpszHostName = host; parts.dwHostNameLength = 256; parts.lpszUrlPath = path; parts.dwUrlPathLength = 2048;
    wchar_t extra[1024] = L""; parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return 0;
    HINTERNET s = proxy.empty()
        ? WinHttpOpen(L"Umbra", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)
        : WinHttpOpen(L"Umbra", WINHTTP_ACCESS_TYPE_NAMED_PROXY, proxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return 0;
    WinHttpSetTimeouts(s, 10000, 10000, 15000, (int)receiveMs);
    int status = 0;
    std::wstring target = std::wstring(path) + extra;
    HINTERNET c = WinHttpConnect(s, host, parts.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, method, target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (r) {
        DWORD noRedirect = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirect, sizeof noRedirect);
    }
    if (r && WinHttpSendRequest(r, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), (DWORD)-1L,
                                body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD st = 0, len = sizeof st;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &len, WINHTTP_NO_HEADER_INDEX);
        status = (int)st;
        char buf[16384]; DWORD got = 0;
        while (WinHttpReadData(r, buf, sizeof buf, &got) && got) {
            out.append(buf, got);
            if (out.size() > 8 * 1024 * 1024) { status = 0; break; }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return status;
}

static std::string FamSeal(const JVal& m) {
    uc::Bytes key; if (!FamBytes(Fam().str(L"key"), key, 32)) return "";
    std::string pt = ToUtf8(m.dump()), aad = FamAad();
    uc::Bytes sealed; uc::Seal(key.data(), pt.data(), pt.size(), aad.data(), aad.size(), sealed);
    uc::Wipe(pt); uc::Wipe(key);
    return uc::B64(sealed);
}
static bool FamOpen(const std::wstring& blob, JVal& out) {
    uc::Bytes key, in, pt;
    if (!FamBytes(Fam().str(L"key"), key, 32) || !uc::UnB64(ToUtf8(blob), in)) return false;
    std::string aad = FamAad();
    bool ok = uc::Open(key.data(), in, aad.data(), aad.size(), pt) && JParse(FromUtf8(std::string(pt.begin(), pt.end())), out) && out.t == JVal::Obj;
    uc::Wipe(pt); uc::Wipe(key);
    return ok;
}
static std::string FamCmdText(const std::string& body) { return "umbra-cmd-v1|" + ToUtf8(Fam().str(L"id")) + "|" + body; }
static bool FamSign(const std::string& msg, uint8_t sig[64]) {
    if (!g_famSign.IsSet() || !CodeActive()) return false;
    g_famSign.With([&](const uint8_t* seed) {
        uint8_t s[32], sk[64], pk[32];
        memcpy(s, seed, 32);
        crypto_eddsa_key_pair(sk, pk, s);
        crypto_eddsa_sign(sig, sk, (const uint8_t*)msg.data(), msg.size());
        crypto_wipe(sk, 64);
        return 0;
    });
    return true;
}
static bool FamWrapKey(const std::wstring& pass, const uc::Bytes& salt, uint8_t out[32]) {
    std::string pw = ToUtf8(pass);
    bool ok = uc::Argon2id((const uint8_t*)pw.data(), pw.size(), salt.data(), salt.size(), 65536, 3, 1, out, 32);
    uc::Wipe(pw);
    return ok;
}
static bool FamWrap(const std::wstring& pass, const uint8_t seed[32]) {
    uc::Bytes salt = uc::Random(16);
    uint8_t wk[32];
    if (!FamWrapKey(pass, salt, wk)) return false;
    std::string aad = "umbra-family-sign|" + ToUtf8(Fam().str(L"id"));
    uc::Bytes sealed; uc::Seal(wk, seed, 32, aad.data(), aad.size(), sealed);
    uc::Wipe(wk, 32);
    Fam().set(L"wrapSalt", JVal::S(FromUtf8(uc::B64(salt))));
    Fam().set(L"wrap", JVal::S(FromUtf8(uc::B64(sealed))));
    return true;
}

static void FamFlush();
static void FamSend(JVal m) {
    if (!FamOn()) return;
    m.set(L"dev", JVal::S(Fam().str(L"device"))); m.set(L"name", JVal::S(Fam().str(L"name")));
    m.set(L"t", JVal::N((double)time(nullptr)));
    std::string blob = FamSeal(m);
    if (blob.empty() || blob.size() > 16000) return;
    JVal* box = FamMut(Fam(), L"outbox");
    if (!box || box->t != JVal::Arr) { Fam().set(L"outbox", JVal::A()); box = FamMut(Fam(), L"outbox"); }
    box->push(JVal::S(FromUtf8(blob)));
    if (box->a.size() > 200) box->a.erase(box->a.begin(), box->a.begin() + (box->a.size() - 200));
    FamSave();
    FamFlush();
}
static void FamFlush() {
    if (g_famSending || !FamOn()) return;
    const JVal* box = FamMut(Fam(), L"outbox");
    if (!box || box->a.empty()) return;
    g_famSending = true;
    std::vector<std::string> blobs;
    for (size_t i = 0; i < box->a.size() && i < 20; ++i) blobs.push_back(ToUtf8(box->a[i].s));
    std::wstring url = FamRelay() + L"/v1/families/" + Fam().str(L"id") + L"/events", proxy = FamProxy();
    std::wstring hdr = L"Authorization: Bearer " + FamToken() + L"\r\nContent-Type: application/json\r\n";
    std::wstring id = Fam().str(L"id");
    std::thread([blobs, url, proxy, hdr, id] {
        size_t sent = 0; bool failed = false;
        for (auto& b : blobs) {
            std::string out;
            int st = FamHttp(url, L"POST", hdr, "{\"blob\":\"" + b + "\"}", out, proxy, 15000);
            if (st == 200) ++sent;
            else if (st == 400 || st == 413) ++sent;
            else { failed = true; if (st == 404) Sleep(1500); else Sleep(20000); break; }
        }
        RunLater([sent, id] {
            g_famSending = false;
            if (Fam().str(L"id") != id) return;
            JVal* box = FamMut(Fam(), L"outbox");
            if (box && sent) { box->a.erase(box->a.begin(), box->a.begin() + std::min(sent, box->a.size())); FamSave(); }
            FamFlush();
        });
    }).detach();
}

static void FamUiUpdate();
static void FamNotify(const std::wstring& title, const std::wstring& text) {
    if (KidMode() || !FamParent()) return;
    Toast(title + L": " + text);
    if (WinOf(GetForegroundWindow())) return;
    FLASHWINFO fi{sizeof fi, LastWin()->hwnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0};
    FlashWindowEx(&fi);
    NOTIFYICONDATAW nid{}; nid.cbSize = sizeof nid; nid.hWnd = g_app; nid.uID = 7;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_INFO;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    wcsncpy_s(nid.szTip, L"Umbra family alerts", _TRUNCATE);
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO;
    if (!g_famTray) { g_famTray = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE; }
    else Shell_NotifyIconW(NIM_MODIFY, &nid);
}
static void FamTrayRemove() {
    if (!g_famTray) return;
    NOTIFYICONDATAW nid{}; nid.cbSize = sizeof nid; nid.hWnd = g_app; nid.uID = 7;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_famTray = false;
}
static JVal& FamList(const wchar_t* key, bool obj = false) {
    JVal* v = FamMut(Fam(), key);
    if (!v || v->t != (obj ? JVal::Obj : JVal::Arr)) { Fam().set(key, obj ? JVal::O() : JVal::A()); v = FamMut(Fam(), key); }
    return *v;
}
static void FamMarkDone(const std::wstring& dev, double ask) {
    for (auto& f : FamList(L"feed").a)
        if (f.str(L"dev") == dev && f.get(L"e") && f.get(L"e")->num(L"time") == ask) f.set(L"done", JVal::B(true));
}
static void FamReopen(const std::wstring& url, const std::wstring& scope) {
    std::vector<std::pair<int, std::wstring>> open;
    for (auto& kv : g_kidBlocks) {
        bool match = scope == L"site" ? SiteOf(Lower(HostOf(kv.second.url))) == SiteOf(Lower(HostOf(url))) : kv.second.url == url;
        if (match && !kv.second.dns) open.push_back({kv.first, kv.second.url});
    }
    for (auto& [tab, u] : open) {
        g_kidBlocks.erase(tab);
        SendKidBar(tab);
        if (Tab* t = FindTab(tab)) if (t->wv) t->wv->Navigate(u.c_str());
    }
}
static void FamCommand(const JVal& m) {
    uc::Bytes pub, sig;
    std::string body = ToUtf8(m.str(L"body"));
    if (!FamBytes(Fam().str(L"pub"), pub, 32) || !FamBytes(m.str(L"sig"), sig, 64) || body.size() > 8000) return;
    std::string text = FamCmdText(body);
    if (crypto_eddsa_check(sig.data(), pub.data(), (const uint8_t*)text.data(), text.size()) != 0) return;
    JVal c; if (!JParse(FromUtf8(body), c) || c.t != JVal::Obj) return;
    double now = (double)time(nullptr), t = c.num(L"t");
    if (now - t > 30 * 86400.0 || t - now > 86400.0) return;
    std::wstring cid = c.str(L"id");
    JVal& seen = FamList(L"cmds");
    for (auto& s : seen.a) if (s.s == cid) return;
    seen.push(JVal::S(cid));
    if (seen.a.size() > 1000) seen.a.erase(seen.a.begin(), seen.a.begin() + (seen.a.size() - 1000));
    std::wstring op = c.str(L"op"), askDev = c.str(L"askDev"), url = c.str(L"url"), scope = c.str(L"scope", L"site");
    double ask = c.num(L"ask", 0);
    if (ask) FamMarkDone(askDev, ask);
    if (op == L"approve" && scope == L"site")
        for (auto& f : FamList(L"feed").a)
            if (const JVal* e = f.get(L"e")) if (!e->boolean(L"ask") && SiteOf(Lower(HostOf(e->str(L"url")))) == SiteOf(Lower(HostOf(url)))) f.set(L"done", JVal::B(true));
    if (ask && askDev == Fam().str(L"device")) KidAskDone(ask);
    if (op == L"approve") {
        if (!StartsWith(Lower(url), L"https://") && !StartsWith(Lower(url), L"http://")) return;
        if (scope != L"site" && scope != L"page" && scope != L"channel") return;
        KidApprove(url, scope, c.str(L"title").substr(0, 120), [url, scope](bool ok, std::wstring) {
            if (!ok) return;
            if (KidMode()) { FamReopen(url, scope); Toast(L"A parent approved " + HostOf(url)); }
            SendSettingsState();
        });
    }
}
static void FamHandle(const JVal& m) {
    std::wstring k = m.str(L"k"), dev = m.str(L"dev");
    if (dev.empty() || dev.size() > 64) return;
    bool mine = dev == Fam().str(L"device");
    if (k != L"cmd") {
        JVal& devs = FamList(L"devices", true);
        JVal d = devs.get(dev) ? *devs.get(dev) : JVal::O();
        d.set(L"name", JVal::S(m.str(L"name").substr(0, 80)));
        d.set(L"seen", JVal::N(m.num(L"t")));
        if (k == L"hello") { d.set(L"role", JVal::S(m.str(L"role") == L"parent" ? L"parent" : L"child")); d.set(L"kid", JVal::B(m.boolean(L"kid"))); }
        if (k == L"leave") { std::erase_if(devs.o, [&](auto& kv) { return kv.first == dev; }); }
        else devs.set(dev, std::move(d));
    }
    if (k == L"alert" && !mine && FamParent()) {
        const JVal* e = m.get(L"e");
        if (!e || e->t != JVal::Obj) return;
        JVal f = JVal::O();
        f.set(L"dev", JVal::S(dev)); f.set(L"name", JVal::S(m.str(L"name").substr(0, 80))); f.set(L"t", JVal::N(m.num(L"t")));
        f.set(L"e", *e);
        JVal& feed = FamList(L"feed");
        feed.push(std::move(f));
        if (feed.a.size() > 300) feed.a.erase(feed.a.begin(), feed.a.begin() + (feed.a.size() - 300));
        std::wstring who = m.str(L"name").substr(0, 80), what = e->str(L"url");
        std::wstring host = HostOf(what); if (!host.empty()) what = host;
        if (e->boolean(L"ask")) FamNotify(who, L"asks for " + (e->str(L"title").empty() ? what : e->str(L"title").substr(0, 80)));
        else FamNotify(who, (e->boolean(L"shown") ? L"page closed after it opened: " : L"blocked ") + what);
    } else if (k == L"done") {
        FamMarkDone(m.str(L"askDev"), m.num(L"ask"));
    } else if (k == L"cmd") {
        FamCommand(m);
    }
}
static void FamilyReceive(const JVal& events) {
    if (!FamOn()) return;
    for (auto& e : events.a) {
        double seq = e.num(L"seq");
        if (seq <= Fam().num(L"after", 0)) continue;
        Fam().set(L"after", JVal::N(seq));
        JVal m;
        if (FamOpen(e.str(L"blob"), m)) FamHandle(m);
    }
    FamSave();
    FamUiUpdate();
}
static void FamSetStatus(const std::wstring& s) {
    if (g_famStatus == s) return;
    g_famStatus = s;
    if (s == L"ok") FamFlush();
    SendSettingsState();
}
static void FamilyListen() {
    if (!FamOn()) return;
    int gen = ++g_famGen;
    std::wstring base = FamRelay() + L"/v1/families/" + Fam().str(L"id"), proxy = FamProxy();
    std::wstring auth = L"Authorization: Bearer " + FamToken() + L"\r\n";
    double after = Fam().num(L"after", 0);
    std::thread([gen, base, proxy, auth, after]() mutable {
        int backoff = 2;
        bool first = true;
        while (g_famGen == gen) {
            std::string out;
            int st = FamHttp(base + L"/events?after=" + std::to_wstring((long long)after) + (first ? L"&wait=0" : L"&wait=25"), L"GET", auth, "", out, proxy, 40000);
            first = false;
            if (g_famGen != gen) return;
            JVal v;
            if (st == 200 && JParse(FromUtf8(out), v)) {
                backoff = 2;
                const JVal* ev = v.get(L"events");
                if (ev && !ev->a.empty()) {
                    after = ev->a.back().num(L"seq");
                    JVal copy = *ev;
                    RunLater([gen, copy] { if (g_famGen == gen) FamilyReceive(copy); });
                } else if (v.num(L"last") < after) {
                    after = v.num(L"last");
                }
                RunLater([gen] { if (g_famGen == gen) FamSetStatus(L"ok"); });
                continue;
            }
            if (st == 404) {
                std::string o2;
                int c = FamHttp(base, L"POST", auth, "", o2, proxy, 15000);
                if (c == 200 || c == 201) { first = true; RunLater([gen] { if (g_famGen == gen) { FamSetStatus(L"ok"); FamFlush(); } }); continue; }
            }
            std::wstring s = st == -1 ? L"proxy" : L"offline";
            RunLater([gen, s] { if (g_famGen == gen) FamSetStatus(s); });
            for (int i = 0; i < backoff * 10 && g_famGen == gen; ++i) Sleep(100);
            backoff = std::min(backoff * 2, 60);
        }
    }).detach();
}
static void FamilyStart() {
    if (g_famStarted || !FamOn()) return;
    g_famStarted = true;
    JVal h = JVal::O(); h.set(L"k", JVal::S(L"hello")); h.set(L"role", JVal::S(Fam().str(L"role"))); h.set(L"kid", JVal::B(KidMode()));
    FamSend(h);
    FamilyListen();
}

static void FamilyAlert(const JVal& entry) {
    if (!FamOn() || !KidMode()) return;
    JVal e = entry;
    if (e.str(L"url").size() > 2000) e.set(L"url", JVal::S(e.str(L"url").substr(0, 2000)));
    JVal m = JVal::O(); m.set(L"k", JVal::S(L"alert")); m.set(L"e", e);
    FamSend(m);
}
static void FamilyDone(double when) {
    if (!FamOn()) return;
    JVal m = JVal::O(); m.set(L"k", JVal::S(L"done")); m.set(L"askDev", JVal::S(Fam().str(L"device"))); m.set(L"ask", JVal::N(when));
    FamSend(m);
}
static void FamilyUnlock(const std::wstring& pass) {
    if (!FamParent() || g_famSign.IsSet()) return;
    uc::Bytes salt, sealed, seed;
    if (!uc::UnB64(ToUtf8(Fam().str(L"wrapSalt")), salt) || !uc::UnB64(ToUtf8(Fam().str(L"wrap")), sealed)) return;
    uint8_t wk[32];
    if (!FamWrapKey(pass, salt, wk)) return;
    std::string aad = "umbra-family-sign|" + ToUtf8(Fam().str(L"id"));
    if (uc::Open(wk, sealed, aad.data(), aad.size(), seed) && seed.size() == 32) g_famSign.Set(seed.data());
    uc::Wipe(wk, 32); uc::Wipe(seed);
}
static void FamilyLock() { g_famSign.Clear(); }
static bool FamilyRewrap(const std::wstring& pass) {
    if (!FamParent()) return true;
    if (!g_famSign.IsSet() || !CodeActive()) return false;
    bool ok = g_famSign.With([&](const uint8_t* seed) { return FamWrap(pass, seed); });
    if (ok) FamSave();
    return ok;
}
static bool FamilyNeedsCode() { return FamParent(); }

static const char* kFamAlpha = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static std::wstring FamInviteCode(const uint8_t s[10]) {
    std::wstring out; uint32_t v = 0; int bits = 0, n = 0;
    for (int i = 0; i < 10; ++i) {
        v = (v << 8) | s[i]; bits += 8;
        while (bits >= 5) { bits -= 5; if (n && n % 4 == 0) out += L'-'; out += (wchar_t)kFamAlpha[(v >> bits) & 31]; ++n; }
    }
    return out;
}
static bool FamInviteSecret(const std::wstring& code, uint8_t s[10]) {
    std::string clean;
    for (wchar_t c : code) {
        if (c == L'-' || c == L' ') continue;
        c = (wchar_t)towupper(c);
        if (c == L'O') c = L'0'; else if (c == L'I' || c == L'L') c = L'1';
        const char* p = c < 128 ? strchr(kFamAlpha, (char)c) : nullptr;
        if (!p || !c) return false;
        clean += (char)(p - kFamAlpha);
    }
    if (clean.size() != 16) return false;
    uint32_t v = 0; int bits = 0, n = 0;
    for (char x : clean) { v = (v << 5) | (uint8_t)x; bits += 5; if (bits >= 8) { bits -= 8; s[n++] = (uint8_t)(v >> bits); } }
    return n == 10;
}
static void FamInviteKeys(const uint8_t s[10], uint8_t key[32], std::wstring& id) {
    uint8_t h[32];
    uc::Kdf(s, 10, "umbra invite id", nullptr, 0, h, 32); id = FromUtf8(FamHex(h, 32));
    uc::Kdf(s, 10, "umbra invite key", nullptr, 0, key, 32);
}

static JVal FamFeedJson() {
    JVal a = JVal::A();
    if (!KidMode()) for (auto& f : FamList(L"feed").a) a.push(f);
    return a;
}
static void FamUiUpdate() {
    if (KidMode()) return;
    JVal r = JVal::O(); r.set(L"type", JVal::S(L"famFeed")); r.set(L"feed", FamFeedJson());
    r.set(L"seen", JVal::N(Fam().num(L"seen", 0)));
    Broadcast(r);
    SendSettingsState();
}
static int FamUnseen() {
    if (KidMode() || !FamParent()) return 0;
    double seen = Fam().num(L"seen", 0); int n = 0;
    for (auto& f : FamList(L"feed").a) if (f.num(L"t") > seen && !f.boolean(L"done")) ++n;
    return n;
}
static void FamilyDecorate(JVal& s) {
    if (KidMode()) return;
    s.set(L"famOn", JVal::B(FamOn()));
    if (!FamOn()) return;
    s.set(L"famRole", JVal::S(Fam().str(L"role")));
    s.set(L"famName", JVal::S(Fam().str(L"name")));
    s.set(L"famStatus", JVal::S(g_famStatus));
    s.set(L"famUnseen", JVal::N(FamUnseen()));
    s.set(L"famCanSign", JVal::B(g_famSign.IsSet() && CodeActive()));
    JVal devs = JVal::A();
    if (const JVal* d = Fam().get(L"devices"))
        for (auto& [id, v] : d->o) {
            JVal o = JVal::O(); o.set(L"name", JVal::S(v.str(L"name"))); o.set(L"role", JVal::S(v.str(L"role", L"child")));
            o.set(L"kid", JVal::B(v.boolean(L"kid"))); o.set(L"seen", JVal::N(v.num(L"seen"))); o.set(L"me", JVal::B(id == Fam().str(L"device")));
            devs.push(std::move(o));
        }
    s.set(L"famDevices", devs);
}

static void FamilyMessage(const std::wstring& type, const JVal& m) {
    if (KidMode()) return;
    auto reply = [](bool ok, const std::wstring& text) {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"famResult")); r.set(L"ok", JVal::B(ok)); r.set(L"text", JVal::S(text)); Send(r);
    };
    auto checkCode = [&](std::wstring& pass) -> bool {
        if (g_settings.str(L"kidHash").empty()) { reply(false, L"Set a family code in Kid mode first."); return false; }
        if (int w = KidLockWait()) { reply(false, L"Too many tries. Try again in " + std::to_wstring((w + 59) / 60) + L" min."); return false; }
        if (!KidCheckPass(pass)) { reply(false, L"That family code isn't right."); SendSettingsState(); return false; }
        g_parentUntil = GetTickCount64() + 10 * 60000;
        return true;
    };
    std::wstring name = m.str(L"name").substr(0, 60);
    if (name.empty()) name = FamDefaultName();

    if (type == L"famGet") {
        FamUiUpdate();
        Fam().set(L"seen", JVal::N((double)time(nullptr))); FamSave(); SendSettingsState();
    } else if (type == L"famSeen") {
        Fam().set(L"seen", JVal::N((double)time(nullptr))); FamSave(); SendSettingsState();
    } else if (type == L"famCreate") {
        if (FamOn()) return;
        std::wstring pass = m.str(L"pass");
        bool ok = checkCode(pass);
        if (!ok) { uc::Wipe(pass); return; }
        uint8_t key[32], seed[32], sk[64], pub[32], seedCopy[32];
        uc::Random(key, 32); uc::Random(seed, 32); memcpy(seedCopy, seed, 32);
        crypto_eddsa_key_pair(sk, pub, seedCopy); crypto_wipe(sk, 64);
        g_family = JVal::O();
        Fam().set(L"v", JVal::N(1));
        Fam().set(L"relay", JVal::S(FamRelayDefault()));
        Fam().set(L"id", JVal::S(FamRandomId(16)));
        Fam().set(L"key", JVal::S(FamB64(key, 32)));
        Fam().set(L"pub", JVal::S(FamB64(pub, 32)));
        Fam().set(L"device", JVal::S(FamRandomId(8)));
        Fam().set(L"name", JVal::S(name));
        Fam().set(L"role", JVal::S(L"parent"));
        bool wrapped = FamWrap(pass, seed);
        if (wrapped) g_famSign.Set(seed);
        uc::Wipe(pass); uc::Wipe(key, 32); uc::Wipe(seed, 32);
        if (!wrapped) { g_family = JVal::O(); reply(false, L"Couldn't start the family."); return; }
        FamSave();
        g_famStarted = false; FamilyStart();
        reply(true, L"Family started. Add your other devices with an invite code.");
        SendSettingsState();
    } else if (type == L"famInvite") {
        if (!FamParent()) return;
        if (!g_famSign.IsSet() || !CodeActive()) { reply(false, L"Enter the family code first."); return; }
        std::wstring role = m.str(L"role") == L"parent" ? L"parent" : L"child";
        uint8_t s[10], ik[32]; std::wstring iid;
        uc::Random(s, 10);
        FamInviteKeys(s, ik, iid);
        JVal p = JVal::O();
        p.set(L"v", JVal::N(1)); p.set(L"relay", JVal::S(FamRelay())); p.set(L"id", JVal::S(Fam().str(L"id")));
        p.set(L"key", JVal::S(Fam().str(L"key"))); p.set(L"pub", JVal::S(Fam().str(L"pub")));
        p.set(L"role", JVal::S(role)); p.set(L"from", JVal::S(Fam().str(L"name")));
        if (role == L"parent") g_famSign.With([&](const uint8_t* seed) { p.set(L"seed", JVal::S(FamB64(seed, 32))); return 0; });
        std::string pt = ToUtf8(p.dump()), aad = "umbra-invite-v1|" + ToUtf8(iid);
        uc::Bytes sealed; uc::Seal(ik, pt.data(), pt.size(), aad.data(), aad.size(), sealed);
        uc::Wipe(pt); uc::Wipe(ik, 32); if (JVal* sp = FamMut(p, L"seed")) uc::Wipe(sp->s);
        std::wstring code = FamInviteCode(s); uc::Wipe(s, 10);
        std::wstring url = FamRelay() + L"/v1/invites/" + iid, proxy = FamProxy();
        std::wstring hdr = L"Authorization: Bearer " + FamToken() + L"\r\nX-Umbra-Family: " + Fam().str(L"id") + L"\r\nContent-Type: application/json\r\n";
        std::string body = "{\"blob\":\"" + uc::B64(sealed) + "\"}";
        std::thread([url, proxy, hdr, body, code, role] {
            std::string out;
            int st = FamHttp(url, L"POST", hdr, body, out, proxy, 15000);
            RunLater([st, code, role] {
                JVal r = JVal::O(); r.set(L"type", JVal::S(L"famInvite"));
                if (st == 200) { r.set(L"code", JVal::S(code)); r.set(L"role", JVal::S(role)); r.set(L"until", JVal::N((double)time(nullptr) + 15 * 60)); }
                else r.set(L"error", JVal::S(st == 429 ? L"Too many invites at once. Use one, or wait 15 minutes." : L"Couldn't reach the family sync server."));
                Send(r);
            });
        }).detach();
    } else if (type == L"famJoin") {
        if (FamOn()) return;
        std::wstring pass = m.str(L"pass");
        uint8_t s[10];
        if (!FamInviteSecret(m.str(L"code"), s)) { uc::Wipe(pass); reply(false, L"That invite code isn't complete. It has 16 letters and numbers."); return; }
        if (!checkCode(pass)) { uc::Wipe(pass); uc::Wipe(s, 10); return; }
        uint8_t ik[32]; std::wstring iid;
        FamInviteKeys(s, ik, iid); uc::Wipe(s, 10);
        std::vector<uint8_t> key(ik, ik + 32); uc::Wipe(ik, 32);
        std::wstring url = FamRelayDefault() + L"/v1/invites/" + iid, proxy = FamProxy();
        reply(true, L"Joining...");
        std::thread([url, proxy, key, iid, pass, name]() mutable {
            std::string out;
            int st = FamHttp(url, L"GET", L"", "", out, proxy, 15000);
            RunLater([st, out, key, iid, pass, name]() mutable {
                auto fail = [&](const std::wstring& t) {
                    uc::Wipe(pass); uc::Wipe(key.data(), key.size());
                    JVal r = JVal::O(); r.set(L"type", JVal::S(L"famResult")); r.set(L"ok", JVal::B(false)); r.set(L"text", JVal::S(t)); Send(r);
                };
                JVal v, p; uc::Bytes sealed, pt;
                if (st != 200) { fail(st == 0 || st == -1 ? L"Couldn't reach the family sync server." : L"That invite code was already used or has expired. Make a new one."); return; }
                std::string aad = "umbra-invite-v1|" + ToUtf8(iid);
                if (!JParse(FromUtf8(out), v) || !uc::UnB64(ToUtf8(v.str(L"blob")), sealed) ||
                    !uc::Open(key.data(), sealed, aad.data(), aad.size(), pt) || !JParse(FromUtf8(std::string(pt.begin(), pt.end())), p)) {
                    uc::Wipe(pt); fail(L"That invite couldn't be opened."); return;
                }
                uc::Wipe(pt);
                uc::Bytes k32, pub, seed;
                std::wstring role = p.str(L"role") == L"parent" ? L"parent" : L"child";
                std::wstring fid = p.str(L"id");
                bool valid = fid.size() == 32 && FamBytes(p.str(L"key"), k32, 32) && FamBytes(p.str(L"pub"), pub, 32) &&
                             (role == L"child" || FamBytes(p.str(L"seed"), seed, 32));
                uc::Wipe(k32);
                if (JVal* sp = FamMut(p, L"seed")) uc::Wipe(sp->s);
                if (!valid || FamOn()) { uc::Wipe(seed); fail(L"That invite couldn't be opened."); return; }
                g_family = JVal::O();
                Fam().set(L"v", JVal::N(1));
                std::wstring relay = p.str(L"relay");
                Fam().set(L"relay", JVal::S(StartsWith(relay, L"https://") || (g_dev && !relay.empty()) ? relay : std::wstring(kRelayUrl)));
                Fam().set(L"id", JVal::S(fid)); Fam().set(L"key", JVal::S(p.str(L"key"))); Fam().set(L"pub", JVal::S(p.str(L"pub")));
                Fam().set(L"device", JVal::S(FamRandomId(8))); Fam().set(L"name", JVal::S(name)); Fam().set(L"role", JVal::S(role));
                if (role == L"parent") {
                    if (!FamWrap(pass, seed.data())) { g_family = JVal::O(); uc::Wipe(seed); fail(L"Couldn't join the family."); return; }
                    g_famSign.Set(seed.data());
                }
                uc::Wipe(seed); uc::Wipe(pass); uc::Wipe(key.data(), key.size());
                FamSave();
                g_famStarted = false; FamilyStart();
                JVal r = JVal::O(); r.set(L"type", JVal::S(L"famResult")); r.set(L"ok", JVal::B(true));
                r.set(L"text", JVal::S(role == L"parent" ? L"Joined. Alerts from your children's devices will show up here." : L"Joined. This device's kid-mode alerts and requests now reach the parents' devices."));
                Send(r);
                SendSettingsState();
            });
        }).detach();
    } else if (!FamOn()) {
        return;
    } else if (type == L"famLeave") {
        if (!g_settings.str(L"kidHash").empty() && !CodeActive()) { reply(false, L"Enter the family code first."); return; }
        JVal bye = JVal::O(); bye.set(L"k", JVal::S(L"leave"));
        std::string blob = (bye.set(L"dev", JVal::S(Fam().str(L"device"))), bye.set(L"name", JVal::S(Fam().str(L"name"))),
                            bye.set(L"t", JVal::N((double)time(nullptr))), FamSeal(bye));
        std::wstring url = FamRelay() + L"/v1/families/" + Fam().str(L"id") + L"/events", proxy = FamProxy();
        std::wstring hdr = L"Authorization: Bearer " + FamToken() + L"\r\nContent-Type: application/json\r\n";
        std::thread([url, proxy, hdr, blob] { std::string out; FamHttp(url, L"POST", hdr, "{\"blob\":\"" + blob + "\"}", out, proxy, 10000); }).detach();
        ++g_famGen;
        g_famSign.Clear();
        DeleteFileW(FamilyPath().c_str());
        g_family = JVal::O(); g_famStarted = false; g_famStatus.clear();
        FamTrayRemove();
        reply(true, L"This device left the family.");
        SendSettingsState();
    } else if (type == L"famRename") {
        if (!g_settings.str(L"kidHash").empty() && !CodeActive()) { reply(false, L"Enter the family code first."); return; }
        Fam().set(L"name", JVal::S(name)); FamSave();
        JVal h = JVal::O(); h.set(L"k", JVal::S(L"hello")); h.set(L"role", JVal::S(Fam().str(L"role"))); h.set(L"kid", JVal::B(false));
        FamSend(h);
        SendSettingsState();
    } else if (type == L"famAnswer") {
        if (!FamParent()) return;
        if (!g_famSign.IsSet() || !CodeActive()) { reply(false, L"Enter the family code first."); return; }
        std::wstring dev = m.str(L"dev"), op = m.str(L"op") == L"decline" ? L"decline" : L"approve", scope = m.str(L"scope", L"site");
        double when = m.num(L"time", 0);
        const JVal* entry = nullptr;
        for (auto& f : FamList(L"feed").a) if (f.str(L"dev") == dev && f.get(L"e") && f.get(L"e")->num(L"time") == when) entry = f.get(L"e");
        if (!entry) return;
        bool isAsk = entry->boolean(L"ask");
        JVal c = JVal::O();
        c.set(L"op", JVal::S(op)); c.set(L"id", JVal::S(FamRandomId(12))); c.set(L"t", JVal::N((double)time(nullptr)));
        c.set(L"url", JVal::S(entry->str(L"url"))); c.set(L"scope", JVal::S(scope));
        c.set(L"title", JVal::S(entry->str(L"title").substr(0, 120)));
        if (isAsk) { c.set(L"askDev", JVal::S(dev)); c.set(L"ask", JVal::N(when)); }
        std::string body = ToUtf8(c.dump());
        uint8_t sig[64];
        if (!FamSign(FamCmdText(body), sig)) { reply(false, L"Enter the family code first."); return; }
        JVal cmd = JVal::O(); cmd.set(L"k", JVal::S(L"cmd")); cmd.set(L"body", JVal::S(FromUtf8(body))); cmd.set(L"sig", JVal::S(FamB64(sig, 64)));
        FamSend(cmd);
        if (isAsk) FamMarkDone(dev, when);
        FamSave();
        reply(true, op == L"decline" ? L"Declined." : L"Approved on every device in the family.");
        FamUiUpdate();
    } else if (type == L"famClear") {
        Fam().set(L"feed", JVal::A()); FamSave(); FamUiUpdate();
    }
}
