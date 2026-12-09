
static void Sha1(const uint8_t* data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    auto block = [&](const uint8_t* p) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
        crypto_wipe(w, sizeof w);
    };
    size_t full = len / 64 * 64;
    for (size_t i = 0; i < full; i += 64) block(data + i);
    uint8_t tail[128] = {};
    size_t rest = len - full;
    memcpy(tail, data + full, rest);
    tail[rest] = 0x80;
    size_t tl = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; ++i) tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    block(tail);
    if (tl == 128) block(tail + 64);
    crypto_wipe(tail, sizeof tail);
    for (int i = 0; i < 5; ++i) for (int j = 0; j < 4; ++j) out[i * 4 + j] = (uint8_t)(h[i] >> (24 - 8 * j));
}

struct Breach { std::wstring name, title, site; double date = 0; };
static std::vector<Breach> g_breaches;
static bool g_breachesLoaded = false, g_breachesFetching = false;

static std::wstring BreachPath() { return g_dataDir + L"\\breaches.json"; }
static double DayToTime(const std::wstring& d) {
    int y = 0, m = 0, dd = 0;
    if (swscanf_s(d.c_str(), L"%d-%d-%d", &y, &m, &dd) != 3 || y < 1990) return 0;
    tm t{}; t.tm_year = y - 1900; t.tm_mon = m - 1; t.tm_mday = dd;
    return (double)_mkgmtime(&t);
}
static std::vector<Breach> ParseBreaches(const JVal& j) {
    std::vector<Breach> out;
    if (j.t != JVal::Arr) return out;
    for (auto& x : j.a) {
        Breach b;
        b.name = x.str(L"n"); b.title = x.str(L"t"); b.site = x.str(L"s"); b.date = x.num(L"d");
        if (!b.name.empty() && !b.site.empty() && b.date > 0) out.push_back(std::move(b));
    }
    return out;
}
static void LoadBreaches() {
    if (g_breachesLoaded) return;
    g_breachesLoaded = true;
    std::string s; JVal j;
    if (ReadAll(BreachPath(), s) && JParse(FromUtf8(s), j)) g_breaches = ParseBreaches(j);
}
static void RefreshBreaches(bool force) {
    LoadBreaches();
    double now = (double)time(nullptr);
    if (g_breachesFetching || !g_settings.boolean(L"leakCheck", true)) return;
    if (!force && now - g_settings.num(L"breachesUpdated", 0) < 86400) return;
    g_settings.set(L"breachesUpdated", JVal::N(now));
    SaveSettings();
    g_breachesFetching = true;
    std::wstring proxy = KidMode() ? L"" : g_settings.str(L"proxy");
    std::thread([proxy] {
        std::string body; JVal j;
        auto list = std::make_shared<JVal>(JVal::A());
        if (HttpsGet(L"haveibeenpwned.com", L"/api/v3/breaches", body, proxy, nullptr, 32 * 1024 * 1024) &&
            JParse(FromUtf8(body), j) && j.t == JVal::Arr)
            for (auto& x : j.a) {
                bool pw = false;
                if (const JVal* dc = x.get(L"DataClasses"); dc && dc->t == JVal::Arr)
                    for (auto& c : dc->a) if (c.t == JVal::Str && c.s == L"Passwords") pw = true;
                std::wstring domain = Lower(x.str(L"Domain"));
                if (!pw || domain.empty() || !x.boolean(L"IsVerified") || x.boolean(L"IsFabricated") || x.boolean(L"IsSpamList") ||
                    x.boolean(L"IsRetired") || x.boolean(L"IsMalware") || x.boolean(L"IsStealerLog")) continue;
                double d = DayToTime(x.str(L"BreachDate"));
                if (d <= 0) continue;
                JVal b = JVal::O();
                b.set(L"n", JVal::S(x.str(L"Name"))); b.set(L"t", JVal::S(x.str(L"Title")));
                b.set(L"s", JVal::S(SiteOf(domain))); b.set(L"d", JVal::N(d));
                list->push(b);
            }
        RunLater([list] {
            g_breachesFetching = false;
            if (list->a.size() < 50) return;
            WriteFileAtomic(BreachPath(), ToUtf8(list->dump()));
            g_breaches = ParseBreaches(*list);
            SendVaultEntries();
        });
    }).detach();
}

