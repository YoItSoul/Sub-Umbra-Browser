
static const wchar_t* kVaultUrl = L"https://umbra-vault.invalid/vault";
static const wchar_t* kVaultClass = L"UmbraVaultHost";

static vault::Store g_vault;
static vault::ProtectedKey g_sessionKey;
static bool g_vaultExists = false, g_vaultBusy = false, g_vaultDamaged = false;
static int g_vaultFails = 0;
static ComPtr<ICoreWebView2> g_vaultWv;
static bool g_vaultReady = false;
static DWORD g_clipSeq = 0;
static std::vector<std::wstring> g_neverWhileLocked;
static uc::Bytes g_pendingCode;
static std::wstring g_pendingCodeKeyPath, g_pendingVaultError;
static bool g_pendingCodeChanged = false;
static void RecycleVaultView();
static void SendVault(const JVal& m);
static std::wstring g_vaultPendingView;
static bool g_vaultReturnAfterUnlock = false;
static void DeliverVaultView() {
    if (g_vaultPendingView.empty() || !g_vaultReady || !g_vault.Unlocked()) return;
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"show")); m.set(L"view", JVal::S(g_vaultPendingView));
    g_vaultPendingView.clear();
    SendVault(m);
}

struct PendingCred {
    int tab = 0;
    std::wstring origin, user, entryId;
    uc::Bytes pw, newPw;
    ULONGLONG at = 0;
    bool saveOnUnlock = false;
};
static std::vector<PendingCred> g_pending;

struct Rotation { std::wstring entryId, site; uc::Bytes newPw; ULONGLONG at = 0; };
static std::vector<Rotation> g_rotations;

static void WipeJ(JVal& j) { uc::Wipe(j.s); for (auto& x : j.a) WipeJ(x); for (auto& kv : j.o) WipeJ(kv.second); }
static std::wstring TakeSecret(LPWSTR p) {
    std::wstring s = p ? p : L"";
    if (p) { SecureZeroMemory(p, wcslen(p) * sizeof(wchar_t)); CoTaskMemFree(p); }
    return s;
}

static uc::Bytes SessionSeal(const std::wstring& s) {
    std::string pt = vault::U8(s); uc::Bytes out;
    g_sessionKey.With([&](const uint8_t* k) { uc::Seal(k, pt.data(), pt.size(), "pending", 7, out); return 0; });
    uc::Wipe(pt);
    return out;
}
static std::wstring SessionOpen(const uc::Bytes& b) {
    if (b.empty()) return L"";
    uc::Bytes pt; std::wstring out;
    if (g_sessionKey.With([&](const uint8_t* k) { return uc::Open(k, b, "pending", 7, pt); })) out = vault::W(std::string(pt.begin(), pt.end()));
    uc::Wipe(pt);
    return out;
}

static std::wstring VaultPath() { return g_dataDir + L"\\vault.umbra"; }

static bool WriteFileAtomic(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr) && w == data.size();
    FlushFileBuffers(h); CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) CopyFileW(path.c_str(), (path + L".bak").c_str(), FALSE);
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}
static bool LoadVaultHeader(vault::Header& h) {
    std::string s; if (!ReadAll(VaultPath(), s)) return false;
    JVal j; return JParse(FromUtf8(s), j) && h.FromJson(j);
}
static bool SaveVault() {
    if (!g_vault.Seal()) return false;
    return WriteFileAtomic(VaultPath(), ToUtf8(g_vault.hdr.ToJson().dump()));
}

static std::vector<std::wstring> RemovableRoots() {
    std::vector<std::wstring> out; DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
        if (mask & (1u << i)) {
            std::wstring r = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
            if (GetDriveTypeW(r.c_str()) == DRIVE_REMOVABLE) out.push_back(r);
        }
    return out;
}
static bool ReadKeyFile(const std::wstring& path, uint8_t secret[32]) {
    if (path.empty()) return false;
    DWORD old = 0; SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &old);
    std::string s;
    bool ok = ReadAll(path, s) && s.size() < 4096 && vault::ParseKeyFile(s, secret);
    SetThreadErrorMode(old, nullptr);
    uc::Wipe(s);
    return ok;
}
static std::wstring g_chosenKey;
static std::wstring FindKeyFile(uint8_t secret[32]) {
    const std::wstring& hint = g_vault.hdr.keyHint;
    std::wstring name = hint.substr(hint.find_last_of(L"\\/") + 1);
    if (name.empty()) name = L"Umbra Vault Key.umbrakey";
    std::vector<std::wstring> tries = {g_chosenKey, hint};
    for (auto& r : RemovableRoots()) tries.push_back(r + name);
    for (auto& p : tries) {
        if (!ReadKeyFile(p, secret)) continue;
        uint8_t check[16]; vault::KeyCheck(secret, check);
        if (g_vault.hdr.keyCheck.size() == 16 && uc::Equal16(check, g_vault.hdr.keyCheck.data())) return p;
    }
    uc::Wipe(secret, 32);
    return L"";
}

static void SendVault(const JVal& m);
static void SendKeyStatus() {
    if (!g_vaultExists || g_vault.Unlocked() || g_vault.hdr.level != L"keyfile") return;
    uint8_t secret[32];
    std::wstring path = FindKeyFile(secret);
    uc::Wipe(secret, sizeof secret);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"keyStatus"));
    m.set(L"found", JVal::B(!path.empty())); m.set(L"path", JVal::S(path));
    SendVault(m);
}

static std::wstring PickKeyFile(bool save, const wchar_t* title) {
    if (g_dev) { wchar_t t[MAX_PATH]; if (GetEnvironmentVariableW(L"UMBRA_TEST_KEYFILE", t, MAX_PATH)) return t; }
    ComPtr<IFileDialog> dlg;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return L"";
    COMDLG_FILTERSPEC spec[] = {{L"Umbra key file", L"*.umbrakey"}, {L"All files", L"*.*"}};
    dlg->SetFileTypes(2, spec);
    dlg->SetDefaultExtension(L"umbrakey");
    dlg->SetTitle(title);
    if (save) dlg->SetFileName(L"Umbra Vault Key.umbrakey");
    DWORD opts = 0; dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
    auto roots = RemovableRoots();
    if (!roots.empty()) {
        ComPtr<IShellItem> f;
        if (SUCCEEDED(SHCreateItemFromParsingName(roots[0].c_str(), nullptr, IID_PPV_ARGS(&f)))) dlg->SetFolder(f.Get());
    }
    if (FAILED(dlg->Show(g_w->hwnd))) return L"";
    ComPtr<IShellItem> item; LPWSTR p = nullptr;
    if (FAILED(dlg->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) return L"";
    return Take(p);
}

static void SendVault(const JVal& m) { if (g_vaultReady && g_vaultWv) g_vaultWv->PostWebMessageAsJson(m.dump().c_str()); }
static std::wstring VaultState() { return !g_vaultExists ? L"none" : g_vault.Unlocked() ? L"unlocked" : L"locked"; }
static void BroadcastVaultState() {
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"vault"));
    m.set(L"state", JVal::S(VaultState()));
    m.set(L"busy", JVal::B(g_vaultBusy));
    m.set(L"count", JVal::N(g_vault.Unlocked() ? (double)g_vault.entries.size() : 0));
    m.set(L"keyHint", JVal::S(g_vault.hdr.keyHint));
    m.set(L"level", JVal::S(g_vaultExists && !g_vaultDamaged ? g_vault.hdr.level : L""));
    Broadcast(m); SendVault(m);
}
static void VaultMsg(const wchar_t* type, const std::wstring& text) {
    JVal m = JVal::O(); m.set(L"type", JVal::S(type)); m.set(L"text", JVal::S(text)); SendVault(m);
}
static std::wstring SiteOfOrigin(const std::wstring& origin) { return SiteOf(HostOf(origin)); }
static std::wstring OriginOf(const std::wstring& url) {
    std::wstring l = Lower(url); size_t p = l.find(L"://");
    if (p == std::wstring::npos) return L"";
    return l.substr(0, l.find_first_of(L"/?#", p + 3));
}
static std::vector<vault::Entry*> EntriesForHost(const std::wstring& host) {
    std::vector<vault::Entry*> out;
    std::wstring site = SiteOf(host);
    for (auto& e : g_vault.entries) if (SiteOfOrigin(e.origin) == site) out.push_back(&e);
    return out;
}
static std::vector<Rotation*> RotationsFor(const std::wstring& host) {
    std::vector<Rotation*> out;
    for (auto& r : g_rotations) if (r.site == SiteOf(host)) out.push_back(&r);
    return out;
}

