

static bool SiteListed(const std::wstring& key, const std::wstring& host) {
    std::wstring h = Lower(host);
    if (StartsWith(h, L"www.")) h.erase(0, 4);
    if (h.empty()) return false;
    for (auto& e : KeepSites(key))
        if (h == e || (h.size() > e.size() && h.compare(h.size() - e.size(), e.size(), e) == 0 && h[h.size() - e.size() - 1] == L'.'))
            return true;
    return false;
}

static bool KeepAwake(const Tab* t) { return t && SiteListed(L"awakeSites", HostOf(t->url.empty() ? t->pendingUrl : t->url)); }

static std::unordered_set<std::wstring> g_adHosts;
static std::wstring AdListPath() { return g_dataDir + L"\\adhosts.txt"; }

static std::vector<std::wstring> ParseAdList(const std::string& raw) {
    std::vector<std::wstring> out; std::string cur;
    for (char c : raw + "\n") {
        if (c == '\n' || c == '\r') {
            bool ok = cur.size() >= 4 && cur.size() <= 253 && cur.find('.') != std::string::npos && cur.front() != '.' && cur.back() != '.';
            for (char x : cur) if (!((x >= 'a' && x <= 'z') || (x >= '0' && x <= '9') || x == '.' || x == '-')) ok = false;
            if (ok) out.push_back(FromUtf8(cur));
            cur.clear();
        } else if (cur.size() < 300) cur += (char)tolower((unsigned char)c);
    }
    return out;
}

static const wchar_t* const kAdNeverBlock[] = {L"ogads-pa.googleapis.com"};

static void SetAdList(std::vector<std::wstring> list) {
    g_adHosts = std::unordered_set<std::wstring>(list.begin(), list.end());
    for (auto h : kAdNeverBlock) g_adHosts.erase(h);
}

static void LoadAdHosts() {
    std::string raw;
    std::vector<std::wstring> list;
    if (ReadAll(AdListPath(), raw)) list = ParseAdList(raw);
    if (list.size() < 1000) list = ParseAdList(Unpack(IDR_ADHOSTS));
    SetAdList(std::move(list));
}

static bool AdBlocked(std::wstring host) {
    host = Lower(host);
    while (host.find(L'.') != std::wstring::npos) {
        if (g_adHosts.count(host)) return true;
        host.erase(0, host.find(L'.') + 1);
    }
    return false;
}

static bool Filtering();
static bool IsYouTubeHost(const std::wstring& h);
static void KidFilterHosts(std::vector<std::wstring>& out);
static bool KidRequest(int tab, const std::wstring& host, ICoreWebView2WebResourceRequestedEventArgs* a);

static void AddAdFilters(Tab* t) {
    ComPtr<ICoreWebView2_22> w22;
    bool all = SUCCEEDED(t->wv.As(&w22));
    auto add = [&](const std::wstring& h, bool workers = true) {
        std::wstring pat = L"*://*" + h + L"/*";
        if (all) w22->AddWebResourceRequestedFilterWithRequestSourceKinds(pat.c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
            workers ? COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL : COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_DOCUMENT);
        else t->wv->AddWebResourceRequestedFilter(pat.c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    };
    if (Filtering()) {
        std::vector<std::wstring> k; KidFilterHosts(k);
        for (auto& h : k) add(h, !IsYouTubeHost(h));
    }
    if (g_dev && _wgetenv(L"UMBRA_TEST_NO_AD_FILTERS")) return;
    if (all) w22->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
        (COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS)(COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_DOCUMENT |
                                                         COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_SHARED_WORKER));
    else t->wv->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
}

static HRESULT AdFilter(int tab, ICoreWebView2WebResourceRequestedEventArgs* a) {
    auto env = EnvOf(tab);
    if (!env) return S_OK;
    ComPtr<ICoreWebView2WebResourceRequest> req;
    if (FAILED(a->get_Request(&req))) return S_OK;
    LPWSTR u = nullptr; req->get_Uri(&u);
    std::wstring host = HostOf(Take(u));
    if (host.empty()) return S_OK;
    if (Filtering() && KidRequest(tab, host, a)) return S_OK;
    if (!(g_settings.boolean(L"adBlock", true) || KidMode()) || !AdBlocked(host)) return S_OK;
    Tab* t = FindTab(tab);
    std::wstring page = t ? HostOf(t->url) : L"";
    if (!KidMode() && !page.empty() && (SiteOf(page) == SiteOf(host) || SiteListed(L"adAllowSites", page))) return S_OK;
    ComPtr<ICoreWebView2WebResourceResponse> resp;
    if (SUCCEEDED(env->CreateWebResourceResponse(nullptr, 403, L"Blocked", L"Content-Type: text/plain", &resp)))
        a->put_Response(resp.Get());
    if (t) ++t->adsBlocked;
    return S_OK;
}