static const Breach* BreachFor(const vault::Entry& e) {
    std::wstring site = SiteOfOrigin(e.origin);
    const bool known = !e.history.empty() && !e.dateUnknown;
    const Breach* hit = nullptr;
    for (auto& b : g_breaches) {
        if (b.site != site) continue;
        if (std::find(e.okBreaches.begin(), e.okBreaches.end(), b.name) != e.okBreaches.end()) continue;
        if (known && e.changed >= b.date + 86400) continue;
        if (!hit || b.date > hit->date) hit = &b;
    }
    return hit;
}

static bool LeakDirect(const vault::Entry& e) { return e.leaks > 0 || BreachFor(e); }
static bool LeakCompromised(const vault::Entry& e) {
    if (!g_settings.boolean(L"leakCheck", true)) return false;
    LoadBreaches();
    if (LeakDirect(e)) return true;
    for (auto& o : g_vault.entries) if (&o != &e && uc::Equal16(o.fp, e.fp) && LeakDirect(o)) return true;
    return false;
}

static bool g_leakRunning = false;
static ULONGLONG g_leakRetryAt = 0;
static std::wstring g_leakError;

static void LeakCheck(bool force) {
    if (g_leakRunning || !g_vault.Unlocked() || !g_settings.boolean(L"leakCheck", true)) return;
    if (!force && GetTickCount64() < g_leakRetryAt) return;
    struct Job { std::array<uint8_t, 16> fp; std::string prefix, suffix; int count = -1; };
    auto jobs = std::shared_ptr<std::vector<Job>>(new std::vector<Job>, [](std::vector<Job>* v) {
        for (auto& j : *v) uc::Wipe(j.suffix);
        delete v;
    });
    const double now = vault::Now();
    for (auto& e : g_vault.entries) {
        if (!force && e.leaks >= 0 && now - e.leakAt < 7 * 86400) continue;
        std::array<uint8_t, 16> fp; memcpy(fp.data(), e.fp, 16);
        bool dup = false;
        for (auto& j : *jobs) if (j.fp == fp) dup = true;
        if (dup) continue;
        std::wstring pw = g_vault.Password(e);
        if (pw.empty()) continue;
        std::string u = ToUtf8(pw);
        uint8_t h[20]; Sha1((const uint8_t*)u.data(), u.size(), h);
        static const char* hx = "0123456789ABCDEF";
        std::string hex; for (uint8_t b : h) { hex += hx[b >> 4]; hex += hx[b & 15]; }
        Job j; j.fp = fp; j.prefix = hex.substr(0, 5); j.suffix = hex.substr(5);
        jobs->push_back(std::move(j));
        uc::Wipe(pw); uc::Wipe(u); uc::Wipe(hex); crypto_wipe(h, sizeof h);
    }
    if (jobs->empty()) return;
    g_leakRunning = true;
    g_leakError.clear();
    std::wstring proxy = KidMode() ? L"" : g_settings.str(L"proxy");
    std::thread([jobs, proxy] {
        std::sort(jobs->begin(), jobs->end(), [](const Job& a, const Job& b) { return a.prefix < b.prefix; });
        bool failed = false;
        for (size_t i = 0; i < jobs->size();) {
            size_t end = i;
            while (end < jobs->size() && (*jobs)[end].prefix == (*jobs)[i].prefix) ++end;
            std::string body;
            std::wstring path = L"/range/" + FromUtf8((*jobs)[i].prefix);
            if (HttpsGet(L"api.pwnedpasswords.com", path.c_str(), body, proxy, L"Add-Padding: true", 2 * 1024 * 1024)) {
                for (size_t k = i; k < end; ++k) (*jobs)[k].count = 0;
                size_t p = 0;
                while (p < body.size()) {
                    size_t nl = body.find('\n', p); if (nl == std::string::npos) nl = body.size();
                    size_t colon = body.find(':', p);
                    if (colon != std::string::npos && colon < nl && colon - p == 35) {
                        for (size_t k = i; k < end; ++k)
                            if (_strnicmp(body.data() + p, (*jobs)[k].suffix.data(), 35) == 0) (*jobs)[k].count = atoi(body.c_str() + colon + 1);
                    }
                    p = nl + 1;
                }
            } else failed = true;
            i = end;
            Sleep(40);
        }
        RunLater([jobs, failed] {
            g_leakRunning = false;
            if (failed) {
                g_leakError = L"Couldn't reach the leak database. Umbra tries again later.";
                g_leakRetryAt = GetTickCount64() + 10 * 60000;
            }
            if (!g_vault.Unlocked()) return;
            const double t = vault::Now();
            int newly = 0;
            for (auto& e : g_vault.entries)
                for (auto& j : *jobs)
                    if (j.count >= 0 && memcmp(j.fp.data(), e.fp, 16) == 0) {
                        if (j.count > 0 && e.leaks <= 0) ++newly;
                        e.leaks = j.count; e.leakAt = t;
                    }
            g_settings.set(L"leakLastRun", JVal::N(t)); SaveSettings();
            SaveVault();
            SendVaultEntries();
            if (newly) Toast(newly == 1 ? L"A saved password was found in a known data leak. Open the vault to change it."
                                        : std::to_wstring(newly) + L" saved passwords were found in known data leaks. Open the vault to change them.");
        });
    }).detach();
}

