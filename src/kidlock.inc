
static WINDOWPLACEMENT g_kioskPrev{sizeof(WINDOWPLACEMENT)};
static LONG g_kioskStyle = 0;
static std::vector<HWND> g_covers;

static bool ScreenLockWanted() {
    return KidMode() && (g_settings.boolean(L"kidScreenLock", true) || g_kidShell) && !ParentActive();
}

static void EdgeGestures(bool block) {
    static const PROPERTYKEY kDisableTouch = {{0x32CE38B2, 0x2C9A, 0x41B1, {0x9B, 0xC5, 0xB3, 0x78, 0x43, 0x94, 0xAA, 0x44}}, 2};
    ComPtr<IPropertyStore> ps;
    if (FAILED(SHGetPropertyStoreForWindow(g_w->hwnd, IID_PPV_ARGS(&ps)))) return;
    PROPVARIANT v; PropVariantInit(&v);
    v.vt = VT_BOOL; v.boolVal = block ? VARIANT_TRUE : VARIANT_FALSE;
    ps->SetValue(kDisableTouch, v);
}

static RECT LockMonitorRect() {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g_w->hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    return mi.rcMonitor;
}
static void SetKiosk(bool on) {
    if (on == g_kiosk) return;
    if (g_w->fullscreen) { g_w->htmlFullscreen = false; g_w->f11 = false; SetFullscreen(false); }
    int corner = on ? 1  : 2;
    if (on) {
        g_kioskPrev.length = sizeof(g_kioskPrev);
        GetWindowPlacement(g_w->hwnd, &g_kioskPrev);
        if (IsZoomed(g_w->hwnd) || IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
        g_kioskStyle = GetWindowLongW(g_w->hwnd, GWL_STYLE);
        g_kiosk = true;
        SetWindowLongW(g_w->hwnd, GWL_STYLE, g_kioskStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU));
        DwmSetWindowAttribute(g_w->hwnd, 33 , &corner, sizeof(corner));
        RECT r = LockMonitorRect();
        SetWindowPos(g_w->hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        g_kiosk = false;
        SetWindowLongW(g_w->hwnd, GWL_STYLE, g_kioskStyle);
        DwmSetWindowAttribute(g_w->hwnd, 33, &corner, sizeof(corner));
        SetWindowPos(g_w->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
        SetWindowPlacement(g_w->hwnd, &g_kioskPrev);
    }
    Layout();
    SendWindowState();
}

static LRESULT CALLBACK CoverProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        HBRUSH b = CreateSolidBrush(RGB(17, 17, 22)); FillRect(dc, &ps.rcPaint, b); DeleteObject(b);
        EndPaint(h, &ps); return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATEANDEAT;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
static void RemoveCovers() {
    for (HWND c : g_covers) DestroyWindow(c);
    g_covers.clear();
}
static void CoverOtherMonitors() {
    RemoveCovers();
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = CoverProc; wc.hInstance = g_inst; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.lpszClassName = L"UmbraCover";
        RegisterClassExW(&wc); reg = true;
    }
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR mon, HDC, LPRECT r, LPARAM) -> BOOL {
        if (mon == MonitorFromWindow(g_w->hwnd, MONITOR_DEFAULTTOPRIMARY)) return TRUE;
        HWND c = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"UmbraCover", L"", WS_POPUP | WS_VISIBLE,
                                 r->left, r->top, r->right - r->left, r->bottom - r->top, nullptr, nullptr, g_inst, nullptr);
        if (c) g_covers.push_back(c);
        return TRUE;
    }, 0);
}

static bool ForegroundIsOurs(HWND fg) {
    if (!fg) return true;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return true;
    bool ok = false;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) {
            std::wstring name = Lower(PathFindFileNameW(path));
            ok = name == L"msedgewebview2.exe" || name == L"consent.exe";
        }
        CloseHandle(p);
    }
    return ok;
}

static void ApplyScreenLock(bool on) {
    if (on == g_lockOn) return;
    if (on) {
        SetKiosk(true);
        g_lockOn = true;
        SetTimer(g_app, TIMER_LOCK, 250, nullptr);
        EdgeGestures(true);
        CoverOtherMonitors();
        LockSetForegroundWindow(LSFW_LOCK);
    } else {
        g_lockOn = false;
        SetTimer(g_app, TIMER_LOCK, 1000, nullptr);
        LockSetForegroundWindow(LSFW_UNLOCK);
        EdgeGestures(false);
        RemoveCovers();
        ClipCursor(nullptr);
        if (!g_kidShell) SetKiosk(false);
    }
    SendWindowState();
}

