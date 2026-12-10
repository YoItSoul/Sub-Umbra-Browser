
static void FamilyAlert(const JVal& entry); static void FamilyDone(double when); static void FamilyUnlock(const std::wstring& pass);
static void FamilyLock(); static void FamReopen(const std::wstring& url, const std::wstring& scope); static bool FamilyRewrap(const std::wstring& pass); static bool FamilyNeedsCode(); static void FamilyDecorate(JVal& s);

static const wchar_t* kKidDns = L"https://doh.cleanbrowsing.org/doh/family-filter/";
static ULONGLONG g_parentUntil = 0;
static int g_kidFails = 0;

static bool KidMode() { return g_kidRun; }
static bool ParentActive() { return KidMode() && GetTickCount64() < g_parentUntil; }

static bool SafeMode() { return !KidMode() && g_settings.boolean(L"safeMode", false); }
static bool Filtering() { return KidMode() || SafeMode(); }
static bool CodeActive() { return GetTickCount64() < g_parentUntil; }
static bool SafeLocked() { return !KidMode() && g_settings.boolean(L"safeLock", false) && !CodeActive(); }
static bool SeesDetails() { return !KidMode() || ParentActive(); }

static const wchar_t* const kKidSites[] = {
    L"pornhub.com", L"phncdn.com", L"xvideos.com", L"xvideos-cdn.com", L"xnxx.com", L"xnxx-cdn.com", L"xhamster.com", L"xhcdn.com",
    L"redtube.com", L"rdtcdn.com", L"youporn.com", L"ypncdn.com", L"tube8.com", L"spankbang.com", L"eporner.com", L"txxx.com",
    L"hclips.com", L"porntrex.com", L"beeg.com", L"motherless.com", L"tnaflix.com", L"empflix.com", L"drtuber.com",
    L"sunporno.com", L"youjizz.com", L"thumbzilla.com", L"porn.com", L"4tube.com", L"porntube.com", L"pornone.com",
    L"ixxx.com", L"heavy-r.com", L"onlyfans.com", L"fansly.com", L"manyvids.com", L"clips4sale.com", L"iwantclips.com",
    L"chaturbate.com", L"stripchat.com", L"bongacams.com", L"livejasmin.com", L"cam4.com", L"camsoda.com",
    L"myfreecams.com", L"flirt4free.com", L"imlive.com", L"streamate.com", L"brazzers.com", L"realitykings.com",
    L"bangbros.com", L"naughtyamerica.com", L"nhentai.net", L"hentaihaven.xxx", L"hanime.tv", L"rule34.xxx",
    L"rule34.paheal.net", L"rule34video.com", L"e621.net", L"e-hentai.org", L"exhentai.org", L"gelbooru.com",
    L"danbooru.donmai.us", L"sankakucomplex.com", L"f95zone.to", L"literotica.com", L"asstr.org", L"fetlife.com",
    L"adultfriendfinder.com", L"ashleymadison.com", L"xxxbunker.com", L"tubegalore.com", L"pornpics.com",
    L"imagefap.com", L"sexvid.xxx", L"erome.com", L"coomer.su", L"kemono.su", L"thothub.to", L"fapello.com",
    L"efukt.com", L"bestgore.com", L"bestgore.fun", L"theync.com", L"kaotic.com", L"documentingreality.com",
    L"crazyshit.com", L"goregrish.com", L"seegore.com", L"gorecenter.com", L"watchpeopledie.tv", L"shockgore.com",
    L"liveleak.com", L"hoodsite.com", L"deathaddict.com",
};
static const wchar_t* const kKidTlds[] = {L"xxx", L"porn", L"adult", L"sex", L"sexy"};
static const wchar_t* const kKidSocial[] = {
    L"reddit.com", L"redd.it", L"redditmedia.com", L"x.com", L"twitter.com", L"tumblr.com", L"4chan.org", L"4channel.org",
    L"8kun.top", L"imgur.com", L"ome.tv", L"omegle.com", L"chatroulette.com", L"monkey.app", L"kick.com",
};
static const wchar_t* const kKidHostWords[] = {
    L"porn", L"porno", L"xxx", L"sex", L"sexy", L"hentai", L"nsfw", L"nude", L"nudes", L"erotic", L"erotica", L"fetish",
    L"bdsm", L"milf", L"camgirl", L"camgirls", L"escorts", L"onlyfans", L"rule34", L"r34", L"xvideos", L"xnxx", L"gore",
};
static const wchar_t* const kKidHostParts[] = {
    L"porn", L"xxx", L"hentai", L"nsfw", L"xvideo", L"onlyfans", L"camgirl", L"sexcam", L"livesex", L"freesex", L"rule34",
};
static const wchar_t* const kAdultQueryWords[] = {
    L"porn", L"porno", L"pornhub", L"xxx", L"hentai", L"nsfw", L"nudes", L"onlyfans", L"rule34", L"r34", L"xvideos", L"xnxx",
};
static const wchar_t* const kKidQueryWords[] = {
    L"porn", L"porno", L"pornhub", L"xxx", L"hentai", L"nsfw", L"nude", L"nudes", L"naked", L"boobs", L"tits", L"pussy",
    L"onlyfans", L"rule34", L"r34", L"erotic", L"sexy", L"sex", L"gore", L"xvideos", L"xnxx", L"fetish", L"milf",
};
static const wchar_t* const kYouTubeHosts[] = {
    L"www.youtube.com", L"m.youtube.com", L"youtubei.googleapis.com", L"youtube.googleapis.com", L"www.youtube-nocookie.com",
};

struct KidReason { std::wstring neutral, detail; bool approval = false; };
static std::wstring QueryParam(const std::wstring& url, const std::wstring& name);

struct KidStarter { const wchar_t* host; const wchar_t* name; const wchar_t* about; };
static const KidStarter kKidStarter[] = {
    {L"pbskids.org", L"PBS KIDS", L"Games and videos from PBS shows"},
    {L"starfall.com", L"Starfall", L"Reading and math for early learners"},
    {L"kids.nationalgeographic.com", L"National Geographic Kids", L"Animals, science and places"},
    {L"spaceplace.nasa.gov", L"NASA Space Place", L"Space and Earth science"},
    {L"khanacademy.org", L"Khan Academy", L"Free lessons in math, science and reading"},
    {L"code.org", L"Code.org", L"Learn to code with games"},
    {L"typingclub.com", L"TypingClub", L"Learn to type"},
    {L"duolingo.com", L"Duolingo", L"Learn a language"},
    {L"storylineonline.net", L"Storyline Online", L"Picture books read aloud"},
    {L"abcya.com", L"ABCya", L"Learning games by grade (has ads; Umbra blocks most)"},
    {L"kiddle.co", L"Kiddle", L"Search made for kids. Results still open only if they're approved"},
};
enum KidApproval { KA_NONE, KA_SITE, KA_PAGE };
static std::map<std::wstring, std::wstring> g_ytChannel, g_ytChannelName;

