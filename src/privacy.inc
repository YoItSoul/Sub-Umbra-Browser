
struct HistEntry { double t = 0, end = 0; std::wstring url, title; bool ghost = false; int tab = 0;  };
static std::vector<HistEntry> g_hist;
static bool g_histLoaded = false, g_histDirty = false;
static ULONGLONG g_histUntil = 0;
static int g_histFails = 0;
static double g_ghostStart = 0;
static const size_t kHistMax = 5000, kGhostMax = 2000;

static std::wstring HistPath() { return g_dataDir + L"\\history.json"; }
static void HistLoad() {
    if (g_histLoaded) return;
    g_histLoaded = true;
    JVal v; std::string raw;
    if (!ReadAll(HistPath(), raw) || !JParse(FromUtf8(raw), v) || v.t != JVal::Arr) return;
    for (auto& e : v.a) {
        if (e.t != JVal::Obj) continue;
        HistEntry h; h.t = e.num(L"t"); h.end = e.num(L"e"); h.url = e.str(L"u"); h.title = e.str(L"ti"); h.ghost = e.boolean(L"g");
        if (h.t > 0 && (h.ghost || !h.url.empty())) g_hist.push_back(std::move(h));
    }
}
static void HistSave() {
    JVal a = JVal::A();
    for (auto& h : g_hist) {
        JVal o = JVal::O(); o.set(L"t", JVal::N(h.t));
        if (h.ghost) { o.set(L"g", JVal::B(true)); o.set(L"e", JVal::N(h.end)); }
        else { o.set(L"u", JVal::S(h.url)); if (!h.title.empty()) o.set(L"ti", JVal::S(h.title)); }
        a.push(std::move(o));
    }
    WriteAll(HistPath(), ToUtf8(a.dump()));
    g_histDirty = false;
}
static void HistFlush() { if (g_histDirty) HistSave(); }
static void HistPrune() {
    size_t pages = 0, ghosts = 0;
    for (auto& h : g_hist) (h.ghost ? ghosts : pages)++;
    for (auto it = g_hist.begin(); it != g_hist.end() && (pages > kHistMax || ghosts > kGhostMax);) {
        if (it->ghost && ghosts > kGhostMax && it->t != g_ghostStart) { it = g_hist.erase(it); --ghosts; }
        else if (!it->ghost && pages > kHistMax) { it = g_hist.erase(it); --pages; }
        else ++it;
    }
}
static void HistDropPages(bool keepKept = false) {
    HistLoad();
    size_t before = g_hist.size();
    std::erase_if(g_hist, [keepKept](const HistEntry& h) { return !h.ghost && !(keepKept && HostKept(HostOf(h.url))); });
    if (g_hist.size() != before) HistSave();
}

static bool HistLocked() { return g_settings.boolean(L"histLock") && !g_settings.str(L"histHash").empty(); }
static bool HistUnlocked() { return GetTickCount64() < g_histUntil; }
static bool HistCanEdit() { return !HistLocked() || HistUnlocked(); }
static int HistLockWait() {
    double until = g_settings.num(L"histLockUntil", 0), now = (double)time(nullptr);
    return until > now ? (int)(until - now) + 1 : 0;
}
static bool HistCheckCode(const std::wstring& pass) {
    if (HistLockWait()) return false;
    uc::Bytes salt;
    std::string stored = ToUtf8(g_settings.str(L"histHash"));
    if (!uc::UnB64(ToUtf8(g_settings.str(L"histSalt")), salt) || stored.empty()) return false;
    std::string h = KidHash(pass, salt);
    bool ok = !h.empty() && h.size() == stored.size();
    if (ok) { uint8_t d = 0; for (size_t i = 0; i < h.size(); ++i) d |= (uint8_t)(h[i] ^ stored[i]); ok = d == 0; }
    if (ok) {
        g_histFails = 0;
        if (g_settings.num(L"histLockouts", 0) != 0) { g_settings.set(L"histLockouts", JVal::N(0)); SaveSettings(); }
    } else if (++g_histFails >= 5) {
        g_histFails = 0;
        int n = (int)g_settings.num(L"histLockouts", 0);
        g_settings.set(L"histLockouts", JVal::N(n + 1));
        g_settings.set(L"histLockUntil", JVal::N((double)time(nullptr) + 60.0 * (1 << std::min(n, 10))));
        SaveSettings();
    }
    return ok;
}
static bool HistSetCode(const std::wstring& pass) {
    uc::Bytes salt = uc::Random(16);
    std::string h = KidHash(pass, salt);
    if (h.empty()) return false;
    g_settings.set(L"histSalt", JVal::S(FromUtf8(uc::B64(salt))));
    g_settings.set(L"histHash", JVal::S(FromUtf8(h)));
    g_settings.set(L"histLockouts", JVal::N(0)); g_settings.set(L"histLockUntil", JVal::N(0));
    g_settings.set(L"histLock", JVal::B(true));
    SaveSettings();
    return true;
}