static JVal LeakStatus() {
    JVal s = JVal::O();
    s.set(L"on", JVal::B(g_settings.boolean(L"leakCheck", true)));
    s.set(L"running", JVal::B(g_leakRunning || g_breachesFetching));
    s.set(L"at", JVal::N(g_settings.num(L"leakLastRun", 0)));
    s.set(L"breaches", JVal::N((double)g_breaches.size()));
    s.set(L"error", JVal::S(g_leakError));
    return s;
}

static void LeakDecorate(JVal& list) {
    LoadBreaches();
    const bool on = g_settings.boolean(L"leakCheck", true);
    auto& E = g_vault.entries;
    std::vector<char> direct(E.size(), 0);
    std::vector<const Breach*> br(E.size(), nullptr);
    for (size_t i = 0; i < E.size(); ++i) {
        if (!on) continue;
        br[i] = BreachFor(E[i]);
        direct[i] = E[i].leaks > 0 || br[i];
    }
    bool pending = false;
    for (size_t i = 0; i < E.size() && i < list.a.size(); ++i) {
        const auto& e = E[i];
        JVal& x = list.a[i];
        x.set(L"leaks", JVal::N(on ? e.leaks : -1));
        x.set(L"leakAt", JVal::N(e.leakAt));
        if (br[i]) {
            JVal b = JVal::O();
            b.set(L"name", JVal::S(br[i]->name)); b.set(L"title", JVal::S(br[i]->title)); b.set(L"date", JVal::N(br[i]->date));
            b.set(L"known", JVal::B(!e.history.empty() && !e.dateUnknown));
            x.set(L"breach", b);
        }
        JVal via = JVal::A();
        for (size_t k = 0; k < E.size(); ++k)
            if (k != i && direct[k] && uc::Equal16(E[k].fp, e.fp))
                via.push(JVal::S(SiteOfOrigin(E[k].origin) + (E[k].username.empty() ? L"" : L" (" + E[k].username + L")")));
        x.set(L"compromised", JVal::B(direct[i] || !via.a.empty()));
        x.set(L"via", via);
        if (on && e.leaks < 0) pending = true;
    }
    if (pending) LeakCheck(false);
}

static void LeakAfterUnlock() {
    RefreshBreaches(false);
    LeakCheck(false);
}

static void LeakMessage(const std::wstring& type, JVal& m) {
    if (type == L"leakCheckNow") {
        g_leakRetryAt = 0;
        RefreshBreaches(true);
        LeakCheck(true);
        SendVaultEntries();
    } else if (type == L"leakOk") {
        vault::Entry* e = g_vault.Find(m.str(L"id"));
        std::wstring b = m.str(L"breach");
        if (!e || b.empty()) return;
        if (std::find(e->okBreaches.begin(), e->okBreaches.end(), b) == e->okBreaches.end()) e->okBreaches.push_back(b);
        SaveVault();
        SendVaultEntries();
    } else if (type == L"leakSetting") {
        g_settings.set(L"leakCheck", JVal::B(m.boolean(L"on")));
        SaveSettings();
        SendSettingsState();
        if (m.boolean(L"on")) LeakAfterUnlock();
        SendVaultEntries();
    }
}
