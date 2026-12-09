
enum WellState { WS_OK, WS_BREAK, WS_TIMESUP, WS_BEDTIME };
static WellState g_wellState = WS_OK;
static double g_sessionSecs = 0, g_idleSecs = 0, g_breakUntil = 0, g_pendingSince = 0;
static ULONGLONG g_lastTick = 0;
static JVal g_kidTime; static bool g_kidTimeLoaded = false;
static int g_kidTimeDirty = 0;
static std::map<std::wstring, double> g_pausePassed;

static std::wstring KidTimePath() { return g_dataDir + (KidMode() ? L"\\kidtime.json" : L"\\focustime.json"); }
static JVal& KidTime() {
    if (!g_kidTimeLoaded) {
        g_kidTimeLoaded = true;
        std::string raw; JVal v;
        g_kidTime = ReadAll(KidTimePath(), raw) && JParse(FromUtf8(raw), v) && v.t == JVal::Obj ? std::move(v) : JVal::O();
    }
    return g_kidTime;
}
static std::wstring DayKey(const SYSTEMTIME& st) {
    wchar_t b[16]; swprintf_s(b, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay); return b;
}
static JVal& Today() {
    SYSTEMTIME st; GetLocalTime(&st);
    std::wstring k = DayKey(st);
    JVal& t = KidTime();
    if (!t.get(k)) {
        JVal d = JVal::O(); d.set(L"total", JVal::N(0)); d.set(L"sites", JVal::O()); d.set(L"extra", JVal::N(0));
        t.set(k, d);
        while (t.o.size() > 35) {
            auto oldest = std::min_element(t.o.begin(), t.o.end(), [](auto& a, auto& b) { return a.first < b.first; });
            t.o.erase(oldest);
        }
    }
    for (auto& kv : t.o) if (kv.first == k) return kv.second;
    return t.o.back().second;
}
static void SaveKidTime() { WriteFileAtomic(KidTimePath(), ToUtf8(KidTime().dump())); g_kidTimeDirty = 0; }