static void LeakDecorate(JVal& list);
static JVal LeakStatus();
static void LeakAfterUnlock();
static void LeakMessage(const std::wstring& type, JVal& m);
static bool LeakCompromised(const vault::Entry& e);
static void SendVaultEntries() {
    if (!g_vault.Unlocked()) return;
    double days = g_settings.num(L"rotateDays", 90), now = vault::Now();
    JVal list = JVal::A();
    for (auto& e : g_vault.entries) {
        JVal x = JVal::O();
        x.set(L"id", JVal::S(e.id)); x.set(L"origin", JVal::S(e.origin)); x.set(L"site", JVal::S(SiteOfOrigin(e.origin)));
        x.set(L"username", JVal::S(e.username)); x.set(L"notes", JVal::S(e.notes));
        x.set(L"created", JVal::N(e.created)); x.set(L"changed", JVal::N(e.changed)); x.set(L"strength", JVal::N(e.strength));
        x.set(L"history", JVal::N((double)e.history.size()));
        x.set(L"due", JVal::B(days > 0 && now - e.changed > days * 86400));
        JVal reused = JVal::A();
        for (auto* o : g_vault.UsersOf(e.fp, e.id)) reused.push(JVal::S(SiteOfOrigin(o->origin) + (o->username.empty() ? L"" : L" (" + o->username + L")")));
        x.set(L"reused", reused);
        bool rot = false; for (auto& r : g_rotations) if (r.entryId == e.id) rot = true;
        x.set(L"rotating", JVal::B(rot));
        list.push(x);
    }
    LeakDecorate(list);
    JVal never = JVal::A(); for (auto& s : g_vault.never) never.push(JVal::S(s));
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"entries")); m.set(L"entries", list); m.set(L"never", never);
    m.set(L"rotateDays", JVal::N(days));
    m.set(L"leakCheck", LeakStatus());
    SendVault(m);
}

static void CopySecret(const std::wstring& s) {
    if (!OpenClipboard(g_vaultWnd ? g_vaultWnd : g_app)) return;
    EmptyClipboard();
    auto put = [](UINT fmt, const void* data, size_t n) {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n); if (!g) return;
        memcpy(GlobalLock(g), data, n); GlobalUnlock(g);
        if (!SetClipboardData(fmt, g)) GlobalFree(g);
    };
    DWORD zero = 0;
    put(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), &zero, sizeof zero);
    put(RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"), &zero, sizeof zero);
    put(RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), &zero, sizeof zero);
    put(CF_UNICODETEXT, s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    g_clipSeq = GetClipboardSequenceNumber();
    SetTimer(g_app, TIMER_CLIP, 30000, nullptr);
}
static void ClearClipboardIfOurs() {
    KillTimer(g_app, TIMER_CLIP);
    if (g_clipSeq && GetClipboardSequenceNumber() == g_clipSeq && OpenClipboard(g_app)) { EmptyClipboard(); CloseClipboard(); }
    g_clipSeq = 0;
}

static void AfterUnlock();

static void LockVault() {
    if (!g_vault.Unlocked() || g_vault.hdr.level == L"open") return;
    g_vault.Lock();
    ClearClipboardIfOurs();
    BroadcastVaultState();
    RecycleVaultView();
}

static void RunWorker(std::function<std::function<void()>()> work) {
    std::thread([work = std::move(work)] { auto done = work(); RunLater(std::move(done)); }).detach();
}

using SecretPtr = std::shared_ptr<std::wstring>;
static SecretPtr MakeSecret(std::wstring s) {
    return SecretPtr(new std::wstring(std::move(s)), [](std::wstring* p) { uc::Wipe(*p); delete p; });
}
struct Key32 { uint8_t b[32] = {}; ~Key32() { crypto_wipe(b, 32); } };

static bool GoodMaster(const std::wstring& pw) { return pw.size() >= 12 && vault::Strength(pw) >= 3; }
static const wchar_t* kWeakMaster = L"Use at least 12 characters that are hard to guess. A few unrelated words works well.";

static bool GoodLevel(const std::wstring& l) { return l == L"open" || l == L"password" || l == L"keyfile"; }
static void ShowPendingCode(const std::wstring& code, const std::wstring& keyPath, bool changed) {
    if (code.empty()) return;
    g_pendingCode = SessionSeal(code); g_pendingCodeKeyPath = keyPath; g_pendingCodeChanged = changed;
}

static void FinishUpgrade(const vault::Header& up) {
    if (up.v < 2 || g_vault.hdr.v >= 2) return;
    std::wstring keep = VaultPath() + L".v1.bak";
    if (GetFileAttributesW(keep.c_str()) == INVALID_FILE_ATTRIBUTES) CopyFileW(VaultPath().c_str(), keep.c_str(), TRUE);
    g_vault.hdr.TakeLocks(up);
    if (!SaveVault()) VaultMsg(L"error", L"Couldn't save the vault with its second layer of encryption. It still opens as before.");
}

static void OpenUnlockedLevel() {
    if (!g_vaultExists || g_vaultDamaged || g_vault.Unlocked() || g_vault.hdr.level != L"open") return;
    Key32 dk;
    if (vault::UnlockOpen(g_vault.hdr, dk.b) == vault::Fail::None && g_vault.Install(dk.b)) { BroadcastVaultState(); AfterUnlock(); }
    else g_vaultDamaged = true;
}

static void VaultCreate(const std::wstring& level, const std::wstring& password) {
    if (g_vaultExists || g_vaultBusy || GetFileAttributesW(VaultPath().c_str()) != INVALID_FILE_ATTRIBUTES) return;
    if (!GoodLevel(level)) return;
    if (level != L"open" && !GoodMaster(password)) { VaultMsg(L"error", kWeakMaster); return; }
    std::wstring keyPath;
    if (level == L"keyfile") {
        keyPath = PickKeyFile(true, L"Save your vault key file (a USB drive is best)");
        if (keyPath.empty()) { VaultMsg(L"error", L"This level needs a key file. Choose where to save it."); return; }
    }
    auto pw = MakeSecret(password);
    g_vaultBusy = true; BroadcastVaultState();
    RunWorker([pw, keyPath, level]() -> std::function<void()> {
        struct R { vault::Header h; Key32 dk, secret; std::wstring code; bool ok = false; ~R() { uc::Wipe(code); } };
        auto r = std::make_shared<R>();
        r->ok = vault::CreateKeys(level, *pw, r->h, r->dk.b, r->secret.b, r->code);
        return [r, keyPath, level] {
            g_vaultBusy = false;
            if (!r->ok) {
                VaultMsg(L"error", uc::CpuHasAes() ? L"Not enough free memory to secure the vault." : L"This PC's processor has no AES instructions, which the vault's second layer of encryption needs.");
                BroadcastVaultState(); return;
            }
            if (level == L"keyfile") {
                std::string kf = vault::KeyFileText(r->secret.b);
                bool wrote = WriteFileAtomic(keyPath, kf);
                uc::Wipe(kf);
                if (!wrote) { VaultMsg(L"error", L"Couldn't save the key file there. Try another location."); BroadcastVaultState(); return; }
            }
            g_vault.Lock();
            g_vault.hdr = r->h;
            g_vault.hdr.keyHint = keyPath;
            g_vault.key.Set(r->dk.b);
            if (!SaveVault()) { g_vault.key.Clear(); g_vault.Lock(); VaultMsg(L"error", L"Couldn't write the vault file."); BroadcastVaultState(); return; }
            g_vaultExists = true;
            ShowPendingCode(r->code, keyPath, false);
            BroadcastVaultState(); AfterUnlock();
            RecycleVaultView();
        };
    });
}

static void VaultUnlock(const std::wstring& password, const std::wstring& explicitKey) {
    if (!g_vaultExists || g_vaultBusy || g_vault.Unlocked()) return;
    if (g_vaultDamaged) {
        VaultMsg(L"error", L"The vault file is damaged or was modified, so it can't be opened. The previous version is saved next to it as vault.umbra.bak.");
        return;
    }
    if (g_vault.hdr.level == L"open") { OpenUnlockedLevel(); return; }
    auto secret = std::make_shared<Key32>();
    std::wstring found;
    bool needKey = g_vault.hdr.level == L"keyfile";
    if (!needKey) found = L"-";
    else if (explicitKey.empty()) found = FindKeyFile(secret->b);
    else if (ReadKeyFile(explicitKey, secret->b)) found = explicitKey;
    if (found.empty()) {
        VaultMsg(L"needKey", explicitKey.empty() ? L"Plug in the drive with your key file, or browse to it."
                                                 : L"That file isn't an Umbra key file.");
        return;
    }
    auto pw = MakeSecret(password);
    vault::Header h = g_vault.hdr;
    int fails = g_vaultFails;
    g_vaultBusy = true; BroadcastVaultState();
    RunWorker([pw, secret, h, found, fails]() -> std::function<void()> {
        if (fails >= 3) Sleep(std::min(30000, 1000 << std::min(fails - 3, 5)));
        auto dk = std::make_shared<Key32>();
        auto up = std::make_shared<vault::Header>();
        vault::Fail f = h.level == L"password" ? vault::UnlockPassword(*pw, h, dk->b) : vault::UnlockKeyFile(*pw, h, secret->b, dk->b, up.get());
        return [f, dk, found, up] {
            g_vaultBusy = false;
            if (f == vault::Fail::None && g_vault.Install(dk->b)) {
                g_vaultFails = 0;
                FinishUpgrade(*up);
                if (g_vault.hdr.level == L"keyfile" && found != g_vault.hdr.keyHint) { g_vault.hdr.keyHint = found; SaveVault(); }
                BroadcastVaultState(); AfterUnlock();
                RecycleVaultView();
                return;
            }
            if (f == vault::Fail::None) {
                g_pendingVaultError = L"Your password is right, but the vault data is damaged or was modified. The previous version is saved next to it as vault.umbra.bak.";
                BroadcastVaultState(); RecycleVaultView();
                return;
            }
            g_vaultFails++;
            g_pendingVaultError = f == vault::Fail::KeyFile ? L"That key file belongs to a different vault."
                                : f == vault::Fail::Memory ? L"Not enough free memory to unlock." : L"Wrong master password.";
            BroadcastVaultState();
            RecycleVaultView();
        };
    });
}