static void HistAdd(const Tab* t) {
    if (!t || t->ghost || KidMode()) return;
    std::wstring l = Lower(t->url);
    if ((!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) || StartsWith(t->url, kOrigin)) return;
    HistLoad();
    double now = (double)time(nullptr);
    if (!g_hist.empty() && !g_hist.back().ghost) {
        HistEntry& last = g_hist.back();
        if (last.url == t->url) { last.t = std::max(last.t, now); g_histDirty = true; return; }
        if (last.tab == t->id && now - last.t <= 3) {
            last.url = t->url; last.title.clear(); last.t = now; g_histDirty = true; return;
        }
    }
    HistEntry e; e.t = now; e.url = t->url; e.tab = t->id;
    g_hist.push_back(std::move(e));
    HistPrune();
    g_histDirty = true;
}
static void HistTitle(const Tab* t) {
    if (!t || t->ghost || KidMode() || t->title.empty() || !g_histLoaded) return;
    int n = 0;
    for (auto it = g_hist.rbegin(); it != g_hist.rend() && n < 50; ++it, ++n)
        if (!it->ghost && it->url == t->url) { if (it->title != t->title) { it->title = t->title.substr(0, 300); g_histDirty = true; } return; }
}

struct SuggestCand { std::wstring url, title, key, keyLower, titleLower; double score = 0; bool bookmark = false; };
static std::vector<SuggestCand> g_sugPages;

static std::wstring SuggestKey(const std::wstring& url) {
    std::wstring k = url;
    size_t p = k.find(L"://");
    if (p != std::wstring::npos) k.erase(0, p + 3);
    if (StartsWith(Lower(k), L"www.")) k.erase(0, 4);
    if (!k.empty() && k.back() == L'/') k.pop_back();
    return k;
}

static void SuggestBookmarks(const JVal& list, std::unordered_map<std::wstring, SuggestCand>& out) {
    if (list.t != JVal::Arr) return;
    for (auto& n : list.a) {
        if (n.str(L"type") == L"folder") { if (auto c = n.get(L"children")) SuggestBookmarks(*c, out); continue; }
        std::wstring url = n.str(L"url");
        if (url.empty()) continue;
        std::wstring k = Lower(SuggestKey(url));
        SuggestCand& c = out[k];
        if (c.url.empty()) { c.url = url; c.key = SuggestKey(url); }
        if (c.title.empty()) c.title = n.str(L"name");
        c.score += 60; c.bookmark = true;
    }
}

static int SuggestMatch(const std::wstring& q, const std::vector<std::wstring>& words, const SuggestCand& c) {
    const std::wstring &k = c.keyLower, &t = c.titleLower;
    if (StartsWith(k, q)) return 4;
    auto wordStart = [](const std::wstring& s, const std::wstring& w) {
        for (size_t p = s.find(w); p != std::wstring::npos; p = s.find(w, p + 1))
            if (p == 0 || !iswalnum(s[p - 1])) return true;
        return false;
    };
    if (q.find(L' ') == std::wstring::npos && wordStart(k, q)) return 2;
    for (auto& w : words) if (!wordStart(t, w) && !wordStart(k, w)) return 0;
    return words.empty() ? 0 : 1;
}

static void SuggestBuild() {
    std::unordered_map<std::wstring, SuggestCand> all;
    HistLoad();
    const double now = (double)time(nullptr);
    for (auto& h : g_hist) {
        if (h.ghost || h.url.empty()) continue;
        std::wstring k = Lower(SuggestKey(h.url));
        SuggestCand& c = all[k];
        if (c.url.empty()) { c.url = h.url; c.key = SuggestKey(h.url); }
        if (!h.title.empty()) c.title = h.title;
        c.score += 10 + 90 / (1 + std::max(0.0, now - h.t) / (3 * 86400.0));
    }
    SuggestBookmarks(g_bookmarks, all);
    for (auto& site : KeepSites()) {
        SuggestCand& c = all[site];
        if (c.url.empty()) { c.url = L"https://" + site + L"/"; c.key = site; c.title = site; }
        c.score += 20;
    }
    g_sugPages.clear();
    g_sugPages.reserve(all.size());
    for (auto& [k, c] : all) { c.keyLower = k; c.titleLower = Lower(c.title); g_sugPages.push_back(std::move(c)); }
}