static int ClockMinutes(const std::wstring& hhmm, int fallback) {
    int h = 0, m = 0;
    if (swscanf_s(hhmm.c_str(), L"%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return fallback;
    return h * 60 + m;
}
static int NowMinutes() { SYSTEMTIME st; GetLocalTime(&st); return st.wHour * 60 + st.wMinute; }
static bool InWindow(int now, int from, int to) { return from <= to ? (now >= from && now < to) : (now >= from || now < to); }

static bool Bedtime() {
    if (!g_settings.boolean(L"kidBedtimeOn", true)) return false;
    return InWindow(NowMinutes(), ClockMinutes(g_settings.str(L"kidScreensOff"), 20 * 60), ClockMinutes(g_settings.str(L"kidScreensOn"), 7 * 60));
}
static bool Evening() {
    if (!KidMode()) return InWindow(NowMinutes(), ClockMinutes(g_settings.str(L"focusWindDown"), 22 * 60), 5 * 60);
    if (!g_settings.boolean(L"kidBedtimeOn", true)) return false;
    int off = ClockMinutes(g_settings.str(L"kidScreensOff"), 20 * 60);
    return InWindow(NowMinutes(), (off + 1440 - 120) % 1440, off);
}
static int DailyLimitSecs() {
    SYSTEMTIME st; GetLocalTime(&st);
    bool weekend = st.wDayOfWeek == 0 || st.wDayOfWeek == 6;
    double m = g_settings.num(weekend ? L"kidWeekendMinutes" : L"kidDailyMinutes", weekend ? 180 : 120);
    return m <= 0 ? 0 : (int)(m * 60);
}
static int SecondsLeft() {
    int lim = DailyLimitSecs();
    if (!lim) return -1;
    JVal& d = Today();
    return std::max(0, (int)(lim + d.num(L"extra") * 60 - d.num(L"total")));
}
static bool OverrideActive() { return (double)time(nullptr) < Today().num(L"override"); }

static WellState WellCompute() {
    if (!KidMode() || OverrideActive()) return WS_OK;
    if (Bedtime()) return WS_BEDTIME;
    if (SecondsLeft() == 0) return WS_TIMESUP;
    if ((double)time(nullptr) < g_breakUntil) return WS_BREAK;
    return WS_OK;
}

static std::wstring ClockText(const std::wstring& hhmm) {
    int h = 0, m = 0;
    if (swscanf_s(hhmm.c_str(), L"%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return HtmlEsc(hhmm);
    wchar_t b[16]; swprintf_s(b, L"%d:%02d %s", h % 12 == 0 ? 12 : h % 12, m, h < 12 ? L"AM" : L"PM");
    return b;
}
static std::wstring WellPageHtml(WellState s) {
    std::wstring title, body, extra;
    if (s == WS_BREAK) {
        int left = std::max(0, (int)(g_breakUntil - (double)time(nullptr)));
        int total = std::max(left, (int)g_settings.num(L"kidBreakMinutes", 5) * 60);
        title = L"Time for a break!";
        body = L"Stretch, get a drink of water, or look out a window.";
        extra = L"<svg class=ring viewBox=\"0 0 120 120\"><circle cx=60 cy=60 r=52 class=bg /><circle cx=60 cy=60 r=52 class=fg id=fg /></svg>"
                L"<p class=count>Back in <b id=c></b></p><script>let s=" + std::to_wstring(left) + L",T=" + std::to_wstring(total) +
                L";const c=document.getElementById('c'),g=document.getElementById('fg'),L=2*Math.PI*52;g.style.strokeDasharray=L;"
                L"const f=()=>{g.style.strokeDashoffset=L*(1-s/T);c.textContent=s>0?(s>=60?Math.ceil(s/60)+(s>=120?' minutes':' minute'):s+' seconds'):'a moment';if(s>0)s--;};f();setInterval(f,1000);</script>";
    } else if (s == WS_TIMESUP) {
        title = L"All done for today!";
        body = L"See you tomorrow. Need more time for homework? Ask a grown-up.";
    } else {
        title = L"Good night!";
        body = L"Screens are off until morning.";
        extra = L"<p class=count>Back at <b>" + ClockText(g_settings.str(L"kidScreensOn")) + L"</b></p>";
    }
    return LR"(<!DOCTYPE html><html lang=en><head><meta charset="utf-8"><title>)" + title + LR"(</title><style>
html{color-scheme:dark}body{margin:0;min-height:100vh;display:grid;place-items:center;background:#101418;color:#e9eef0;
font:16px "Segoe UI Variable Text","Segoe UI",sans-serif}.c{max-width:520px;padding:32px;text-align:center}
.ic{width:72px;height:72px;margin:0 auto 20px;border-radius:22px;background:#7ee2a81f;color:#7ee2a8;display:grid;place-items:center;
font:32px "Segoe Fluent Icons","Segoe MDL2 Assets"}h1{font:600 26px "Segoe UI Variable Display","Segoe UI",sans-serif;margin:0 0 10px}
p{color:#b4c0c4;line-height:1.6;margin:0 0 14px;font-size:18px}.count{font-size:24px;color:#e9eef0}.count b{font-variant-numeric:tabular-nums}
.ic{width:120px!important;height:120px!important;border-radius:36px!important;font-size:56px!important}h1{font-size:34px!important}
.ring{width:150px;height:150px;margin:8px auto 4px;display:block;transform:rotate(-90deg)}.ring circle{fill:none;stroke-width:12}
.ring .bg{stroke:#7ee2a826}.ring .fg{stroke:#7ee2a8;stroke-linecap:round;transition:stroke-dashoffset 1s linear}
</style></head><body><main class=c>)" + std::wstring(s == WS_BREAK ? L"" : s == WS_BEDTIME ? L"<div class=ic aria-hidden=true>&#xE708;</div>" : L"<div class=ic aria-hidden=true>&#xE706;</div>") +
        L"<h1>" + title + L"</h1><p>" + body + L"</p>" + extra + L"</main></body></html>";
}

static std::wstring PausePageHtml(const std::wstring& url, int secs, const std::wstring& note, const std::wstring& token) {
    std::wstring site = HtmlEsc(SiteOf(HostOf(url)));
    return LR"(<!DOCTYPE html><html lang=en><head><meta charset="utf-8"><title>Pause</title><style>
html{color-scheme:dark}body{margin:0;min-height:100vh;display:grid;place-items:center;background:#111116;color:#e8e8ee;
font:16px "Segoe UI Variable Text","Segoe UI",sans-serif}.c{max-width:500px;padding:32px;text-align:center}
h1{font:600 24px "Segoe UI Variable Display","Segoe UI",sans-serif;margin:0 0 10px}p{color:#a4a4b0;line-height:1.6;margin:0 0 22px}
.b{display:flex;gap:10px;justify-content:center}a,button{font:inherit;font-size:15px;border:0;border-radius:10px;padding:10px 18px;text-decoration:none;cursor:pointer}.go:disabled{cursor:default}
.no{background:#a99bff;color:#14121f;font-weight:600}.go{background:#22222b;color:#8b8b96}.go:disabled{opacity:.5}.go:not(:disabled){color:#e8e8ee}
.ring{font-size:42px;font-weight:300;margin:6px 0 18px;font-variant-numeric:tabular-nums}</style></head><body><main class=c>
<h1>Take a breath</h1><p>You're about to open <b>)" + site + LR"(</b>. Is this what you want to do right now?</p>)" + (note.empty() ? L"" : L"<p>" + HtmlEsc(note) + L"</p>") + LR"(<div class=ring id=r>)" + std::to_wstring(secs) + LR"(</div>
<div class=b><button class=no id=no autofocus>Never mind</button><button class=go id=go disabled>Open it</button></div>
<script>let s=)" + std::to_wstring(secs) + LR"(;const r=document.getElementById('r'),g=document.getElementById('go');
const t=setInterval(()=>{s--;r.textContent=s>0?s:'';if(s<=0){clearInterval(t);g.disabled=false;}},1000);
g.onclick=()=>{g.disabled=true;document.title=')" + token + LR"(';};
document.getElementById('no').onclick=()=>{if(history.length>1)history.back();else location.href='https://umbra.invalid/newtab';};</script>
</main></body></html>)";
}

static void ShowWellPage(Tab* t) {
    if (!t || !t->wv) return;
    std::wstring l = Lower(t->url);
    if (!t->wellShown && (StartsWith(l, L"https://") || StartsWith(l, L"http://"))) t->wellReturn = t->url;
    t->wellShown = true;
    ShowOwnPage(t, WellPageHtml(g_wellState));
}

static void RestoreWellPages() {
    for (auto& up : g_tabs) {
        Tab* t = up.get();
        if (!t->wellShown) continue;
        t->wellShown = false;
        if (t->wv) t->wv->Navigate(t->wellReturn.empty() ? NewTabTarget().c_str() : t->wellReturn.c_str());
        t->wellReturn.clear();
    }
}

static std::wstring WellFilter() {
    const bool kid = KidMode();
    std::wstring g = g_settings.str(kid ? L"kidGrayscale" : L"focusGrayscale");
    bool evening = Evening();
    std::wstring f;
    if (g == L"always" || (g == L"evening" && evening)) {
        int pct = std::clamp((int)g_settings.num(kid ? L"kidGrayAmount" : L"focusGrayAmount", 100), 10, 100);
        f += L"grayscale(" + std::to_wstring(pct) + L"%) ";
    }
    if (evening && g_settings.boolean(kid ? L"kidEveningDim" : L"focusEveningDim", kid)) f += L"brightness(0.82) sepia(0.18) ";
    return Trim(f);
}
static std::wstring g_appliedFilter;
static void ApplyWellFilter(Tab* t);
static void RefreshWellFilter() {
    std::wstring f = WellFilter();
    if (f != g_appliedFilter) { g_appliedFilter = f; for (auto& up : g_tabs) ApplyWellFilter(up.get()); }
}
static void ApplyWellFilter(Tab* t) {
    if (!t || !t->wv) return;
    std::wstring f = WellFilter();
    if (f.empty() && g_appliedFilter.empty() && !KidMode()) return;
    std::wstring js = L"(()=>{let s=document.getElementById('umbra-well');if(!s){s=document.createElement('style');s.id='umbra-well';(document.head||document.documentElement).append(s);}s.textContent=" +
        std::wstring(f.empty() ? L"''" : L"'html{filter:" + f + L" !important}'") + L";})()";
    t->wv->ExecuteScript(js.c_str(), nullptr);
}
static void ApplyWellZoom(Tab* t) {
    if (!KidMode() || !t || !t->ctrl) return;
    double z = g_settings.num(L"kidZoom", 100);
    if (z >= 80 && z <= 200) t->ctrl->put_ZoomFactor(z / 100.0);
}

static const wchar_t* kWellScript = LR"JS((() => {
  if (window.top !== window || !/(^|\.)youtube\.com$/.test(location.hostname)) return;
  const css = `ytd-reel-shelf-renderer, ytd-rich-shelf-renderer[is-shorts], ytd-rich-section-renderer, ytd-shorts,
    a[title="Shorts"], ytd-guide-entry-renderer:has(a[title="Shorts"]), ytd-mini-guide-entry-renderer[aria-label="Shorts"],
    #related, ytd-watch-next-secondary-results-renderer, .ytp-endscreen-content, .ytp-ce-element, .ytp-autonav-endscreen-countdown-overlay,
    .ytp-autonav-toggle-button-container, ytd-browse[page-subtype="home"] ytd-rich-grid-renderer { display: none !important; }`;
  const add = () => { if (!document.documentElement || document.getElementById("umbra-calm")) return; const s = document.createElement("style"); s.id = "umbra-calm"; s.textContent = css; (document.head || document.documentElement).append(s); };
  const tick = () => {
    add();
    if (location.pathname.startsWith("/shorts/")) { location.replace("/watch?v=" + location.pathname.split("/")[2]); return; }
    const t = document.querySelector('.ytp-autonav-toggle-button[aria-checked="true"]'); if (t) t.click();
  };
  setInterval(() => { try { tick(); } catch (e) {} }, 1000);
  try { tick(); } catch (e) {}
})();
)JS";

static double FocusSecondsToday();
static bool WellNavigation(int tab, const std::wstring& uri, ICoreWebView2NavigationStartingEventArgs* a) {
    const bool kid = KidMode();
    if (!kid && !g_settings.boolean(L"focusPause", false)) return false;
    Tab* t = FindTab(tab);
    if (!t) return false;
    std::wstring l = Lower(uri);
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) return false;
    t->pauseTarget.clear();
    if (!t->pausePass.empty() && uri == t->pausePass) { t->pausePass.clear(); return false; }
    t->pausePass.clear();
    if (StartsWith(uri, kOrigin)) return false;
    if (kid && g_wellState != WS_OK) {
        a->put_Cancel(TRUE);
        t->wellReturn = uri;
        RunLater([tab] { ShowWellPage(FindTab(tab)); });
        return true;
    }
    t->wellShown = false;
    std::wstring site = SiteOf(HostOf(uri));
    if (SiteListed(kid ? L"kidPauseSites" : L"focusPauseSites", HostOf(uri)) && SiteOf(HostOf(t->url)) != site) {
        auto it = g_pausePassed.find(site);
        double budget = kid ? 0 : g_settings.num(L"focusDailyMinutes", 0) * 60;
        bool over = budget > 0 && FocusSecondsToday() >= budget;
        if (over || it == g_pausePassed.end() || (double)time(nullptr) - it->second > 30 * 60) {
            a->put_Cancel(TRUE);
            int secs = over ? 30 : 10;
            std::wstring note = over ? L"You've used today's " + std::to_wstring((int)(budget / 60)) + L" minutes for these sites." : L"";
            RunLater([tab, uri, secs, note] {
                Tab* t = FindTab(tab);
                if (!t) return;
                t->pauseToken = FromUtf8(uc::B64(uc::Random(18)));
                for (auto& c : t->pauseToken) if (!iswalnum(c)) c = L'x';
                ShowOwnPage(t, PausePageHtml(uri, secs, note, t->pauseToken));
                t->pauseTarget = uri; t->pauseShown = GetTickCount64(); t->pauseSecs = secs;
            });
            return true;
        }
    }
    return false;
}

static void PauseGo(int tab) {
    Tab* t = FindTab(tab);
    if (!t || !t->wv || t->pauseTarget.empty()) return;
    if (GetTickCount64() - t->pauseShown < (ULONGLONG)(t->pauseSecs - 1) * 1000) return;
    std::wstring target = t->pauseTarget;
    t->pauseTarget.clear(); t->pauseToken.clear();
    g_pausePassed[SiteOf(HostOf(target))] = (double)time(nullptr);
    t->pausePass = target;
    t->wv->Navigate(target.c_str());
}

static void SendWell() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"kidWell"));
    m.set(L"state", JVal::S(g_wellState == WS_BREAK ? L"break" : g_wellState == WS_TIMESUP ? L"timesup" : g_wellState == WS_BEDTIME ? L"bedtime" : L"ok"));
    int left = SecondsLeft();
    m.set(L"left", JVal::N(left < 0 ? -1 : left / 60));
    m.set(L"tab", JVal::N(g_activeId));
    Send(m);
}

