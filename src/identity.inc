
static std::wstring g_idUa;
static JVal g_idMeta;
static bool g_idReady = false, g_idProbing = false;
static int g_idAttempts = 0;
static std::vector<std::pair<int, std::function<void()>>> g_idWaiting;

static bool MakerBrand(const std::wstring& b) {
    return b.find(L"Microsoft") != std::wstring::npos || b.find(L"Edge") != std::wstring::npos;
}

static bool BuildIdentity(const JVal& v) {
    std::wstring ua = v.str(L"ua");
    size_t e = ua.find(L" Edg/");
    if (e != std::wstring::npos) { size_t end = ua.find(L' ', e + 1); ua.erase(e, end == std::wstring::npos ? std::wstring::npos : end - e); }
    const JVal* h = v.get(L"h");
    if (ua.empty() || !h || h->t != JVal::Obj) return false;
    JVal meta = JVal::O(), brands = JVal::A(), full = JVal::A();
    if (auto b = h->get(L"brands")) for (auto& x : b->a) if (!MakerBrand(x.str(L"brand"))) brands.push(x);
    if (auto b = h->get(L"fullVersionList")) for (auto& x : b->a) if (!MakerBrand(x.str(L"brand"))) full.push(x);
    std::wstring fullVer;
    for (auto& x : full.a) if (x.str(L"brand") == L"Chromium") fullVer = x.str(L"version");
    if (brands.a.empty() || fullVer.empty()) return false;
    meta.set(L"brands", brands);
    meta.set(L"fullVersionList", full);
    meta.set(L"fullVersion", JVal::S(fullVer));
    meta.set(L"platform", JVal::S(h->str(L"platform", L"Windows")));
    meta.set(L"platformVersion", JVal::S(h->str(L"platformVersion")));
    meta.set(L"architecture", JVal::S(h->str(L"architecture")));
    meta.set(L"model", JVal::S(h->str(L"model")));
    meta.set(L"mobile", JVal::B(h->boolean(L"mobile")));
    meta.set(L"bitness", JVal::S(h->str(L"bitness")));
    meta.set(L"wow64", JVal::B(h->boolean(L"wow64")));
    if (auto f = h->get(L"formFactors")) meta.set(L"formFactors", *f);
    g_idUa = ua; g_idMeta = meta;
    return true;
}

static void ApplyIdentity(Tab* t, std::function<void()> cont);

static std::wstring IdentityCachePath() { return g_dataDir + L"\\engine-id.json"; }
static bool LoadCachedIdentity() {
    JVal c; LoadJson(IdentityCachePath(), c);
    const JVal* meta = c.get(L"meta");
    if (g_version.empty() || c.str(L"version") != g_version || c.str(L"ua").empty() || !meta || !meta->get(L"brands")) return false;
    g_idUa = c.str(L"ua"); g_idMeta = *meta;
    return true;
}
static void SaveCachedIdentity() {
    JVal c = JVal::O();
    c.set(L"version", JVal::S(g_version)); c.set(L"ua", JVal::S(g_idUa)); c.set(L"meta", g_idMeta);
    WriteAll(IdentityCachePath(), ToUtf8(c.dump()));
}

static void IdentityFlush() {
    Mark("identity ready");
    g_idReady = true;
    auto waiting = std::move(g_idWaiting); g_idWaiting.clear();
    for (auto& w : waiting) {
        Tab* t = FindTab(w.first);
        if (t && t->wv) ApplyIdentity(t, std::move(w.second)); else w.second();
    }
}

static void IdentityProbe() {
    if (g_idProbing || g_idReady) return;
    if (g_idAttempts == 0 && LoadCachedIdentity()) { IdentityFlush(); return; }
    ComPtr<ICoreWebView2> chrome = AnyChrome();
    if (!chrome) { if (++g_idAttempts < 40) SetTimer(g_app, TIMER_IDENTITY, 100, nullptr); else IdentityFlush(); return; }
    g_idProbing = true;
    JVal p = JVal::O();
    p.set(L"expression", JVal::S(L"navigator.userAgentData.getHighEntropyValues([\"architecture\",\"bitness\",\"model\","
        L"\"platformVersion\",\"fullVersionList\",\"wow64\",\"formFactors\"]).then(h => JSON.stringify({ ua: navigator.userAgent, h }))"));
    p.set(L"awaitPromise", JVal::B(true));
    p.set(L"returnByValue", JVal::B(true));
    chrome->CallDevToolsProtocolMethod(L"Runtime.evaluate", p.dump().c_str(),
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([](HRESULT hr, LPCWSTR json) {
            g_idProbing = false;
            JVal r, v;
            const JVal* res = nullptr;
            if (SUCCEEDED(hr) && json && JParse(json, r) && (res = r.get(L"result")) && JParse(res->str(L"value"), v) && BuildIdentity(v)) {
                SaveCachedIdentity();
                IdentityFlush();
            } else if (++g_idAttempts < 40) {
                SetTimer(g_app, TIMER_IDENTITY, 100, nullptr);
            } else {
                IdentityFlush();
            }
            return S_OK;
        }).Get());
}

static void ApplyIdentity(Tab* t, std::function<void()> cont) {
    if (!g_idReady) { g_idWaiting.emplace_back(t->id, std::move(cont)); IdentityProbe(); return; }
    if (g_idUa.empty() || !t->wv || (g_dev && HasEnv(L"UMBRA_TEST_NO_IDENTITY")) || (TestBare() & 8)) { cont(); return; }
    std::wstring ua = g_idUa;
    JVal meta = g_idMeta;
    if (!t->ghost) {
        ua += L" Umbra/" UMBRA_VERSION_WSTR;
        JVal b = JVal::O(); b.set(L"brand", JVal::S(L"Umbra")); b.set(L"version", JVal::S(std::to_wstring(UMBRA_VER_MAJOR)));
        JVal f = JVal::O(); f.set(L"brand", JVal::S(L"Umbra")); f.set(L"version", JVal::S(UMBRA_VERSION_WSTR));
        auto& brands = meta.set(L"brands", *meta.get(L"brands"));
        brands.a.insert(brands.a.begin(), b);
        auto& full = meta.set(L"fullVersionList", *meta.get(L"fullVersionList"));
        full.a.insert(full.a.begin(), f);
    }
    JVal p = JVal::O();
    p.set(L"userAgent", JVal::S(ua));
    p.set(L"userAgentMetadata", meta);
    t->wv->CallDevToolsProtocolMethod(L"Emulation.setUserAgentOverride", p.dump().c_str(),
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([](HRESULT, LPCWSTR) { return S_OK; }).Get());
    cont();
}