static bool IsYouTubeVideoHost(const std::wstring& h) {
    return h == L"youtube.com" || h == L"www.youtube.com" || h == L"m.youtube.com" || h == L"youtu.be" ||
           h == L"www.youtube-nocookie.com" || h == L"youtube-nocookie.com" || h == L"music.youtube.com";
}
static std::wstring UrlPath(const std::wstring& url) {
    size_t s = url.find(L"://"); if (s == std::wstring::npos) return L"/";
    size_t p = url.find(L'/', s + 3);
    if (p == std::wstring::npos) return L"/";
    return url.substr(p, url.find_first_of(L"?#", p) - p);
}
static std::wstring YouTubeVideoId(const std::wstring& url) {
    std::wstring host = Lower(HostOf(url));
    if (!IsYouTubeVideoHost(host)) return L"";
    std::wstring path = UrlPath(url), id;
    if (host == L"youtu.be") id = path.substr(1);
    else if (path == L"/watch") id = QueryParam(url, L"v");
    else for (auto pre : {L"/embed/", L"/shorts/", L"/live/", L"/v/"})
        if (StartsWith(path, pre)) id = path.substr(wcslen(pre));
    id = id.substr(0, id.find(L'/'));
    if (id.size() < 6 || id.size() > 20) return L"";
    for (wchar_t c : id) if (!(iswalnum(c) || c == L'-' || c == L'_')) return L"";
    return id;
}
static bool IsYouTubeEmbed(const std::wstring& url) {
    std::wstring host = Lower(HostOf(url));
    return IsYouTubeVideoHost(host) && StartsWith(UrlPath(url), L"/embed/");
}
static std::vector<std::wstring> KidPages() {
    std::vector<std::wstring> out; std::wstring cur;
    for (wchar_t c : g_settings.str(L"kidAllowPages") + L",") {
        if (c == L',' || c == L' ' || c == L'\n') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    return out;
}
static bool ValidPageList(const std::wstring& s) {
    if (s.size() > 32768) return false;
    for (wchar_t c : s) if (c < 32 || c > 126 || c == L'"' || c == L'<' || c == L'>' || c == L'\\' || c == L'`') return false;
    return true;
}
static std::wstring PageEntry(const std::wstring& url) {
    std::wstring host = Lower(HostOf(url));
    if (StartsWith(host, L"www.")) host.erase(0, 4);
    if (host.empty()) return L"";
    std::wstring vid = YouTubeVideoId(url);
    if (!vid.empty()) return L"youtube.com/watch?v=" + vid;
    std::wstring path = UrlPath(url), e = host + (path == L"/" ? L"" : path);
    std::wstring out;
    for (wchar_t c : e) {
        if (c == L',' || c == L' ' || c == L'"' || c == L'<' || c == L'>' || c == L'\\' || c == L'`' || c < 32 || c > 126) {
            wchar_t b[4]; swprintf_s(b, L"%%%02X", (unsigned)(c & 0xFF)); out += b;
        } else out += c;
    }
    return out;
}
static std::wstring ChannelEntryFromPath(const std::wstring& path) {
    std::wstring p = path;
    if (StartsWith(p, L"/@")) return L"youtube.com" + Lower(p.substr(0, p.find(L'/', 1)));
    for (auto pre : {L"/channel/", L"/c/", L"/user/"})
        if (StartsWith(p, pre)) { size_t e = p.find(L'/', wcslen(pre)); return L"youtube.com" + Lower(p.substr(0, e)); }
    return L"";
}
static bool HasChannelEntries() {
    for (auto& e : KidPages()) if (StartsWith(e, L"youtube.com/") && !StartsWith(e, L"youtube.com/watch")) return true;
    return false;
}
static KidApproval KidApproved(const std::wstring& url) {
    std::wstring host = Lower(HostOf(url));
    if (host.empty()) return KA_NONE;
    if (SiteListed(L"kidAllowSites", host)) return KA_SITE;
    std::wstring bare = StartsWith(host, L"www.") ? host.substr(4) : host;
    std::wstring path = UrlPath(url), vid = YouTubeVideoId(url);
    bool yt = IsYouTubeVideoHost(host);
    for (auto& e : KidPages()) {
        size_t slash = e.find(L'/');
        std::wstring eh = e.substr(0, slash), ep = slash == std::wstring::npos ? L"/" : e.substr(slash);
        if (eh == L"youtube.com") {
            if (!yt) continue;
            if (StartsWith(ep, L"/watch?v=")) { if (!vid.empty() && ep.substr(9) == vid) return KA_PAGE; continue; }
            std::wstring lp = Lower(path);
            if (lp == ep || (StartsWith(lp, ep) && lp[ep.size()] == L'/')) return KA_SITE;
            if (!vid.empty()) { auto it = g_ytChannel.find(vid); if (it != g_ytChannel.end() && L"youtube.com" + it->second == e) return KA_SITE; }
            continue;
        }
        if (bare != eh) continue;
        std::wstring p = PageEntry(L"https://" + bare + path);
        p = p.substr(p.find(L'/') == std::wstring::npos ? p.size() : p.find(L'/'));
        if (p.empty()) p = L"/";
        if (p == ep) return KA_PAGE;
        if (StartsWith(p, ep) && (ep.back() == L'/' || p[ep.size()] == L'/')) return KA_SITE;
    }
    return KA_NONE;
}

static std::vector<std::wstring> Words(const std::wstring& s) {
    std::vector<std::wstring> out; std::wstring cur;
    for (wchar_t c : Lower(s) + L" ") {
        if (iswalnum(c)) cur += c;
        else { if (!cur.empty()) out.push_back(cur); cur.clear(); }
    }
    return out;
}

static std::wstring QueryParam(const std::wstring& url, const std::wstring& name) {
    size_t q = url.find(L'?');
    if (q == std::wstring::npos) return L"";
    std::wstring query = url.substr(q + 1);
    query = query.substr(0, query.find(L'#'));
    size_t i = 0;
    while (i < query.size()) {
        size_t amp = query.find(L'&', i);
        std::wstring part = query.substr(i, amp == std::wstring::npos ? std::wstring::npos : amp - i);
        size_t eq = part.find(L'=');
        if (eq != std::wstring::npos && part.substr(0, eq) == name) {
            std::wstring v = part.substr(eq + 1);
            std::replace(v.begin(), v.end(), L'+', L' ');
            return UrlDecode(v);
        }
        if (amp == std::wstring::npos) break;
        i = amp + 1;
    }
    return L"";
}

static bool IsSearchHost(const std::wstring& host) {
    return host.find(L"google.") != std::wstring::npos || EndsWithHost(host, L"bing.com") || EndsWithHost(host, L"duckduckgo.com") ||
           EndsWithHost(host, L"search.brave.com") || EndsWithHost(host, L"startpage.com") || EndsWithHost(host, L"search.yahoo.com") ||
           EndsWithHost(host, L"youtube.com") || EndsWithHost(host, L"kagi.com") || EndsWithHost(host, L"ecosia.org") ||
           EndsWithHost(host, L"kiddle.co");
}

static std::vector<KidReason> KidCheckUrl(const std::wstring& url) {
    std::vector<KidReason> r;
    std::wstring l = Lower(url);
    if (l == L"about:blank" || StartsWith(url, kOrigin)) return r;
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) {
        if (!KidMode()) return r;
        r.push_back({L"This kind of page isn't allowed in kid mode", L"Address type: " + l.substr(0, l.find(L':') + 1)});
        return r;
    }
    std::wstring host = HostOf(url);
    KidApproval ap = KidMode() ? KidApproved(url) : SiteListed(L"safeAllowSites", host) ? KA_PAGE : KA_NONE;
    if (ap == KA_PAGE) return r;
    if (ap == KA_NONE) {
    if (KidMode() && g_settings.boolean(L"kidOnlyAllowed", false)) {
        std::wstring vid = YouTubeVideoId(url);
        auto ch = vid.empty() ? g_ytChannelName.end() : g_ytChannelName.find(vid);
        r.push_back({L"Only sites a parent approved can be opened",
                     ch != g_ytChannelName.end() ? L"This video is from " + (ch->second.empty() ? L"a channel that couldn't be checked" : ch->second) + L", which is not on the approved list"
                                                 : SiteOf(host) + L" is not on the approved list", true});
    }
    if (KidMode() && SiteListed(L"kidBlockSites", host))
        r.push_back({L"A parent blocked this site", L"Parent block list matched " + host});
    for (auto s : kKidSites)
        if (EndsWithHost(host, s)) { r.push_back({L"The site is on Umbra's list of adult, violent or shock sites", std::wstring(L"List entry: ") + s}); break; }
    std::wstring tld = host.substr(host.rfind(L'.') + 1);
    for (auto x : kKidTlds)
        if (tld == x) r.push_back({L"The site uses a domain ending reserved for adult content", L"Domain ending: ." + tld});
    if (KidMode() && g_settings.boolean(L"kidBlockSocial", true))
        for (auto s : kKidSocial)
            if (EndsWithHost(host, s)) { r.push_back({L"Kid mode blocks social sites that have adult sections", std::wstring(L"List entry: ") + s}); break; }
    std::wstring hit;
    std::wstring tokenSrc = host; std::replace(tokenSrc.begin(), tokenSrc.end(), L'-', L'.');
    for (auto& part : Words(tokenSrc))
        for (auto w : kKidHostWords) if (part == w && hit.empty()) hit = w;
    for (auto w : kKidHostParts) if (hit.empty() && host.find(w) != std::wstring::npos) hit = w;
    if (!hit.empty()) r.push_back({L"The web address contains a blocked word", L"Word \"" + hit + L"\" in " + host});
    }
    if (IsSearchHost(host)) {
        std::wstring q = QueryParam(url, L"q"); if (q.empty()) q = QueryParam(url, L"p");
        if (q.empty()) q = QueryParam(url, L"query"); if (q.empty()) q = QueryParam(url, L"search_query");
        for (auto& w : Words(q)) {
            bool bad = false;
            if (KidMode()) { for (auto x : kKidQueryWords) if (w == x) bad = true; }
            else for (auto x : kAdultQueryWords) if (w == x) bad = true;
            if (bad) { r.push_back({L"The search contains a blocked word", L"Word \"" + w + L"\" in the search \"" + q.substr(0, 120) + L"\""}); break; }
        }
    }
    return r;
}