double FocusSecondsToday() {
    double sum = 0;
    if (const JVal* sites = Today().get(L"sites"); sites && sites->t == JVal::Obj)
        for (auto& kv : sites->o) if (SiteListed(L"focusPauseSites", kv.first)) sum += kv.second.n;
    return sum;
}

static void FocusTick() {
    std::wstring f = WellFilter();
    if (f != g_appliedFilter) { g_appliedFilter = f; for (auto& up : g_tabs) ApplyWellFilter(up.get()); }
    if (!g_settings.boolean(L"focusPause", false) || g_settings.num(L"focusDailyMinutes", 0) <= 0) { g_lastTick = 0; return; }
    ULONGLONG now = GetTickCount64();
    double dt = g_lastTick ? std::min(60.0, (now - g_lastTick) / 1000.0) : 0;
    g_lastTick = now;
    Tab* t = Active();
    LASTINPUTINFO li{sizeof li}; GetLastInputInfo(&li);
    bool active = GetForegroundWindow() == g_hwnd && !IsIconic(g_hwnd) && (GetTickCount() - li.dwTime < 120000 || (t && t->audio));
    if (!active || dt <= 0 || !t || !SiteListed(L"focusPauseSites", HostOf(t->url))) return;
    JVal& d = Today();
    std::wstring site = SiteOf(HostOf(t->url));
    if (!t->ghost)
        for (auto& kv : d.o) if (kv.first == L"sites") kv.second.set(site, JVal::N(kv.second.num(site) + dt));
    d.set(L"total", JVal::N(d.num(L"total") + dt));
    if (++g_kidTimeDirty >= 4) SaveKidTime();
}