static void VaultRecover(const std::wstring& password, const std::wstring& code) {
    if (!g_vaultExists || g_vaultBusy || g_vault.Unlocked()) return;
    if (vault::NormalizeRecovery(code).size() != 32) { VaultMsg(L"error", L"A recovery code has 32 letters and numbers."); return; }
    std::wstring keyPath = PickKeyFile(true, L"Save your new key file (a USB drive is best)");
    if (keyPath.empty()) return;
    auto pw = MakeSecret(password), rc = MakeSecret(code);
    vault::Header h = g_vault.hdr;
    g_vaultBusy = true; BroadcastVaultState();
    RunWorker([pw, rc, h, keyPath]() mutable -> std::function<void()> {
        auto dk = std::make_shared<Key32>(), secret = std::make_shared<Key32>();
        auto hdr = std::make_shared<vault::Header>();
        vault::Fail f = vault::Recover(*pw, *rc, h, dk->b, secret->b, *hdr);
        return [f, dk, secret, hdr, keyPath, h] {
            g_vaultBusy = false;
            if (f != vault::Fail::None) {
                g_vaultFails++;
                VaultMsg(L"error", f == vault::Fail::Memory ? L"Not enough free memory." : L"The master password or recovery code is wrong.");
                BroadcastVaultState(); return;
            }
            std::string kf = vault::KeyFileText(secret->b);
            bool wrote = WriteFileAtomic(keyPath, kf);
            uc::Wipe(kf);
            if (!wrote) { VaultMsg(L"error", L"Couldn't save the new key file there. Nothing was changed."); BroadcastVaultState(); return; }
            g_vault.hdr = h;
            if (!g_vault.Install(dk->b)) { VaultMsg(L"error", L"The vault data is damaged."); BroadcastVaultState(); return; }
            if (h.v < 2) { std::wstring keep = VaultPath() + L".v1.bak"; if (GetFileAttributesW(keep.c_str()) == INVALID_FILE_ATTRIBUTES) CopyFileW(VaultPath().c_str(), keep.c_str(), TRUE); }
            g_vault.hdr.TakeLocks(*hdr);
            g_vault.hdr.keyHint = keyPath;
            SaveVault();
            g_vaultFails = 0;
            g_pendingVaultError.clear();
            BroadcastVaultState(); AfterUnlock();
            RecycleVaultView();
            Toast(L"Vault recovered. Your new key file is saved; the old one no longer works.");
        };
    });
}

static void VaultSetLevel(const std::wstring& level, const std::wstring& current, const std::wstring& next) {
    if (!g_vault.Unlocked() || g_vaultBusy || !GoodLevel(level)) return;
    const vault::Header h = g_vault.hdr;
    bool wasKey = h.level == L"keyfile", toKey = level == L"keyfile";
    std::wstring newPw = next.empty() ? current : next;
    if (level != L"open") {
        if (next.empty() && h.level == L"open") { VaultMsg(L"error", L"Choose a master password."); return; }
        if (!GoodMaster(newPw)) { VaultMsg(L"error", kWeakMaster); return; }
    }
    auto secret = std::make_shared<Key32>();
    std::wstring keyPath = h.keyHint;
    if (wasKey && FindKeyFile(secret->b).empty()) { VaultMsg(L"error", L"Plug in the drive with your key file first."); return; }
    if (toKey && !wasKey) {
        keyPath = PickKeyFile(true, L"Save your vault key file (a USB drive is best)");
        if (keyPath.empty()) { VaultMsg(L"error", L"This level needs a key file. Choose where to save it."); return; }
    }
    auto cur = MakeSecret(current), nx = MakeSecret(level == L"open" ? L"" : newPw);
    g_vaultBusy = true; BroadcastVaultState();
    RunWorker([cur, nx, secret, h, level, wasKey, toKey, keyPath]() -> std::function<void()> {
        auto hdr = std::make_shared<vault::Header>(h);
        auto dk = std::make_shared<Key32>();
        auto code = MakeSecret(L"");
        vault::Fail f = vault::Prove(*cur, h, wasKey ? secret->b : nullptr, dk->b);
        bool ok = f == vault::Fail::None && vault::BuildLocks(level, *nx, *hdr, dk->b, secret->b, wasKey && toKey, *code);
        return [ok, f, hdr, code, secret, level, wasKey, toKey, keyPath] {
            g_vaultBusy = false;
            if (!ok) {
                VaultMsg(L"error", f == vault::Fail::Password ? L"The current master password is wrong." : f == vault::Fail::Memory ? L"Not enough free memory." : L"Couldn't change the vault's security.");
                BroadcastVaultState(); return;
            }
            if (toKey && !wasKey) {
                std::string kf = vault::KeyFileText(secret->b);
                bool wrote = WriteFileAtomic(keyPath, kf);
                uc::Wipe(kf);
                if (!wrote) { VaultMsg(L"error", L"Couldn't save the key file there. Nothing was changed."); BroadcastVaultState(); return; }
            }
            vault::Header before = g_vault.hdr;
            g_vault.hdr.TakeLocks(*hdr);
            if (toKey) g_vault.hdr.keyHint = keyPath; else g_vault.hdr.keyHint.clear();
            if (!SaveVault()) { g_vault.hdr = before; VaultMsg(L"error", L"Couldn't write the vault file. Nothing was changed."); BroadcastVaultState(); return; }
            ShowPendingCode(*code, toKey && !wasKey ? keyPath : L"", wasKey);
            BroadcastVaultState();
            RecycleVaultView();
            if (code->empty()) Toast(level == L"open" ? L"The vault no longer has a lock." : L"Vault security changed.");
        };
    });
}

static void VaultChangeMaster(const std::wstring& current, const std::wstring& next) {
    if (!g_vault.hdr.Locked()) return;
    VaultSetLevel(g_vault.hdr.level, current, next);
}

static std::wstring PickCsvFile() {
    if (g_dev) { wchar_t t[MAX_PATH]; if (GetEnvironmentVariableW(L"UMBRA_TEST_CSV", t, MAX_PATH)) return t; }
    ComPtr<IFileDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return L"";
    COMDLG_FILTERSPEC spec[] = {{L"Password export (CSV)", L"*.csv"}, {L"All files", L"*.*"}};
    dlg->SetFileTypes(2, spec);
    dlg->SetTitle(L"Choose the passwords file you exported");
    DWORD opts = 0; dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    PWSTR dl = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &dl))) {
        ComPtr<IShellItem> f;
        if (SUCCEEDED(SHCreateItemFromParsingName(dl, nullptr, IID_PPV_ARGS(&f)))) dlg->SetFolder(f.Get());
        CoTaskMemFree(dl);
    }
    if (FAILED(dlg->Show(g_w->hwnd))) return L"";
    ComPtr<IShellItem> item; LPWSTR p = nullptr;
    if (FAILED(dlg->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) return L"";
    return Take(p);
}

static bool ParseCsv(const std::wstring& t, std::vector<std::vector<std::wstring>>& rows) {
    std::vector<std::wstring> row; std::wstring f;
    bool q = false, any = false;
    for (size_t i = 0; i < t.size(); ++i) {
        wchar_t c = t[i];
        if (q) {
            if (c == L'"') { if (i + 1 < t.size() && t[i + 1] == L'"') { f += L'"'; ++i; } else q = false; }
            else f += c;
        } else if (c == L'"') { q = true; any = true; }
        else if (c == L',') { row.push_back(std::move(f)); f.clear(); any = true; }
        else if (c == L'\r' || c == L'\n') {
            if (c == L'\r' && i + 1 < t.size() && t[i + 1] == L'\n') ++i;
            if (any || !f.empty()) { row.push_back(std::move(f)); rows.push_back(std::move(row)); }
            f.clear(); row.clear(); any = false;
        } else { f += c; any = true; }
    }
    if (q) return false;
    if (any || !f.empty()) { row.push_back(std::move(f)); rows.push_back(std::move(row)); }
    return true;
}