static std::wstring SetParam(const std::wstring& url, const std::wstring& name, const std::wstring& value) {
    if (QueryParam(url, name) == value) return url;
    size_t hash = url.find(L'#');
    std::wstring base = url.substr(0, hash), frag = hash == std::wstring::npos ? L"" : url.substr(hash);
    size_t q = base.find(L'?');
    if (q != std::wstring::npos) {
        std::wstring head = base.substr(0, q), query = base.substr(q + 1), kept;
        size_t i = 0;
        while (i <= query.size()) {
            size_t amp = query.find(L'&', i);
            std::wstring part = query.substr(i, amp == std::wstring::npos ? std::wstring::npos : amp - i);
            if (!part.empty() && part.substr(0, part.find(L'=')) != name) kept += (kept.empty() ? L"" : L"&") + part;
            if (amp == std::wstring::npos) break;
            i = amp + 1;
        }
        base = head + (kept.empty() ? L"" : L"?" + kept);
    }
    return base + (base.find(L'?') == std::wstring::npos ? L"?" : L"&") + name + L"=" + value + frag;
}

static std::wstring KidSafeSearch(const std::wstring& url) {
    std::wstring host = HostOf(url);
    size_t p = url.find(L'/', url.find(L"://") + 3);
    std::wstring path = p == std::wstring::npos ? L"/" : Lower(url.substr(p, url.find_first_of(L"?#", p) - p));
    bool google = StartsWith(host, L"www.google.") || StartsWith(host, L"google.") || StartsWith(host, L"images.google.");
    if (google && (StartsWith(path, L"/search") || StartsWith(path, L"/images") || path == L"/webhp")) return SetParam(url, L"safe", L"active");
    if (EndsWithHost(host, L"bing.com") && (StartsWith(path, L"/search") || StartsWith(path, L"/images") || StartsWith(path, L"/videos")))
        return SetParam(url, L"adlt", L"strict");
    if (EndsWithHost(host, L"duckduckgo.com") && !QueryParam(url, L"q").empty()) return SetParam(url, L"kp", L"1");
    if (host == L"search.brave.com" && (StartsWith(path, L"/search") || StartsWith(path, L"/images") || StartsWith(path, L"/videos") || StartsWith(path, L"/news")))
        return SetParam(url, L"safesearch", L"strict");
    if (EndsWithHost(host, L"startpage.com") && (StartsWith(path, L"/do/") || StartsWith(path, L"/sp/search"))) return SetParam(url, L"qadf", L"heavy");
    if (EndsWithHost(host, L"search.yahoo.com") && StartsWith(path, L"/search")) return SetParam(url, L"vm", L"r");
    return url;
}

static bool IsYouTubeHost(const std::wstring& h) { for (auto y : kYouTubeHosts) if (h == y) return true; return false; }
static void KidFilterHosts(std::vector<std::wstring>& out) {
    for (auto h : kKidSites) out.push_back(h);
    for (auto h : kYouTubeHosts) out.push_back(h);
    for (auto x : kKidTlds) out.push_back(std::wstring(L".") + x);
}
static bool KidRequest(int tab, const std::wstring& host, ICoreWebView2WebResourceRequestedEventArgs* a) {
    for (auto y : kYouTubeHosts)
        if (host == y) {
            ComPtr<ICoreWebView2WebResourceRequest> req; ComPtr<ICoreWebView2HttpRequestHeaders> hd;
            if (SUCCEEDED(a->get_Request(&req)) && SUCCEEDED(req->get_Headers(&hd))) hd->SetHeader(L"YouTube-Restrict", KidMode() ? L"Strict" : L"Moderate");
            return true;
        }
    if (SiteListed(KidMode() ? L"kidAllowSites" : L"safeAllowSites", host)) return false;
    bool bad = false;
    for (auto s : kKidSites) if (EndsWithHost(host, s)) bad = true;
    std::wstring tld = host.substr(host.rfind(L'.') + 1);
    for (auto x : kKidTlds) if (tld == x) bad = true;
    if (!bad) return false;
    ComPtr<ICoreWebView2WebResourceResponse> resp;
    auto env = EnvOf(tab);
    if (env && SUCCEEDED(env->CreateWebResourceResponse(nullptr, 403, L"Blocked", L"Content-Type: text/plain", &resp)))
        a->put_Response(resp.Get());
    return true;
}

static std::string KidHash(const std::wstring& pass, const uc::Bytes& salt) {
    std::string pw = ToUtf8(pass);
    uint8_t out[32];
    bool ok = uc::Argon2id((const uint8_t*)pw.data(), pw.size(), salt.data(), salt.size(), 65536, 3, 1, out, 32);
    uc::Wipe(pw);
    std::string h = ok ? uc::B64(out, 32) : "";
    uc::Wipe(out, sizeof out);
    return h;
}

static int KidLockWait() {
    double until = g_settings.num(L"kidLockUntil", 0), now = (double)time(nullptr);
    return until > now ? (int)(until - now) + 1 : 0;
}
static bool KidCheckPass(const std::wstring& pass) {
    if (KidLockWait()) return false;
    uc::Bytes salt;
    std::string stored = ToUtf8(g_settings.str(L"kidHash"));
    if (!uc::UnB64(ToUtf8(g_settings.str(L"kidSalt")), salt) || stored.empty()) return false;
    std::string h = KidHash(pass, salt);
    bool ok = h.size() == stored.size() && !h.empty();
    if (ok) { uint8_t d = 0; for (size_t i = 0; i < h.size(); ++i) d |= (uint8_t)(h[i] ^ stored[i]); ok = d == 0; }
    if (ok) {
        g_kidFails = 0;
        if (g_settings.num(L"kidLockouts", 0) != 0) { g_settings.set(L"kidLockouts", JVal::N(0)); SaveSettings(); }
    } else if (++g_kidFails >= 5) {
        g_kidFails = 0;
        int n = (int)g_settings.num(L"kidLockouts", 0);
        g_settings.set(L"kidLockouts", JVal::N(n + 1));
        g_settings.set(L"kidLockUntil", JVal::N((double)time(nullptr) + 60.0 * (1 << std::min(n, 10))));
        SaveSettings();
    }
    return ok;
}