static void SendSuggestions(const std::wstring& typed, double seq, bool fresh) {
    JVal m = JVal::O(), items = JVal::A();
    m.set(L"type", JVal::S(L"suggest")); m.set(L"seq", JVal::N(seq)); m.set(L"text", JVal::S(typed));
    std::wstring q = Lower(Trim(typed));
    if (q.empty() || q.size() > 200 || KidMode() || !g_settings.boolean(L"addressSuggest", true)) { m.set(L"items", items); Send(m); return; }
    if (fresh || g_sugPages.empty()) SuggestBuild();

    std::vector<std::wstring> words;
    for (size_t i = 0; i < q.size();) {
        size_t j = q.find(L' ', i);
        if (j == std::wstring::npos) j = q.size();
        if (j > i) words.push_back(q.substr(i, j - i));
        i = j + 1;
    }
    const bool inlineOk = q.find(L' ') == std::wstring::npos;
    std::unordered_map<std::wstring, std::pair<double, const SuggestCand*>> sites;
    std::vector<std::pair<double, const SuggestCand*>> ranked;
    for (auto& c : g_sugPages) {
        int f = SuggestMatch(q, words, c);
        if (!f) continue;
        ranked.push_back({c.score * f, &c});
        if (f == 4 && inlineOk) {
            std::wstring done = q.find(L'/') == std::wstring::npos ? c.key.substr(0, c.key.find(L'/')) : c.key;
            auto& s = sites[Lower(done)];
            s.first += c.score;
            if (!s.second || c.key.size() < s.second->key.size()) s.second = &c;
        }
    }
    std::wstring inlineUrl;
    if (!sites.empty()) {
        auto best = std::max_element(sites.begin(), sites.end(), [](auto& a, auto& b) { return a.second.first < b.second.first; });
        const SuggestCand* c = best->second.second;
        std::wstring done = q.find(L'/') == std::wstring::npos ? c->key.substr(0, c->key.find(L'/')) : c->key;
        inlineUrl = c->url;
        if (done.size() < c->key.size()) {
            size_t p = c->url.find(L"://");
            size_t e = c->url.find_first_of(L"/?#", p == std::wstring::npos ? 0 : p + 3);
            inlineUrl = c->url.substr(0, e) + L"/";
        }
        JVal in = JVal::O(); in.set(L"text", JVal::S(done)); in.set(L"url", JVal::S(inlineUrl));
        m.set(L"inline", in);
        JVal it = JVal::O(); it.set(L"url", JVal::S(inlineUrl));
        const std::wstring frontKey = Lower(SuggestKey(inlineUrl));
        auto front = std::find_if(g_sugPages.begin(), g_sugPages.end(), [&](const SuggestCand& p) { return p.keyLower == frontKey; });
        it.set(L"title", JVal::S(front != g_sugPages.end() ? front->title : c->title));
        if (front != g_sugPages.end() && front->bookmark) it.set(L"bookmark", JVal::B(true));
        items.push(std::move(it));
    }
    std::sort(ranked.begin(), ranked.end(), [](auto& a, auto& b) { return a.first > b.first; });
    const std::wstring inlineKey = Lower(SuggestKey(inlineUrl));
    for (auto& [score, c] : ranked) {
        if (items.a.size() >= 6) break;
        if (!inlineUrl.empty() && c->keyLower == inlineKey) continue;
        JVal it = JVal::O(); it.set(L"url", JVal::S(c->url)); it.set(L"title", JVal::S(c->title));
        if (c->bookmark) it.set(L"bookmark", JVal::B(true));
        items.push(std::move(it));
    }
    m.set(L"items", items);
    Send(m);
}

static void GhostTorBegin(); static void GhostTorEnd();
static void GhostOpened() {
    if (g_ghostStart > 0) return;
    HistLoad();
    HistEntry e; e.ghost = true; e.t = e.end = (double)time(nullptr);
    if (!g_hist.empty() && g_hist.back().t >= e.t) e.t = e.end = g_hist.back().t + 1;
    g_ghostStart = e.t;
    g_hist.push_back(std::move(e));
    HistPrune();
    HistSave();
    GhostTorBegin();
}
static HistEntry* GhostRecord() {
    if (g_ghostStart <= 0) return nullptr;
    for (auto it = g_hist.rbegin(); it != g_hist.rend(); ++it) if (it->ghost && it->t == g_ghostStart) return &*it;
    return nullptr;
}
static void GhostTick() {
    if (HistEntry* e = GhostRecord()) { e->end = std::max(e->end, (double)time(nullptr)); g_histDirty = true; }
    HistFlush();
}
static void GhostTorBegin(); static void GhostTorEnd();
static void GhostClosed() {
    if (HistEntry* e = GhostRecord()) e->end = std::max(e->end, (double)time(nullptr));
    g_ghostStart = 0;
    HistSave();
    GhostTorEnd();
}
static int GhostTabs() { int n = 0; for (auto& t : g_tabs) if (t->ghost) ++n; return n; }
static HANDLE g_torProc = nullptr, g_torJob = nullptr;
static int g_torPort = 0, g_torProgress = 0;
static std::wstring g_torState = L"off";
static std::atomic<int> g_torGen{0};
static bool g_ghostTor = false;
static bool g_ghostEnvCreating = false;