static bool EraseFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size{}; GetFileSizeEx(h, &size);
        std::vector<uint8_t> junk(64 * 1024);
        for (LONGLONG left = size.QuadPart; left > 0;) {
            DWORD n = (DWORD)std::min<LONGLONG>(left, (LONGLONG)junk.size()), w = 0;
            uc::Random(junk.data(), n);
            if (!WriteFile(h, junk.data(), n, &w, nullptr) || !w) break;
            left -= w;
        }
        FlushFileBuffers(h);
        CloseHandle(h);
    }
    return DeleteFileW(path.c_str()) != FALSE;
}

static void VaultImportCsv() {
    if (!g_vault.Unlocked()) return;
    std::wstring path = PickCsvFile();
    if (path.empty()) return;
    std::string raw;
    {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) { VaultMsg(L"error", L"Couldn't open that file."); return; }
        LARGE_INTEGER size{}; GetFileSizeEx(h, &size);
        if (size.QuadPart <= 0 || size.QuadPart > 32 * 1024 * 1024) { CloseHandle(h); VaultMsg(L"error", L"That file is empty or too large to be a password export."); return; }
        raw.resize((size_t)size.QuadPart);
        DWORD got = 0; BOOL ok = ReadFile(h, raw.data(), (DWORD)raw.size(), &got, nullptr);
        CloseHandle(h);
        if (!ok || got != raw.size()) { uc::Wipe(raw); VaultMsg(L"error", L"Couldn't read that file."); return; }
    }
    size_t skip = raw.size() >= 3 && (uint8_t)raw[0] == 0xEF && (uint8_t)raw[1] == 0xBB && (uint8_t)raw[2] == 0xBF ? 3 : 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, raw.data() + skip, (int)(raw.size() - skip), nullptr, 0);
    std::wstring text(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, raw.data() + skip, (int)(raw.size() - skip), text.data(), n);
    uc::Wipe(raw);

    std::vector<std::vector<std::wstring>> rows;
    bool parsed = ParseCsv(text, rows);
    uc::Wipe(text);
    auto wipeRows = [&] { for (auto& r : rows) for (auto& f : r) uc::Wipe(f); rows.clear(); };
    if (!parsed || rows.size() < 1) { wipeRows(); VaultMsg(L"error", L"That file isn't a valid CSV export."); return; }

    int cUrl = -1, cUser = -1, cPw = -1, cNote = -1;
    for (int i = 0; i < (int)rows[0].size(); ++i) {
        std::wstring k = Lower(Trim(rows[0][i]));
        if (cUrl < 0 && (k == L"url" || k == L"login_uri" || k == L"website" || k == L"origin" || k == L"web site")) cUrl = i;
        else if (cUser < 0 && (k == L"username" || k == L"login_username" || k == L"user name" || k == L"login")) cUser = i;
        else if (cPw < 0 && (k == L"password" || k == L"login_password")) cPw = i;
        else if (cNote < 0 && (k == L"note" || k == L"notes" || k == L"extra")) cNote = i;
    }
    if (cUrl < 0 || cPw < 0) { wipeRows(); VaultMsg(L"error", L"That file isn't a password export: it needs url and password columns."); return; }

    int added = 0, updated = 0, same = 0, skipped = 0;
    auto cell = [](const std::vector<std::wstring>& r, int c) -> const std::wstring& {
        static const std::wstring none; return c >= 0 && c < (int)r.size() ? r[c] : none;
    };
    for (size_t i = 1; i < rows.size(); ++i) {
        const auto& r = rows[i];
        std::wstring url = Trim(cell(r, cUrl)), user = Trim(cell(r, cUser));
        const std::wstring& pw = cell(r, cPw);
        std::wstring lowUrl = Lower(url);
        if (pw.empty() || !(StartsWith(lowUrl, L"https://") || StartsWith(lowUrl, L"http://"))) { ++skipped; continue; }
        std::wstring host = HostOf(url);
        if (host.empty() || host.find(L'.') == std::wstring::npos || host.size() > 253) { ++skipped; continue; }
        vault::Entry* hit = nullptr;
        for (auto& e : g_vault.entries)
            if (HostOf(e.origin) == host && Lower(e.username) == Lower(user)) { hit = &e; break; }
        if (hit) {
            std::wstring cur = g_vault.Password(*hit);
            if (cur == pw) ++same; else { g_vault.SetPassword(*hit, pw); hit->dateUnknown = true; ++updated; }
            uc::Wipe(cur);
            if (hit->notes.empty() && !cell(r, cNote).empty()) hit->notes = cell(r, cNote);
        } else {
            vault::Entry& e = g_vault.Add(L"https://" + host, user, pw);
            e.notes = cell(r, cNote);
            e.dateUnknown = true;
            ++added;
        }
    }
    wipeRows();
    if (!SaveVault()) { VaultMsg(L"error", L"Couldn't save the vault. The CSV file was left in place."); return; }
    bool erased = EraseFile(path);
    SendVaultEntries(); BroadcastVaultState();
    std::wstring msg = L"Imported " + std::to_wstring(added) + L" new";
    if (updated) msg += L", updated " + std::to_wstring(updated);
    if (same) msg += L", " + std::to_wstring(same) + L" already saved";
    if (skipped) msg += L", skipped " + std::to_wstring(skipped) + L" (not a website or no password)";
    msg += erased ? L". The CSV file was overwritten and deleted." : L". Delete the CSV file yourself: Umbra couldn't.";
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"imported")); m.set(L"text", JVal::S(msg)); m.set(L"erased", JVal::B(erased));
    SendVault(m);
}

static void VaultBackupKey() {
    Key32 secret;
    if (FindKeyFile(secret.b).empty()) { VaultMsg(L"error", L"Plug in the drive with your key file first."); return; }
    std::wstring path = PickKeyFile(true, L"Save a backup copy of your key file");
    if (path.empty()) return;
    std::string kf = vault::KeyFileText(secret.b);
    bool ok = WriteFileAtomic(path, kf);
    uc::Wipe(kf);
    VaultMsg(ok ? L"toast" : L"error", ok ? L"Backup key file saved." : L"Couldn't save the backup there.");
}

static std::wstring UniquePassword(int length = 24, bool symbols = true) {
    for (;;) {
        std::wstring p = vault::Generate(length, symbols);
        if (!g_vault.Unlocked()) return p;
        uint8_t fp[16]; g_vault.Fingerprint(p, fp);
        bool used = !g_vault.UsersOf(fp).empty();
        for (auto& r : g_rotations) { std::wstring o = SessionOpen(r.newPw); if (o == p) used = true; uc::Wipe(o); }
        if (!used) return p;
        uc::Wipe(p);
    }
}

static const wchar_t* kFillScript = LR"JS((() => {
  if (location.origin !== __ORIGIN__ || window.top !== window) return "origin";
  const U = __USER__, P = __PASS__, N = __NEW__, AUTO = __AUTO__;
  const vis = el => { const r = el.getBoundingClientRect(); const cs = getComputedStyle(el);
    return r.width > 2 && r.height > 2 && cs.visibility !== "hidden" && cs.display !== "none" && !el.disabled && !el.readOnly; };
  const setter = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set;
  const put = (el, v) => { if (AUTO && el.value) return; el.focus(); setter.call(el, v);
    el.dispatchEvent(new Event("input", { bubbles: true })); el.dispatchEvent(new Event("change", { bubbles: true })); };
  const pws = Array.from(document.querySelectorAll("input[type=password]")).filter(vis);
  const textLike = i => /^(text|email|tel|)$/i.test(i.getAttribute("type") || "");
  const userField = before => {
    const scope = (before && before.form) || document;
    const all = Array.from(scope.querySelectorAll("input")).filter(i => textLike(i) && vis(i));
    const hinted = all.find(i => /username|email/i.test(i.autocomplete || ""));
    if (hinted) return hinted;
    const prior = before ? all.filter(i => i.compareDocumentPosition(before) & Node.DOCUMENT_POSITION_FOLLOWING) : all;
    return prior[prior.length - 1] || null;
  };
  if (N) {
    const hintedNew = pws.filter(i => /new-password/i.test(i.autocomplete || ""));
    let cur = pws.find(i => /current-password/i.test(i.autocomplete || ""));
    let targets;
    if (P) {
      if (!cur && pws.length >= 2) cur = pws[0];
      targets = hintedNew.length ? hintedNew : pws.filter(i => i !== cur);
      if (cur) put(cur, P);
    } else {
      targets = hintedNew.length ? hintedNew : pws;
      if (U) { const u = userField(pws[0]); if (u && !u.value) put(u, U); }
    }
    targets.forEach(t => put(t, N));
    return targets.length ? "ok" : "nofield";
  }
  if (!pws.length) { const u = userField(null); if (u && U) { put(u, U); return "user"; } return "nofield"; }
  const u = userField(pws[0]);
  if (u && U) put(u, U);
  put(pws[0], P);
  return "ok";
})())JS";

