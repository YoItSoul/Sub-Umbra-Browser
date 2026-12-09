
struct PermKindInfo { COREWEBVIEW2_PERMISSION_KIND kind; const wchar_t* id; const wchar_t* noun; };
static const PermKindInfo kPermKinds[] = {
    {COREWEBVIEW2_PERMISSION_KIND_CAMERA, L"camera", L"camera"},
    {COREWEBVIEW2_PERMISSION_KIND_MICROPHONE, L"microphone", L"microphone"},
    {COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION, L"location", L"location"},
    {COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS, L"notifications", L"notifications"},
    {COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ, L"clipboard", L"clipboard"},
    {COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS, L"downloads", L"several downloads at once"},
    {COREWEBVIEW2_PERMISSION_KIND_FILE_READ_WRITE, L"files", L"files on this PC"},
    {COREWEBVIEW2_PERMISSION_KIND_OTHER_SENSORS, L"sensors", L"motion sensors"},
    {COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES, L"midi", L"MIDI devices"},
    {COREWEBVIEW2_PERMISSION_KIND_LOCAL_FONTS, L"fonts", L"installed fonts"},
    {COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT, L"windows", L"window placement"},
};
static const PermKindInfo* PermInfo(COREWEBVIEW2_PERMISSION_KIND k) {
    for (auto& i : kPermKinds) if (i.kind == k) return &i;
    return nullptr;
}
static const PermKindInfo* PermInfo(const std::wstring& id) {
    for (auto& i : kPermKinds) if (id == i.id) return &i;
    return nullptr;
}
static const wchar_t* PermStateName(COREWEBVIEW2_PERMISSION_STATE s) {
    return s == COREWEBVIEW2_PERMISSION_STATE_ALLOW ? L"allow" : s == COREWEBVIEW2_PERMISSION_STATE_DENY ? L"block" : L"ask";
}

struct PermRequest {
    int id, tab;
    std::wstring origin;
    COREWEBVIEW2_PERMISSION_KIND kind;
    ComPtr<ICoreWebView2PermissionRequestedEventArgs> args;
    ComPtr<ICoreWebView2Deferral> deferral;
};
static std::vector<PermRequest> g_permReqs;
static int g_permSeq = 0;

static std::wstring PermOrigin(const std::wstring& uri) {
    size_t p = uri.find(L"://");
    if (p == std::wstring::npos) return L"";
    size_t end = uri.find_first_of(L"/?#", p + 3);
    return Lower(uri.substr(0, end));
}

static void SendPermPrompt(int tab) {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"permPrompt")); m.set(L"tab", JVal::N(tab));
    JVal kinds = JVal::A(); std::wstring origin;
    for (auto& r : g_permReqs) {
        if (r.tab != tab) continue;
        if (origin.empty()) origin = r.origin;
        if (r.origin != origin) continue;
        bool dup = false;
        for (auto& k : kinds.a) if (k.s == PermInfo(r.kind)->id) dup = true;
        if (!dup) kinds.push(JVal::S(PermInfo(r.kind)->id));
    }
    if (origin.empty()) { m.set(L"type", JVal::S(L"permClear")); Send(m); return; }
    m.set(L"origin", JVal::S(origin)); m.set(L"host", JVal::S(HostOf(origin))); m.set(L"kinds", kinds);
    Send(m);
}

static void FinishPerm(PermRequest& r, COREWEBVIEW2_PERMISSION_STATE st, bool remember) {
    ComPtr<ICoreWebView2PermissionRequestedEventArgs3> a3;
    if (SUCCEEDED(r.args.As(&a3))) a3->put_SavesInProfile(remember ? TRUE : FALSE);
    r.args->put_State(st);
    if (r.deferral) r.deferral->Complete();
}

static void AnswerPerms(int tab, const std::wstring& origin, const std::wstring& choice) {
    COREWEBVIEW2_PERMISSION_STATE st = (choice == L"allow" || choice == L"once") ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY;
    bool remember = choice == L"allow" || choice == L"block";
    for (auto it = g_permReqs.begin(); it != g_permReqs.end();) {
        if (it->tab == tab && it->origin == origin) { FinishPerm(*it, st, remember); it = g_permReqs.erase(it); }
        else ++it;
    }
    SendPermPrompt(tab);
}

static void DropPermRequests(int tab) {
    bool any = false;
    for (auto it = g_permReqs.begin(); it != g_permReqs.end();) {
        if (it->tab == tab) { FinishPerm(*it, COREWEBVIEW2_PERMISSION_STATE_DENY, false); it = g_permReqs.erase(it); any = true; }
        else ++it;
    }
    if (any) SendPermPrompt(tab);
}