static void LockTick() {
    if (g_closing || !g_w->hwnd) return;
    if (g_kidShell && !g_kiosk) SetKiosk(true);
    bool want = ScreenLockWanted();
    if (want != g_lockOn) ApplyScreenLock(want);
    if (!g_lockOn) return;
    if (IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
    RECT r = LockMonitorRect(), w;
    GetWindowRect(g_w->hwnd, &w);
    if (!g_w->fullscreen && !EqualRect(&r, &w))
        SetWindowPos(g_w->hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    ClipCursor(&r);
    HWND fg = GetForegroundWindow();
    if (!ForegroundIsOurs(fg)) {
        DWORD fgThread = GetWindowThreadProcessId(fg, nullptr), me = GetCurrentThreadId();
        bool attached = fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
        SetWindowPos(g_w->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        BringWindowToTop(g_w->hwnd);
        SetForegroundWindow(g_w->hwnd);
        if (attached) AttachThreadInput(me, fgThread, FALSE);
        if (!ForegroundIsOurs(GetForegroundWindow())) {
            INPUT in[2]{};
            in[0].type = in[1].type = INPUT_KEYBOARD;
            in[0].ki.wVk = in[1].ki.wVk = VK_ESCAPE;
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
        }
    }
}

static std::wstring SelfExe() { wchar_t b[MAX_PATH]; GetModuleFileNameW(nullptr, b, MAX_PATH); return b; }
static std::wstring SharedDir() {
    if (g_dev) { wchar_t d[MAX_PATH]; if (GetEnvironmentVariableW(L"UMBRA_TEST_INSTALL_DIR", d, MAX_PATH)) return d; }
    PWSTR pf = nullptr; SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &pf);
    return Take(pf) + L"\\Umbra";
}
static std::wstring SharedExe() { return SharedDir() + L"\\Umbra.exe"; }
static bool SharedInstalled() { return GetFileAttributesW(SharedExe().c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool RunningShared() { return _wcsicmp(SelfExe().c_str(), SharedExe().c_str()) == 0; }

static bool IsAdminAccount() {
    if (g_dev && HasEnv(L"UMBRA_TEST_NOT_ADMIN")) return false;
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return true;
    bool admin = false;
    TOKEN_ELEVATION_TYPE et{}; DWORD n = 0;
    if (GetTokenInformation(tok, TokenElevationType, &et, sizeof et, &n) && et != TokenElevationTypeDefault) admin = true;
    else {
        BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD sz = sizeof sid; BOOL member = FALSE;
        if (CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &sz) && CheckTokenMembership(nullptr, sid, &member)) admin = member != FALSE;
        else admin = true;
    }
    CloseHandle(tok);
    return admin;
}
static std::wstring UserSid() {
    HANDLE tok = nullptr; std::wstring out;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return out;
    BYTE buf[256]; DWORD n = 0;
    if (GetTokenInformation(tok, TokenUser, buf, sizeof buf, &n)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf)->User.Sid, &s)) { out = s; LocalFree(s); }
    }
    CloseHandle(tok);
    return out;
}
static bool SidIsAdmin(PSID sid) {
    wchar_t name[256], dom[256]; DWORD nn = 256, dn = 256; SID_NAME_USE use;
    if (!LookupAccountSidW(nullptr, sid, name, &nn, dom, &dn, &use)) return true;
    BYTE asid[SECURITY_MAX_SID_SIZE]; DWORD asz = sizeof asid;
    wchar_t aname[256], adom[256]; DWORD an = 256, ad = 256;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, asid, &asz) || !LookupAccountSidW(nullptr, asid, aname, &an, adom, &ad, &use)) return true;
    LPBYTE buf = nullptr; DWORD read = 0, total = 0;
    if (NetUserGetLocalGroups(nullptr, name, 0, LG_INCLUDE_INDIRECT, &buf, MAX_PREFERRED_LENGTH, &read, &total) != NERR_Success) return true;
    bool admin = false;
    auto* g = reinterpret_cast<LOCALGROUP_USERS_INFO_0*>(buf);
    for (DWORD i = 0; i < read; ++i) if (_wcsicmp(g[i].lgrui0_name, aname) == 0) admin = true;
    NetApiBufferFree(buf);
    return admin;
}

