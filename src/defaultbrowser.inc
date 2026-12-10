
static const wchar_t kBrowserProgId[] = L"UmbraHTML";
static bool g_defaultAsked = false;

static bool DefaultTestMode() { return g_dev && HasEnv(L"UMBRA_DATA_DIR"); }
static std::wstring RegRoot() { return DefaultTestMode() ? L"Software\\UmbraTestReg\\" : L""; }

static bool RegStr(const std::wstring& key, const wchar_t* name, const std::wstring& val) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (RegRoot() + key).c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}
static std::wstring RegRead(const std::wstring& key, const wchar_t* name) {
    wchar_t buf[2048]; DWORD n = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &n) != ERROR_SUCCESS) return L"";
    return buf;
}

static bool BrowserRegistered() {
    return !RegRead(RegRoot() + L"Software\\RegisteredApplications", L"Umbra").empty();
}
static bool BrowserIsDefault() {
    return RegRead(L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\https\\UserChoice", L"ProgId") == kBrowserProgId;
}

static bool RegisterBrowser() {
    std::wstring exe = SelfExe();
    if (exe.empty()) return false;
    std::wstring open = L"\"" + exe + L"\" --single-argument %1", icon = exe + L",0";
    std::wstring cls = std::wstring(L"Software\\Classes\\") + kBrowserProgId;
    std::wstring app = L"Software\\Clients\\StartMenuInternet\\Umbra", cap = app + L"\\Capabilities";
    bool ok = RegStr(cls, nullptr, L"Umbra HTML Document")
        && RegStr(cls, L"FriendlyTypeName", L"Umbra HTML Document")
        && RegStr(cls + L"\\DefaultIcon", nullptr, icon)
        && RegStr(cls + L"\\Application", L"ApplicationName", L"Umbra")
        && RegStr(cls + L"\\Application", L"ApplicationIcon", icon)
        && RegStr(cls + L"\\shell\\open\\command", nullptr, open)
        && RegStr(app, nullptr, L"Umbra")
        && RegStr(app + L"\\DefaultIcon", nullptr, icon)
        && RegStr(app + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\"")
        && RegStr(cap, L"ApplicationName", L"Umbra")
        && RegStr(cap, L"ApplicationDescription", L"Sub Umbra Browser: a dark, private browser.")
        && RegStr(cap, L"ApplicationIcon", icon)
        && RegStr(cap + L"\\StartMenu", L"StartMenuInternet", L"Umbra");
    for (auto s : {L"http", L"https"}) ok = ok && RegStr(cap + L"\\URLAssociations", s, kBrowserProgId);
    for (auto e : {L".htm", L".html", L".shtml", L".xht", L".xhtml", L".svg", L".pdf"}) {
        ok = ok && RegStr(cap + L"\\FileAssociations", e, kBrowserProgId);
        ok = ok && RegStr(std::wstring(L"Software\\Classes\\") + e + L"\\OpenWithProgids", kBrowserProgId, L"");
    }
    ok = ok && RegStr(L"Software\\RegisteredApplications", L"Umbra", cap);
    if (ok && !DefaultTestMode()) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

static void SendDefaultState() {
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"defBrowserState"));
    m.set(L"registered", JVal::B(BrowserRegistered()));
    m.set(L"isDefault", JVal::B(BrowserIsDefault()));
    Broadcast(m);
}

static void MakeDefaultBrowser() {
    if (!RegisterBrowser()) { Toast(L"Couldn't add Umbra to Windows' list of browsers."); return; }
    g_defaultAsked = true;
    SendDefaultState();
    if (DefaultTestMode()) return;
    if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=Umbra", nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
}

static void RefreshBrowserRegistration() {
    if (DefaultTestMode() || !BrowserRegistered()) return;
    std::wstring cmd = RegRead(std::wstring(L"Software\\Classes\\") + kBrowserProgId + L"\\shell\\open\\command", nullptr);
    if (cmd.size() < 3 || cmd[0] != L'"') return;
    std::wstring exe = cmd.substr(1, cmd.find(L'"', 1) - 1);
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) RegisterBrowser();
}

static void DefaultOnActivate() {
    if (g_defaultAsked) RunLater([] { SendDefaultState(); });
}

static void DefaultBrowserMessage(const std::wstring& type) {
    if (type == L"defBrowserGet") SendDefaultState();
    else if (type == L"defBrowserSet") MakeDefaultBrowser();
}

static std::wstring StartArg(std::wstring a) {
    a = Trim(a);
    if (a.size() >= 2 && a.front() == L'"' && a.back() == L'"') a = a.substr(1, a.size() - 2);
    DWORD at = a.size() > 2 && a[1] == L':' ? GetFileAttributesW(a.c_str()) : INVALID_FILE_ATTRIBUTES;
    if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) {
        wchar_t u[2084]; DWORD n = (DWORD)std::size(u);
        if (SUCCEEDED(UrlCreateFromPathW(a.c_str(), u, &n, 0))) return u;
    }
    return a;
}