static void FillTab(Tab* t, const std::wstring& user, const std::wstring& pw, const std::wstring& newPw, bool automatic) {
    if (!t || !t->wv || !StartsWith(Lower(t->url), L"https://")) return;
    std::wstring js = kFillScript;
    auto sub = [&](const wchar_t* key, const std::wstring& v) {
        std::wstring lit = JVal::S(v).dump();
        size_t p = js.find(key);
        if (p != std::wstring::npos) js.replace(p, wcslen(key), lit);
        uc::Wipe(lit);
    };
    sub(L"__ORIGIN__", OriginOf(t->url));
    sub(L"__USER__", user); sub(L"__PASS__", pw); sub(L"__NEW__", newPw);
    if (size_t p = js.find(L"__AUTO__"); p != std::wstring::npos) js.replace(p, 8, automatic ? L"true" : L"false");
    t->wv->ExecuteScript(js.c_str(), nullptr);
    uc::Wipe(js);
    if (!automatic) FocusContent();
}

static void FillEntry(int tab, const std::wstring& entryId) {
    Tab* t = FindTab(tab); vault::Entry* e = g_vault.Unlocked() ? g_vault.Find(entryId) : nullptr;
    if (!t || !e || SiteOfOrigin(e->origin) != SiteOf(HostOf(t->url))) return;
    std::wstring pw = g_vault.Password(*e);
    FillTab(t, e->username, pw, L"", false);
    uc::Wipe(pw);
}
static const wchar_t* kNewFieldsScript = LR"JS((() => {
  if (window.top !== window) return 0;
  const vis = el => { const r = el.getBoundingClientRect(); const cs = getComputedStyle(el);
    return r.width > 2 && r.height > 2 && cs.visibility !== "hidden" && cs.display !== "none" && !el.disabled && !el.readOnly; };
  let pws = Array.from(document.querySelectorAll("input[type=password]")).filter(vis);
  const hinted = pws.filter(i => /new-password/i.test(i.autocomplete || ""));
  const curHint = pws.some(i => /current-password/i.test(i.autocomplete || ""));
  if (hinted.length) pws = hinted;
  else { pws = pws.filter(i => !/current-password/i.test(i.autocomplete || "")); if (__CUR__ && !curHint && pws.length >= 2) pws = pws.slice(1); }
  const lim = pws.map(i => i.maxLength).filter(n => n > 0);
  return lim.length ? Math.min(...lim) : 0;
})())JS";

static void FillNew(int tab, const std::wstring& entryId) {
    Tab* t = FindTab(tab);
    if (!t || !t->wv || !g_vault.Unlocked() || !StartsWith(Lower(t->url), L"https://")) return;
    std::wstring site = SiteOf(HostOf(t->url));
    if (!entryId.empty()) {
        vault::Entry* e = g_vault.Find(entryId);
        if (!e || SiteOfOrigin(e->origin) != site) return;
    }
    std::wstring js = kNewFieldsScript, url = t->url;
    js.replace(js.find(L"__CUR__"), 7, entryId.empty() ? L"false" : L"true");
    t->wv->ExecuteScript(js.c_str(), Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
        [tab, entryId, url, site](HRESULT hr, LPCWSTR result) -> HRESULT {
            Tab* t = FindTab(tab);
            if (!t || t->url != url || !g_vault.Unlocked()) return S_OK;
            vault::Entry* e = entryId.empty() ? nullptr : g_vault.Find(entryId);
            if (!entryId.empty() && !e) return S_OK;
            int max = SUCCEEDED(hr) && result ? _wtoi(result) : 0;
            int len = max >= 8 && max < 24 ? max : 24;
            Rotation* r = nullptr;
            for (auto& x : g_rotations) if (x.site == site && x.entryId == entryId) r = &x;
            std::wstring np = r ? SessionOpen(r->newPw) : L"";
            if (np.empty() || (int)np.size() > len) {
                uc::Wipe(np);
                np = UniquePassword(len);
                if (r) { uc::Wipe(r->newPw); r->newPw = SessionSeal(np); r->at = GetTickCount64(); }
                else g_rotations.push_back({entryId, site, SessionSeal(np), GetTickCount64()});
            } else r->at = GetTickCount64();
            std::wstring cur = e ? g_vault.Password(*e) : L"";
            FillTab(t, e ? e->username : L"", cur, np, false);
            uc::Wipe(cur); uc::Wipe(np);
            Toast(e ? L"Filled your current password and a strong new one. Umbra saves the new one when you submit."
                    : L"Strong unique password filled. Umbra saves it when you submit.");
            if (e) SendVaultEntries();
            return S_OK;
        }).Get());
    uc::Wipe(js);
}

static void ShowKeyBar(int tab, bool automatic) {
    Tab* t = FindTab(tab);
    if (!t || !StartsWith(Lower(t->url), L"https://")) return;
    std::wstring host = HostOf(t->url);
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"keybar")); m.set(L"id", JVal::N(tab));
    m.set(L"site", JVal::S(SiteOf(host)));
    m.set(L"state", JVal::S(VaultState()));
    m.set(L"newpw", JVal::B(t->pwState == L"new"));
    JVal rot = JVal::A();
    if (g_vault.Unlocked())
        for (auto* r : RotationsFor(host))
            if (vault::Entry* e = g_vault.Find(r->entryId)) { JVal a = JVal::O(); a.set(L"id", JVal::S(e->id)); a.set(L"username", JVal::S(e->username.empty() ? L"(no username)" : e->username)); rot.push(a); }
    m.set(L"rotating", rot);
    m.set(L"auto", JVal::B(automatic));
    JVal acc = JVal::A();
    if (g_vault.Unlocked())
        for (auto* e : EntriesForHost(host)) {
            JVal a = JVal::O(); a.set(L"id", JVal::S(e->id)); a.set(L"username", JVal::S(e->username.empty() ? L"(no username)" : e->username));
            a.set(L"bad", JVal::B(LeakCompromised(*e)));
            acc.push(a);
        }
    m.set(L"accounts", acc);
    Send(m);
}

static void StartRotation(const std::wstring& entryId) {
    vault::Entry* e = g_vault.Unlocked() ? g_vault.Find(entryId) : nullptr;
    if (!e) return;
    std::wstring site = SiteOfOrigin(e->origin);
    for (auto& r : g_rotations) if (r.entryId == entryId) uc::Wipe(r.newPw);
    g_rotations.erase(std::remove_if(g_rotations.begin(), g_rotations.end(), [&](Rotation& r) { return r.entryId == entryId; }), g_rotations.end());
    std::wstring np = UniquePassword();
    g_rotations.push_back({entryId, site, SessionSeal(np), GetTickCount64()});
    uc::Wipe(np);
    CreateTab(e->origin + L"/.well-known/change-password", true, -1, false);
    if (IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
    SetForegroundWindow(g_w->hwnd);
    Toast(L"Opening " + site + L"'s change-password page" + (e->username.empty() ? L"" : L" for " + e->username) + L". Use the key button to fill the new password.");
    SendVaultEntries();
}

static bool KeepPromptApplies(const std::wstring& host) {
    if (!g_settings.boolean(L"wipeOnClose") || !g_settings.boolean(L"askOnLogin", true)) return false;
    std::wstring site = SiteOf(host);
    if (site.empty() || site.find(L'.') == std::wstring::npos || IsLocalHost(host)) return false;
    if (HostKept(host) || InList(L"neverAskSites", site)) return false;
    return std::find(g_promptedSites.begin(), g_promptedSites.end(), site) == g_promptedSites.end();
}

static PendingCred* PendingFor(int tab) {
    for (auto& p : g_pending) if (p.tab == tab) return &p;
    return nullptr;
}
static void DropPending(int tab, bool tellUi = true) {
    for (auto it = g_pending.begin(); it != g_pending.end();)
        if (it->tab == tab) { uc::Wipe(it->pw); uc::Wipe(it->newPw); it = g_pending.erase(it); } else ++it;
    if (tellUi) { JVal m = JVal::O(); m.set(L"type", JVal::S(L"clearPrompt")); m.set(L"id", JVal::N(tab)); Send(m); }
}

static void SendSavePrompt(const PendingCred& p, const wchar_t* kind, const std::vector<std::wstring>& reusedOn,
                           const std::vector<vault::Entry*>& choices = {}) {
    std::wstring host = HostOf(p.origin);
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"savePrompt")); m.set(L"id", JVal::N(p.tab));
    m.set(L"site", JVal::S(SiteOf(host))); m.set(L"user", JVal::S(p.user)); m.set(L"kind", JVal::S(kind));
    m.set(L"state", JVal::S(VaultState()));
    Tab* t = FindTab(p.tab);
    bool keep = t && !t->ghost && KeepPromptApplies(host);
    m.set(L"keep", JVal::B(keep));
    if (keep) g_promptedSites.push_back(SiteOf(host));
    JVal r = JVal::A(); for (auto& s : reusedOn) r.push(JVal::S(s));
    m.set(L"reused", r);
    JVal ch = JVal::A();
    for (auto* e : choices) { JVal a = JVal::O(); a.set(L"id", JVal::S(e->id)); a.set(L"username", JVal::S(e->username.empty() ? L"(no username)" : e->username)); ch.push(a); }
    m.set(L"choices", ch);
    Send(m);
}