static HRESULT OnPermissionRequested(int tab, ICoreWebView2PermissionRequestedEventArgs* a) {
    COREWEBVIEW2_PERMISSION_KIND kind; a->get_PermissionKind(&kind);
    const PermKindInfo* info = PermInfo(kind);
    if (!info) return S_OK;
    LPWSTR u = nullptr; a->get_Uri(&u);
    std::wstring origin = PermOrigin(Take(u));
    if (kind == COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS && g_settings.boolean(L"blockNotifications", false)) {
        ComPtr<ICoreWebView2PermissionRequestedEventArgs2> a2;
        if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&a2)))) a2->put_Handled(TRUE);
        a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
        return S_OK;
    }
    PermRequest r{++g_permSeq, tab, origin, kind, a, nullptr};
    ComPtr<ICoreWebView2PermissionRequestedEventArgs2> a2;
    if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&a2)))) a2->put_Handled(TRUE);
    if (FAILED(a->GetDeferral(&r.deferral))) return S_OK;
    g_permReqs.push_back(std::move(r));
    SendPermPrompt(tab);
    return S_OK;
}

static ComPtr<ICoreWebView2Profile4> Profile4() {
    ComPtr<ICoreWebView2Profile4> p4; auto p = Profile();
    if (p) p.As(&p4);
    return p4;
}

static void SendPermSettings() {
    auto p4 = Profile4();
    if (!p4) return;
    p4->GetNonDefaultPermissionSettings(Callback<ICoreWebView2GetNonDefaultPermissionSettingsCompletedHandler>(
        [](HRESULT hr, ICoreWebView2PermissionSettingCollectionView* list) {
            JVal sites = JVal::O();
            UINT n = 0;
            if (SUCCEEDED(hr) && list) list->get_Count(&n);
            for (UINT i = 0; i < n; ++i) {
                ComPtr<ICoreWebView2PermissionSetting> s;
                if (FAILED(list->GetValueAtIndex(i, &s))) continue;
                COREWEBVIEW2_PERMISSION_KIND k; COREWEBVIEW2_PERMISSION_STATE st; LPWSTR o = nullptr;
                s->get_PermissionKind(&k); s->get_PermissionState(&st); s->get_PermissionOrigin(&o);
                std::wstring origin = PermOrigin(Take(o));
                const PermKindInfo* info = PermInfo(k);
                if (!info || origin.empty()) continue;
                JVal* site = nullptr;
                for (auto& kv : sites.o) if (kv.first == origin) site = &kv.second;
                if (!site) site = &sites.set(origin, JVal::O());
                site->set(info->id, JVal::S(PermStateName(st)));
            }
            JVal m = JVal::O(); m.set(L"type", JVal::S(L"permSettings")); m.set(L"sites", sites);
            Send(m);
            return S_OK;
        }).Get());
}

static void SetSitePermission(const std::wstring& origin, const std::wstring& kindId, const std::wstring& state) {
    const PermKindInfo* info = PermInfo(kindId);
    auto p4 = Profile4();
    std::wstring o = PermOrigin(origin);
    if (!info || !p4 || o.empty() || !(StartsWith(o, L"https://") || StartsWith(o, L"http://"))) return;
    COREWEBVIEW2_PERMISSION_STATE st = state == L"allow" ? COREWEBVIEW2_PERMISSION_STATE_ALLOW
                                     : state == L"block" ? COREWEBVIEW2_PERMISSION_STATE_DENY : COREWEBVIEW2_PERMISSION_STATE_DEFAULT;
    p4->SetPermissionState(info->kind, o.c_str(), st, Callback<ICoreWebView2SetPermissionStateCompletedHandler>(
        [](HRESULT) { SendPermSettings(); return S_OK; }).Get());
}

static void ResetSitePermissions(const std::wstring& origin) {
    auto p4 = Profile4(); std::wstring o = PermOrigin(origin);
    if (!p4 || o.empty()) return;
    auto left = std::make_shared<int>((int)std::size(kPermKinds));
    for (auto& i : kPermKinds)
        p4->SetPermissionState(i.kind, o.c_str(), COREWEBVIEW2_PERMISSION_STATE_DEFAULT,
            Callback<ICoreWebView2SetPermissionStateCompletedHandler>([left](HRESULT) {
                if (--*left == 0) SendPermSettings();
                return S_OK;
            }).Get());
}