static std::wstring ExeDir() {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring d = exe; return d.substr(0, d.find_last_of(L'\\'));
}
static const wchar_t* kTorBundle = L"/torbrowser/16.0.4/tor-expert-bundle-windows-x86_64-16.0.4.tar.gz";
static const char* kTorBlake2b = "d1b1d4545f2cf754ee46e4ae7f2eb699d2b88bd4d1652d1f78f142460569a3b5"
                                 "c90e1666af75de98de6cd18c1da63a804f92d39ec5df3a2f67f1212e459a9763";
static std::wstring TorDir() { return g_dataDir + L"\\TorBin"; }
static std::wstring TorExe() { return TorDir() + L"\\tor.exe"; }
static bool TorAvailable() { return GetFileAttributesW(TorExe().c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::wstring g_torInstall;
static std::vector<std::wstring> g_ghostPending;

static bool TorFileOk(HANDLE f) {
    LARGE_INTEGER size{}; if (!GetFileSizeEx(f, &size) || size.QuadPart < 1000000 || size.QuadPart > 64000000) return false;
    SetFilePointer(f, 0, nullptr, FILE_BEGIN);
    crypto_blake2b_ctx ctx; crypto_blake2b_init(&ctx, 64);
    std::vector<uint8_t> buf(1 << 16); DWORD got = 0;
    while (ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got) crypto_blake2b_update(&ctx, buf.data(), got);
    uint8_t h[64]; crypto_blake2b_final(&ctx, h);
    char hex[129]; for (int i = 0; i < 64; ++i) sprintf_s(hex + i * 2, 3, "%02x", h[i]);
    return strcmp(hex, kTorBlake2b) == 0;
}
static HANDLE OpenTorLocked(const std::wstring& path) {
    return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}
static void SendTorState() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"torState"));
    m.set(L"installed", JVal::B(TorAvailable())); m.set(L"install", JVal::S(g_torInstall));
    Broadcast(m);
}
static void OpenGhostTab(const std::wstring& url);
static void TorDownload() {
    if (KidMode() || SafeLocked() || g_torInstall == L"downloading") return;
    g_torInstall = L"downloading"; SendTorState();
    std::wstring dir = TorDir(), proxy = g_settings.str(L"proxy");
    std::thread([dir, proxy] {
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring tgz = dir + L"\\bundle.tar.gz", tmp = dir + L"\\unpack", text;
        std::string body;
        bool ok = HttpsGet(L"dist.torproject.org", kTorBundle, body, proxy, nullptr, 64u << 20) ||
                  (body.clear(), HttpsGet(L"archive.torproject.org", (std::wstring(L"/tor-package-archive") + kTorBundle).c_str(), body, proxy, nullptr, 64u << 20));
        if (!ok) text = L"Couldn't download Tor. Check your connection and try again.";
        if (ok) { WriteAll(tgz, body); body.clear(); body.shrink_to_fit(); ok = GetFileAttributesW(tgz.c_str()) != INVALID_FILE_ATTRIBUTES; }
        if (ok) {
            std::error_code ec; std::filesystem::remove_all(tmp, ec); CreateDirectoryW(tmp.c_str(), nullptr);
            wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
            std::wstring tar = std::wstring(sys) + L"\\tar.exe";
            std::wstring cmd = L"\"" + tar + L"\" -xzf \"" + tgz + L"\" -C \"" + tmp + L"\" tor/tor.exe";
            STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
            ok = CreateProcessW(tar.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, tmp.c_str(), &si, &pi);
            if (ok) {
                DWORD code = 1;
                ok = WaitForSingleObject(pi.hProcess, 120000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && code == 0;
                if (!ok) TerminateProcess(pi.hProcess, 1);
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            }
            if (!ok) text = L"Couldn't unpack Tor.";
        }
        if (ok) {
            std::wstring got = tmp + L"\\tor\\tor.exe";
            HANDLE f = OpenTorLocked(got);
            ok = f != INVALID_HANDLE_VALUE && TorFileOk(f);
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
            if (!ok) text = L"The Tor download didn't match the version Umbra trusts, so it was deleted.";
            else ok = MoveFileExW(got.c_str(), (dir + L"\\tor.exe").c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        DeleteFileW(tgz.c_str());
        std::error_code ec; std::filesystem::remove_all(tmp, ec);
        RunLater([ok, text] {
            g_torInstall = ok ? L"" : L"failed";
            SendTorState();
            if (!ok) { Toast(text); g_ghostPending.clear(); return; }
            Toast(L"Tor is ready. Ghost tabs are on.");
            auto pending = std::move(g_ghostPending); g_ghostPending.clear();
            for (auto& u : pending) OpenGhostTab(u);
        });
    }).detach();
}
static void TorRemove() {
    if (GhostTabs() > 0) { Toast(L"Close your ghost tabs first."); return; }
    std::error_code ec; std::filesystem::remove_all(TorDir(), ec);
    std::filesystem::remove_all(g_dataDir + L"\\tor", ec);
    SendTorState();
    Toast(ec ? L"Couldn't remove all of Tor. Try again after restarting Umbra." : L"Tor removed. Ghost tabs are off.");
}

static bool GhostWantsTor() { return !KidMode() && !SafeLocked() && TorAvailable(); }
static bool GhostTorSession() { return g_ghostTor; }
static std::wstring GhostUdf() { return g_dataDir + L"\\GhostTor"; }

static void SendGhostStatus() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"ghostStatus"));
    m.set(L"tor", JVal::B(g_ghostTor)); m.set(L"state", JVal::S(g_torState)); m.set(L"progress", JVal::N(g_torProgress));
    Broadcast(m);
}