static void CommitPending(int tab, bool keep, const std::wstring& choice = L"");

static void EvaluatePending(int tab, bool autoSave, bool generated = false) {
    PendingCred* p = PendingFor(tab);
    if (!p) return;
    std::wstring host = HostOf(p->origin), site = SiteOf(host);
    if (!g_vault.Unlocked()) { SendSavePrompt(*p, L"save", {}); return; }
    if (!generated && std::find(g_vault.never.begin(), g_vault.never.end(), site) != g_vault.never.end()) {
        DropPending(tab); OfferKeepLogin(tab, host); return;
    }
    std::wstring pw = SessionOpen(p->newPw.empty() ? p->pw : p->newPw);
    uint8_t fp[16]; g_vault.Fingerprint(pw, fp);
    uc::Wipe(pw);
    auto here = EntriesForHost(host);
    vault::Entry* match = nullptr;
    for (auto* e : here) if (!p->user.empty() && Lower(e->username) == Lower(p->user)) { match = e; break; }
    if (!match && !p->newPw.empty()) {
        std::wstring cur = SessionOpen(p->pw); uint8_t cfp[16]; g_vault.Fingerprint(cur, cfp); uc::Wipe(cur);
        for (auto* e : here) if (uc::Equal16(e->fp, cfp)) { match = e; break; }
    }
    if (!match && p->user.empty() && here.size() == 1) match = here[0];
    if (!match && p->user.empty() && here.size() > 1) {
        for (auto* e : here) if (uc::Equal16(e->fp, fp)) { DropPending(tab); OfferKeepLogin(tab, host); return; }
        if (!autoSave || generated) { SendSavePrompt(*p, L"choose", {}, here); return; }
    }
    if (match && uc::Equal16(match->fp, fp)) {
        DropPending(tab); OfferKeepLogin(tab, host); return;
    }
    if (match && p->user.empty()) p->user = match->username;
    std::vector<std::wstring> reused;
    for (auto* o : g_vault.UsersOf(fp, match ? match->id : L"")) {
        std::wstring s = SiteOfOrigin(o->origin);
        if (std::find(reused.begin(), reused.end(), s) == reused.end()) reused.push_back(s);
    }
    p->entryId = match ? match->id : L"";
    if (autoSave) CommitPending(tab, false);
    else SendSavePrompt(*p, match ? L"update" : L"save", reused);
}

static void CommitPending(int tab, bool keep, const std::wstring& choice) {
    PendingCred* p = PendingFor(tab);
    if (!p) return;
    std::wstring host = HostOf(p->origin), site = SiteOf(host);
    if (!choice.empty() && g_vault.Unlocked()) {
        if (choice == L"new") p->entryId.clear();
        else if (vault::Entry* e = g_vault.Find(choice); e && SiteOfOrigin(e->origin) == site) { p->entryId = e->id; p->user = e->username; }
    }
    if (keep) { KeepSignIn(tab, site); SaveSettings(); SendSettingsState(); }
    if (!g_vault.Unlocked()) {
        p->saveOnUnlock = true;
        if (g_vaultExists) g_vaultReturnAfterUnlock = true;
        JVal m = JVal::O(); m.set(L"type", JVal::S(L"clearPrompt")); m.set(L"id", JVal::N(tab)); Send(m);
        OpenVaultWindow();
        return;
    }
    std::wstring pw = SessionOpen(p->newPw.empty() ? p->pw : p->newPw);
    if (pw.empty()) { DropPending(tab); return; }
    vault::Entry* e = p->entryId.empty() ? nullptr : g_vault.Find(p->entryId);
    if (e) g_vault.SetPassword(*e, pw);
    else g_vault.Add(OriginOf(p->origin), p->user, pw);
    uc::Wipe(pw);
    bool ok = SaveVault();
    DropPending(tab);
    Toast(ok ? L"Password saved for " + site : L"Couldn't write the vault file");
    SendVaultEntries(); BroadcastVaultState();
}

static bool FinishGenerated(int tab, const std::wstring& url, const std::wstring& user, const std::wstring& pw, const std::wstring& newPw) {
    if (!g_vault.Unlocked()) return false;
    std::wstring site = SiteOf(HostOf(url));
    for (auto it = g_rotations.begin(); it != g_rotations.end(); ++it) {
        if (it->site != site) continue;
        std::wstring expected = SessionOpen(it->newPw);
        bool asNew = !newPw.empty() && expected == newPw, asOnly = newPw.empty() && expected == pw;
        uc::Wipe(expected);
        if (!asNew && !asOnly) continue;
        std::wstring entryId = it->entryId;
        uc::Wipe(it->newPw); g_rotations.erase(it);
        if (vault::Entry* e = entryId.empty() ? nullptr : g_vault.Find(entryId)) {
            g_vault.SetPassword(*e, asNew ? newPw : pw);
            bool ok = SaveVault();
            Toast(ok ? L"New password saved for " + site + L". The old one is kept in its history." : L"Couldn't write the vault file");
            SendVaultEntries(); BroadcastVaultState();
            return true;
        }
        DropPending(tab, false);
        PendingCred p;
        p.tab = tab; p.origin = OriginOf(url); p.user = user;
        p.pw = SessionSeal(pw);
        if (asNew) p.newPw = SessionSeal(newPw);
        p.at = GetTickCount64();
        g_pending.push_back(std::move(p));
        EvaluatePending(tab, true, true);
        return true;
    }
    return false;
}

static void OnCapture(int tab, const std::wstring& url, const std::wstring& user, const std::wstring& pw, const std::wstring& newPw) {
    std::wstring host = HostOf(url);
    if (pw.empty() && newPw.empty()) return;
    if (FinishGenerated(tab, url, user, pw, newPw)) return;
    if (!g_settings.boolean(L"offerSave", true)) { OfferKeepLogin(tab, host); return; }
    DropPending(tab, false);
    PendingCred p;
    p.tab = tab; p.origin = OriginOf(url); p.user = user;
    p.pw = SessionSeal(pw);
    if (!newPw.empty()) p.newPw = SessionSeal(newPw);
    p.at = GetTickCount64();
    g_pending.push_back(std::move(p));
    std::wstring site = SiteOf(host);
    if (!g_vault.Unlocked() && std::find(g_neverWhileLocked.begin(), g_neverWhileLocked.end(), site) != g_neverWhileLocked.end()) {
        DropPending(tab, false); OfferKeepLogin(tab, host); return;
    }
    EvaluatePending(tab, false);
}

static void DismissPending(int tab, bool never, bool keep) {
    PendingCred* p = PendingFor(tab);
    if (!p) return;
    std::wstring site = SiteOf(HostOf(p->origin));
    if (keep) { KeepSignIn(tab, site); SaveSettings(); SendSettingsState(); }
    if (never) {
        if (g_vault.Unlocked()) { g_vault.never.push_back(site); SaveVault(); }
        else g_neverWhileLocked.push_back(site);
    }
    DropPending(tab);
}

static void AutoFill(Tab* t);
static void AfterUnlock() {
    LeakAfterUnlock();
    if (!g_neverWhileLocked.empty()) {
        for (auto& s : g_neverWhileLocked)
            if (std::find(g_vault.never.begin(), g_vault.never.end(), s) == g_vault.never.end()) g_vault.never.push_back(s);
        g_neverWhileLocked.clear();
        SaveVault();
    }
    std::vector<std::pair<int, bool>> todo;
    for (auto& p : g_pending) todo.emplace_back(p.tab, p.saveOnUnlock);
    for (auto& [tab, autoSave] : todo) EvaluatePending(tab, autoSave);
    if (g_vaultReturnAfterUnlock) { g_vaultReturnAfterUnlock = false; HideVault(); }
    if (Tab* t = Active()) if (t->pwState != L"none") {
        t->autoFilled.clear();
        AutoFill(t);
        if (t->autoFilled.empty() || EntriesForHost(HostOf(t->url)).size() != 1) ShowKeyBar(t->id, true);
    }
}

