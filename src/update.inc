
static const char kUpdateKey[] = "69f45ccc00940e82dd99e1e156c824b802dd6c9dc6794b7a370b94fa6d53d2ec";
static const wchar_t kUpdateRepo[] = L"/YoItSoul/Sub-Umbra-Browser";

static std::wstring g_updState, g_updNext, g_updError;
static bool g_updToasted = false, g_updRestart = false;

static std::wstring UpdateDir() { return g_dataDir + L"\\Update"; }
static bool UpdTestMode() { return g_dev && _wgetenv(L"UMBRA_TEST_UPDATE_DIR"); }

static bool UpdUnhex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != n * 2) return false;
    for (size_t i = 0; i < n; ++i) {
        auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        int hi = v(s[i * 2]), lo = v(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)(hi * 16 + lo);
    }
    return true;
}
static std::string UpdHex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef"; std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}
static bool UpdKey(uint8_t pk[32]) {
    std::string hex = kUpdateKey;
    if (UpdTestMode()) if (const wchar_t* t = _wgetenv(L"UMBRA_TEST_UPDATE_KEY")) hex = ToUtf8(t);
    return UpdUnhex(hex, pk, 32);
}

static int VerCmp(const std::string& a, const std::string& b) {
    int x[3] = {}, y[3] = {};
    sscanf_s(a.c_str(), "%d.%d.%d", &x[0], &x[1], &x[2]);
    sscanf_s(b.c_str(), "%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; ++i) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

struct UpdInfo { std::string version, b2; size_t size = 0; };

static std::string UpdBody(const std::string& version, size_t size, const std::string& b2) {
    return "umbra-update 1\nversion " + version + "\nsize " + std::to_string(size) + "\nblake2b " + b2 + "\n";
}

static bool ParseUpdate(const std::string& file, UpdInfo& u) {
    uint8_t pk[32], sig[64];
    if (!UpdKey(pk) || file.size() > 4096) return false;
    size_t s = file.rfind("sig ");
    if (s == std::string::npos || file.size() < s + 4 + 128 || !UpdUnhex(file.substr(s + 4, 128), sig, 64)) return false;
    std::string body = file.substr(0, s);
    if (crypto_eddsa_check(sig, pk, (const uint8_t*)body.data(), body.size())) return false;
    char ver[32] = {}, b2[129] = {}; unsigned long long size = 0;
    if (sscanf_s(body.c_str(), "umbra-update 1\nversion %31[0-9.]\nsize %llu\nblake2b %128[0-9a-f]\n", ver, (unsigned)sizeof ver, &size, b2, (unsigned)sizeof b2) != 3) return false;
    u.version = ver; u.size = (size_t)size; u.b2 = b2;
    return u.b2.size() == 128 && u.size > 4096 && u.size < (64u << 20) && UpdBody(u.version, u.size, u.b2) == body;
}
static bool ExeMatches(const std::string& exe, const UpdInfo& u) {
    if (exe.size() != u.size || exe.size() < 2 || exe[0] != 'M' || exe[1] != 'Z') return false;
    uint8_t h[64]; crypto_blake2b(h, 64, (const uint8_t*)exe.data(), exe.size());
    return UpdHex(h, 64) == u.b2;
}

static void SendUpdateState() {
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"updState"));
    m.set(L"state", JVal::S(g_updState));
    m.set(L"current", JVal::S(UMBRA_VERSION_WSTR));
    m.set(L"next", JVal::S(g_updNext));
    m.set(L"error", JVal::S(g_updError));
    Send(m);
}

static bool StagedUpdate(UpdInfo& u, std::string* exeOut = nullptr) {
    std::string file, exe;
    if (!ReadAll(UpdateDir() + L"\\umbra-update.txt", file) || !ParseUpdate(file, u)) return false;
    if (VerCmp(u.version, UMBRA_VERSION_STR) <= 0) return false;
    if (!ReadAll(UpdateDir() + L"\\Umbra.exe", exe) || !ExeMatches(exe, u)) return false;
    if (exeOut) *exeOut = std::move(exe);
    return true;
}

static bool UpdFetch(const std::wstring& name, const std::wstring& version, std::string& out, size_t max, const std::wstring& proxy) {
    if (UpdTestMode()) return ReadAll(std::wstring(_wgetenv(L"UMBRA_TEST_UPDATE_DIR")) + L"\\" + name, out) && out.size() <= max;
    std::wstring path = std::wstring(kUpdateRepo) + (version.empty() ? L"/releases/latest/download/" : L"/releases/download/v" + version + L"/") + name;
    return HttpsGet(L"github.com", path.c_str(), out, proxy, nullptr, max);
}