static void WellTick() {
    if (!KidMode()) { FocusTick(); return; }
    ULONGLONG now = GetTickCount64();
    double dt = g_lastTick ? std::min(60.0, (now - g_lastTick) / 1000.0) : 0;
    g_lastTick = now;
    Tab* t = Active();
    LASTINPUTINFO li{sizeof li}; GetLastInputInfo(&li);
    bool inputRecent = GetTickCount() - li.dwTime < 120000;
    bool testActive = g_dev && _wgetenv(L"UMBRA_TEST_ACTIVE");
    bool active = (testActive || (GetForegroundWindow() == g_hwnd && !IsIconic(g_hwnd) && (inputRecent || (t && t->audio)))) && !(t && t->wellShown);
    if (active && dt > 0) {
        JVal& d = Today();
        d.set(L"total", JVal::N(d.num(L"total") + dt));
        std::wstring site = t ? SiteOf(HostOf(t->url)) : L"";
        if (!site.empty() && StartsWith(Lower(t->url), L"http")) {
            JVal* sites = nullptr;
            for (auto& kv : d.o) if (kv.first == L"sites") sites = &kv.second;
            if (sites) sites->set(site, JVal::N(sites->num(site) + dt));
        }
        if (++g_kidTimeDirty >= 6) SaveKidTime();
        g_sessionSecs += dt; g_idleSecs = 0;
    } else if (dt > 0) {
        g_idleSecs += dt;
        if (g_idleSecs >= g_settings.num(L"kidBreakMinutes", 5) * 60) g_sessionSecs = 0;
    }
    double every = g_settings.num(L"kidBreakEvery", 30);
    if (every > 0 && g_sessionSecs >= every * 60 && g_wellState == WS_OK && !OverrideActive()) {
        g_breakUntil = (double)time(nullptr) + g_settings.num(L"kidBreakMinutes", 5) * 60;
        g_sessionSecs = 0;
    }
    WellState s = WellCompute();
    bool changed = s != g_wellState;
    g_wellState = s;
    if (s == WS_OK) { g_pendingSince = 0; if (changed) RestoreWellPages(); }
    else if (t && !t->wellShown) {
        if (!g_pendingSince) g_pendingSince = (double)time(nullptr);
        if (!t->audio || (double)time(nullptr) - g_pendingSince > 600) ShowWellPage(t);
    }
    std::wstring f = WellFilter();
    if (f != g_appliedFilter) { g_appliedFilter = f; for (auto& up : g_tabs) ApplyWellFilter(up.get()); }
    SendWell();
}