static void AutoFill(Tab* t) {
    if (!t || !g_vault.Unlocked() || !g_settings.boolean(L"fillLogins", true)) return;
    if (!StartsWith(Lower(t->url), L"https://")) return;
    std::wstring key = t->url + L"|" + t->pwState;
    if (t->autoFilled == key) return;
    auto entries = EntriesForHost(HostOf(t->url));
    if (entries.empty()) return;
    t->autoFilled = key;
    if (entries.size() > 1) { ShowKeyBar(t->id, true); return; }
    vault::Entry* e = entries[0];
    std::wstring pw = t->pwState == L"login" ? g_vault.Password(*e) : L"";
    if (t->pwState == L"ident" && e->username.empty()) return;
    FillTab(t, e->username, pw, L"", true);
    uc::Wipe(pw);
    if (LeakCompromised(*e)) ShowKeyBar(t->id, true);
}

static void OnPageMessage(int id, const std::wstring& url, const JVal& m) {
    Tab* t = FindTab(id);
    if (!t) return;
    std::wstring kind = m.str(L"umbra"), host = HostOf(url);
    if (KidMode()) { if (kind == L"kid") KidPageReport(id, url, m); return; }
    if (kind == L"fields") {
        std::wstring st = m.str(L"state");
        if (st != L"none" && st != L"login" && st != L"new" && st != L"ident") return;
        bool changed = t->pwState != st;
        t->pwState = st;
        if (changed) SendTab(*t);
        if (changed && st == L"new" && (!RotationsFor(host).empty() ||
            (!t->ghost && g_vault.Unlocked() && g_settings.boolean(L"suggestPasswords", true)))) ShowKeyBar(id, true);
        if ((st == L"login" || st == L"ident") && !t->ghost) AutoFill(t);
    } else if (kind == L"ident") {
        std::wstring u = m.str(L"user");
        if (!u.empty() && u.size() < 256) { t->identUser = u; t->identSite = SiteOf(host); }
    } else if (kind == L"login") {
        std::wstring user = m.str(L"user"), pw = m.str(L"pw"), np = m.str(L"newPw");
        if (user.size() > 256 || pw.size() > 1024 || np.size() > 1024) { uc::Wipe(pw); uc::Wipe(np); return; }
        if (user.empty() && t->identSite == SiteOf(host)) user = t->identUser;
        if (t->ghost) FinishGenerated(id, url, user, pw, np);
        else OnCapture(id, url, user, pw, np);
        uc::Wipe(pw); uc::Wipe(np);
    }
}

static void VaultTick() {
    if (g_vault.Unlocked()) {
        int mins = (int)g_settings.num(L"vaultLockMinutes", 10);
        LASTINPUTINFO li{sizeof li}; GetLastInputInfo(&li);
        if (mins > 0 && GetTickCount() - li.dwTime > (DWORD)mins * 60000u) LockVault();
    }
    ULONGLONG now = GetTickCount64();
    std::vector<int> stale;
    for (auto& p : g_pending) if (now - p.at > 10 * 60000) stale.push_back(p.tab);
    for (int t : stale) DropPending(t);
    for (auto it = g_rotations.begin(); it != g_rotations.end();)
        if (now - it->at > 60 * 60000) { uc::Wipe(it->newPw); it = g_rotations.erase(it); } else ++it;
}

static void OnVaultMessage(JVal& m) {
    std::wstring type = m.str(L"type");
    std::wstring id = m.str(L"id");
    if (type == L"ready") {
        g_vaultReady = true;
        BroadcastVaultState(); SendVaultEntries(); SendKeyStatus();
        if (!g_pendingCode.empty()) {
            std::wstring code = SessionOpen(g_pendingCode);
            JVal r = JVal::O(); r.set(L"type", JVal::S(L"recovery")); r.set(L"code", JVal::S(code));
            r.set(L"keyPath", JVal::S(g_pendingCodeKeyPath)); r.set(L"changed", JVal::B(g_pendingCodeChanged));
            SendVault(r);
            uc::Wipe(code); WipeJ(r);
        }
        if (!g_pendingVaultError.empty()) { VaultMsg(L"error", g_pendingVaultError); g_pendingVaultError.clear(); }
        DeliverVaultView();
    } else if (type == L"codeDone") {
        uc::Wipe(g_pendingCode); g_pendingCodeKeyPath.clear();
        RecycleVaultView();
    } else if (type == L"create") VaultCreate(m.str(L"level", L"keyfile"), m.str(L"password"));
    else if (type == L"unlock") VaultUnlock(m.str(L"password"), L"");
    else if (type == L"unlockBrowse") {
        std::wstring path = PickKeyFile(false, L"Find your Umbra key file");
        if (!path.empty()) VaultUnlock(m.str(L"password"), path);
    } else if (type == L"keyStatus") SendKeyStatus();
    else if (type == L"pickKey") {
        if (!g_vaultExists || g_vault.Unlocked()) return;
        std::wstring path = PickKeyFile(false, L"Choose your Umbra key file");
        if (path.empty()) return;
        uint8_t secret[32];
        if (!ReadKeyFile(path, secret)) { VaultMsg(L"error", L"That file isn't an Umbra key file."); return; }
        uint8_t check[16]; vault::KeyCheck(secret, check);
        uc::Wipe(secret, sizeof secret);
        if (g_vault.hdr.keyCheck.size() != 16 || !uc::Equal16(check, g_vault.hdr.keyCheck.data())) {
            VaultMsg(L"error", L"That key file belongs to a different vault."); return;
        }
        g_chosenKey = path;
        SendKeyStatus();
    } else if (type == L"recover") VaultRecover(m.str(L"password"), m.str(L"code"));
    else if (type == L"lock") LockVault();
    else if (type == L"close") HideVault();
    else if (type == L"backupKey") VaultBackupKey();
    else if (type == L"changeMaster") VaultChangeMaster(m.str(L"current"), m.str(L"next"));
    else if (type == L"setLevel") VaultSetLevel(m.str(L"level"), m.str(L"current"), m.str(L"next"));
    else if (type == L"passphrase") {
        int words = (int)m.num(L"words", 10);
        std::wstring s = vault::Passphrase(words);
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"passphrase")); r.set(L"value", JVal::S(s));
        r.set(L"target", JVal::S(m.str(L"target")));
        r.set(L"bits", JVal::N(std::floor(std::clamp(words, 6, 20) * std::log2((double)vault::kWordCount))));
        SendVault(r);
        uc::Wipe(s); WipeJ(r);
    }
    else if (!g_vault.Unlocked()) return;
    else if (type == L"importCsv") VaultImportCsv();
    else if (type.rfind(L"leak", 0) == 0) LeakMessage(type, m);
    else if (type == L"copy") {
        vault::Entry* e = g_vault.Find(id); if (!e) return;
        std::wstring what = m.str(L"what");
        if (what == L"username") CopySecret(e->username);
        else {
            std::wstring s;
            if (what == L"old") {
                size_t i = (size_t)m.num(L"index", -1);
                if (i < e->history.size()) g_vault.OpenText(e->history[i].pw, L"old|" + e->id, s);
            } else s = g_vault.Password(*e);
            if (!s.empty()) { CopySecret(s); VaultMsg(L"toast", L"Copied. The clipboard clears in 30 seconds."); }
            uc::Wipe(s);
        }
    } else if (type == L"reveal") {
        vault::Entry* e = g_vault.Find(id); if (!e) return;
        std::wstring s = g_vault.Password(*e);
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"revealed")); r.set(L"id", JVal::S(id)); r.set(L"value", JVal::S(s));
        SendVault(r);
        uc::Wipe(s); WipeJ(r);
    } else if (type == L"generate") {
        std::wstring s = UniquePassword(std::max(12, (int)m.num(L"length", 24)), m.boolean(L"symbols", true));
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"generated")); r.set(L"value", JVal::S(s));
        SendVault(r);
        uc::Wipe(s); WipeJ(r);
    } else if (type == L"save") {
        std::wstring site = Trim(m.str(L"origin")), user = Trim(m.str(L"username")), pw = m.str(L"password");
        if (site.find(L"://") == std::wstring::npos) site = L"https://" + site;
        std::wstring host = HostOf(site);
        if (host.empty() || host.find(L'.') == std::wstring::npos || host.find_first_of(L" \t<>\"'") != std::wstring::npos || host.size() > 253) {
            VaultMsg(L"error", L"Enter the site's address, like example.com."); return;
        }
        std::wstring origin = L"https://" + host;
        vault::Entry* e = id.empty() ? nullptr : g_vault.Find(id);
        if (!e && pw.empty()) { VaultMsg(L"error", L"Enter a password, or generate one."); return; }
        if (e) {
            e->origin = origin; e->username = user; e->notes = m.str(L"notes");
            if (!pw.empty()) {
                std::wstring cur = g_vault.Password(*e);
                if (cur != pw) g_vault.SetPassword(*e, pw);
                uc::Wipe(cur);
            }
        } else {
            e = &g_vault.Add(origin, user, pw);
            e->notes = m.str(L"notes");
        }
        bool ok = SaveVault();
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"saved")); r.set(L"id", JVal::S(e->id)); r.set(L"ok", JVal::B(ok));
        SendVault(r);
        SendVaultEntries(); BroadcastVaultState();
    } else if (type == L"copyValue") {
        std::wstring v = m.str(L"value");
        if (!v.empty() && v.size() <= 128) { CopySecret(v); VaultMsg(L"toast", L"Copied. The clipboard clears in 30 seconds."); }
        uc::Wipe(v);
    } else if (type == L"delete") {
        if (g_vault.Remove(id)) { SaveVault(); SendVaultEntries(); BroadcastVaultState(); }
    } else if (type == L"rotate") StartRotation(id);
    else if (type == L"open") {
        if (vault::Entry* e = g_vault.Find(id)) {
            CreateTab(e->origin, true, -1, false);
            if (IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
            SetForegroundWindow(g_w->hwnd);
        }
    } else if (type == L"unnever") {
        std::wstring s = m.str(L"site");
        g_vault.never.erase(std::remove(g_vault.never.begin(), g_vault.never.end(), s), g_vault.never.end());
        SaveVault(); SendVaultEntries();
    }
}