static void StopTor() {
    ++g_torGen;
    KillTimer(g_app, TIMER_TOR);
    if (g_torProc) { TerminateProcess(g_torProc, 0); CloseHandle(g_torProc); g_torProc = nullptr; }
    if (g_torJob) { CloseHandle(g_torJob); g_torJob = nullptr; }
    g_torPort = 0; g_torProgress = 0; g_torState = L"off";
}

static void StartTor() {
    if (g_torProc) return;
    const int gen = ++g_torGen;
    std::wstring dir = g_dataDir + L"\\tor";
    CreateDirectoryW(dir.c_str(), nullptr);
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { g_torState = L"failed"; SendGhostStatus(); return; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE lockF = OpenTorLocked(TorExe());
    if (lockF == INVALID_HANDLE_VALUE || !TorFileOk(lockF)) {
        if (lockF != INVALID_HANDLE_VALUE) CloseHandle(lockF);
        CloseHandle(rd); CloseHandle(wr);
        g_torState = L"failed"; SendGhostStatus();
        if (lockF != INVALID_HANDLE_VALUE) { DeleteFileW(TorExe().c_str()); SendTorState(); }
        Toast(L"Tor's file was changed or damaged, so it won't run. Download it again in Settings, Privacy.");
        return;
    }
    std::wstring cmd = L"\"" + TorExe() + L"\" --ignore-missing-torrc -f \"" + dir + L"\\torrc\" --defaults-torrc \"" + dir +
        L"\\torrc-defaults\" --SocksPort \"127.0.0.1:auto\" --DataDirectory \"" + dir + L"\\data\" --ClientOnly 1 --ControlPort 0"
        L" --AvoidDiskWrites 1 --Log \"notice stdout\" --__OwningControllerProcess " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(TorExe().c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, dir.c_str(), &si, &pi);
    CloseHandle(lockF);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); g_torState = L"failed"; SendGhostStatus(); return; }
    g_torJob = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (g_torJob) { SetInformationJobObject(g_torJob, JobObjectExtendedLimitInformation, &li, sizeof li); AssignProcessToJobObject(g_torJob, pi.hProcess); }
    ResumeThread(pi.hThread); CloseHandle(pi.hThread);
    g_torProc = pi.hProcess;
    g_torState = L"starting"; g_torProgress = 0;
    SetTimer(g_app, TIMER_TOR, 120000, nullptr);
    SendGhostStatus();
    HWND hwnd = g_app;
    std::thread([rd, gen, hwnd] {
        std::string buf; char chunk[1024]; DWORD n = 0;
        while (ReadFile(rd, chunk, sizeof chunk, &n, nullptr) && n) {
            buf.append(chunk, n);
            for (size_t nl; (nl = buf.find('\n')) != std::string::npos; buf.erase(0, nl + 1)) {
                std::string line = buf.substr(0, nl);
                size_t p;
                if ((p = line.find("Opened Socks listener connection (ready) on 127.0.0.1:")) != std::string::npos) {
                    int port = atoi(line.c_str() + p + 54);
                    if (port > 0 && port < 65536) PostMessageW(hwnd, WM_APP_TOR, gen, ((LPARAM)port << 8) | 0xFE);
                } else if ((p = line.find("Bootstrapped ")) != std::string::npos) {
                    int pct = atoi(line.c_str() + p + 13);
                    PostMessageW(hwnd, WM_APP_TOR, gen, pct & 0x7F);
                } else if (line.find("[err]") != std::string::npos) {
                    PostMessageW(hwnd, WM_APP_TOR, gen, 0xFF);
                }
            }
        }
        CloseHandle(rd);
        PostMessageW(hwnd, WM_APP_TOR, gen, 0xFF);
    }).detach();
}