static void KidMoreTime(const std::wstring& pass, int minutes) {
    auto reply = [](bool ok, const std::wstring& text) {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidResult")); r.set(L"ok", JVal::B(ok)); r.set(L"text", JVal::S(text)); Send(r);
    };
    if (!ParentActive()) {
        if (int w = KidLockWait()) { reply(false, L"Too many tries. Try again in " + std::to_wstring((w + 59) / 60) + L" min."); return; }
        if (!KidCheckPass(pass)) { reply(false, L"That code isn't right."); return; }
    }
    if (minutes == 0) {
        g_breakUntil = 0; g_sessionSecs = 0;
        reply(true, L"Break ended."); WellTick(); return;
    }
    if (minutes < 5 || minutes > 600) return;
    JVal& d = Today();
    d.set(L"override", JVal::N((double)time(nullptr) + minutes * 60.0));
    if (SecondsLeft() == 0) d.set(L"extra", JVal::N(d.num(L"extra") + minutes));
    g_breakUntil = 0; g_sessionSecs = 0;
    SaveKidTime();
    reply(true, std::to_wstring(minutes) + L" more minutes added.");
    WellTick();
}

static const wchar_t* FocusScript() { return g_settings.boolean(L"focusCalm", false) ? kWellScript : L""; }
static const wchar_t* kLockScript = LR"JS((() => {
  try {
    window.print = () => {};
    for (const k of ["showOpenFilePicker", "showSaveFilePicker", "showDirectoryPicker"]) { try { window[k] = undefined; } catch (e) {} }
    const isFile = el => el && el.tagName === "INPUT" && el.type === "file";
    document.addEventListener("click", e => {
      const t = e.target, lab = t && t.closest ? t.closest("label") : null;
      if (isFile(t) || (lab && isFile(lab.control))) { e.preventDefault(); e.stopImmediatePropagation(); }
    }, true);
    const click = HTMLInputElement.prototype.click, pick = HTMLInputElement.prototype.showPicker;
    HTMLInputElement.prototype.click = function () { if (!isFile(this)) return click.call(this); };
    if (pick) HTMLInputElement.prototype.showPicker = function () { if (!isFile(this)) return pick.call(this); };
  } catch (e) {}
})();
)JS";
static const wchar_t* KidScript() {
    static std::wstring s = std::wstring(kKidScript) + (g_settings.boolean(L"kidHideFeeds", true) ? kWellScript : L"") +
                            ((g_settings.boolean(L"kidScreenLock", true) || g_kidShell) ? kLockScript : L"");
    return s.c_str();
}

static void SendKidUsage() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"kidUsage")); m.set(L"days", KidTime()); Send(m);
}