static bool RegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& val) {
    HKEY k; if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k); return ok;
}
static bool RegSetDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD val) {
    HKEY k; if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    bool ok = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof val) == ERROR_SUCCESS;
    RegCloseKey(k); return ok;
}
static void RegDelete(HKEY root, const std::wstring& key, const wchar_t* name) {
    HKEY k; if (RegOpenKeyExW(root, key.c_str(), 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    RegDeleteValueW(k, name); RegCloseKey(k);
}

enum { ACCT_OK = 0, ACCT_FAIL = 1, ACCT_BADSID = 2, ACCT_ADMIN = 3, ACCT_NOTSIGNEDIN = 4, ACCT_NOEXE = 5, ACCT_BUSY = 7, ACCT_CANCELLED = 10 };

static int InstallShared() {
    std::wstring dir = SharedDir(), dst = SharedExe(), src = SelfExe();
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (_wcsicmp(src.c_str(), dst.c_str()) != 0 && !CopyFileW(src.c_str(), dst.c_str(), FALSE))
        return GetLastError() == ERROR_SHARING_VIOLATION ? ACCT_BUSY : ACCT_FAIL;
    std::wstring lnkDir = dir;
    if (!(g_dev && HasEnv(L"UMBRA_TEST_INSTALL_DIR"))) { PWSTR p = nullptr; SHGetKnownFolderPath(FOLDERID_CommonPrograms, 0, nullptr, &p); lnkDir = Take(p); }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<IShellLinkW> link; ComPtr<IPersistFile> pf;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        link->SetPath(dst.c_str()); link->SetWorkingDirectory(dir.c_str()); link->SetDescription(L"Umbra browser");
        if (SUCCEEDED(link.As(&pf))) pf->Save((lnkDir + L"\\Umbra.lnk").c_str(), TRUE);
    }
    CoUninitialize();
    return ACCT_OK;
}

static int AccountTool(bool lock, const std::wstring& sidStr) {
    PSID sid = nullptr;
    if (sidStr.empty() || !ConvertStringSidToSidW(sidStr.c_str(), &sid)) return ACCT_BADSID;
    bool admin = !(g_dev && HasEnv(L"UMBRA_TEST_NOT_ADMIN")) && SidIsAdmin(sid);
    LocalFree(sid);
    if (admin && lock) return ACCT_ADMIN;
    HKEY root = HKEY_USERS; std::wstring base = sidStr;
    wchar_t test[MAX_PATH];
    if (g_dev && GetEnvironmentVariableW(L"UMBRA_TEST_REGROOT", test, MAX_PATH)) { root = HKEY_CURRENT_USER; base = std::wstring(test) + L"\\" + sidStr; }
    else { HKEY k; if (RegOpenKeyExW(HKEY_USERS, sidStr.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return ACCT_NOTSIGNEDIN; RegCloseKey(k); }
    const std::wstring winlogon = base + L"\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
    const std::wstring sys = base + L"\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
    const std::wstring cmd = base + L"\\Software\\Policies\\Microsoft\\Windows\\System";
    if (lock) {
        if (!SharedInstalled()) return ACCT_NOEXE;
        bool ok = RegSetStr(root, winlogon, L"Shell", L"\"" + SharedExe() + L"\" --kid-shell") &&
                  RegSetDword(root, sys, L"DisableTaskMgr", 1) && RegSetDword(root, sys, L"DisableRegistryTools", 1) &&
                  RegSetDword(root, sys, L"DisableChangePassword", 1) && RegSetDword(root, cmd, L"DisableCMD", 1);
        return ok ? ACCT_OK : ACCT_FAIL;
    }
    RegDelete(root, winlogon, L"Shell");
    for (auto n : {L"DisableTaskMgr", L"DisableRegistryTools", L"DisableChangePassword"}) RegDelete(root, sys, n);
    RegDelete(root, cmd, L"DisableCMD");
    return ACCT_OK;
}

static int KidShellWatch() {
    std::wstring exe = SelfExe();
    int missing = 2;
    for (;;) {
        HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\Umbra.Browser.Instance");
        if (m) { CloseHandle(m); missing = 0; }
        else if (++missing >= 2) {
            std::wstring cmd = L"\"" + exe + L"\" --kid-shell-run";
            STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
            missing = -4;
        }
        Sleep(1500);
    }
}

static void RunElevated(const std::wstring& args, std::function<void(int)> done) {
    std::wstring exe = SelfExe(), a = args + (g_dev ? L" --dev" : L"");
    bool test = g_dev && HasEnv(L"UMBRA_TEST_NO_ELEVATE");
    std::thread([exe, a, test, done] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        DWORD code = ACCT_FAIL;
        SHELLEXECUTEINFOW ei{sizeof(ei)};
        ei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        ei.lpVerb = test ? L"open" : L"runas"; ei.lpFile = exe.c_str(); ei.lpParameters = a.c_str(); ei.nShow = SW_HIDE;
        if (ShellExecuteExW(&ei) && ei.hProcess) {
            WaitForSingleObject(ei.hProcess, 120000);
            GetExitCodeProcess(ei.hProcess, &code);
            CloseHandle(ei.hProcess);
        } else if (GetLastError() == ERROR_CANCELLED) code = ACCT_CANCELLED;
        CoUninitialize();
        RunLater([done, code] { done((int)code); });
    }).detach();
}
static std::wstring AccountError(int code) {
    switch (code) {
    case ACCT_CANCELLED: return L"Cancelled. A parent's Windows password is needed for this step.";
    case ACCT_ADMIN: return L"This is an administrator account. Make a separate standard account for your child.";
    case ACCT_NOTSIGNEDIN: return L"Windows couldn't find this account's settings. Sign out, sign back in and try again.";
    case ACCT_NOEXE: return L"Install Umbra for all accounts first (from a parent's account).";
    case ACCT_BUSY: return L"Umbra is open in another account. Close it there and try again.";
    default: return L"That didn't work. Nothing was changed.";
    }
}

static void AccountDecorate(JVal& s) {
    s.set(L"acctAdmin", JVal::B(IsAdminAccount()));
    s.set(L"acctShared", JVal::B(SharedInstalled()));
    s.set(L"acctRunningShared", JVal::B(RunningShared()));
    s.set(L"acctShell", JVal::B(g_kidShell));
}

static void AccountMessage(const std::wstring& type, const JVal& m) {
    auto reply = [](bool ok, const std::wstring& text) {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidResult")); r.set(L"ok", JVal::B(ok)); r.set(L"text", JVal::S(text)); Send(r);
    };
    if (g_settings.str(L"kidHash").empty()) { reply(false, L"Set a family code first."); return; }
    if (!CodeActive()) { reply(false, L"Enter the family code first."); return; }
    if (type == L"acctInstall") {
        if (!IsAdminAccount()) { reply(false, L"Do this from a parent's administrator account."); return; }
        RunElevated(L"--install-shared", [reply](int code) {
            reply(code == ACCT_OK, code == ACCT_OK ? L"Umbra is installed for all accounts." : AccountError(code));
            SendSettingsState();
        });
    } else if (type == L"acctOpenSettings") {
        ShellExecuteW(nullptr, L"open", L"ms-settings:otherusers", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (type == L"acctMake") {
        if (IsAdminAccount()) { reply(false, AccountError(ACCT_ADMIN)); return; }
        if (!RunningShared()) { reply(false, L"Open Umbra from the Start menu in this account (the copy installed for all accounts), then try again."); return; }
        std::wstring sid = UserSid();
        if (sid.empty()) { reply(false, AccountError(ACCT_FAIL)); return; }
        RunElevated(L"--lock-account " + sid, [reply](int code) {
            if (code != ACCT_OK) { reply(false, AccountError(code)); return; }
            g_settings.set(L"kidAccount", JVal::B(true));
            g_settings.set(L"kidScreenLock", JVal::B(true));
            g_settings.set(L"kidMode", JVal::B(true));
            SaveSettings();
            reply(true, L"Done. From the next sign-in, Umbra is the whole screen for this account.");
            if (!KidMode()) Restart(); else SendSettingsState();
        });
    } else if (type == L"acctRelease") {
        std::wstring sid = UserSid();
        RunElevated(L"--unlock-account " + sid, [reply](int code) {
            if (code != ACCT_OK) { reply(false, AccountError(code)); return; }
            g_settings.set(L"kidAccount", JVal::B(false));
            SaveSettings(); SendSettingsState();
            reply(true, L"Released. Sign out and back in to get the Windows desktop back.");
        });
    }
}