static void CreateGhostEnv() {
    if (g_ghostEnv || g_ghostEnvCreating || g_torPort <= 0) return;
    g_ghostEnvCreating = true;
    std::wstring udf = GhostUdf();
    {
        std::wstring dir = udf + L"\\EBWebView";
        SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        WriteAll(dir + L"\\Local State", "{\"dns_over_https\":{\"mode\":\"off\",\"templates\":\"\"}}");
    }
    auto opts = Make<CoreWebView2EnvironmentOptions>();
    std::wstring args = BuildBrowserArgs(g_torPort);
    opts->put_AdditionalBrowserArguments(args.c_str());
    const int gen = g_torGen;
    wchar_t saved[4096]; DWORD savedLen = GetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", saved, 4096);
    wchar_t test[1024]; DWORD testLen = 0;
    if (GetEnvironmentVariableW(L"UMBRA_TEST_INSTANCE", nullptr, 0)) testLen = GetEnvironmentVariableW(L"UMBRA_GHOST_TEST_ARGS", test, 1024);
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", testLen && testLen < 1024 ? test : nullptr);
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.c_str(), opts.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([gen](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            g_ghostEnvCreating = false;
            if (gen != g_torGen || !g_ghostTor) return S_OK;
            if (FAILED(hr) || !env) { g_torState = L"failed"; SendGhostStatus(); Toast(L"Couldn't start the ghost-tab engine."); return S_OK; }
            g_ghostEnv = env;
            for (auto& t : g_tabs) if (t->tor && !t->ctrl) CreateWebView(t.get());
            for (auto& t : g_tabs) if (t->tor) SendTab(*t);
            return S_OK;
        }).Get());
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", savedLen && savedLen < 4096 ? saved : nullptr);
    if (FAILED(hr)) { g_ghostEnvCreating = false; g_torState = L"failed"; SendGhostStatus(); }
}

static void OnTorMessage(WPARAM gen, LPARAM lp) {
    if ((int)gen != g_torGen) return;
    int code = (int)(lp & 0xFF);
    if (code == 0xFE) { g_torPort = (int)(lp >> 8); return; }
    if (code == 0xFF) {
        if (g_torState == L"ready" || g_torState == L"starting") {
            bool wasReady = g_torState == L"ready";
            StopTor();
            g_torState = L"failed";
            SendGhostStatus();
            Toast(wasReady ? L"Tor stopped. Ghost tabs are cut off until you open them again."
                           : L"Couldn't connect to Tor. Close the ghost tabs and try again.");
        }
        return;
    }
    g_torProgress = std::min(code, 100);
    if (g_torProgress >= 100 && g_torState == L"starting") {
        g_torState = L"ready";
        KillTimer(g_app, TIMER_TOR);
        CreateGhostEnv();
    }
    SendGhostStatus();
}
static void OnTorTimeout() {
    KillTimer(g_app, TIMER_TOR);
    if (g_torState != L"starting") return;
    StopTor();
    g_torState = L"failed";
    SendGhostStatus();
    Toast(L"Couldn't connect to Tor. Close the ghost tabs and try again.");
}

static void GhostTorBegin() {
    g_ghostTor = GhostWantsTor();
    if (g_ghostTor) StartTor();
    SendGhostStatus();
}
static void GhostTorEnd() {
    if (!g_ghostTor && !g_ghostEnv) return;
    g_ghostTor = false;
    g_ghostEnv.Reset();
    StopTor();
    SendGhostStatus();
    std::wstring udf = GhostUdf();
    std::thread([udf] {
        for (int i = 0; i < 20; ++i) {
            Sleep(1500);
            std::error_code ec; std::filesystem::remove_all(udf, ec);
            if (!ec && GetFileAttributesW(udf.c_str()) == INVALID_FILE_ATTRIBUTES) return;
        }
    }).detach();
}

