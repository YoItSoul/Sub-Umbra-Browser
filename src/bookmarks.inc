
static JVal g_bookmarks = JVal::A();
static std::wstring BookmarksPath() { return g_dataDir + (KidMode() ? L"\\kidbookmarks.json" : L"\\bookmarks.json"); }

static bool WebUrl(const std::wstring& u) {
    std::wstring l = Lower(u);
    return u.size() <= 4096 && (StartsWith(l, L"https://") || StartsWith(l, L"http://")) && !HostOf(u).empty();
}

static bool CleanBookmarks(const JVal& in, JVal& out, int depth, int& count) {
    out = JVal::A();
    if (in.t != JVal::Arr || depth > 12) return depth <= 12;
    for (const JVal& n : in.a) {
        if (n.t != JVal::Obj) continue;
        if (++count > 20000) return false;
        std::wstring type = n.str(L"type"), name = n.str(L"name").substr(0, 300), id = n.str(L"id").substr(0, 40);
        JVal c = JVal::O();
        if (type == L"url") {
            std::wstring url = n.str(L"url");
            if (!WebUrl(url)) continue;
            c.set(L"type", JVal::S(L"url")); c.set(L"name", JVal::S(name)); c.set(L"url", JVal::S(url));
        } else if (type == L"folder") {
            JVal kids;
            if (!CleanBookmarks(n.get(L"children") ? *n.get(L"children") : JVal::A(), kids, depth + 1, count)) return false;
            c.set(L"type", JVal::S(L"folder")); c.set(L"name", JVal::S(name.empty() ? L"Folder" : name)); c.set(L"children", kids);
        } else continue;
        if (!id.empty()) c.set(L"id", JVal::S(id));
        out.push(std::move(c));
    }
    return true;
}

static void LoadBookmarks() {
    std::string raw;
    if (!ReadAll(BookmarksPath(), raw)) return;
    JVal v; int count = 0; JVal clean;
    if (JParse(FromUtf8(raw), v) && CleanBookmarks(v, clean, 0, count)) g_bookmarks = std::move(clean);
}

static void SendBookmarks() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"bookmarks")); m.set(L"items", g_bookmarks);
    Broadcast(m);
}

struct BookmarkSource { std::wstring id, name, path; };

static std::vector<BookmarkSource> BookmarkSources() {
    wchar_t roam[MAX_PATH] = L"", local[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"APPDATA", roam, MAX_PATH);
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    std::wstring R = roam, L_ = local;
    struct C { const wchar_t* id; const wchar_t* name; std::wstring dir; };
    std::vector<C> cands = {
        {L"opera", L"Opera", R + L"\\Opera Software\\Opera Stable"},
        {L"operagx", L"Opera GX", R + L"\\Opera Software\\Opera GX Stable"},
        {L"chrome", L"Chrome", L_ + L"\\Google\\Chrome\\User Data"},
        {L"edge", L"Edge", L_ + L"\\Microsoft\\Edge\\User Data"},
        {L"brave", L"Brave", L_ + L"\\BraveSoftware\\Brave-Browser\\User Data"},
        {L"vivaldi", L"Vivaldi", L_ + L"\\Vivaldi\\User Data"},
    };
    std::vector<BookmarkSource> out;
    for (auto& c : cands)
        for (const wchar_t* sub : {L"\\Default\\Bookmarks", L"\\Bookmarks"}) {
            std::wstring p = c.dir + sub;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) { out.push_back({c.id, c.name, p}); break; }
        }
    return out;
}

static void ConvertChromium(const JVal& node, JVal& into, int depth) {
    if (node.t != JVal::Obj || depth > 12) return;
    std::wstring type = node.str(L"type");
    if (type == L"url") {
        std::wstring url = node.str(L"url");
        if (!WebUrl(url)) return;
        JVal c = JVal::O();
        c.set(L"type", JVal::S(L"url")); c.set(L"name", JVal::S(node.str(L"name").substr(0, 300))); c.set(L"url", JVal::S(url));
        into.push(std::move(c));
    } else if (type == L"folder") {
        JVal kids = JVal::A();
        if (const JVal* ch = node.get(L"children"); ch && ch->t == JVal::Arr)
            for (const JVal& k : ch->a) ConvertChromium(k, kids, depth + 1);
        if (kids.a.empty()) return;
        if (kids.a.size() == 1 && kids.a[0].str(L"type") == L"folder") { into.push(std::move(kids.a[0])); return; }
        JVal c = JVal::O();
        c.set(L"type", JVal::S(L"folder")); c.set(L"name", JVal::S(node.str(L"name").substr(0, 300))); c.set(L"children", kids);
        into.push(std::move(c));
    }
}

static void ImportBookmarks(const std::wstring& id) {
    for (auto& src : BookmarkSources()) {
        if (src.id != id) continue;
        std::string raw;
        HANDLE h = CreateFileW(src.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{}; GetFileSizeEx(h, &size);
            if (size.QuadPart > 0 && size.QuadPart < 64 * 1024 * 1024) {
                raw.resize((size_t)size.QuadPart); DWORD got = 0;
                if (!ReadFile(h, raw.data(), (DWORD)raw.size(), &got, nullptr)) raw.clear(); else raw.resize(got);
            }
            CloseHandle(h);
        }
        JVal doc;
        const JVal* roots = nullptr;
        if (!raw.empty() && JParse(FromUtf8(raw), doc)) roots = doc.get(L"roots");
        if (!roots || roots->t != JVal::Obj) { Toast(L"Couldn't read " + src.name + L"'s bookmarks."); return; }

        JVal items = JVal::A();
        auto children = [](const JVal* n, JVal& into) {
            if (const JVal* ch = n ? n->get(L"children") : nullptr; ch && ch->t == JVal::Arr)
                for (const JVal& k : ch->a) ConvertChromium(k, into, 1);
        };
        auto folder = [&](const JVal* n, const wchar_t* name) {
            JVal kids = JVal::A(); children(n, kids);
            if (kids.a.empty()) return;
            JVal f = JVal::O(); f.set(L"type", JVal::S(L"folder")); f.set(L"name", JVal::S(name)); f.set(L"children", kids);
            items.push(std::move(f));
        };
        children(roots->get(L"bookmark_bar"), items);
        if (const JVal* custom = roots->get(L"custom_root"); custom && custom->t == JVal::Obj) {
            folder(custom->get(L"speedDial"), L"Speed Dial");
            folder(custom->get(L"userRoot"), L"My folders");
            folder(custom->get(L"unsorted"), L"Unsorted");
        }
        folder(roots->get(L"other"), L"Other bookmarks");
        folder(roots->get(L"synced"), L"Mobile bookmarks");

        JVal m = JVal::O();
        m.set(L"type", JVal::S(L"bookmarkImport")); m.set(L"source", JVal::S(src.name)); m.set(L"items", items);
        Send(m);
        return;
    }
    Toast(L"That browser's bookmarks weren't found.");
}

static JVal BookmarkSourcesJson() {
    JVal a = JVal::A();
    for (auto& s : BookmarkSources()) {
        JVal o = JVal::O(); o.set(L"id", JVal::S(s.id)); o.set(L"name", JVal::S(s.name)); a.push(std::move(o));
    }
    return a;
}

static void SaveBookmarksFrom(const JVal& items) {
    JVal clean; int count = 0;
    if (!CleanBookmarks(items, clean, 0, count)) { Toast(L"Too many bookmarks to save."); SendBookmarks(); return; }
    g_bookmarks = std::move(clean);
    WriteFileAtomic(BookmarksPath(), ToUtf8(g_bookmarks.dump()));
}
