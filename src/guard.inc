
static bool KidMode();
static void KidLogDownload(const std::wstring& pageUrl, const std::wstring& name);

static bool EndsWithHost(const std::wstring& host, const std::wstring& d) {
    return host == d || (host.size() > d.size() && host.compare(host.size() - d.size(), d.size(), d) == 0 && host[host.size() - d.size() - 1] == L'.');
}

static bool BlockPopup(int tab, ICoreWebView2NewWindowRequestedEventArgs* a) {
    BOOL user = TRUE; a->get_IsUserInitiated(&user);
    if (user || !(g_settings.boolean(L"popupBlock", true) || KidMode())) return false;
    Tab* t = FindTab(tab);
    std::wstring host = t ? HostOf(t->url) : L"";
    if (!KidMode() && SiteListed(L"popupAllowSites", host)) return false;
    LPWSTR u = nullptr; a->get_Uri(&u);
    std::wstring url = Take(u);
    a->put_Handled(TRUE);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"popupBlocked")); m.set(L"tab", JVal::N(tab));
    m.set(L"site", JVal::S(SiteOf(host)));
    m.set(L"url", JVal::S(StartsWith(Lower(url), L"https://") || StartsWith(Lower(url), L"http://") ? url : L""));
    m.set(L"kid", JVal::B(KidMode()));
    Send(m);
    return true;
}

static const wchar_t* const kTrackingParams[] = {
    L"utm_source", L"utm_medium", L"utm_campaign", L"utm_term", L"utm_content", L"utm_id", L"utm_name", L"utm_brand",
    L"utm_social", L"utm_social-type", L"fbclid", L"gclid", L"gclsrc", L"dclid", L"gbraid", L"wbraid", L"msclkid",
    L"mc_cid", L"mc_eid", L"yclid", L"igshid", L"_hsenc", L"_hsmi", L"__hssc", L"__hstc", L"__hsfp", L"hsCtaTracking",
    L"mkt_tok", L"oly_anon_id", L"oly_enc_id", L"vero_id", L"vero_conv", L"ttclid", L"twclid", L"li_fat_id", L"s_kwcid",
    L"epik", L"_openstat", L"wickedid", L"rb_clickid", L"ScCid", L"irclickid", L"srsltid",
};

static std::wstring StripTracking(const std::wstring& url) {
    size_t q = url.find(L'?');
    if (q == std::wstring::npos) return url;
    size_t hash = url.find(L'#', q);
    std::wstring query = url.substr(q + 1, hash == std::wstring::npos ? std::wstring::npos : hash - q - 1);
    std::wstring frag = hash == std::wstring::npos ? L"" : url.substr(hash);
    std::wstring host = HostOf(url), kept;
    bool changed = false;
    size_t i = 0;
    while (i <= query.size()) {
        size_t amp = query.find(L'&', i);
        std::wstring part = query.substr(i, amp == std::wstring::npos ? std::wstring::npos : amp - i);
        std::wstring name = part.substr(0, part.find(L'='));
        bool drop = false;
        for (auto p : kTrackingParams) if (_wcsicmp(name.c_str(), p) == 0) drop = true;
        if (name == L"si" && (host == L"youtu.be" || EndsWithHost(host, L"youtube.com") || EndsWithHost(host, L"spotify.com"))) drop = true;
        if (drop) changed = true;
        else if (!part.empty()) kept += (kept.empty() ? L"" : L"&") + part;
        if (amp == std::wstring::npos) break;
        i = amp + 1;
    }
    if (!changed) return url;
    return url.substr(0, q) + (kept.empty() ? L"" : L"?" + kept) + frag;
}

static bool RiskyFile(const std::wstring& path) {
    static const wchar_t* const ext[] = {
        L"exe", L"msi", L"msix", L"msixbundle", L"appx", L"appxbundle", L"bat", L"cmd", L"com", L"scr", L"pif", L"ps1",
        L"psm1", L"psd1", L"vbs", L"vbe", L"js", L"jse", L"wsf", L"wsh", L"hta", L"cpl", L"msc", L"jar", L"lnk", L"reg",
        L"dll", L"sys", L"iso", L"img", L"vhd", L"vhdx", L"scf", L"url", L"inf", L"application", L"appref-ms", L"gadget",
        L"msp", L"mst", L"xll", L"library-ms", L"settingcontent-ms", L"chm", L"apk", L"sh", L"py", L"pyw"};
    size_t dot = path.rfind(L'.'), slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return false;
    std::wstring e = Lower(path.substr(dot + 1));
    for (auto x : ext) if (e == x) return true;
    return false;
}

struct PendingDownload {
    int id, tab;
    ComPtr<ICoreWebView2DownloadStartingEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
};
static std::vector<PendingDownload> g_downloads;
static int g_downloadSeq = 0;

static void HookDownloads(Tab* t) {
    ComPtr<ICoreWebView2_4> w4;
    if (FAILED(t->wv.As(&w4))) return;
    const int id = t->id;
    EventRegistrationToken tok;
    w4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) {
            InWin in(WinOfTab(id));
            LPWSTR p = nullptr; a->get_ResultFilePath(&p);
            std::wstring path = Take(p);
            if (!KidMode()) { JVal seen = JVal::O(); seen.set(L"type", JVal::S(L"downloadSeen")); Broadcast(seen); }
            if (!RiskyFile(path) || !(g_settings.boolean(L"downloadGuard", true) || KidMode())) return S_OK;
            std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
            Tab* t = FindTab(id);
            JVal m = JVal::O(); m.set(L"tab", JVal::N(id)); m.set(L"name", JVal::S(name));
            m.set(L"site", JVal::S(t ? SiteOf(HostOf(t->url)) : L""));
            if (KidMode()) {
                a->put_Cancel(TRUE);
                KidLogDownload(t ? t->url : L"", name);
                m.set(L"type", JVal::S(L"downloadBlocked")); Send(m);
                return S_OK;
            }
            PendingDownload d{++g_downloadSeq, id, a, nullptr};
            if (FAILED(a->GetDeferral(&d.deferral))) return S_OK;
            m.set(L"type", JVal::S(L"downloadAsk")); m.set(L"id", JVal::N(d.id));
            g_downloads.push_back(std::move(d));
            Send(m);
            return S_OK;
        }).Get(), &tok);
}

static void AnswerDownload(int id, bool keep) {
    for (auto it = g_downloads.begin(); it != g_downloads.end(); ++it) {
        if (it->id != id) continue;
        if (!keep) it->args->put_Cancel(TRUE);
        it->deferral->Complete();
        g_downloads.erase(it);
        return;
    }
}

static void DropDownloads(int tab) {
    for (auto it = g_downloads.begin(); it != g_downloads.end();) {
        if (it->tab == tab) { it->args->put_Cancel(TRUE); it->deferral->Complete(); it = g_downloads.erase(it); }
        else ++it;
    }
}

static void RelieveMemory() {
    if (!g_settings.boolean(L"lowMemoryUnload", true)) return;
    MEMORYSTATUSEX ms{sizeof ms};
    if (!GlobalMemoryStatusEx(&ms) || ms.dwMemoryLoad < 90) return;
    Tab* pick = nullptr;
    ULONGLONG now = GetTickCount64();
    for (auto& up : g_tabs) {
        Tab* t = up.get();
        if (Showing(t) || !t->ctrl || t->creating || t->audio || KeepAwake(t) || now - t->lastActive < 120000) continue;
        if (!pick || t->lastActive < pick->lastActive) pick = t;
    }
    if (pick) UnloadTab(pick);
}