static std::wstring KidLogPath() { return g_dataDir + L"\\kidlog.json"; }
static JVal LoadKidLog() {
    JVal v; std::string raw;
    if (ReadAll(KidLogPath(), raw) && JParse(FromUtf8(raw), v) && v.t == JVal::Arr) return v;
    return JVal::A();
}
static JVal ReasonsJson(const std::vector<KidReason>& rs) {
    JVal a = JVal::A();
    for (auto& r : rs) { JVal o = JVal::O(); o.set(L"neutral", JVal::S(r.neutral)); o.set(L"detail", JVal::S(r.detail)); a.push(std::move(o)); }
    return a;
}
static void KidLog(const std::wstring& url, const std::vector<KidReason>& rs, bool shown = false, const std::wstring& title = L"") {
    JVal log = LoadKidLog();
    if (!log.a.empty() && title.empty()) {
        const JVal& last = log.a.back();
        if (last.str(L"url") == url && (double)time(nullptr) - last.num(L"time") < 60 && !last.boolean(L"ask")) return;
    }
    JVal e = JVal::O();
    e.set(L"time", JVal::N((double)time(nullptr))); e.set(L"url", JVal::S(url)); e.set(L"reasons", ReasonsJson(rs));
    e.set(L"shown", JVal::B(shown));
    if (!title.empty()) {
        e.set(L"ask", JVal::B(true)); e.set(L"title", JVal::S(title.substr(0, 200)));
        std::wstring vid = YouTubeVideoId(url);
        auto ch = vid.empty() ? g_ytChannelName.end() : g_ytChannelName.find(vid);
        if (ch != g_ytChannelName.end() && !ch->second.empty()) e.set(L"channel", JVal::S(ch->second));
        bool yt = IsYouTubeVideoHost(Lower(HostOf(url)));
        e.set(L"canChannel", JVal::B(yt && (!vid.empty() || !ChannelEntryFromPath(UrlPath(url)).empty())));
        e.set(L"canPage", JVal::B(UrlPath(url) != L"/"));
    }
    FamilyAlert(e);
    log.push(std::move(e));
    if (log.a.size() > 300) log.a.erase(log.a.begin(), log.a.begin() + (log.a.size() - 300));
    WriteFileAtomic(KidLogPath(), ToUtf8(log.dump()));
    SendSettingsState();
}
static int KidAlertCount() {
    double seen = g_settings.num(L"kidAlertsSeen", 0);
    int n = 0;
    for (auto& e : LoadKidLog().a) if (e.num(L"time") > seen) ++n;
    return n;
}

static JVal g_kidHistory; static bool g_kidHistoryLoaded = false;
static std::wstring KidHistoryPath() { return g_dataDir + L"\\kidhistory.json"; }
static JVal& KidHistory() {
    if (!g_kidHistoryLoaded) {
        g_kidHistoryLoaded = true;
        std::string raw; JVal v;
        g_kidHistory = ReadAll(KidHistoryPath(), raw) && JParse(FromUtf8(raw), v) && v.t == JVal::Arr ? std::move(v) : JVal::A();
    }
    return g_kidHistory;
}
static void SaveKidHistory() { WriteFileAtomic(KidHistoryPath(), ToUtf8(KidHistory().dump())); }
static void KidHistoryAdd(const Tab* t) {
    if (!KidMode() || !t) return;
    std::wstring l = Lower(t->url);
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) return;
    JVal& h = KidHistory();
    double now = (double)time(nullptr);
    if (!h.a.empty() && h.a.back().str(L"url") == t->url) { h.a.back().set(L"time", JVal::N(now)); SaveKidHistory(); return; }
    JVal e = JVal::O();
    e.set(L"time", JVal::N(now)); e.set(L"url", JVal::S(t->url)); e.set(L"title", JVal::S(t->title.substr(0, 300)));
    h.push(std::move(e));
    if (h.a.size() > 3000) h.a.erase(h.a.begin(), h.a.begin() + (h.a.size() - 3000));
    SaveKidHistory();
}
static void KidHistoryTitle(const Tab* t) {
    if (!KidMode() || !t || t->title.empty()) return;
    JVal& h = KidHistory();
    for (size_t i = h.a.size(), n = 0; i-- > 0 && n < 20; ++n)
        if (h.a[i].str(L"url") == t->url) {
            if (h.a[i].str(L"title") != t->title) { h.a[i].set(L"title", JVal::S(t->title.substr(0, 300))); SaveKidHistory(); }
            return;
        }
}

static int KidAskCount();
static void AccountDecorate(JVal& s);
static void PrivacyDecorate(JVal& s);
static void KidDecorate(JVal& s) {
    s.set(L"kidHash", JVal::S(L"")); s.set(L"kidSalt", JVal::S(L""));
    PrivacyDecorate(s);
    s.set(L"kidReady", JVal::B(!g_settings.str(L"kidHash").empty()));
    s.set(L"kidParent", JVal::B(ParentActive()));
    s.set(L"kidAlerts", JVal::N(KidAlertCount()));
    s.set(L"kidLockWait", JVal::N(KidLockWait()));
    s.set(L"codeActive", JVal::B(CodeActive()));
    s.set(L"kidAsks", JVal::N(KidAskCount()));
    JVal st = JVal::A();
    for (auto& k : kKidStarter) {
        JVal o = JVal::O(); o.set(L"host", JVal::S(k.host)); o.set(L"name", JVal::S(k.name)); o.set(L"about", JVal::S(k.about)); st.push(std::move(o));
    }
    s.set(L"kidStarter", st);
    AccountDecorate(s);
    FamilyDecorate(s);
}

static JVal g_tileIcons; static bool g_tileIconsLoaded = false;
static std::vector<std::wstring> g_tileIconFetching;
static std::wstring TileIconPath() { return g_dataDir + L"\\tileicons.json"; }
static JVal& TileIcons() {
    if (!g_tileIconsLoaded) { g_tileIconsLoaded = true; LoadJson(TileIconPath(), g_tileIcons); if (g_tileIcons.t != JVal::Obj) g_tileIcons = JVal::O(); }
    return g_tileIcons;
}
static std::wstring ImageDataUrl(const std::string& b) {
    const wchar_t* type = nullptr;
    auto u = [&](size_t i) { return i < b.size() ? (unsigned char)b[i] : 0u; };
    if (b.size() > 8 && u(0) == 0x89 && u(1) == 0x50 && u(2) == 0x4E && u(3) == 0x47) type = L"image/png";
    else if (b.size() > 6 && u(0) == 0 && u(1) == 0 && u(2) == 1 && u(3) == 0) type = L"image/x-icon";
    else if (b.size() > 3 && u(0) == 0xFF && u(1) == 0xD8 && u(2) == 0xFF) type = L"image/jpeg";
    else if (b.size() > 6 && !memcmp(b.data(), "GIF8", 4)) type = L"image/gif";
    if (!type) return L"";
    DWORD n = 0;
    CryptBinaryToStringW((const BYTE*)b.data(), (DWORD)b.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
    std::wstring b64(n, 0);
    CryptBinaryToStringW((const BYTE*)b.data(), (DWORD)b.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &n);
    b64.resize(n);
    return L"data:" + std::wstring(type) + L";base64," + b64;
}
static std::wstring TileIcon(const std::wstring& url) {
    std::wstring vid = IsYouTubeVideoHost(Lower(HostOf(url))) ? YouTubeVideoId(url) : L"";
    std::wstring host = vid.empty() ? HostOf(url) : L"yt:" + vid;
    const JVal* o = TileIcons().get(host);
    std::wstring icon = o ? o->str(L"icon") : L"";
    bool stale = !o || (icon.empty() && (double)time(nullptr) - o->num(L"at") > 7 * 86400);
    if (stale && std::find(g_tileIconFetching.begin(), g_tileIconFetching.end(), host) == g_tileIconFetching.end()) {
        g_tileIconFetching.push_back(host);
        std::thread([host, vid] {
            std::wstring icon;
            if (!vid.empty()) {
                std::string b;
                if (HttpsGet(L"i.ytimg.com", (L"/vi/" + vid + L"/mqdefault.jpg").c_str(), b, L"", nullptr, 300 * 1024)) icon = ImageDataUrl(b);
            }
            std::vector<std::wstring> hosts;
            if (vid.empty()) { hosts.push_back(host); if (!StartsWith(host, L"www.")) hosts.push_back(L"www." + host); }
            for (auto& h : hosts) {
                for (auto p : {L"/apple-touch-icon.png", L"/apple-touch-icon-precomposed.png", L"/favicon.ico"}) {
                    std::string b;
                    if (HttpsGet(h.c_str(), p, b, L"", nullptr, 300 * 1024)) icon = ImageDataUrl(b);
                    if (!icon.empty()) break;
                }
                if (!icon.empty()) break;
            }
            RunLater([host, icon] {
                g_tileIconFetching.erase(std::remove(g_tileIconFetching.begin(), g_tileIconFetching.end(), host), g_tileIconFetching.end());
                JVal o = JVal::O(); o.set(L"icon", JVal::S(icon)); o.set(L"at", JVal::N((double)time(nullptr)));
                TileIcons().set(host, o);
                WriteFileAtomic(TileIconPath(), ToUtf8(TileIcons().dump()));
            });
        }).detach();
    }
    return icon;
}

static bool KidSearchApproved() { return KidMode() && SiteListed(L"kidAllowSites", L"kiddle.co"); }
static std::string KidSearchMode() {
    if (!KidMode()) return "\"web\"";
    if (!g_settings.boolean(L"kidOnlyAllowed", true)) return "\"web\"";
    return KidSearchApproved() ? "\"kiddle\"" : "\"\"";
}
static JVal KidTiles() {
    JVal a = JVal::A();
    auto add = [&](const std::wstring& url, const std::wstring& name) {
        JVal o = JVal::O(); o.set(L"url", JVal::S(url)); o.set(L"name", JVal::S(name));
        o.set(L"icon", JVal::S(TileIcon(url)));
        a.push(std::move(o));
    };
    for (auto& h : KeepSites(L"kidAllowSites")) {
        std::wstring name = h;
        for (auto& k : kKidStarter) if (h == k.host) name = k.name;
        add(L"https://" + h + L"/", name);
    }
    const JVal* names = g_settings.get(L"kidPageNames");
    for (auto& e : KidPages()) {
        std::wstring name = names && names->t == JVal::Obj && names->get(e) ? names->get(e)->s
                          : StartsWith(e, L"youtube.com/watch") ? L"Video" : e;
        add(L"https://" + (StartsWith(e, L"youtube.com/") ? L"www." + e : e), name);
    }
    if (a.a.empty() && !g_settings.boolean(L"kidOnlyAllowed", true))
        for (auto& k : kKidStarter) if (std::wstring(k.host) != L"kiddle.co") add(L"https://" + std::wstring(k.host) + L"/", k.name);
    return a;
}
static std::string KidTilesJson() {
    if (!KidMode()) return "null";
    std::string j = ToUtf8(KidTiles().dump()), out;
    for (char c : j) { if (c == 0x3C) { out += (char)92; out += "u003c"; } else out += c; }
    return out;
}

struct KidBlock { std::wstring url; std::vector<KidReason> reasons; bool dns = false; bool asked = false; };
static std::map<int, KidBlock> g_kidBlocks;

static std::wstring HtmlEsc(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'<') o += L"&lt;"; else if (c == L'>') o += L"&gt;"; else if (c == L'&') o += L"&amp;";
        else if (c == L'"') o += L"&quot;"; else if (c == L'\'') o += L"&#39;"; else o += c;
    }
    return o;
}