static bool HttpsGet(const wchar_t* host, const wchar_t* path, std::string& body, const std::wstring& proxy,
                     const wchar_t* headers = nullptr, size_t maxBytes = 4 * 1024 * 1024) {
    if (!proxy.empty() && Lower(proxy).find(L"socks") != std::wstring::npos) return false;
    HINTERNET s = proxy.empty()
        ? WinHttpOpen(L"Umbra", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)
        : WinHttpOpen(L"Umbra", WINHTTP_ACCESS_TYPE_NAMED_PROXY, proxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest(r, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            ok = true;
            char buf[16384]; DWORD got = 0;
            while (WinHttpReadData(r, buf, sizeof buf, &got) && got) {
                body.append(buf, got);
                if (body.size() > maxBytes) { ok = false; break; }
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

static void UpdateAdHosts() {
    double now = (double)time(nullptr);
    if (!g_settings.boolean(L"adBlock", true) || now - g_settings.num(L"adListUpdated", 0) < 7 * 86400) return;
    g_settings.set(L"adListUpdated", JVal::N(now));
    SaveSettings();
    std::wstring proxy = KidMode() ? L"" : g_settings.str(L"proxy");
    std::thread([proxy] {
        std::string body;
        if (!HttpsGet(L"pgl.yoyo.org", L"/adservers/serverlist.php?hostformat=nohtml&showintro=0&mimetype=plaintext", body, proxy)) return;
        auto list = std::make_shared<std::vector<std::wstring>>(ParseAdList(body));
        if (list->size() < 1000) return;
        RunLater([list] {
            std::wstring out;
            for (auto& h : *list) out += h + L"\n";
            WriteFileAtomic(AdListPath(), ToUtf8(out));
            SetAdList(std::move(*list));
        });
    }).detach();
}

static void UnloadTab(Tab* t) {
    if (!t->ctrl || t->creating || t->url.empty()) return;
    DropPermRequests(t->id);
    t->pendingUrl = t->url;
    ComPtr<ICoreWebView2Controller> c = t->ctrl;
    t->ctrl.Reset(); t->wv.Reset();
    c->Close();
    t->sleeping = true; t->loading = false; t->audio = false; t->canBack = t->canFwd = false;
    SendTab(*t);
}

static void SleepIdleTabs() {
    double sleepMins = g_settings.num(L"sleepMinutes", 15), unloadMins = g_settings.num(L"unloadMinutes", 60);
    ULONGLONG now = GetTickCount64();
    for (auto& up : g_tabs) {
        Tab* t = up.get();
        if (t->id == g_activeId || !t->wv || t->audio || KeepAwake(t)) continue;
        ULONGLONG idle = now - t->lastActive;
        if (unloadMins > 0 && idle >= (ULONGLONG)(unloadMins * 60000)) { UnloadTab(t); continue; }
        if (sleepMins <= 0 || t->sleeping || idle < (ULONGLONG)(sleepMins * 60000)) continue;
        ComPtr<ICoreWebView2_3> w3;
        if (FAILED(t->wv.As(&w3))) continue;
        const int id = t->id;
        w3->TrySuspend(Callback<ICoreWebView2TrySuspendCompletedHandler>([id](HRESULT hr, BOOL ok) {
            if (Tab* t = FindTab(id)) if (SUCCEEDED(hr) && ok && id != g_activeId) { t->sleeping = true; SendTab(*t); }
            return S_OK;
        }).Get());
    }
}

static void ApplyAwake() {
    for (auto& up : g_tabs) {
        Tab* t = up.get();
        if (!KeepAwake(t)) continue;
        if (!t->ctrl) { if (!t->creating) CreateWebView(t); continue; }
        ComPtr<ICoreWebView2_3> w3;
        if (t->sleeping && t->wv && SUCCEEDED(t->wv.As(&w3))) w3->Resume();
        t->sleeping = false;
        SetMemoryLow(t, false);
        SendTab(*t);
    }
}

static void Preconnect(const std::wstring& text) {
    if (!g_settings.boolean(L"preconnect", true)) return;
    if (Tab* t = Active(); t && t->ghost) return;
    std::wstring url = ResolveInput(text), l = Lower(url);
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) return;
    std::wstring origin = PermOrigin(url);
    if (HostOf(origin).empty() || AdBlocked(HostOf(origin))) return;
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"preconnect")); m.set(L"origin", JVal::S(origin));
    Send(m);
}
