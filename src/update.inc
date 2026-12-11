#include "signer.h"

static const wchar_t kUpdateRepo[] = L"/YoItSoul/Sub-Umbra-Browser";
static const wchar_t kUpdateProduct[] = L"Umbra";

static std::wstring g_updState, g_updNext, g_updError;
static bool g_updToasted = false, g_updRestart = false;

static std::wstring UpdateDir() { return g_dataDir + L"\\Update"; }
static bool UpdTestMode() { return g_dev && HasEnv(L"UMBRA_TEST_UPDATE_DIR"); }

static int VerCmp(const std::string& a, const std::string& b) {
    int x[3] = {}, y[3] = {};
    sscanf_s(a.c_str(), "%d.%d.%d", &x[0], &x[1], &x[2]);
    sscanf_s(b.c_str(), "%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; ++i) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

struct UpdInfo { std::string version; size_t size = 0; };

static bool ParseUpdate(const std::string& file, UpdInfo& u) {
    if (file.size() > 256) return false;
    char ver[32] = {}; unsigned long long size = 0;
    if (sscanf_s(file.c_str(), "umbra-update 2\nversion %31[0-9.]\nsize %llu\n", ver, (unsigned)sizeof ver, &size) != 2) return false;
    u.version = ver; u.size = (size_t)size;
    return u.size > 4096 && u.size < (64u << 20) && file == "umbra-update 2\nversion " + u.version + "\nsize " + std::to_string(u.size) + "\n";
}
static bool UpdSigned(const std::wstring& exe, const UpdInfo& u, bool online) {
    return signer::Release(exe.c_str(), kUpdateProduct, FromUtf8(u.version), online);
}

static void SendUpdateState() {
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"updState"));
    m.set(L"state", JVal::S(g_updState));
    m.set(L"current", JVal::S(UMBRA_VERSION_WSTR));
    m.set(L"next", JVal::S(g_updNext));
    m.set(L"error", JVal::S(g_updError));
    Broadcast(m);
}

static bool StagedUpdate(UpdInfo& u, std::string* exeOut = nullptr) {
    std::string file, exe;
    if (!ReadAll(UpdateDir() + L"\\update.txt", file) || !ParseUpdate(file, u)) return false;
    if (VerCmp(u.version, UMBRA_VERSION_STR) <= 0) return false;
    const std::wstring staged = UpdateDir() + L"\\Umbra.exe";
    if (!ReadAll(staged, exe) || exe.size() != u.size || !UpdSigned(staged, u, false)) return false;
    if (exeOut) *exeOut = std::move(exe);
    return true;
}

static bool UpdFetch(const std::wstring& name, const std::wstring& version, std::string& out, size_t max, const std::wstring& proxy) {
    if (UpdTestMode()) return ReadAll(EnvVar(L"UMBRA_TEST_UPDATE_DIR") + L"\\" + name, out) && out.size() <= max;
    std::wstring path = std::wstring(kUpdateRepo) + (version.empty() ? L"/releases/latest/download/" : L"/releases/download/v" + version + L"/") + name;
    return HttpsGet(L"github.com", path.c_str(), out, proxy, nullptr, max);
}

static void UpdateCheck(bool manual) {
    if (g_updState == L"checking" || g_updState == L"downloading") return;
    if (!manual && !g_settings.boolean(L"autoUpdate", true)) return;
    if (g_dev && !UpdTestMode()) return;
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
        if (!UpdFetch(L"update.txt", L"", file, 256, proxy)) return done(L"failed", L"", L"Couldn't check for updates. It tries again in a few hours.");
        if (!ParseUpdate(file, u)) return done(L"failed", L"", L"The update file didn't make sense, so it was ignored.");
        if (VerCmp(u.version, UMBRA_VERSION_STR) <= 0) return done(L"latest");
        RunLater([] { g_updState = L"downloading"; SendUpdateState(); });
        std::string exe;
        if (!UpdFetch(L"Umbra.exe", FromUtf8(u.version), exe, 64u << 20, proxy)) return done(L"failed", L"", L"The download didn't finish.");
        if (exe.size() != u.size || exe.compare(0, 2, "MZ") != 0) return done(L"failed", L"", L"The download didn't finish.");
        CreateDirectoryW(dir.c_str(), nullptr);
        if (!WriteFileAtomic(dir + L"\\Umbra.exe", exe) || !WriteFileAtomic(dir + L"\\update.txt", file))
            return done(L"failed", L"", L"Couldn't save the update.");
        DeleteFileW((dir + L"\\Umbra.exe.bak").c_str()); DeleteFileW((dir + L"\\update.txt.bak").c_str());
        if (!UpdSigned(dir + L"\\Umbra.exe", u, true)) {
            DeleteFileW((dir + L"\\Umbra.exe").c_str()); DeleteFileW((dir + L"\\update.txt").c_str());
            return done(L"failed", L"", L"The download didn't pass its signature check, so it was deleted.");
        }
        done(L"ready", FromUtf8(u.version));
    }).detach();
}

static void ClearStagedUpdate() {
    for (auto n : {L"\\Umbra.exe", L"\\update.txt", L"\\Umbra.exe.bak", L"\\update.txt.bak", L"\\umbra-update.txt", L"\\umbra-update.txt.bak"})
        DeleteFileW((UpdateDir() + n).c_str());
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
    if (!ok || !UpdSigned(tmp, u, false)) { DeleteFileW(tmp.c_str()); return false; }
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
        if (g_updState.empty()) { UpdInfo u; if (StagedUpdate(u)) { g_updState = L"ready"; g_updNext = FromUtf8(u.version); } }
        SendUpdateState();
    }
    else if (type == L"updCheck") UpdateCheck(true);
    else if (type == L"updRestart") { g_updRestart = true; PostMessageW(g_app, WM_APP_QUIT, 0, 0); }
}