static void HistOnClose() {
    if (g_ghostStart > 0) GhostClosed();
    if (!KidMode() && g_settings.boolean(L"wipeOnClose", true) && !HistLocked()) HistDropPages(true);
    HistFlush();
}
static bool HistOnClearData() {
    if (HistLocked()) return false;
    HistDropPages();
    return true;
}

static void ApplyProfileTo(ICoreWebView2Profile* p);
static ComPtr<ICoreWebView2Profile> ProfileOf(Tab* t) {
    ComPtr<ICoreWebView2_13> w13; ComPtr<ICoreWebView2Profile> p;
    if (t && t->wv && SUCCEEDED(t->wv.As(&w13))) w13->get_Profile(&p);
    return p;
}
static void ApplyGhostProfiles() {
    for (auto& t : g_tabs) if (t->ghost && t->wv) { if (auto p = ProfileOf(t.get())) ApplyProfileTo(p.Get()); return; }
}

static const wchar_t* kGpcScript =
    LR"JS(try { Object.defineProperty(Navigator.prototype, "globalPrivacyControl", { get() { return true; }, configurable: true, enumerable: true }); } catch (e) {}
)JS";
static std::wstring PrivacyScript() { return g_settings.boolean(L"gpc", true) ? kGpcScript : L""; }

static void PrivacyRequest(ICoreWebView2WebResourceRequestedEventArgs* a, ICoreWebView2WebResourceRequest* req, const std::wstring& uri) {
    COREWEBVIEW2_WEB_RESOURCE_CONTEXT ctx = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
    if (FAILED(a->get_ResourceContext(&ctx)) || ctx != COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT) return;
    ComPtr<ICoreWebView2HttpRequestHeaders> h;
    if (FAILED(req->get_Headers(&h)) || !h) return;
    if (g_settings.boolean(L"gpc", true)) h->SetHeader(L"Sec-GPC", L"1");
    (void)uri;
}

static void WriteProfilePrefs() {
    std::wstring dir = g_dataDir + (KidMode() ? L"\\KidProfile" : L"\\Profile") + L"\\EBWebView\\Default";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring path = dir + L"\\Preferences";
    JVal p = JVal::O(); std::string raw;
    if (ReadAll(path, raw)) { JVal v; if (JParse(FromUtf8(raw), v) && v.t == JVal::Obj) p = std::move(v); else return; }
    const bool block = g_settings.boolean(L"blockThirdPartyCookies", true) || KidMode();
    JVal prof = JVal::O();
    if (const JVal* x = p.get(L"profile"); x && x->t == JVal::Obj) prof = *x;
    prof.set(L"cookie_controls_mode", JVal::N(block ? 1 : 0));
    prof.set(L"block_third_party_cookies", JVal::B(block));
    JVal cs = JVal::O();
    if (const JVal* x = prof.get(L"content_settings"); x && x->t == JVal::Obj) cs = *x;
    JVal ex = JVal::O();
    if (const JVal* x = cs.get(L"exceptions"); x && x->t == JVal::Obj) ex = *x;
    JVal cookies = JVal::O();
    if (!KidMode())
        for (auto& site : KeepSites()) {
            JVal e = JVal::O(); e.set(L"setting", JVal::N(1)); e.set(L"last_modified", JVal::S(L"13380000000000000"));
            cookies.set(L"[*.]" + site + L",*", e);
        }
    ex.set(L"cookies", cookies);
    cs.set(L"exceptions", ex);
    prof.set(L"content_settings", cs);
    p.set(L"profile", prof);
    WriteAll(path, ToUtf8(p.dump()));
}

static void PrivacyDecorate(JVal& s) {
    s.set(L"histHash", JVal::S(L"")); s.set(L"histSalt", JVal::S(L""));
    s.set(L"histLocked", JVal::B(HistLocked()));
    s.set(L"histUnlocked", JVal::B(HistLocked() && HistUnlocked()));
    s.set(L"histLockWait", JVal::N(HistLockWait()));
    s.set(L"ghostOpen", JVal::B(g_ghostStart > 0));
}

static void SendHistory() {
    HistLoad();
    JVal a = JVal::A();
    for (auto& h : g_hist) {
        JVal o = JVal::O(); o.set(L"t", JVal::N(h.t));
        if (h.ghost) { o.set(L"ghost", JVal::B(true)); o.set(L"end", JVal::N(h.end)); o.set(L"open", JVal::B(h.t == g_ghostStart)); }
        else { o.set(L"url", JVal::S(h.url)); o.set(L"title", JVal::S(h.title)); }
        a.push(std::move(o));
    }
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"history")); m.set(L"entries", a); Send(m);
}