static void UpdateCheck(bool manual) {
    if (g_updState == L"checking" || g_updState == L"downloading") return;
    if (!manual && !g_settings.boolean(L"autoUpdate", true)) return;
    if (g_dev && !UpdTestMode()) return;
    uint8_t pk[32];
    if (!UpdKey(pk)) { g_updState = L"nokey"; SendUpdateState(); return; }
    { UpdInfo u; if (StagedUpdate(u)) { g_updState = L"ready"; g_updNext = FromUtf8(u.version); SendUpdateState(); return; } }
    g_updState = L"checking"; g_updError.clear(); SendUpdateState();
    std::wstring proxy = KidMode() ? L"" : g_settings.str(L"proxy"), dir = UpdateDir();
    std::thread([proxy, dir] {
        auto done = [](std::wstring state, std::wstring next = L"", std::wstring err = L"") {
            RunLater([state, next, err] {
                g_updState = state; g_updNext = next; g_updError = err;
                if (state == L"ready" && !g_updToasted) {
                    g_updToasted = true;
                    Toast(L"Umbra " + next + L" is ready. It installs when you close Umbra.");
                }
                SendUpdateState();
            });
        };
        std::string file; UpdInfo u;
        if (!UpdFetch(L"umbra-update.txt", L"", file, 4096, proxy)) return done(L"failed", L"", L"Couldn't check for updates. It tries again in a few hours.");
        if (!ParseUpdate(file, u)) return done(L"failed", L"", L"The update file's signature didn't check out, so it was ignored.");
        if (VerCmp(u.version, UMBRA_VERSION_STR) <= 0) return done(L"latest");
        RunLater([] { g_updState = L"downloading"; SendUpdateState(); });
        std::string exe;
        if (!UpdFetch(L"Umbra.exe", FromUtf8(u.version), exe, 64u << 20, proxy)) return done(L"failed", L"", L"The download didn't finish.");
        if (!ExeMatches(exe, u)) return done(L"failed", L"", L"The download didn't match the signed fingerprint, so it was deleted.");
        CreateDirectoryW(dir.c_str(), nullptr);
        if (!WriteFileAtomic(dir + L"\\Umbra.exe", exe) || !WriteFileAtomic(dir + L"\\umbra-update.txt", file))
            return done(L"failed", L"", L"Couldn't save the update.");
        DeleteFileW((dir + L"\\Umbra.exe.bak").c_str()); DeleteFileW((dir + L"\\umbra-update.txt.bak").c_str());
        done(L"ready", FromUtf8(u.version));
    }).detach();
}

static void ClearStagedUpdate() {
    for (auto n : {L"\\Umbra.exe", L"\\umbra-update.txt", L"\\Umbra.exe.bak", L"\\umbra-update.txt.bak"}) DeleteFileW((UpdateDir() + n).c_str());
    RemoveDirectoryW(UpdateDir().c_str());
}

static bool ApplyUpdate() {
    if (g_dev && !UpdTestMode()) return false;
    UpdInfo u; std::string staged;
    if (!StagedUpdate(u, &staged)) { if (GetFileAttributesW(UpdateDir().c_str()) != INVALID_FILE_ATTRIBUTES) ClearStagedUpdate(); return false; }
    std::wstring exe = SelfExe(), old = exe.substr(0, exe.size() - 4) + L".old.exe", tmp = exe + L".new";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0; BOOL ok = WriteFile(h, staged.data(), (DWORD)staged.size(), &w, nullptr) && w == staged.size();
    CloseHandle(h);
    std::string check;
    if (!ok || !ReadAll(tmp, check) || !ExeMatches(check, u)) { DeleteFileW(tmp.c_str()); return false; }
    DeleteFileW(old.c_str());
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), exe.c_str(), MOVEFILE_WRITE_THROUGH)) {
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_WRITE_THROUGH);
        DeleteFileW(tmp.c_str());
        return false;
    }
    ClearStagedUpdate();
    return true;
}

static void UpdateStartup() {
    if (g_dev && !UpdTestMode()) return;
    std::wstring exe = SelfExe();
    DeleteFileW((exe.substr(0, exe.size() - 4) + L".old.exe").c_str());
}

static void UpdateMessage(const std::wstring& type) {
    if (type == L"updGet") {
        if (g_updState.empty()) { uint8_t pk[32]; UpdInfo u; if (!UpdKey(pk)) g_updState = L"nokey"; else if (StagedUpdate(u)) { g_updState = L"ready"; g_updNext = FromUtf8(u.version); } }
        SendUpdateState();
    }
    else if (type == L"updCheck") UpdateCheck(true);
    else if (type == L"updRestart") { g_updRestart = true; SaveSession(); PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
}