static LRESULT CALLBACK VaultProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE:
        if (g_vaultCtrl) { RECT rc; GetClientRect(h, &rc); g_vaultCtrl->put_Bounds(rc); }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        HBRUSH b = CreateSolidBrush(RGB(17, 17, 22)); FillRect(dc, &ps.rcPaint, b); DeleteObject(b);
        EndPaint(h, &ps); return 0;
    }
    case WM_DESTROY:
        if (g_vaultCtrl) g_vaultCtrl->Close();
        g_vaultCtrl.Reset(); g_vaultWv.Reset();
        g_vaultReady = false; g_vaultWnd = nullptr; g_vaultShown = false;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void CreateVaultView(HWND wnd);

static void ShowVaultPanel(bool show) {
    if (!g_env || !g_w->hwnd) return;
    if (show && g_vaultWnd && g_vaultWin != g_w) {
        if (Alive(g_vaultWin) && g_vaultShown) { InWin in(g_vaultWin); ShowVaultPanel(false); }
        SetParent(g_vaultWnd, g_w->hwnd);
        if (g_vaultCtrl) g_vaultCtrl->NotifyParentWindowPositionChanged();
    }
    if (show) g_vaultWin = g_w;
    if (show && !g_vaultWnd) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{sizeof(wc)};
            wc.lpfnWndProc = VaultProc; wc.hInstance = g_inst; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kVaultClass;
            RegisterClassExW(&wc);
            registered = true;
        }
        g_vaultWnd = CreateWindowExW(0, kVaultClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, g_w->hwnd, nullptr, g_inst, nullptr);
        if (!g_vaultWnd) return;
        CreateVaultView(g_vaultWnd);
    }
    if (show == g_vaultShown) { if (show) FocusContent(); return; }
    g_vaultShown = show;
    ApplyVaultCapture();
    Layout();
    if (g_vaultCtrl) g_vaultCtrl->put_IsVisible(show);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"vaultPanel")); m.set(L"open", JVal::B(show)); Send(m);
    if (show) {
        if (IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
        SetForegroundWindow(g_w->hwnd);
    } else RecycleVaultView();
    FocusContent();
}
static void OpenVaultWindow() { ShowVaultPanel(true); }
static void ApplyVaultCapture() {
    for (auto& w : g_wins) {
        bool hide = g_vaultShown && w.get() == g_vaultWin && g_settings.boolean(L"vaultHideCapture", false);
        if (w->hwnd) SetWindowDisplayAffinity(w->hwnd, hide ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    }
}
static void HideVault() { if (g_vaultShown && g_vaultWin == g_w) ShowVaultPanel(false); }

static void RecycleVaultView() {
    if (!g_vaultWnd || !g_vaultCtrl) return;
    g_vaultCtrl->Close();
    g_vaultCtrl.Reset(); g_vaultWv.Reset(); g_vaultReady = false;
    CreateVaultView(g_vaultWnd);
}

static void CreateVaultView(HWND wnd) {
    g_env->CreateCoreWebView2Controller(wnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [wnd](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
            if (FAILED(hr) || !c || wnd != g_vaultWnd) { if (c) c->Close(); return S_OK; }
            g_vaultCtrl = c;
            c->get_CoreWebView2(&g_vaultWv);
            ComPtr<ICoreWebView2Controller2> c2;
            if (SUCCEEDED(g_vaultCtrl.As(&c2))) c2->put_DefaultBackgroundColor({255, 17, 17, 22});
            c->put_IsVisible(g_vaultShown);
            EventRegistrationToken accTok;
            c->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                [](ICoreWebView2Controller* cc, ICoreWebView2AcceleratorKeyPressedEventArgs* a) {
                    InWin in(Alive(g_vaultWin) ? g_vaultWin : nullptr);
                    return OnAccelerator(cc, a, true);
                }).Get(), &accTok);
            ComPtr<ICoreWebView2Settings> st; g_vaultWv->get_Settings(&st);
            { ComPtr<ICoreWebView2Settings8> s8; if (SUCCEEDED(st.As(&s8))) s8->put_IsReputationCheckingRequired(FALSE); }
            st->put_AreDevToolsEnabled(!g_uiDir.empty());
            st->put_IsStatusBarEnabled(FALSE);
            st->put_IsZoomControlEnabled(FALSE);
            st->put_AreHostObjectsAllowed(FALSE);
            st->put_IsBuiltInErrorPageEnabled(FALSE);
            ComPtr<ICoreWebView2Settings3> s3; if (SUCCEEDED(st.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
            ComPtr<ICoreWebView2Settings4> s4; if (SUCCEEDED(st.As(&s4))) { s4->put_IsGeneralAutofillEnabled(FALSE); s4->put_IsPasswordAutosaveEnabled(FALSE); }
            ComPtr<ICoreWebView2Settings5> s5; if (SUCCEEDED(st.As(&s5))) s5->put_IsPinchZoomEnabled(FALSE);
            ComPtr<ICoreWebView2Settings6> s6; if (SUCCEEDED(st.As(&s6))) s6->put_IsSwipeNavigationEnabled(FALSE);
            EventRegistrationToken tok;
            g_vaultWv->AddWebResourceRequestedFilter(L"https://umbra-vault.invalid/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
            g_vaultWv->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) { return ServeUi(a, 2); }).Get(), &tok);
            g_vaultWv->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
                    LPWSTR v; a->get_Uri(&v);
                    if (Take(v) != kVaultUrl) a->put_Cancel(TRUE);
                    return S_OK;
                }).Get(), &tok);
            g_vaultWv->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) { a->put_Handled(TRUE); return S_OK; }).Get(), &tok);
            g_vaultWv->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
                    LPWSTR src; a->get_Source(&src);
                    if (Take(src) != kVaultUrl) return S_OK;
                    LPWSTR json; if (FAILED(a->get_WebMessageAsJson(&json))) return S_OK;
                    std::wstring raw = TakeSecret(json);
                    auto m = std::make_shared<JVal>();
                    bool ok = raw.size() < 65536 && JParse(raw, *m) && m->t == JVal::Obj;
                    uc::Wipe(raw);
                    InWin in(Alive(g_vaultWin) ? g_vaultWin : nullptr);
                    if (ok) RunLater([m] { OnVaultMessage(*m); WipeJ(*m); });
                    return S_OK;
                }).Get(), &tok);
            ComPtr<ICoreWebView2_11> w11;
            if (SUCCEEDED(g_vaultWv.As(&w11)))
                w11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
                    [](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) {
                        ComPtr<ICoreWebView2ContextMenuTarget> target; BOOL editable = FALSE;
                        if (SUCCEEDED(a->get_ContextMenuTarget(&target))) target->get_IsEditable(&editable);
                        if (!editable && g_uiDir.empty()) a->put_Handled(TRUE);
                        return S_OK;
                    }).Get(), &tok);
            RECT rc; GetClientRect(wnd, &rc);
            c->put_Bounds(rc);
            g_vaultWv->Navigate(kVaultUrl);
            if (g_vaultShown) c->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return S_OK;
        }).Get());
}