static void OpenGhostTab(const std::wstring& url) {
    if (KidMode()) return;
    if (SafeLocked()) { Toast(L"Ghost tabs are off while Safety & focus is locked."); return; }
    if (!TorAvailable()) {
        if (g_ghostPending.size() < 5) g_ghostPending.push_back(url);
        JVal m = JVal::O(); m.set(L"type", JVal::S(L"ghostNeedsTor")); m.set(L"install", JVal::S(g_torInstall)); Send(m);
        return;
    }
    CreateTab(url, true, -1, false, L"", true);
}

static void PrivacyMessage(const std::wstring& type, const JVal& m) {
    if (KidMode()) return;
    auto reply = [](bool ok, const std::wstring& text) {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"histResult")); r.set(L"ok", JVal::B(ok)); r.set(L"text", JVal::S(text)); Send(r);
    };
    auto tooMany = [] { int w = HistLockWait(); return L"Too many tries. Try again in " + std::to_wstring((w + 59) / 60) + L" min."; };
    if (type == L"histGet") { SendHistory(); return; }
    if (type == L"histRemove") {
        if (!HistCanEdit()) { reply(false, L"History is locked. Enter the accountability code first."); return; }
        double t = m.num(L"t");
        HistLoad();
        size_t before = g_hist.size();
        std::erase_if(g_hist, [t](const HistEntry& h) { return h.t == t && h.t != g_ghostStart; });
        if (g_hist.size() != before) HistSave();
        SendHistory();
    } else if (type == L"histClear") {
        if (!HistCanEdit()) { reply(false, L"History is locked. Enter the accountability code first."); return; }
        HistLoad();
        std::erase_if(g_hist, [](const HistEntry& h) { return h.t != g_ghostStart; });
        HistSave();
        reply(true, L"History cleared.");
        SendHistory();
    } else if (type == L"histLockOn") {
        std::wstring pass = m.str(L"pass");
        if (HistLocked()) { uc::Wipe(pass); return; }
        if (pass.size() < 6) { uc::Wipe(pass); reply(false, L"Use at least 6 characters."); return; }
        bool ok = HistSetCode(pass);
        uc::Wipe(pass);
        g_histUntil = 0;
        reply(ok, ok ? L"History is locked. Only the accountability code can clear it or turn the lock off." : L"Couldn't save the code.");
        SendSettingsState();
    } else if (type == L"histUnlock") {
        std::wstring pass = m.str(L"pass");
        if (HistLockWait()) { uc::Wipe(pass); reply(false, tooMany()); SendSettingsState(); return; }
        bool ok = HistCheckCode(pass);
        uc::Wipe(pass);
        if (!ok) { reply(false, HistLockWait() ? tooMany() : L"That code isn't right."); SendSettingsState(); return; }
        g_histUntil = GetTickCount64() + 10 * 60000;
        reply(true, L"Unlocked for 10 minutes.");
        SendSettingsState();
    } else if (type == L"histRelock") {
        g_histUntil = 0;
        reply(true, L"");
        SendSettingsState();
    } else if (type == L"histChangeCode") {
        std::wstring pass = m.str(L"pass");
        if (!HistLocked() || !HistUnlocked()) { uc::Wipe(pass); return; }
        if (pass.size() < 6) { uc::Wipe(pass); reply(false, L"Use at least 6 characters."); return; }
        bool ok = HistSetCode(pass);
        uc::Wipe(pass);
        reply(ok, ok ? L"New accountability code saved." : L"Couldn't save the code.");
        SendSettingsState();
    } else if (type == L"histLockOff") {
        if (!HistLocked() || !HistUnlocked()) return;
        g_settings.set(L"histLock", JVal::B(false));
        g_settings.set(L"histHash", JVal::S(L"")); g_settings.set(L"histSalt", JVal::S(L""));
        SaveSettings();
        g_histUntil = 0;
        reply(true, L"History lock turned off.");
        SendSettingsState();
    } else if (type == L"torInstall") TorDownload();
    else if (type == L"torRemove") TorRemove();
    else if (type == L"torGet") SendTorState();
    else if (type == L"torCancel") g_ghostPending.clear();
    else if (type == L"ghostNew") {
        std::wstring u = m.str(L"url");
        OpenGhostTab(u.empty() ? L"" : ResolveInput(u));
    }
}