static std::vector<int> g_kidOwnNav;
static void ShowOwnPage(Tab* t, const std::wstring& html) {
    if (!t || !t->wv) return;
    g_kidOwnNav.push_back(t->id);
    t->wv->NavigateToString(html.c_str());
}

static bool OnlyApproval(const std::vector<KidReason>& rs);
static std::wstring KidBlockHtml(const KidBlock& b, bool details) {
    std::wstring items;
    for (auto& r : b.reasons) {
        items += L"<li><b>" + HtmlEsc(r.neutral) + L"</b>";
        if (details) items += L"<span>" + HtmlEsc(r.detail) + L"</span>";
        items += L"</li>";
    }
    std::wstring addr = details ? L"<p class=addr>" + HtmlEsc(b.url) + L"</p>" : L"";
    std::wstring note = details
        ? L"<p class=note>Parent view. Allow the site from the bar above, or review all blocks in Settings, Kid mode.</p>"
        : b.dns ? L"<p class=note>This one stays blocked.</p>"
                : L"<p class=note>Want it? Tap \"Ask a parent\" at the top.</p>";
    if (!KidMode()) note = L"<p class=note>Safe browsing is on. If this is a mistake, allow the site from the bar above.</p>";
    std::wstring out;
    if (KidMode()) {
        out = L"<div class=go><button class=back onclick=\"history.length>1?history.back():location.href='" + std::wstring(kNewTabUrl) +
              L"'\"><i>&#xE72B;</i>Go back</button><a class=home href=\"" + std::wstring(kNewTabUrl) + L"\"><i>&#xE80F;</i>My sites</a></div>";
        JVal tiles = KidTiles();
        if (!tiles.a.empty()) {
            out += L"<p class=pick>Or pick one of your sites:</p><nav class=tiles>";
            size_t n = 0;
            for (auto& t : tiles.a) {
                if (++n > 8) break;
                std::wstring name = t.str(L"name"), icon = t.str(L"icon");
                std::wstring pic = !icon.empty() ? L"<img alt=\"\" src=\"" + HtmlEsc(icon) + L"\">" : L"<em>" + HtmlEsc(name.substr(0, 1)) + L"</em>";
                out += L"<a class=t href=\"" + HtmlEsc(t.str(L"url")) + L"\">" + pic + L"<span>" + HtmlEsc(name) + L"</span></a>";
            }
            out += L"</nav>";
        }
    }
    return LR"(<!DOCTYPE html><html><head><meta charset="utf-8"><title>Blocked</title><style>
html{color-scheme:dark}body{margin:0;min-height:100vh;display:grid;place-items:center;background:#111116;color:#e8e8ee;
font:14px "Segoe UI Variable Text","Segoe UI",sans-serif}.c{max-width:560px;padding:32px}
.ic{width:56px;height:56px;border-radius:16px;background:linear-gradient(#2a2a34,#17171d);display:grid;place-items:center;
font:26px "Segoe Fluent Icons","Segoe MDL2 Assets";color:#a99bff;margin-bottom:18px}h1{font:600 22px "Segoe UI Variable Display","Segoe UI",sans-serif;margin:0 0 6px}
p{color:#a4a4b0;line-height:1.5;margin:0 0 16px}ul{list-style:none;padding:0;margin:0 0 18px;border:1px solid #2a2a33;border-radius:12px;overflow:hidden}
li{padding:12px 14px;background:#18181e;border-top:1px solid #24242c}li:first-child{border-top:0}li b{display:block;font-weight:600}
li span{display:block;color:#b9b3ff;margin-top:3px;word-break:break-all}
.go{display:flex;gap:12px;margin:22px 0 8px}.go button,.go a{flex:1;display:flex;align-items:center;justify-content:center;gap:10px;height:56px;border-radius:14px;
font:600 17px "Segoe UI Variable Text","Segoe UI",sans-serif;text-decoration:none;cursor:pointer;border:1px solid #33333d;background:#1d1d24;color:#ececf1}
.go .home{background:#8b7cff;border-color:#8b7cff;color:#0d0d12}.go i{font:normal 20px "Segoe Fluent Icons","Segoe MDL2 Assets"}
.go button:hover,.go a:hover{filter:brightness(1.12)}.pick{margin:18px 0 10px;color:#c9c9d4;font-size:15px}
.tiles{display:grid;grid-template-columns:repeat(4,1fr);gap:10px}.t{display:flex;flex-direction:column;align-items:center;gap:8px;padding:14px 6px 10px;
border-radius:14px;background:#18181e;border:1px solid #2a2a33;color:#ececf1;text-decoration:none;font-size:12.5px;text-align:center}
.t:hover{border-color:#8b7cff}.t img,.t em{width:48px;height:48px;border-radius:13px;background:#fff;object-fit:contain;padding:5px;box-sizing:border-box}
.t em{display:grid;place-items:center;font:600 22px "Segoe UI",sans-serif;font-style:normal;background:#8b7cff;color:#fff}.addr{font:12.5px Consolas,monospace;color:#c9c9d4;word-break:break-all;
background:#18181e;border:1px solid #2a2a33;border-radius:8px;padding:8px 10px}.note{font-size:12.5px}</style></head><body><div class=c>
<div class=ic>&#xE72E;</div><h1>)" + std::wstring(KidMode() && !details && OnlyApproval(b.reasons) ? L"This page isn't on your list" : L"This page is blocked") + L"</h1><p>"
        + std::wstring(KidMode() && !details ? L"Here's why:" : KidMode() ? L"Kid mode is on. Here's why this page was blocked:" : L"Safe browsing is on. Here's why this page was blocked:") + L"</p>"
        + addr + L"<ul>" + items + L"</ul>" + note + out + L"</div></body></html>";
}

static void SendKidBar(int tab) {
    auto it = g_kidBlocks.find(tab);
    JVal m = JVal::O();
    m.set(L"tab", JVal::N(tab));
    if (it == g_kidBlocks.end()) { m.set(L"type", JVal::S(L"kidClear")); Send(m); return; }
    m.set(L"type", JVal::S(L"kidBlocked"));
    m.set(L"parent", JVal::B(SeesDetails()));
    m.set(L"adult", JVal::B(!KidMode()));
    m.set(L"locked", JVal::B(SafeLocked()));
    m.set(L"site", JVal::S(SeesDetails() ? SiteOf(HostOf(it->second.url)) : L""));
    m.set(L"dns", JVal::B(it->second.dns));
    std::wstring url = it->second.url, vid = YouTubeVideoId(url);
    bool http = StartsWith(Lower(url), L"https://") || StartsWith(Lower(url), L"http://");
    m.set(L"canPage", JVal::B(KidMode() && http && UrlPath(url) != L"/"));
    m.set(L"canChannel", JVal::B(KidMode() && (!vid.empty() || !ChannelEntryFromPath(UrlPath(url)).empty()) && IsYouTubeVideoHost(Lower(HostOf(url)))));
    m.set(L"canAsk", JVal::B(KidMode() && http && !it->second.dns));
    m.set(L"asked", JVal::B(it->second.asked));
    Send(m);
}

static void RenderKidBlock(int tab) {
    auto it = g_kidBlocks.find(tab);
    Tab* t = FindTab(tab);
    if (it == g_kidBlocks.end() || !t || !t->wv) return;
    ShowOwnPage(t, KidBlockHtml(it->second, SeesDetails()));
    SendKidBar(tab);
}

static void ShowKidBlock(int tab, const std::wstring& url, const std::vector<KidReason>& reasons, bool dns = false, bool shown = false) {
    if (!FindTab(tab) || reasons.empty()) return;
    g_kidBlocks[tab] = KidBlock{url, reasons, dns};
    if (KidMode()) KidLog(url, reasons, shown);
    RenderKidBlock(tab);
}

static bool OnlyApproval(const std::vector<KidReason>& rs) {
    for (auto& r : rs) if (!r.approval) return false;
    return !rs.empty();
}
static bool NeedsChannelLookup(const std::wstring& url, const std::vector<KidReason>& rs) {
    std::wstring vid = YouTubeVideoId(url);
    return !vid.empty() && OnlyApproval(rs) && !g_ytChannel.count(vid) && HasChannelEntries();
}
static void LookUpChannel(int tab, const std::wstring& url) {
    std::wstring vid = YouTubeVideoId(url);
    if (vid.empty()) return;
    std::thread([tab, url, vid] {
        std::string body; JVal v;
        std::wstring path = L"/oembed?format=json&url=" + UrlEncode(L"https://www.youtube.com/watch?v=" + vid);
        std::wstring chan, name;
        if (HttpsGet(L"www.youtube.com", path.c_str(), body, L"") && JParse(FromUtf8(body), v)) {
            std::wstring au = v.str(L"author_url");
            if (StartsWith(Lower(au), L"https://www.youtube.com/")) chan = ChannelEntryFromPath(UrlPath(au));
            if (!chan.empty()) chan = chan.substr(11);
            name = v.str(L"author_name").substr(0, 100);
        }
        RunLater([tab, url, vid, chan, name] {
            g_ytChannel[vid] = chan; g_ytChannelName[vid] = name;
            Tab* t = FindTab(tab);
            if (!t || !t->wv) return;
            auto reasons = KidCheckUrl(url);
            if (reasons.empty()) { if (t->url != url) t->wv->Navigate(url.c_str()); }
            else ShowKidBlock(tab, url, reasons);
        });
    }).detach();
}

static std::wstring UnwrapRedirect(const std::wstring& url) {
    std::wstring host = Lower(HostOf(url));
    bool google = StartsWith(host, L"www.google.") || StartsWith(host, L"google.");
    if (!google || UrlPath(url) != L"/url") return L"";
    std::wstring t = QueryParam(url, L"q");
    if (t.empty()) t = QueryParam(url, L"url");
    std::wstring l = Lower(t);
    return StartsWith(l, L"https://") || StartsWith(l, L"http://") ? t : L"";
}

static bool KidNavigation(int tab, const std::wstring& uri, ICoreWebView2NavigationStartingEventArgs* a) {
    if (!Filtering()) return false;
    if (StartsWith(Lower(uri), L"data:")) {
        auto own = std::find(g_kidOwnNav.begin(), g_kidOwnNav.end(), tab);
        if (own != g_kidOwnNav.end()) { g_kidOwnNav.erase(own); return false; }
    }
    auto reasons = KidCheckUrl(uri);
    if (!reasons.empty()) {
        a->put_Cancel(TRUE);
        if (NeedsChannelLookup(uri, reasons)) { RunLater([tab, uri] { LookUpChannel(tab, uri); }); return true; }
        RunLater([tab, uri, reasons] { ShowKidBlock(tab, uri, reasons); });
        return true;
    }
    if (g_kidBlocks.erase(tab)) RunLater([tab] { SendKidBar(tab); });
    return false;
}

static void KidSourceChanged(int tab, const std::wstring& url) {
    if (!KidMode()) return;
    std::wstring l = Lower(url);
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) return;
    if (StartsWith(url, kOrigin)) return;
    auto reasons = KidCheckUrl(url);
    if (reasons.empty()) return;
    if (NeedsChannelLookup(url, reasons)) { LookUpChannel(tab, url); return; }
    ShowKidBlock(tab, url, reasons);
}

static bool FrameFitsPage(const std::wstring& frame, const std::wstring& page) {
    if (page.empty() || KidApproved(page) == KA_NONE) return false;
    std::wstring fh = Lower(HostOf(frame));
    if (SiteOf(fh) == SiteOf(Lower(HostOf(page))) || IsYouTubeEmbed(frame)) return true;
    std::wstring path = UrlPath(frame);
    return (fh == L"www.google.com" && StartsWith(path, L"/recaptcha/")) || fh == L"www.recaptcha.net" ||
           fh == L"challenges.cloudflare.com" || fh == L"newassets.hcaptcha.com" || fh == L"js.hcaptcha.com";
}
static void KidHookFrames(Tab* t) {
    EventRegistrationToken tok;
    const int id = t->id;
    t->wv->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
            InWin in(WinOfTab(id));
            if (!Filtering()) return S_OK;
            LPWSTR v; a->get_Uri(&v); std::wstring uri = Take(v);
            std::wstring l = Lower(uri);
            if (l == L"about:blank" || l == L"about:srcdoc" || StartsWith(l, L"data:") || StartsWith(l, L"blob:")) return S_OK;
            auto rs = KidCheckUrl(uri);
            if (rs.empty()) return S_OK;
            Tab* t = FindTab(id);
            if (OnlyApproval(rs) && t && FrameFitsPage(uri, t->url)) return S_OK;
            a->put_Cancel(TRUE);
            return S_OK;
        }).Get(), &tok);
    ComPtr<ICoreWebView2_11> w11;
    if (KidMode() && SUCCEEDED(t->wv.As(&w11)))
        w11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) {
                ComPtr<ICoreWebView2ContextMenuItemCollection> items;
                if (FAILED(a->get_MenuItems(&items))) return S_OK;
                UINT32 n = 0; items->get_Count(&n);
                for (UINT32 i = n; i-- > 0;) {
                    ComPtr<ICoreWebView2ContextMenuItem> it; LPWSTR name = nullptr;
                    if (FAILED(items->GetValueAtIndex(i, &it)) || FAILED(it->get_Name(&name))) continue;
                    std::wstring nm = Take(name);
                    for (auto bad : {L"saveAs", L"print", L"saveImageAs", L"saveLinkAs", L"saveMediaAs", L"saveFrameAs", L"inspectElement",
                                     L"share", L"webCapture", L"createQrCode", L"openLinkInNewWindow", L"copyImageLocation"})
                        if (nm == bad) { items->RemoveValueAtIndex(i); break; }
                }
                return S_OK;
            }).Get(), &tok);
}

static void KidDnsCheck(int tab, const std::wstring& url) {
    if (!Filtering()) return;
    std::wstring host = HostOf(url);
    if (host.empty()) return;
    std::thread([tab, url, host] {
        std::string body;
        if (!HttpsGet(L"dns.google", (L"/resolve?type=A&name=" + UrlEncode(host)).c_str(), body, L"")) return;
        JVal v;
        bool exists = JParse(FromUtf8(body), v) && v.num(L"Status", -1) == 0 && v.get(L"Answer") && v.get(L"Answer")->t == JVal::Arr && !v.get(L"Answer")->a.empty();
        if (!exists) return;
        RunLater([tab, url, host] {
            Tab* t = FindTab(tab);
            if (!t || t->url != url) return;
            ShowKidBlock(tab, url, {{L"The family DNS filter refused this address",
                L"CleanBrowsing Family Filter blocked " + host + L". The address exists (checked with Google Public DNS), so it was filtered on purpose, not mistyped."}}, true);
        });
    }).detach();
}

static void KidPageReport(int tab, const std::wstring& url, const JVal& m) {
    if (!KidMode() || KidApproved(url) == KA_PAGE) return;
    std::vector<KidReason> rs;
    if (const JVal* f = m.get(L"found"); f && f->t == JVal::Arr)
        for (auto& x : f->a) {
            if (x.t != JVal::Arr || x.a.empty()) continue;
            std::wstring kind = x.a[0].s, v1 = x.a.size() > 1 ? x.a[1].s.substr(0, 160) : L"", v2 = x.a.size() > 2 ? x.a[2].s.substr(0, 200) : L"";
            if (kind == L"rating") rs.push_back({L"The page labels itself as adult content", L"Page label: rating = \"" + v1 + L"\""});
            else if (kind == L"title") {
                bool bad = false;
                for (auto w : kKidQueryWords) if (Lower(v1) == w) bad = true;
                if (bad) rs.push_back({L"The page title contains a blocked word", L"Word \"" + v1 + L"\" in the title \"" + v2 + L"\""});
            }
        }
    if (rs.empty()) return;
    rs.push_back({L"The page was open for a moment before this check blocked it", L"Review this alert: the child may have seen part of the page."});
    ShowKidBlock(tab, url, rs, false, true);
}

static const wchar_t* kKidScript = LR"JS((() => {
  const wv = window.chrome && window.chrome.webview;
  if (!wv || window.top !== window) return;
  const post = wv.postMessage.bind(wv);
  const words = /\b(porn|porno|pornhub|xxx|hentai|nsfw|nude|nudes|naked|boobs|tits|pussy|onlyfans|rule34|r34|erotic|sexy|sex|xvideos|xnxx|fetish|milf)\b/i;
  let sent = false;
  const check = () => {
    if (sent) return;
    const found = [];
    for (const m of document.querySelectorAll("meta[name]")) {
      if (m.name.toLowerCase() !== "rating") continue;
      const c = (m.content || "").trim();
      if (/adult|mature|RTA-5042-1996-1400-1577-RTA|restricted|18\+/i.test(c)) found.push(["rating", c]);
    }
    const t = document.title || "", w = t.match(words);
    if (w) found.push(["title", w[1], t]);
    if (found.length) { sent = true; post({ umbra: "kid", found }); }
  };
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", check, { once: true }); else check();
  setTimeout(check, 2500); setTimeout(check, 8000);
})();
)JS";

static void KidLogDownload(const std::wstring& pageUrl, const std::wstring& name) {
    KidLog(pageUrl, {{L"A program download was blocked", L"File: " + name}});
}

static void KidForgetTab(int tab) { g_kidBlocks.erase(tab); }
static bool KidBlockedAddress(int tab, std::wstring& shown) {
    auto it = g_kidBlocks.find(tab);
    if (it == g_kidBlocks.end()) return false;
    shown = SeesDetails() ? it->second.url : L"";
    return true;
}

static void AddPageApproval(const std::wstring& entry, const std::wstring& label) {
    if (entry.empty() || !ValidPageList(entry)) return;
    auto pages = KidPages();
    if (std::find(pages.begin(), pages.end(), entry) == pages.end()) {
        std::wstring cur = Trim(g_settings.str(L"kidAllowPages"));
        g_settings.set(L"kidAllowPages", JVal::S(cur.empty() ? entry : cur + L", " + entry));
    }
    if (!label.empty()) {
        JVal names = g_settings.get(L"kidPageNames") && g_settings.get(L"kidPageNames")->t == JVal::Obj ? *g_settings.get(L"kidPageNames") : JVal::O();
        names.set(entry, JVal::S(label.substr(0, 120)));
        g_settings.set(L"kidPageNames", names);
    }
    SaveSettings();
}
static void KidApprove(const std::wstring& url, const std::wstring& scope, const std::wstring& title, std::function<void(bool, std::wstring)> done) {
    std::wstring host = Lower(HostOf(url));
    if (host.empty()) { done(false, L"That address can't be approved."); return; }
    if (scope == L"page") {
        AddPageApproval(PageEntry(url), title);
        done(true, L"Approved this page.");
    } else if (scope == L"channel") {
        std::wstring chan = ChannelEntryFromPath(UrlPath(url)), vid = YouTubeVideoId(url);
        if (!chan.empty()) { AddPageApproval(chan, chan.substr(12) + L" on YouTube"); done(true, L"Approved the channel."); return; }
        if (vid.empty()) { done(false, L"That isn't a YouTube video."); return; }
        auto known = g_ytChannel.find(vid);
        if (known != g_ytChannel.end() && !known->second.empty()) {
            AddPageApproval(L"youtube.com" + known->second, g_ytChannelName[vid] + L" on YouTube");
            done(true, L"Approved " + g_ytChannelName[vid] + L".");
            return;
        }
        std::thread([url, vid, done] {
            std::string body; JVal v; std::wstring chan, name;
            std::wstring path = L"/oembed?format=json&url=" + UrlEncode(L"https://www.youtube.com/watch?v=" + vid);
            if (HttpsGet(L"www.youtube.com", path.c_str(), body, L"") && JParse(FromUtf8(body), v)) {
                std::wstring au = v.str(L"author_url");
                if (StartsWith(Lower(au), L"https://www.youtube.com/")) chan = ChannelEntryFromPath(UrlPath(au));
                name = v.str(L"author_name").substr(0, 100);
            }
            RunLater([vid, chan, name, done] {
                if (chan.empty()) { done(false, L"Couldn't find the video's channel. Approve the video instead."); return; }
                g_ytChannel[vid] = chan.substr(11); g_ytChannelName[vid] = name;
                AddPageApproval(chan, (name.empty() ? chan.substr(12) : name) + L" on YouTube");
                done(true, L"Approved " + (name.empty() ? chan.substr(12) : name) + L".");
            });
        }).detach();
    } else {
        std::wstring site = SiteOf(host);
        if (site.empty() || !ValidKeepList(site)) { done(false, L"That address can't be approved."); return; }
        AddToList(L"kidAllowSites", site); SaveSettings();
        done(true, L"Approved " + site + L".");
    }
}
static void KidAskDone(double when) {
    JVal log = LoadKidLog();
    bool changed = false;
    for (auto& e : log.a) if (e.boolean(L"ask") && e.num(L"time") == when && !e.boolean(L"done")) { e.set(L"done", JVal::B(true)); changed = true; }
    if (changed) { WriteFileAtomic(KidLogPath(), ToUtf8(log.dump())); FamilyDone(when); }
}
static int KidAskCount() {
    int n = 0;
    for (auto& e : LoadKidLog().a) if (e.boolean(L"ask") && !e.boolean(L"done")) ++n;
    return n;
}

static void KidSendState() { SendSettingsState(); for (auto& kv : g_kidBlocks) RenderKidBlock(kv.first); }
static void ParentTick() {
    static bool was = false;
    bool now = CodeActive();
    if (now == was) return;
    was = now;
    if (!now) { g_parentUntil = 0; FamilyLock(); KidSendState(); }
}

static void KidMessage(const std::wstring& type, const JVal& m) {
    auto reply = [](bool ok, const std::wstring& text) {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidResult")); r.set(L"ok", JVal::B(ok)); r.set(L"text", JVal::S(text)); Send(r);
    };
    const bool parent = KidMode() ? ParentActive() : !SafeLocked();
    if (type == L"kidSetCode") {
        if (!parent) return;
        std::wstring pass = m.str(L"pass");
        if (pass.size() < 6) { reply(false, L"Use at least 6 characters."); uc::Wipe(pass); return; }
        if (!FamilyRewrap(pass)) { reply(false, L"Enter the current family code first: this device's family key is sealed with it."); uc::Wipe(pass); return; }
        uc::Bytes salt = uc::Random(16);
        std::string h = KidHash(pass, salt);
        uc::Wipe(pass);
        if (h.empty()) { reply(false, L"Couldn't save the code."); return; }
        g_settings.set(L"kidSalt", JVal::S(FromUtf8(uc::B64(salt))));
        g_settings.set(L"kidHash", JVal::S(FromUtf8(h)));
        g_settings.set(L"kidLockouts", JVal::N(0)); g_settings.set(L"kidLockUntil", JVal::N(0));
        SaveSettings(); SendSettingsState();
        if (!KidMode()) g_parentUntil = GetTickCount64() + 10 * 60000;
        reply(true, L"Family code saved.");
    } else if (type == L"kidEnter") {
        if (KidMode() || g_settings.str(L"kidHash").empty()) return;
        if (g_settings.boolean(L"kidOnlyAllowed", true) && KeepSites(L"kidAllowSites").empty() && KidPages().empty()) {
            reply(false, L"Pick at least one site for your child first (Settings, Kid mode, Starter sites)."); return;
        }
        g_settings.set(L"kidMode", JVal::B(true));
        SaveSettings();
        Restart();
    } else if (type == L"kidUnlock") {
        std::wstring pass = m.str(L"pass");
        if (int w = KidLockWait()) { uc::Wipe(pass); reply(false, L"Too many tries. Try again in " + std::to_wstring((w + 59) / 60) + L" min."); SendSettingsState(); return; }
        bool ok = KidCheckPass(pass);
        if (ok) FamilyUnlock(pass);
        uc::Wipe(pass);
        if (!ok) { int w = KidLockWait(); reply(false, w ? L"Too many tries. Try again in " + std::to_wstring((w + 59) / 60) + L" min." : L"That code isn't right."); SendSettingsState(); return; }
        g_parentUntil = GetTickCount64() + 10 * 60000;
        reply(true, L"");
        KidSendState();
    } else if (type == L"kidLock") {
        g_parentUntil = 0;
        FamilyLock();
        KidSendState();
    } else if (type == L"kidAsk") {
        int tab = (int)m.num(L"tab");
        auto it = g_kidBlocks.find(tab);
        if (!KidMode() || it == g_kidBlocks.end() || it->second.dns || it->second.asked) return;
        it->second.asked = true;
        std::wstring title = HostOf(it->second.url) + UrlPath(it->second.url);
        for (auto& h : KidHistory().a) if (h.str(L"url") == it->second.url && !h.str(L"title").empty()) title = h.str(L"title");
        for (auto& e : LoadKidLog().a)
            if (e.boolean(L"ask") && !e.boolean(L"done") && e.str(L"url") == it->second.url) { reply(true, L"You already asked. A parent will see it."); SendKidBar(tab); return; }
        KidLog(it->second.url, it->second.reasons, false, title);
        reply(true, L"Asked. A parent will see your request.");
        SendKidBar(tab);
    } else if (type == L"kidGetHistory") {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidHistory")); r.set(L"entries", KidHistory()); Send(r);
    } else if (!parent) {
        return;
    } else if (type == L"kidExit") {
        if (!KidMode()) return;
        g_settings.set(L"kidMode", JVal::B(false));
        g_parentUntil = 0;
        SaveSettings();
        Restart();
    } else if (type == L"kidRemoveCode") {
        if (KidMode() || SafeLocked()) return;
        if (FamilyNeedsCode()) { reply(false, L"Leave the family first: this device's family key is sealed with the code."); return; }
        g_settings.set(L"kidHash", JVal::S(L"")); g_settings.set(L"kidSalt", JVal::S(L""));
        g_settings.set(L"safeLock", JVal::B(false));
        SaveSettings(); SendSettingsState();
    } else if (type == L"kidAllow") {
        if (SafeLocked()) { reply(false, L"Enter the code first."); return; }
        int tab = (int)m.num(L"tab");
        auto it = g_kidBlocks.find(tab);
        if (it == g_kidBlocks.end() || it->second.dns) return;
        std::wstring url = it->second.url, site = SiteOf(HostOf(url));
        if (site.empty()) return;
        if (!KidMode()) {
            AddToList(L"safeAllowSites", site); SaveSettings();
            g_kidBlocks.erase(it);
            SendKidBar(tab); SendSettingsState();
            if (Tab* t = FindTab(tab)) if (t->wv) t->wv->Navigate(url.c_str());
            return;
        }
        std::wstring title;
        for (auto& h : KidHistory().a) if (h.str(L"url") == url && !h.str(L"title").empty()) title = h.str(L"title");
        if (title.empty()) title = HostOf(url) + UrlPath(url);
        KidApprove(url, m.str(L"scope", L"site"), title, [tab, url, reply](bool ok, std::wstring text) {
            reply(ok, text);
            if (!ok) return;
            for (auto& e : LoadKidLog().a) if (e.boolean(L"ask") && e.str(L"url") == url) KidAskDone(e.num(L"time"));
            g_kidBlocks.erase(tab);
            SendKidBar(tab);
            if (Tab* t = FindTab(tab)) if (t->wv) t->wv->Navigate(url.c_str());
            g_parentUntil = 0; FamilyLock(); KidSendState();
        });
    } else if (type == L"kidAllowSite") {
        std::wstring url = m.str(L"url");
        double when = m.num(L"time", 0);
        if (!StartsWith(Lower(url), L"https://") && !StartsWith(Lower(url), L"http://")) return;
        std::wstring scope = m.str(L"scope", L"site");
        KidApprove(url, scope, m.str(L"title").substr(0, 120), [when, reply, url, scope](bool ok, std::wstring text) {
            reply(ok, text);
            if (ok && when) KidAskDone(when);
            if (ok) FamReopen(url, scope);
            JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidLog")); r.set(L"entries", LoadKidLog()); Send(r);
            SendSettingsState();
        });
    } else if (type == L"kidAskDone") {
        KidAskDone(m.num(L"time"));
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidLog")); r.set(L"entries", LoadKidLog()); Send(r);
        SendSettingsState();
    } else if (type == L"kidGetLog") {
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidLog")); r.set(L"entries", LoadKidLog());
        r.set(L"seen", JVal::N(g_settings.num(L"kidAlertsSeen", 0)));
        Send(r);
        g_settings.set(L"kidAlertsSeen", JVal::N((double)time(nullptr))); SaveSettings(); SendSettingsState();
    } else if (type == L"kidClearLog") {
        DeleteFileW(KidLogPath().c_str());
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidLog")); r.set(L"entries", JVal::A()); Send(r);
        SendSettingsState();
    } else if (type == L"kidClearHistory") {
        KidHistory() = JVal::A(); SaveKidHistory();
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"kidHistory")); r.set(L"entries", JVal::A()); Send(r);
    }
}
