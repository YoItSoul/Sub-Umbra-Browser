
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincrypt.h>
#include <wrl.h>
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <algorithm>
#include <thread>
#include <unordered_set>
#include <unordered_map>
#include <map>
#include <ctime>
#include <winhttp.h>
#include <wtsapi32.h>
#include <atomic>
#include <array>
#include <propsys.h>
#include <sddl.h>
#include <lm.h>
#include <filesystem>
#include <compressapi.h>
#include "vault.h"
#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include "json.h"
#include "resource.h"
#include "version.h"

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
using Microsoft::WRL::Make;

static const wchar_t* kOrigin    = L"https://umbra.invalid/";
static const wchar_t* kShellUrl  = L"https://umbra.invalid/shell";
static const wchar_t* kNewTabUrl = L"https://umbra.invalid/newtab";
static const wchar_t* kSearchUrl = L"https://umbra.invalid/search?q=";
static const wchar_t* kInsecureUrl = L"https://umbra.invalid/insecure?u=";
static const wchar_t* kProceedUrl = L"https://umbra.invalid/proceed?u=";
static const wchar_t* kProceedAlwaysUrl = L"https://umbra.invalid/proceed?always=1&u=";
static std::wstring g_wndClass = L"UmbraWindow";
static const wchar_t* kHostClass = L"UmbraContentHost";
static const wchar_t* kAppClass = L"UmbraApp";

enum : UINT { WM_APP_RUN = WM_APP + 1, WM_APP_TRAY = WM_APP + 2, WM_APP_TOR = WM_APP + 3, WM_APP_QUIT = WM_APP + 4 };
enum : UINT_PTR { TIMER_SLEEP = 1, TIMER_ENV_RETRY = 2, TIMER_SHOW = 3, TIMER_SAVE = 4, TIMER_CLOSE = 5, TIMER_VAULT = 6, TIMER_CLIP = 7, TIMER_KID = 8, TIMER_LOCK = 9, TIMER_TOR = 10, TIMER_UPDATE = 11, TIMER_IDENTITY = 12 };

struct Win {
    HWND hwnd = nullptr, host = nullptr;
    ComPtr<ICoreWebView2Controller> chromeCtrl;
    ComPtr<ICoreWebView2> chrome;
    int activeId = 0;
    bool uiReady = false, shown = false, showMax = false, fullscreen = false, f11 = false;
    bool drawerOpen = false;
    bool settingsPage = false;
    bool htmlFullscreen = false, focusChrome = false;
    double view[4] = {0, 0, 0, 0};
    double popup[4] = {0, 0, 0, 0};
    bool cutout = false;
    double strip = 40;
    bool closingTabs = false;
    WINDOWPLACEMENT prevPlacement{sizeof(WINDOWPLACEMENT)};
    LONG prevStyle = 0;
};

struct Tab {
    int id = 0;
    Win* win = nullptr;
    ComPtr<ICoreWebView2Controller> ctrl;
    ComPtr<ICoreWebView2> wv;
    std::wstring title, url, favicon, pendingUrl;
    bool loading = false, audio = false, muted = false, sleeping = false;
    double zoom = 1.0;
    bool creating = false, canBack = false, canFwd = false;
    ULONGLONG lastActive = 0;
    std::wstring upgradedFrom, upgradedTo, blockedHttp;
    UINT64 upgradeNavId = 0;
    int openerId = 0;
    std::wstring prevUrl;
    std::wstring pwState = L"none", identUser, identSite;
    std::wstring autoFilled;
    unsigned adsBlocked = 0;
    bool wellShown = false;
    std::wstring wellReturn;
    std::wstring pauseTarget;
    ULONGLONG pauseShown = 0; int pauseSecs = 10;
    std::wstring pausePass;
    std::wstring pauseToken;
    bool wdsiHelp = false;
    bool ghost = false;
    bool tor = false;
    std::wstring idpSite;
};
static bool KeepAwake(const Tab* t);
static bool KidMode();
static bool ParentActive();
static bool SafeLocked();
static bool Filtering();
static void KidDecorate(JVal& s);

static HINSTANCE g_inst;
static std::string Unpack(int id) {
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return {};
    const void* src = LockResource(LoadResource(g_inst, r));
    DWORD n = SizeofResource(g_inst, r);
    DECOMPRESSOR_HANDLE d = nullptr;
    if (!src || !n || !CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &d)) return {};
    SIZE_T need = 0;
    Decompress(d, src, n, nullptr, 0, &need);
    std::string out;
    if (need && need < (64u << 20)) {
        out.resize(need);
        if (!Decompress(d, src, n, out.data(), out.size(), &need) || need != out.size()) out.clear();
    }
    CloseDecompressor(d);
    return out;
}
const std::vector<std::string_view>& vault::WordList() {
    static const std::string raw = Unpack(IDR_WORDS);
    static const std::vector<std::string_view> words = [] {
        std::vector<std::string_view> w;
        size_t i = 0;
        while (i < raw.size()) {
            size_t e = raw.find(10 , i); if (e == std::string::npos) e = raw.size();
            std::string_view line(raw.data() + i, e - i);
            if (!line.empty() && line.back() == 13) line.remove_suffix(1);
            if (!line.empty() && line[0] != '#') {
                for (char c : line) if (c < 'a' || c > 'z') __fastfail(FAST_FAIL_FATAL_APP_EXIT);
                w.push_back(line);
            }
            i = e + 1;
        }
        return w;
    }();
    if (words.size() != kWordCount) __fastfail(FAST_FAIL_FATAL_APP_EXIT);
    return words;
}
static HWND g_app;
static std::vector<std::unique_ptr<Win>> g_wins, g_closedWins;
static Win* g_w = nullptr;
static Win* g_lastWin = nullptr;
static bool Alive(const Win* w) { for (auto& x : g_wins) if (x.get() == w) return true; return false; }
static Win* LastWin() { return Alive(g_lastWin) ? g_lastWin : g_wins.front().get(); }
static Win* WinOf(HWND h) { for (auto& w : g_wins) if (h && w->hwnd == h) return w.get(); return nullptr; }
struct InWin {
    Win* prev;
    explicit InWin(Win* w) : prev(g_w) { if (w) g_w = w; }
    ~InWin() { g_w = Alive(prev) ? prev : LastWin(); }
    InWin(const InWin&) = delete;
    InWin& operator=(const InWin&) = delete;
};
static ComPtr<ICoreWebView2Environment> g_env;
static ComPtr<ICoreWebView2Environment> g_ghostEnv;
static std::vector<std::unique_ptr<Tab>> g_tabs;
static int g_nextId = 1, g_envAttempt = 0;
static bool g_restarting = false, g_closing = false;
static std::wstring g_dataDir, g_uiDir, g_runningArgs, g_version;
static std::vector<std::wstring> g_closedStack, g_startUrls;
static JVal g_settings = JVal::O();
static JVal g_session = JVal::O();
static std::vector<std::wstring> g_httpAllowed;
static std::vector<std::wstring> g_origins;
static bool g_closeFinished = false;
static bool g_dev = false;
static bool HasEnv(const wchar_t* name) { return GetEnvironmentVariableW(name, nullptr, 0) > 0; }
static std::wstring EnvVar(const wchar_t* name) {
    std::wstring v(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
    v.resize(v.empty() ? 0 : GetEnvironmentVariableW(name, v.data(), (DWORD)v.size()));
    return v;
}
static int TestBare() { return g_dev ? _wtoi(EnvVar(L"UMBRA_TEST_BARE").c_str()) : 0; }
static void Mark(const char* what) {
    static int on = -1;
    if (on < 0) on = (g_dev && HasEnv(L"UMBRA_TEST_TRACE")) ? 1 : 0;
    if (!on) return;
    FILETIME c, e, k, u, now; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u); GetSystemTimePreciseAsFileTime(&now);
    ULONGLONG ms = ((((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime) - (((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime)) / 10000;
    FILE* f = nullptr;
    if (!_wfopen_s(&f, (g_dataDir + L"\\trace.txt").c_str(), L"a") && f) { fprintf(f, "%6llu %s\n", ms, what); fclose(f); }
}
static bool g_restarted = false;
static bool g_kidRun = false;
static bool g_kiosk = false;
static bool g_lockOn = false;
static bool g_kidShell = false;
static bool g_sessionEnding = false;
static std::vector<std::wstring> g_promptedSites;
static HWND g_vaultWnd = nullptr;
static bool g_vaultShown = false;
static Win* g_vaultWin = nullptr;
static ComPtr<ICoreWebView2Controller> g_vaultCtrl;
static void HideVault();
static void ApplyVaultCapture();

static std::wstring Take(LPWSTR p) { std::wstring s = p ? p : L""; if (p) CoTaskMemFree(p); return s; }

static std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static bool ReadAll(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{}; GetFileSizeEx(f, &sz);
    if (sz.QuadPart > 16 * 1024 * 1024) { CloseHandle(f); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD rd = 0; BOOL ok = ReadFile(f, out.data(), (DWORD)out.size(), &rd, nullptr);
    CloseHandle(f);
    out.resize(rd);
    return ok;
}
static void WriteAll(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0; WriteFile(f, data.data(), (DWORD)data.size(), &wr, nullptr);
    CloseHandle(f);
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}
static bool LoadJson(const std::wstring& path, JVal& out) {
    std::string raw; if (!ReadAll(path, raw)) return false;
    JVal v; if (!JParse(FromUtf8(raw), v) || v.t != JVal::Obj) return false;
    out = std::move(v); return true;
}
static bool StartsWith(const std::wstring& s, const std::wstring& p) { return s.compare(0, p.size(), p) == 0; }
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
static double Scale() { return g_w->hwnd ? GetDpiForWindow(g_w->hwnd) / 96.0 : 1.0; }

static void RunLater(std::function<void()> fn) {
    Win* w = g_w;
    auto* job = new std::function<void()>([w, fn = std::move(fn)] { InWin in(Alive(w) ? w : nullptr); fn(); });
    if (!PostMessageW(g_app, WM_APP_RUN, 0, (LPARAM)job)) delete job;
}

static std::wstring UrlEncode(const std::wstring& w) {
    static const char* hx = "0123456789ABCDEF";
    std::string u = ToUtf8(w), o;
    for (unsigned char c : u) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; }
    }
    return FromUtf8(o);
}
static std::wstring UrlDecode(const std::wstring& w) {
    std::string u = ToUtf8(w), o;
    for (size_t i = 0; i < u.size(); ++i) {
        if (u[i] == '%' && i + 2 < u.size() && isxdigit((unsigned char)u[i + 1]) && isxdigit((unsigned char)u[i + 2])) {
            o += (char)strtol(u.substr(i + 1, 2).c_str(), nullptr, 16); i += 2;
        } else o += u[i];
    }
    return FromUtf8(o);
}

static void SettingsDefaults() {
    auto def = [](const wchar_t* k, JVal v) { if (!g_settings.get(k)) g_settings.set(k, std::move(v)); };
    def(L"searchEngine", JVal::S(L"google"));
    def(L"customSearch", JVal::S(L""));
    def(L"startup", JVal::S(L"restore"));
    def(L"newTabUrl", JVal::S(L""));
    def(L"downloadFolder", JVal::S(L""));
    def(L"trackingPrevention", JVal::N(2));
    def(L"smartScreen", JVal::B(false));
    def(L"offerSave", JVal::B(true));
    def(L"bookmarksBar", JVal::B(true));
    def(L"httpAllowSites", JVal::S(L""));
    def(L"fillLogins", JVal::B(true));
    def(L"suggestPasswords", JVal::B(true));
    def(L"blockNotifications", JVal::B(false));
    def(L"adBlock", JVal::B(true));
    def(L"adAllowSites", JVal::S(L""));
    def(L"awakeSites", JVal::S(L""));
    def(L"unloadMinutes", JVal::N(60));
    def(L"cacheLimitMb", JVal::N(250));
    def(L"autoUpdate", JVal::B(true));
    def(L"preconnect", JVal::B(true));
    def(L"addressSuggest", JVal::B(true));
    def(L"popupBlock", JVal::B(true));
    def(L"popupAllowSites", JVal::S(L""));
    def(L"stripTracking", JVal::B(true));
    def(L"hideLocalIp", JVal::B(true));
    def(L"hardenedJs", JVal::B(false));
    def(L"downloadGuard", JVal::B(true));
    def(L"lowMemoryUnload", JVal::B(true));
    def(L"kidMode", JVal::B(false));
    def(L"kidHash", JVal::S(L""));
    def(L"kidSalt", JVal::S(L""));
    def(L"kidOnlyAllowed", JVal::B(true));
    def(L"kidAllowPages", JVal::S(L""));
    def(L"kidPageNames", JVal::O());
    def(L"kidScreenLock", JVal::B(true));
    def(L"kidAccount", JVal::B(false));
    def(L"kidBlockSocial", JVal::B(true));
    def(L"kidAllowSites", JVal::S(L""));
    def(L"kidBlockSites", JVal::S(L""));
    def(L"kidAlertsSeen", JVal::N(0));
    def(L"kidLockUntil", JVal::N(0));
    def(L"kidLockouts", JVal::N(0));
    def(L"kidAge", JVal::S(L"6to12"));
    def(L"kidDailyMinutes", JVal::N(120));
    def(L"kidWeekendMinutes", JVal::N(180));
    def(L"kidBedtimeOn", JVal::B(true));
    def(L"kidScreensOff", JVal::S(L"20:00"));
    def(L"kidScreensOn", JVal::S(L"07:00"));
    def(L"kidBreakEvery", JVal::N(30));
    def(L"kidBreakMinutes", JVal::N(5));
    def(L"kidPauseSites", JVal::S(L"youtube.com, tiktok.com, instagram.com, twitch.tv, roblox.com"));
    def(L"kidHideFeeds", JVal::B(true));
    def(L"kidGrayscale", JVal::S(L"off"));
    def(L"kidGrayAmount", JVal::N(100));
    def(L"kidEveningDim", JVal::B(true));
    def(L"kidZoom", JVal::N(100));
    def(L"safeMode", JVal::B(false));
    def(L"safeLock", JVal::B(false));
    def(L"safeAllowSites", JVal::S(L""));
    def(L"focusCalm", JVal::B(false));
    def(L"focusPause", JVal::B(false));
    def(L"focusPauseSites", JVal::S(L"youtube.com, tiktok.com, instagram.com, facebook.com, x.com, reddit.com"));
    def(L"focusDailyMinutes", JVal::N(0));
    def(L"focusGrayscale", JVal::S(L"off"));
    def(L"focusGrayAmount", JVal::N(100));
    def(L"focusWindDown", JVal::S(L"22:00"));
    def(L"focusEveningDim", JVal::B(false));
    def(L"focusHideBadges", JVal::B(false));
    def(L"vaultHideCapture", JVal::B(false));
    def(L"vaultLockMinutes", JVal::N(10));
    def(L"rotateDays", JVal::N(90));
    def(L"autofill", JVal::B(false));
    def(L"sleepMinutes", JVal::N(15));
    def(L"gpuBoost", JVal::B(false));
    def(L"smoothScrolling", JVal::B(true));
    def(L"overlayScrollbars", JVal::B(true));
    def(L"autoplay", JVal::S(L"default"));
    def(L"forceDark", JVal::B(false));
    def(L"colorScheme", JVal::S(L"dark"));
    def(L"backdrop", JVal::S(L"mica"));
    def(L"accent", JVal::S(L"#8b7cff"));
    def(L"httpsOnly", JVal::B(true));
    def(L"secureDns", JVal::S(L"cloudflare"));
    def(L"customDns", JVal::S(L""));
    def(L"proxy", JVal::S(L""));
    def(L"wipeOnClose", JVal::B(true));
    def(L"keepSites", JVal::S(L"google.com, youtube.com"));
    def(L"neverAskSites", JVal::S(L""));
    def(L"askOnLogin", JVal::B(true));
    def(L"gpc", JVal::B(true));
    def(L"blockThirdPartyCookies", JVal::B(true));
    def(L"deviceAccess", JVal::B(false));
    def(L"histLock", JVal::B(false));
    def(L"histHash", JVal::S(L""));
    def(L"histSalt", JVal::S(L""));
    def(L"histLockUntil", JVal::N(0));
    def(L"histLockouts", JVal::N(0));
    def(L"privacyRev", JVal::N(0));
    def(L"ghostTor", JVal::B(true));
    def(L"leakCheck", JVal::B(true));
}

static bool OneOf(const std::wstring& v, std::initializer_list<const wchar_t*> opts) {
    for (auto o : opts) if (v == o) return true;
    return false;
}

static bool ValidDohTemplate(const std::wstring& s) {
    if (s.size() > 512 || !StartsWith(Lower(s), L"https://") || s.size() < 12) return false;
    for (wchar_t c : s)
        if (!(iswalnum(c) || wcschr(L":/.-_~?=&%{}+@", c))) return false;
    return true;
}
static bool ValidProxy(const std::wstring& s) {
    std::wstring l = Lower(s);
    size_t sep = l.find(L"://");
    if (sep == std::wstring::npos || !OneOf(l.substr(0, sep), {L"socks5", L"socks4", L"http", L"https"})) return false;
    std::wstring rest = l.substr(sep + 3);
    size_t colon = rest.rfind(L':');
    if (colon == std::wstring::npos || colon == 0 || rest.size() - colon - 1 < 1 || rest.size() - colon - 1 > 5) return false;
    for (size_t i = 0; i < rest.size(); ++i) {
        wchar_t c = rest[i];
        if (i > colon) { if (!iswdigit(c)) return false; }
        else if (!(iswalnum(c) || c == L'.' || c == L'-' || c == L'[' || c == L']' || c == L':')) return false;
    }
    return true;
}
static bool ValidKeepList(const std::wstring& s) {
    if (s.size() > 4096) return false;
    for (wchar_t c : s) if (!(iswalnum(c) || c == L'.' || c == L'-' || c == L',' || c == L' ')) return false;
    return true;
}
static std::vector<std::wstring> KeepSites(const std::wstring& key = L"keepSites") {
    std::vector<std::wstring> out; std::wstring cur;
    for (wchar_t c : Lower(g_settings.str(key)) + L",") {
        if (c == L',' || c == L' ') {
            cur = Trim(cur);
            while (!cur.empty() && cur[0] == L'.') cur.erase(0, 1);
            if (StartsWith(cur, L"www.")) cur.erase(0, 4);
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else cur += c;
    }
    return out;
}
static bool HostKept(std::wstring host) {
    host = Lower(host);
    while (!host.empty() && host[0] == L'.') host.erase(0, 1);
    for (auto& k : KeepSites()) {
        if (host == k) return true;
        if (host.size() > k.size() && host.compare(host.size() - k.size(), k.size(), k) == 0 && host[host.size() - k.size() - 1] == L'.') return true;
    }
    return false;
}
static std::wstring SiteOf(std::wstring host) {
    host = Lower(host);
    if (host.empty() || host[0] == L'[' || iswdigit(host.back())) return host;
    std::vector<std::wstring> parts; size_t a = 0;
    for (size_t b; (b = host.find(L'.', a)) != std::wstring::npos; a = b + 1) parts.push_back(host.substr(a, b - a));
    parts.push_back(host.substr(a));
    if (parts.size() <= 2) return host;
    std::wstring last2 = parts[parts.size() - 2] + L"." + parts.back();
    static const wchar_t* sld[] = {L"co.uk", L"org.uk", L"ac.uk", L"gov.uk", L"com.au", L"net.au", L"org.au", L"co.nz", L"co.jp",
        L"ne.jp", L"or.jp", L"com.br", L"com.mx", L"co.za", L"co.in", L"co.kr", L"com.cn", L"com.tw", L"com.sg", L"com.tr", L"co.il",
        L"herokuapp.com", L"github.io", L"vercel.app", L"netlify.app", L"pages.dev", L"workers.dev", L"web.app", L"firebaseapp.com",
        L"azurewebsites.net", L"blogspot.com", L"appspot.com", L"cloudfront.net", L"onrender.com", L"fly.dev", L"glitch.me", L"repl.co"};
    size_t take = 2;
    for (auto x : sld) if (last2 == x) take = 3;
    std::wstring out;
    for (size_t i = parts.size() - take; i < parts.size(); ++i) { if (!out.empty()) out += L"."; out += parts[i]; }
    return out;
}
static bool InList(const std::wstring& key, const std::wstring& site) {
    for (auto& e : KeepSites(key)) if (e == site) return true;
    return false;
}
static void AddToList(const std::wstring& key, const std::wstring& site) {
    if (InList(key, site)) return;
    std::wstring cur = Trim(g_settings.str(key));
    g_settings.set(key, JVal::S(cur.empty() ? site : cur + L", " + site));
}

static std::wstring DohTemplate() {
    if (KidMode()) return L"https://doh.cleanbrowsing.org/doh/family-filter/";
    std::wstring p = g_settings.str(L"secureDns");
    if (p == L"cbfamily") return L"https://doh.cleanbrowsing.org/doh/family-filter/";
    if (p == L"cbadult" || g_settings.boolean(L"safeMode")) return L"https://doh.cleanbrowsing.org/doh/adult-filter/";
    if (p == L"cloudflare") return L"https://cloudflare-dns.com/dns-query";
    if (p == L"quad9") return L"https://dns.quad9.net/dns-query";
    if (p == L"mullvad") return L"https://dns.mullvad.net/dns-query";
    if (p == L"google") return L"https://dns.google/dns-query";
    if (p == L"custom") return g_settings.str(L"customDns");
    return L"";
}

static bool Accept(const std::wstring& k, const JVal& v);
static bool ValidPageList(const std::wstring& s);
static int MergeSettings(const JVal& in) {
    int rejected = 0;
    if (in.t != JVal::Obj) return 0;
    for (auto& [k, v] : in.o) {
        const JVal* cur = g_settings.get(k);
        if (!cur || cur->t != v.t) { ++rejected; continue; }
        if (!Accept(k, v)) { ++rejected; continue; }
        g_settings.set(k, v);
    }
    return rejected;
}

static bool Accept(const std::wstring& k, const JVal& v) {
    if (k == L"kidMode" || k == L"kidHash" || k == L"kidSalt" || k == L"kidAlertsSeen" || k == L"kidLockUntil" || k == L"kidLockouts" || k == L"adListUpdated" ||
        k == L"kidPageNames" || k == L"kidAccount") return false;
    if (StartsWith(k, L"hist") || k == L"privacyRev") return false;
    if (KidMode() && !ParentActive()) return false;
    if (SafeLocked() && (StartsWith(k, L"safe") || StartsWith(k, L"focus") || k == L"secureDns" || k == L"customDns" || k == L"proxy")) return false;
    if (k == L"safeLock" && v.t == JVal::Bool && v.b && g_settings.str(L"kidHash").empty()) return false;
    {
        if (v.t == JVal::Str) {
            const std::wstring& s = v.s;
            if (s.size() > 2048) return false;
            if (k == L"searchEngine" && !OneOf(s, {L"google", L"duckduckgo", L"bing", L"brave", L"startpage", L"kagi", L"custom"})) return false;
            if (k == L"startup" && !OneOf(s, {L"restore", L"newtab"})) return false;
            if (k == L"autoplay" && !OneOf(s, {L"default", L"allow", L"block"})) return false;
            if (k == L"colorScheme" && !OneOf(s, {L"dark", L"light", L"system"})) return false;
            if (k == L"backdrop" && !OneOf(s, {L"mica", L"micaalt", L"acrylic", L"solid"})) return false;
            if (k == L"accent") {
                if (s.size() != 7 || s[0] != L'#') return false;
                bool ok = true; for (size_t i = 1; i < 7; ++i) ok &= !!iswxdigit(s[i]);
                if (!ok) return false;
            }
            if (k == L"secureDns" && !OneOf(s, {L"off", L"cloudflare", L"quad9", L"mullvad", L"google", L"cbfamily", L"cbadult", L"custom"})) return false;
            if (k == L"customDns" && !s.empty() && !ValidDohTemplate(s)) return false;
            if (k == L"kidAge" && !OneOf(s, {L"under6", L"6to12", L"teen"})) return false;
            if ((k == L"kidGrayscale" || k == L"focusGrayscale") && !OneOf(s, {L"off", L"evening", L"always"})) return false;
            if (k == L"kidScreensOff" || k == L"kidScreensOn" || k == L"focusWindDown") {
                int h = -1, mi = -1;
                if (s.size() != 5 || swscanf_s(s.c_str(), L"%d:%d", &h, &mi) != 2 || h < 0 || h > 23 || mi < 0 || mi > 59) return false;
            }
            if (k == L"proxy" && !s.empty() && !ValidProxy(s)) return false;
            if ((k == L"keepSites" || k == L"neverAskSites" || k == L"awakeSites" || k == L"adAllowSites" || k == L"popupAllowSites" || k == L"kidAllowSites" || k == L"kidBlockSites" || k == L"kidPauseSites" || k == L"safeAllowSites" || k == L"focusPauseSites") && !ValidKeepList(s)) return false;
            if (k == L"kidAllowPages" && !ValidPageList(s)) return false;
            if (k == L"customSearch" && !s.empty() &&
                !((StartsWith(Lower(s), L"https://") || StartsWith(Lower(s), L"http://")) && s.find(L"%s") != std::wstring::npos)) return false;
        }
        if (v.t == JVal::Num) {
            if (k == L"trackingPrevention" && (v.n < 0 || v.n > 3)) return false;
            if ((k == L"kidGrayAmount" || k == L"focusGrayAmount") && (v.n < 10 || v.n > 100)) return false;
            if (k == L"sleepMinutes" && (v.n < 0 || v.n > 1440)) return false;
            if (k == L"unloadMinutes" && (v.n < 0 || v.n > 10080)) return false;
            if (k == L"cacheLimitMb" && v.n != 0 && v.n != 100 && v.n != 250 && v.n != 500 && v.n != 1000) return false;
            if ((k == L"kidDailyMinutes" || k == L"kidWeekendMinutes") && (v.n < 0 || v.n > 1440)) return false;
            if (k == L"kidBreakEvery" && (v.n < 0 || v.n > 240)) return false;
            if (k == L"kidBreakMinutes" && (v.n < 1 || v.n > 60)) return false;
            if (k == L"kidZoom" && (v.n < 80 || v.n > 200)) return false;
            if (k == L"focusDailyMinutes" && (v.n < 0 || v.n > 1440)) return false;
            if (k == L"vaultLockMinutes" && (v.n < 0 || v.n > 1440)) return false;
            if (k == L"rotateDays" && (v.n < 0 || v.n > 3650)) return false;
        }
    }
    return true;
}

static void SaveSettings() { WriteAll(g_dataDir + L"\\settings.json", ToUtf8(g_settings.dump())); }

static std::wstring BuildBrowserArgs(int torPort = 0) {
    std::wstring a, features;
    auto feature = [&](const wchar_t* f) { if (!features.empty()) features += L","; features += f; };
    if (g_settings.boolean(L"forceDark")) feature(L"WebContentsForceDark");
    if (g_settings.boolean(L"overlayScrollbars", true)) feature(L"OverlayScrollbar");
    if (!features.empty()) a += L" --enable-features=" + features;
    if (g_settings.boolean(L"gpuBoost")) a += L" --ignore-gpu-blocklist --enable-gpu-rasterization --enable-zero-copy";
    if (int mb = (int)g_settings.num(L"cacheLimitMb", 250)) a += L" --disk-cache-size=" + std::to_wstring((long long)mb << 20);
    if (!g_settings.boolean(L"smoothScrolling", true)) a += L" --disable-smooth-scrolling";
    const bool lockedSafe = KidMode() || (g_settings.boolean(L"safeMode") && g_settings.boolean(L"safeLock"));
    std::wstring proxy = lockedSafe ? L"" : g_settings.str(L"proxy");
    if (torPort > 0) {
        a += L" --proxy-server=socks5://127.0.0.1:" + std::to_wstring(torPort) +
             L" --host-resolver-rules=\"MAP * ~NOTFOUND , EXCLUDE 127.0.0.1\""
             L" --force-webrtc-ip-handling-policy=disable_non_proxied_udp";
    } else if (!proxy.empty() && ValidProxy(proxy))
        a += L" --proxy-server=" + proxy + L" --force-webrtc-ip-handling-policy=disable_non_proxied_udp";
    else if (g_settings.boolean(L"hideLocalIp", true) || KidMode())
        a += L" --force-webrtc-ip-handling-policy=default_public_interface_only";
    if (lockedSafe && torPort <= 0) a += L" --no-proxy-server";
    if (g_settings.boolean(L"hardenedJs")) a += L" --js-flags=--jitless";
    a += L" --disable-breakpad --disable-domain-reliability --no-pings"
         L" --disable-features=OptimizationHints,OptimizationHintsFetching,OptimizationGuideModelDownloading,"
         L"AutofillServerCommunication,NetworkTimeServiceQuerying,MediaRouter,DialMediaRouteProvider,"
         L"BrowsingTopics,InterestGroupStorage,Fledge,AdInterestGroupAPI,ConversionMeasurement,"
         L"AttributionReportingCrossAppWeb,PrivateAggregationApi,SharedStorageAPI,FledgeBiddingAndAuctionServer";
    if (!g_settings.boolean(L"deviceAccess") || KidMode()) a += L" --disable-blink-features=WebUSB,Serial,WebHID,WebBluetooth";
    std::wstring ap = KidMode() ? L"block" : g_settings.str(L"autoplay");
    if (ap == L"allow") a += L" --autoplay-policy=no-user-gesture-required";
    else if (ap == L"block") a += L" --autoplay-policy=user-gesture-required";
    return Trim(a);
}

static std::wstring StartupSignature() {
    return BuildBrowserArgs() + L"|dns=" + DohTemplate() + L"|3p=" + (g_settings.boolean(L"blockThirdPartyCookies", true) ? L"1" : L"0");
}
static std::wstring g_runningSig;

static void WriteDnsPrefs() {
    std::wstring dir = g_dataDir + (KidMode() ? L"\\KidProfile" : L"\\Profile") + L"\\EBWebView";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring path = dir + L"\\Local State";
    JVal ls = JVal::O();
    std::string raw;
    if (ReadAll(path, raw)) { JVal v; if (JParse(FromUtf8(raw), v) && v.t == JVal::Obj) ls = std::move(v); else return; }
    std::wstring tpl = DohTemplate();
    JVal doh = JVal::O();
    doh.set(L"mode", JVal::S(tpl.empty() ? L"off" : L"secure"));
    doh.set(L"templates", JVal::S(tpl));
    ls.set(L"dns_over_https", doh);
    WriteAll(path, ToUtf8(ls.dump()));
}

static bool SiteListed(const std::wstring& key, const std::wstring& host);
static std::wstring SearchTemplate() {
    if (g_kidRun && g_settings.boolean(L"kidOnlyAllowed", true) && SiteListed(L"kidAllowSites", L"kiddle.co"))
        return L"https://www.kiddle.co/s.php?q=%s";
    std::wstring e = g_settings.str(L"searchEngine");
    if (e == L"duckduckgo") return L"https://duckduckgo.com/?q=%s";
    if (e == L"bing") return L"https://www.bing.com/search?q=%s";
    if (e == L"brave") return L"https://search.brave.com/search?q=%s";
    if (e == L"startpage") return L"https://www.startpage.com/do/search?q=%s";
    if (e == L"kagi") return L"https://kagi.com/search?q=%s";
    if (e == L"custom" && !g_settings.str(L"customSearch").empty()) return g_settings.str(L"customSearch");
    return L"https://www.google.com/search?q=%s";
}

static std::wstring ResolveInput(const std::wstring& raw) {
    std::wstring t = Trim(raw);
    if (t.empty()) return L"";
    std::wstring l = Lower(t);
    for (auto p : {L"http://", L"https://", L"file://", L"about:", L"edge://", L"view-source:"})
        if (StartsWith(l, p)) return t;
    bool hasSpace = t.find_first_of(L" \t") != std::wstring::npos;
    if (!hasSpace && !StartsWith(l, L"javascript:")) {
        if (t.size() > 2 && iswalpha(t[0]) && t[1] == L':' && (t[2] == L'\\' || t[2] == L'/')) {
            std::wstring f = t; std::replace(f.begin(), f.end(), L'\\', L'/');
            return L"file:///" + f;
        }
        std::wstring host = l.substr(0, l.find_first_of(L"/?#"));
        std::wstring hostNoPort = host.substr(0, host.find(L':'));
        bool hasPort = host.find(L':') != std::wstring::npos;
        if (hostNoPort == L"localhost") return L"http://" + t;
        int dots = 0; bool numeric = !hostNoPort.empty();
        for (wchar_t c : hostNoPort) { if (c == L'.') ++dots; else if (!iswdigit(c)) numeric = false; }
        if (numeric && dots == 3) return L"http://" + t;
        if (dots > 0 && hostNoPort.front() != L'.' && hostNoPort.back() != L'.') {
            std::wstring tld = hostNoPort.substr(hostNoPort.rfind(L'.') + 1);
            bool alpha = tld.size() >= 2;
            for (wchar_t c : tld) if (!iswalpha(c) && c != L'-') alpha = false;
            if (alpha || (tld.size() >= 4 && StartsWith(tld, L"xn--"))) return L"https://" + t;
        }
        if (hasPort && !hostNoPort.empty()) return L"http://" + t;
    }
    std::wstring tpl = SearchTemplate();
    size_t p = tpl.find(L"%s");
    return p == std::wstring::npos ? tpl + UrlEncode(t) : tpl.substr(0, p) + UrlEncode(t) + tpl.substr(p + 2);
}

static std::wstring NewTabTarget() {
    std::wstring custom = g_settings.str(L"newTabUrl");
    if (!custom.empty()) { std::wstring r = ResolveInput(custom); if (!r.empty()) return r; }
    return kNewTabUrl;
}

static Tab* FindTab(int id) {
    for (auto& t : g_tabs) if (t->id == id) return t.get();
    return nullptr;
}
static int IndexOf(int id) {
    for (size_t i = 0; i < g_tabs.size(); ++i) if (g_tabs[i]->id == id) return (int)i;
    return -1;
}
static Tab* Active() { return FindTab(g_w->activeId); }
static ComPtr<ICoreWebView2Environment> EnvOf(int tab) {
    Tab* t = FindTab(tab);
    return (t && t->tor) ? g_ghostEnv : g_env;
}

static void Send(const JVal& msg) {
    if (g_w->uiReady && g_w->chrome) g_w->chrome->PostWebMessageAsJson(msg.dump().c_str());
}
static void Broadcast(const JVal& msg) {
    std::wstring json = msg.dump();
    for (auto& w : g_wins) if (w->uiReady && w->chrome) w->chrome->PostWebMessageAsJson(json.c_str());
}
static std::vector<Tab*> TabsIn(const Win* w) {
    std::vector<Tab*> v;
    for (auto& t : g_tabs) if (t->win == w) v.push_back(t.get());
    return v;
}
static Win* WinOfTab(int id) {
    for (auto& t : g_tabs) if (t->id == id) return t->win;
    return nullptr;
}
static ComPtr<ICoreWebView2> AnyChrome() {
    for (auto& w : g_wins) if (w->chrome) return w->chrome;
    return nullptr;
}
static Win* ForegroundWin() {
    Win* w = WinOf(GetForegroundWindow());
    return w && !IsIconic(w->hwnd) ? w : nullptr;
}
static bool Showing(const Tab* t) { return t && t->win && t->win->activeId == t->id; }
static bool KidBlockedAddress(int tab, std::wstring& shown);
static JVal TabJson(const Tab& t) {
    JVal j = JVal::O();
    std::wstring pend = (!t.pendingUrl.empty() && t.pendingUrl[0] == L'') ? L"" : t.pendingUrl;
    bool nt = StartsWith(t.url, kNewTabUrl) || (t.url.empty() && t.pendingUrl.empty());
    j.set(L"id", JVal::N(t.id));
    std::wstring shown = t.url.empty() ? pend : t.url;
    if (StartsWith(shown, kInsecureUrl)) shown = UrlDecode(shown.substr(wcslen(kInsecureUrl)));
    if (shown == L"about:blank" && t.wellShown) shown = StartsWith(t.wellReturn, kNewTabUrl) ? L"" : t.wellReturn;
    else if (shown == L"about:blank") KidBlockedAddress(t.id, shown);
    std::wstring title = t.title;
    if (g_settings.boolean(L"focusHideBadges") || KidMode()) {
        size_t e = title.size() > 2 && title[0] == L'(' ? title.find(L')') : std::wstring::npos;
        bool num = e != std::wstring::npos && e > 1 && e < 8;
        for (size_t i = 1; num && i < e; ++i) if (!iswdigit(title[i]) && title[i] != L'+') num = false;
        if (num) title = Trim(title.substr(e + 1));
    }
    j.set(L"title", JVal::S(nt ? std::wstring(L"New tab") : (title.empty() ? shown : title)));
    j.set(L"url", JVal::S(nt ? std::wstring() : shown));
    j.set(L"favicon", JVal::S(t.favicon));
    j.set(L"loading", JVal::B(t.loading));
    j.set(L"audio", JVal::B(t.audio));
    j.set(L"muted", JVal::B(t.muted));
    j.set(L"zoom", JVal::N(t.zoom));
    j.set(L"adsBlocked", JVal::N(t.adsBlocked));
    j.set(L"sleeping", JVal::B(t.sleeping || (!t.ctrl && !t.creating)));
    j.set(L"canBack", JVal::B(t.canBack));
    j.set(L"canFwd", JVal::B(t.canFwd));
    j.set(L"newtab", JVal::B(nt));
    j.set(L"pw", JVal::S(t.pwState));
    j.set(L"ghost", JVal::B(t.ghost));
    j.set(L"tor", JVal::B(t.tor));
    return j;
}
static void UpdateTitle() {
    Tab* t = Active();
    std::wstring s = L"Umbra";
    if (t) {
        JVal j = TabJson(*t);
        s = j.str(L"title") + L" - Umbra";
    }
    SetWindowTextW(g_w->hwnd, s.c_str());
}
static void SendTab(const Tab& t) {
    InWin in(t.win);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"tab")); m.set(L"tab", TabJson(t)); Send(m);
    if (t.id == g_w->activeId) UpdateTitle();
}
static void SendOrder() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"order"));
    JVal ids = JVal::A(); for (Tab* t : TabsIn(g_w)) ids.push(JVal::N(t->id));
    m.set(L"ids", ids); m.set(L"active", JVal::N(g_w->activeId)); Send(m);
}
static void SendWindowState() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"window"));
    m.set(L"maximized", JVal::B(IsZoomed(g_w->hwnd) != FALSE));
    m.set(L"fullscreen", JVal::B(g_w->fullscreen));
    m.set(L"locked", JVal::B(g_kiosk));
    Send(m);
}
static void SendSettingsState() {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"settings"));
    JVal pub = g_settings; KidDecorate(pub);
    m.set(L"settings", pub);
    m.set(L"restartNeeded", JVal::B(StartupSignature() != g_runningSig));
    Broadcast(m);
}
static void Toast(const std::wstring& text) {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"toast")); m.set(L"text", JVal::S(text)); Send(m);
}

static int TopResizeBand() {
    if (IsZoomed(g_w->hwnd) || g_w->fullscreen || g_kiosk) return 0;
    return std::max(1, (int)lround(4 * Scale()));
}

static void ApplyBackdrop() {
    std::wstring b = g_settings.str(L"backdrop", L"mica");
    int type = b == L"micaalt" ? 4 : b == L"acrylic" ? 3 : b == L"solid" ? 1 : 2;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_w->hwnd, 20 , &dark, sizeof(dark));
    int corner = 2;
    DwmSetWindowAttribute(g_w->hwnd, 33 , &corner, sizeof(corner));
    COLORREF none = 0xFFFFFFFE;
    DwmSetWindowAttribute(g_w->hwnd, 35 , &none, sizeof(none));
    COLORREF border = RGB(48, 48, 58);
    DwmSetWindowAttribute(g_w->hwnd, 34 , &border, sizeof(border));
    DwmSetWindowAttribute(g_w->hwnd, 38 , &type, sizeof(type));
    MARGINS m = type == 1 ? MARGINS{0, 0, 0, 0} : MARGINS{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(g_w->hwnd, &m);
    InvalidateRect(g_w->hwnd, nullptr, TRUE);
}

static void Layout() {
    if (!g_w->hwnd) return;
    RECT rc; GetClientRect(g_w->hwnd, &rc);
    if (g_w->fullscreen) {
        if (g_w->chromeCtrl) g_w->chromeCtrl->put_IsVisible(FALSE);
        if (g_w->host) SetWindowPos(g_w->host, HWND_TOP, 0, 0, rc.right, rc.bottom, SWP_NOACTIVATE);
        return;
    }
    RECT cb = rc; cb.top += TopResizeBand();
    if (g_w->chromeCtrl) { g_w->chromeCtrl->put_Bounds(cb); g_w->chromeCtrl->put_IsVisible(TRUE); }
    if (g_w->host) {
        double s = Scale();
        int x = cb.left + (int)lround(g_w->view[0] * s), y = cb.top + (int)lround(g_w->view[1] * s);
        int w = std::max(0, std::min((int)lround(g_w->view[2] * s), (int)(rc.right - x)));
        int h = std::max(0, std::min((int)lround(g_w->view[3] * s), (int)(rc.bottom - y)));
        SetWindowPos(g_w->host, HWND_TOP, x, y, w, h, SWP_NOACTIVATE);
        if (g_w->popup[2] > 0 && g_w->popup[3] > 0) {
            HRGN all = CreateRectRgn(0, 0, w, h);
            int px = cb.left + (int)lround(g_w->popup[0] * s) - x, py = cb.top + (int)lround(g_w->popup[1] * s) - y;
            const int r = (int)lround(20 * s);
            HRGN hole = CreateRoundRectRgn(px, py, px + (int)lround(g_w->popup[2] * s) + 1, py + (int)lround(g_w->popup[3] * s) + 1, r, r);
            CombineRgn(all, all, hole, RGN_DIFF);
            DeleteObject(hole);
            SetWindowRgn(g_w->host, all, TRUE);
            g_w->cutout = true;
        } else if (g_w->cutout) {
            SetWindowRgn(g_w->host, nullptr, TRUE);
            g_w->cutout = false;
        }
        if (g_vaultWnd && g_vaultWin == g_w)
            SetWindowPos(g_vaultWnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | (g_vaultShown ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
}

static void SetFullscreen(bool on) {
    if (on == g_w->fullscreen) return;
    if (on) HideVault();
    if (on) {
        g_w->prevPlacement.length = sizeof(g_w->prevPlacement);
        GetWindowPlacement(g_w->hwnd, &g_w->prevPlacement);
        g_w->prevStyle = GetWindowLongW(g_w->hwnd, GWL_STYLE);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(g_w->hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        g_w->fullscreen = true;
        SetWindowLongW(g_w->hwnd, GWL_STYLE, g_w->prevStyle & ~(WS_CAPTION | WS_THICKFRAME));
        SetWindowPos(g_w->hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        g_w->fullscreen = false;
        SetWindowLongW(g_w->hwnd, GWL_STYLE, g_w->prevStyle);
        SetWindowPlacement(g_w->hwnd, &g_w->prevPlacement);
        SetWindowPos(g_w->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
    Layout();
    SendWindowState();
}

static void SetMemoryLow(Tab* t, bool low) {
    ComPtr<ICoreWebView2_19> w19;
    if (low && KeepAwake(t)) low = false;
    if (t && t->wv && SUCCEEDED(t->wv.As(&w19)))
        w19->put_MemoryUsageTargetLevel(low ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
}

static bool CanFocus() { return GetActiveWindow() == g_w->hwnd; }
static void FocusAddressBar() {
    if (!g_w->chromeCtrl) return;
    if (CanFocus()) g_w->chromeCtrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"focusAddress")); Send(m);
}
static bool ClickInViews(HWND h) {
    POINT pt; RECT rc;
    if (!GetCursorPos(&pt) || !ScreenToClient(h, &pt) || !GetClientRect(h, &rc) || !PtInRect(&rc, pt)) return false;
    return pt.y >= TopResizeBand() + (int)lround(g_w->strip * Scale());
}
static void FocusContent() {
    if (!CanFocus()) return;
    if (g_w->settingsPage && g_w->chromeCtrl) { g_w->chromeCtrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); return; }
    if (g_vaultShown && g_vaultWin == g_w && g_vaultCtrl) { g_vaultCtrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); return; }
    Tab* t = Active();
    if (t && t->ctrl) t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

static void ApplyReputation(Tab* t) {
    ComPtr<ICoreWebView2Settings> s; ComPtr<ICoreWebView2Settings8> s8;
    if (t->wv && SUCCEEDED(t->wv->get_Settings(&s)) && SUCCEEDED(s.As(&s8)))
        s8->put_IsReputationCheckingRequired(g_settings.boolean(L"smartScreen", true));
}

static std::wstring StreamToDataUrl(IStream* st) {
    std::string bytes; char buf[16384]; ULONG rd = 0;
    while (SUCCEEDED(st->Read(buf, sizeof(buf), &rd)) && rd > 0) {
        bytes.append(buf, rd);
        if (bytes.size() > 512 * 1024) return L"";
    }
    if (bytes.empty()) return L"";
    DWORD n = 0;
    CryptBinaryToStringW((const BYTE*)bytes.data(), (DWORD)bytes.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
    std::wstring b64(n, 0);
    CryptBinaryToStringW((const BYTE*)bytes.data(), (DWORD)bytes.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &n);
    b64.resize(n);
    return L"data:image/png;base64," + b64;
}

static HRESULT ServeUi(ICoreWebView2WebResourceRequestedEventArgs* args, int view, ICoreWebView2Environment* env = nullptr);
static HRESULT OnAccelerator(ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args, bool fromChrome);
static int CreateTab(const std::wstring& url, bool activate, int index, bool lazy, const std::wstring& title = L"", bool ghost = false);
static void WdsiFill(Tab* t);
static void CloseTab(int id);
static void Activate(int id);
static void Restart();
static int StripIndex(int id);
static void OpenNewWindow();
static void TearOff(int id, const POINT* at);
static void DragHint(int id, bool out);
static void DropTab(int id, POINT at);
static void CreateChrome(Win* w);

static std::wstring HostOf(const std::wstring& url) {
    size_t p = url.find(L"://");
    if (p == std::wstring::npos) return L"";
    std::wstring rest = url.substr(p + 3);
    rest = rest.substr(0, rest.find_first_of(L"/?#"));
    size_t at = rest.rfind(L'@'); if (at != std::wstring::npos) rest = rest.substr(at + 1);
    if (!rest.empty() && rest[0] == L'[') return Lower(rest.substr(0, rest.find(L']') + 1));
    return Lower(rest.substr(0, rest.find(L':')));
}
static bool IsLocalHost(const std::wstring& h) {
    if (h == L"localhost" || h == L"[::1]" || h.find(L'.') == std::wstring::npos) return true;
    auto ends = [&](const wchar_t* s) { size_t n = wcslen(s); return h.size() >= n && h.compare(h.size() - n, n, s) == 0; };
    if (ends(L".localhost") || ends(L".local") || ends(L".lan") || ends(L".home.arpa") || ends(L".internal")) return true;
    int o[4]; wchar_t tail;
    if (swscanf_s(h.c_str(), L"%d.%d.%d.%d%lc", &o[0], &o[1], &o[2], &o[3], &tail, 1) == 4)
        return o[0] == 127 || o[0] == 10 || (o[0] == 192 && o[1] == 168) || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) || (o[0] == 169 && o[1] == 254);
    return false;
}
static void NoteOrigin(const std::wstring& url) {
    std::wstring l = Lower(url);
    if (!StartsWith(l, L"https://") && !StartsWith(l, L"http://")) return;
    size_t p = l.find(L"://") + 3;
    std::wstring origin = l.substr(0, l.find_first_of(L"/?#", p));
    if (StartsWith(origin, kOrigin) || origin + L"/" == kOrigin) return;
    if (std::find(g_origins.begin(), g_origins.end(), origin) == g_origins.end()) {
        g_origins.push_back(origin);
        if (g_origins.size() > 5000) g_origins.erase(g_origins.begin());
    }
}

static bool IsIdentityProvider(const std::wstring& host) {
    static const wchar_t* idp[] = {L"accounts.google.com", L"login.microsoftonline.com", L"login.live.com", L"appleid.apple.com",
        L"github.com", L"www.facebook.com", L"m.facebook.com", L"discord.com", L"id.twitch.tv", L"api.twitter.com", L"x.com",
        L"auth0.com", L"okta.com", L"www.linkedin.com", L"steamcommunity.com", L"accounts.spotify.com"};
    for (auto x : idp) if (host == x) return true;
    auto ends = [&](const wchar_t* suf) { size_t n = wcslen(suf); return host.size() > n && host.compare(host.size() - n, n, suf) == 0; };
    return ends(L".auth0.com") || ends(L".okta.com") || ends(L".b2clogin.com");
}

static bool IsAuthUrl(const std::wstring& url) {
    if (!IsIdentityProvider(HostOf(url))) return false;
    std::wstring l = Lower(url);
    size_t p = l.find(L"://"); p = l.find(L'/', p == std::wstring::npos ? 0 : p + 3);
    std::wstring path = p == std::wstring::npos ? L"" : l.substr(p);
    for (auto k : {L"oauth", L"authorize", L"login", L"signin", L"sign_in", L"auth", L"sso", L"consent", L"session", L"o/saml2", L"accountchooser"})
        if (path.find(k) != std::wstring::npos) return true;
    return HostOf(url) == L"accounts.google.com" || HostOf(url) == L"login.microsoftonline.com" || HostOf(url) == L"login.live.com" || HostOf(url) == L"appleid.apple.com";
}

static void Send(const JVal& msg);
static void SendSettingsState();
static void SaveSettings();

static std::wstring KeepSignIn(int tab, const std::wstring& site) {
    AddToList(L"keepSites", site);
    Tab* t = FindTab(tab);
    if (!t || t->ghost || t->idpSite.empty() || t->idpSite == site || InList(L"keepSites", t->idpSite)) return L"";
    AddToList(L"keepSites", t->idpSite);
    return t->idpSite;
}

static void OfferKeepLogin(int tabId, const std::wstring& host) {
    if (Tab* t = FindTab(tabId); t && t->ghost) return;
    if (!g_settings.boolean(L"wipeOnClose") || !g_settings.boolean(L"askOnLogin", true)) return;
    std::wstring site = SiteOf(host);
    if (site.empty() || site.find(L'.') == std::wstring::npos || IsLocalHost(host)) return;
    if (HostKept(host) || InList(L"neverAskSites", site)) return;
    if (std::find(g_promptedSites.begin(), g_promptedSites.end(), site) != g_promptedSites.end()) return;
    g_promptedSites.push_back(site);
    JVal m = JVal::O();
    m.set(L"type", JVal::S(L"loginPrompt"));
    m.set(L"id", JVal::N(tabId));
    m.set(L"site", JVal::S(site));
    Send(m);
}

static const wchar_t* kPageScript = LR"JS((() => {
  const wv = window.chrome && window.chrome.webview;
  if (!wv) return;
  const post = wv.postMessage.bind(wv);
  try { delete window.chrome.webview; } catch (e) {}
  try { if (window.chrome && window.chrome.webview) Object.defineProperty(window.chrome, "webview", { value: undefined, configurable: true }); } catch (e) {}
  if (window.top !== window) return;
  const vis = el => { const r = el.getBoundingClientRect(); const cs = getComputedStyle(el);
    return r.width > 2 && r.height > 2 && cs.visibility !== "hidden" && cs.display !== "none"; };
  const pwFields = () => Array.from(document.querySelectorAll("input[type=password]")).filter(vis);
  const textLike = i => /^(text|email|tel|)$/i.test(i.getAttribute("type") || "");
  const userFor = before => {
    const scope = (before && before.form) || document;
    const all = Array.from(scope.querySelectorAll("input")).filter(i => textLike(i) && vis(i) && i.value);
    const hinted = all.find(i => /username|email/i.test(i.autocomplete || ""));
    if (hinted) return hinted.value;
    const prior = before ? all.filter(i => i.compareDocumentPosition(before) & Node.DOCUMENT_POSITION_FOLLOWING) : all;
    const last = prior[prior.length - 1];
    return last ? last.value : "";
  };
  let state = "";
  const identField = () => Array.from(document.querySelectorAll("input")).find(i => textLike(i) &&
    (/username/i.test(i.autocomplete || "") || /^(identifier|identifierId|loginfmt|login|username|user)$/i.test(i.name || i.id || "")) && vis(i));
  const report = () => {
    const f = pwFields();
    const st = !f.length ? (identField() ? "ident" : "none")
             : (f.length >= 2 || f.some(i => /new-password/i.test(i.autocomplete || ""))) ? "new" : "login";
    if (st !== state) { state = st; post({ umbra: "fields", state: st }); }
  };
  let timer = 0;
  const later = () => { if (!timer && !document.hidden) timer = setTimeout(() => { timer = 0; report(); }, 350); };
  document.addEventListener("visibilitychange", later);
  let last = 0;
  const capture = e => {
    if (!e.isTrusted) return;
    if (e.type === "submit" && !(navigator.userActivation && navigator.userActivation.isActive)) return;
    const now = Date.now();
    if (now - last < 1500) return;
    const f = pwFields().filter(i => i.value);
    if (!f.length) {
      const u = userFor(null);
      if (u && document.querySelector("input[type=email],input[autocomplete~=username],input[name*=user i],input[name*=mail i]")) post({ umbra: "ident", user: u });
      return;
    }
    last = now;
    let pw = f[0].value, newPw = "";
    const cur = f.find(i => /current-password/i.test(i.autocomplete || ""));
    const nw = f.filter(i => /new-password/i.test(i.autocomplete || ""));
    if (cur && nw.length) { pw = cur.value; newPw = nw[0].value; }
    else if (f.length >= 3) { if (f[1].value === f[2].value) newPw = f[1].value; }
    else if (f.length === 2 && f[0].value !== f[1].value) newPw = f[1].value;
    post({ umbra: "login", user: userFor(f[0]), pw, newPw });
  };
  addEventListener("submit", capture, true);
  addEventListener("click", e => { const t = e.target; if (t && t.closest && t.closest("button,input[type=submit],input[type=button],[role=button],a")) capture(e); }, true);
  addEventListener("keydown", e => { if (e.key === "Enter" && e.target && e.target.tagName === "INPUT") capture(e); }, true);
  addEventListener("focusin", later, true);
  const start = () => { report(); new MutationObserver(later).observe(document.documentElement, { childList: true, subtree: true, attributes: true, attributeFilter: ["type", "hidden"] }); };
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start); else start();
  addEventListener("pageshow", () => { state = ""; report(); });
})();)JS";

static void OnPageMessage(int id, const std::wstring& url, const JVal& m);
static HRESULT OnPermissionRequested(int tab, ICoreWebView2PermissionRequestedEventArgs* a);
static void DropPermRequests(int tab);
static void AddAdFilters(Tab* t);
static bool BlockPopup(int tab, ICoreWebView2NewWindowRequestedEventArgs* a);
static std::wstring StripTracking(const std::wstring& url);
static void HookDownloads(Tab* t);
static void DropDownloads(int tab);
static bool KidNavigation(int tab, const std::wstring& uri, ICoreWebView2NavigationStartingEventArgs* a);
static std::wstring KidSafeSearch(const std::wstring& url);
static void KidHookFrames(Tab* t);
static void KidHistoryAdd(const Tab* t);
static void KidHistoryTitle(const Tab* t);
static void KidDnsCheck(int tab, const std::wstring& url);
static void KidPageReport(int tab, const std::wstring& url, const JVal& m);
static void KidForgetTab(int tab);
static const wchar_t* KidScript();
static void KidSourceChanged(int tab, const std::wstring& url);
static std::wstring UnwrapRedirect(const std::wstring& url);
static const wchar_t* FocusScript();
static bool WellNavigation(int tab, const std::wstring& uri, ICoreWebView2NavigationStartingEventArgs* a);
static void WellTick();
static void ParentTick();
static void PauseGo(int tab);
static void ApplyWellFilter(Tab* t);
static void RefreshWellFilter();
static void ApplyWellZoom(Tab* t);
static HRESULT AdFilter(int tab, ICoreWebView2WebResourceRequestedEventArgs* a);
static void ApplyAwake();
static void UpdateAdHosts();
static void OpenVaultWindow();
static void HistAdd(const Tab* t);
static void HistTitle(const Tab* t);
static std::wstring PrivacyScript();
static void PrivacyRequest(ICoreWebView2WebResourceRequestedEventArgs* a, ICoreWebView2WebResourceRequest* req, const std::wstring& uri);
static void ApplyGhostProfiles();
static void GhostOpened();
static void GhostClosed();
static int GhostTabs();
static bool GhostTorSession();

static std::vector<std::pair<int, std::function<void(Tab*)>>> g_openers;
static void RegisterOpener(int id, std::function<void(Tab*)> fn) { g_openers.emplace_back(id, std::move(fn)); }
static std::function<void(Tab*)> TakeOpener(int id) {
    for (auto it = g_openers.begin(); it != g_openers.end(); ++it)
        if (it->first == id) { auto fn = std::move(it->second); g_openers.erase(it); return fn; }
    return nullptr;
}

static void ConfigureContent(Tab* t) {
    const int id = t->id;
    ComPtr<ICoreWebView2Settings> s; t->wv->get_Settings(&s);
    s->put_AreHostObjectsAllowed(FALSE);
    s->put_IsWebMessageEnabled(TRUE);
    s->put_AreDevToolsEnabled(!KidMode());
    s->put_IsStatusBarEnabled(TRUE);
    s->put_AreDefaultContextMenusEnabled(TRUE);
    s->put_IsZoomControlEnabled(TRUE);
    if (KidMode()) {
        ComPtr<ICoreWebView2Settings3> s3; if (SUCCEEDED(s.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    }
    ApplyReputation(t);

    EventRegistrationToken tok;
    if (!(TestBare() & 4)) {
    t->wv->AddWebResourceRequestedFilter(L"https://umbra.invalid/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    AddAdFilters(t);
    if (!(TestBare() & 16)) t->wv->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT);
    t->wv->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) {
            InWin in(WinOfTab(id));
            ComPtr<ICoreWebView2WebResourceRequest> req; LPWSTR u = nullptr;
            if (SUCCEEDED(a->get_Request(&req))) req->get_Uri(&u);
            std::wstring uri = Take(u);
            if (StartsWith(uri, L"https://umbra.invalid/")) return ServeUi(a, 0, EnvOf(id).Get());
            if (req) PrivacyRequest(a, req.Get(), uri);
            return AdFilter(id, a);
        }).Get(), &tok);
    }

    if (!(TestBare() & 2))
    t->wv->AddScriptToExecuteOnDocumentCreated((PrivacyScript() + (KidMode() ? KidScript() : FocusScript()) + kPageScript).c_str(), nullptr);
    KidHookFrames(t);
    HookDownloads(t);
    t->wv->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
            InWin in(WinOfTab(id));
            LPWSTR src; a->get_Source(&src);
            std::wstring url = Take(src);
            if (!StartsWith(Lower(url), L"https://") || StartsWith(url, kOrigin)) return S_OK;
            LPWSTR json; if (FAILED(a->get_WebMessageAsJson(&json))) return S_OK;
            std::wstring raw = json ? json : L"";
            if (json) { SecureZeroMemory(json, raw.size() * sizeof(wchar_t)); CoTaskMemFree(json); }
            auto m = std::make_shared<JVal>();
            bool ok = raw.size() < 16384 && JParse(raw, *m) && m->t == JVal::Obj;
            uc::Wipe(raw);
            if (ok) RunLater([id, url, m] { OnPageMessage(id, url, *m); for (auto& kv : m->o) uc::Wipe(kv.second.s); });
            return S_OK;
        }).Get(), &tok);

    t->wv->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
        [id](ICoreWebView2* w, IUnknown*) {
            InWin in(WinOfTab(id));
            if (Tab* t = FindTab(id)) {
                LPWSTR v; w->get_DocumentTitle(&v); std::wstring title = Take(v);
                if (!t->pauseToken.empty() && title == t->pauseToken) { RunLater([id] { PauseGo(id); }); return S_OK; }
                t->title = title; SendTab(*t); KidHistoryTitle(t); HistTitle(t);
            }
            return S_OK;
        }).Get(), &tok);

    t->wv->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
        [id](ICoreWebView2* w, ICoreWebView2SourceChangedEventArgs*) {
            InWin in(WinOfTab(id));
            if (Tab* t = FindTab(id)) {
                LPWSTR v; w->get_Source(&v); t->url = Take(v);
                if (!t->ghost) NoteOrigin(t->url);
                std::wstring host = HostOf(t->url);
                if (!t->prevUrl.empty() && IsAuthUrl(t->prevUrl) && !IsIdentityProvider(host) && StartsWith(Lower(t->url), L"https://"))
                    t->idpSite = SiteOf(HostOf(t->prevUrl));
                if (!t->ghost && !t->prevUrl.empty() && IsAuthUrl(t->prevUrl) && !IsIdentityProvider(host) && StartsWith(Lower(t->url), L"https://"))
                    RunLater([id, host] { OfferKeepLogin(id, host); });
                if (!host.empty()) t->prevUrl = t->url;
                SendTab(*t);
                HistAdd(t);
                std::wstring u = t->url;
                RunLater([id, u] { KidSourceChanged(id, u); });
            }
            return S_OK;
        }).Get(), &tok);

    t->wv->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
            InWin in(WinOfTab(id));
            LPWSTR v; a->get_Uri(&v); std::wstring uri = Take(v);
            if (StartsWith(uri, kSearchUrl)) {
                a->put_Cancel(TRUE);
                std::wstring q = uri.substr(wcslen(kSearchUrl));
                q = q.substr(0, q.find(L'&'));
                std::wstring target = ResolveInput(UrlDecode(q));
                if (!target.empty()) RunLater([id, target] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(target.c_str()); });
                return S_OK;
            }
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            bool always = StartsWith(uri, kProceedAlwaysUrl);
            if (always || StartsWith(uri, kProceedUrl)) {
                a->put_Cancel(TRUE);
                std::wstring target = UrlDecode(uri.substr(wcslen(always ? kProceedAlwaysUrl : kProceedUrl)));
                if (!t->blockedHttp.empty() && target == t->blockedHttp && StartsWith(t->url, kInsecureUrl)) {
                    g_httpAllowed.push_back(HostOf(target));
                    if (always && !KidMode()) { AddToList(L"httpAllowSites", HostOf(target)); SaveSettings(); SendSettingsState(); }
                    t->blockedHttp.clear();
                    RunLater([id, target] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(target.c_str()); });
                }
                return S_OK;
            }
            if (Filtering() || g_settings.boolean(L"stripTracking", true)) {
                std::wstring real = UnwrapRedirect(uri);
                if (!real.empty()) {
                    a->put_Cancel(TRUE);
                    RunLater([id, real] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(real.c_str()); });
                    return S_OK;
                }
            }
            if (KidNavigation(id, uri, a)) return S_OK;
            if (WellNavigation(id, uri, a)) return S_OK;
            {
                std::wstring clean = uri;
                if (g_settings.boolean(L"stripTracking", true)) clean = StripTracking(clean);
                if (Filtering()) clean = KidSafeSearch(clean);
                if (clean != uri) {
                    a->put_Cancel(TRUE);
                    RunLater([id, clean] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(clean.c_str()); });
                    return S_OK;
                }
            }
            if (g_settings.boolean(L"httpsOnly", true) && StartsWith(Lower(uri), L"http://")) {
                std::wstring host = HostOf(uri);
                bool allowed = IsLocalHost(host) || std::find(g_httpAllowed.begin(), g_httpAllowed.end(), host) != g_httpAllowed.end() ||
                               (!KidMode() && SiteListed(L"httpAllowSites", host));
                if (!allowed) {
                    a->put_Cancel(TRUE);
                    if (uri == t->upgradedFrom) {
                        t->blockedHttp = uri;
                        std::wstring page = kInsecureUrl + UrlEncode(uri);
                        RunLater([id, page] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(page.c_str()); });
                    } else {
                        t->upgradedFrom = uri;
                        t->upgradedTo = L"https://" + uri.substr(7);
                        std::wstring up = t->upgradedTo;
                        RunLater([id, up] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(up.c_str()); });
                    }
                    return S_OK;
                }
            }
            if (!t->upgradedTo.empty() && uri == t->upgradedTo) a->get_NavigationId(&t->upgradeNavId);
            t->loading = true; t->pwState = L"none"; t->autoFilled.clear(); t->adsBlocked = 0; SendTab(*t);
            RunLater([id] { DropPermRequests(id); });
            return S_OK;
        }).Get(), &tok);

    t->wv->add_ContentLoading(Callback<ICoreWebView2ContentLoadingEventHandler>(
        [id](ICoreWebView2* w, ICoreWebView2ContentLoadingEventArgs*) {
            InWin in(WinOfTab(id));
            Tab* t = FindTab(id); if (!t) return S_OK;
            LPWSTR v; w->get_Source(&v); std::wstring u = Take(v);
            ComPtr<ICoreWebView2Controller2> c2;
            if (SUCCEEDED(t->ctrl.As(&c2))) {
                bool ours = StartsWith(u, kOrigin) || u == L"about:blank";
                c2->put_DefaultBackgroundColor(ours ? COREWEBVIEW2_COLOR{255, 17, 17, 22} : COREWEBVIEW2_COLOR{255, 255, 255, 255});
            }
            return S_OK;
        }).Get(), &tok);

    t->wv->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) {
            InWin in(WinOfTab(id));
            Mark("tab navigation completed");
            Tab* t = FindTab(id);
            if (!t) return S_OK;
            t->loading = false;
            if (t->wdsiHelp) WdsiFill(t);
            UINT64 nav = 0; a->get_NavigationId(&nav);
            if (t->upgradeNavId && nav == t->upgradeNavId) {
                BOOL ok = FALSE; a->get_IsSuccess(&ok);
                COREWEBVIEW2_WEB_ERROR_STATUS err; a->get_WebErrorStatus(&err);
                if (!ok && err != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED && err != COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED) {
                    t->blockedHttp = t->upgradedFrom;
                    std::wstring page = kInsecureUrl + UrlEncode(t->upgradedFrom);
                    RunLater([id, page] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Navigate(page.c_str()); });
                }
                t->upgradeNavId = 0; t->upgradedTo.clear();
                if (ok) t->upgradedFrom.clear();
            }
            {
                BOOL ok = FALSE; a->get_IsSuccess(&ok);
                COREWEBVIEW2_WEB_ERROR_STATUS err = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN; a->get_WebErrorStatus(&err);
                if (ok) { KidHistoryAdd(t); ApplyWellFilter(t); }
                else if (err == COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED) KidDnsCheck(id, t->url);
            }
            SendTab(*t);
            return S_OK;
        }).Get(), &tok);

    t->wv->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>(
        [id](ICoreWebView2* w, IUnknown*) {
            InWin in(WinOfTab(id));
            if (Tab* t = FindTab(id)) {
                BOOL b = FALSE, f = FALSE; w->get_CanGoBack(&b); w->get_CanGoForward(&f);
                t->canBack = b; t->canFwd = f; SendTab(*t);
            }
            return S_OK;
        }).Get(), &tok);

    t->wv->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) { InWin in(WinOfTab(id)); return OnPermissionRequested(id, a); }).Get(), &tok);

    t->wv->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) {
            InWin in(WinOfTab(id));
            if (BlockPopup(id, a)) return S_OK;
            ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args = a;
            ComPtr<ICoreWebView2Deferral> deferral;
            a->GetDeferral(&deferral);
            a->put_Handled(TRUE);
            int idx = StripIndex(id);
            Tab* from = FindTab(id);
            BOOL user = FALSE; a->get_IsUserInitiated(&user);
            bool background = user && (GetKeyState(VK_CONTROL) & 0x8000);
            int newId = CreateTab(L"", !background, idx < 0 ? -1 : idx + 1, false, L"", from && from->ghost);
            Tab* nt = FindTab(newId);
            if (nt) nt->openerId = id;
            if (!nt) { deferral->Complete(); return S_OK; }
            nt->pendingUrl = L"\x01opener";
            struct Pending { ComPtr<ICoreWebView2NewWindowRequestedEventArgs> args; ComPtr<ICoreWebView2Deferral> d; };
            auto p = std::make_shared<Pending>(Pending{args, deferral});
            RegisterOpener(newId, [p](Tab* t) {
                if (t && t->wv) p->args->put_NewWindow(t->wv.Get());
                p->d->Complete();
            });
            return S_OK;
        }).Get(), &tok);

    t->wv->add_WindowCloseRequested(Callback<ICoreWebView2WindowCloseRequestedEventHandler>(
        [id](ICoreWebView2*, IUnknown*) {
            InWin in(WinOfTab(id));
            if (Tab* t = FindTab(id)) {
                Tab* opener = FindTab(t->openerId);
                if (opener && IsAuthUrl(t->prevUrl)) opener->idpSite = SiteOf(HostOf(t->prevUrl));
                if (opener && !opener->ghost && IsAuthUrl(t->prevUrl)) {
                    int oid = opener->id; std::wstring host = HostOf(opener->url);
                    RunLater([oid, host] { OfferKeepLogin(oid, host); });
                }
            }
            RunLater([id] { CloseTab(id); });
            return S_OK;
        }).Get(), &tok);

    t->wv->add_ContainsFullScreenElementChanged(Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
        [id](ICoreWebView2* w, IUnknown*) {
            InWin in(WinOfTab(id));
            BOOL fs = FALSE; w->get_ContainsFullScreenElement(&fs);
            if (id == g_w->activeId) {
                g_w->htmlFullscreen = fs != FALSE;
                SetFullscreen(g_w->htmlFullscreen || g_w->f11);
            }
            return S_OK;
        }).Get(), &tok);

    t->wv->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
        [id](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) {
            InWin in(WinOfTab(id));
            COREWEBVIEW2_PROCESS_FAILED_KIND k; a->get_ProcessFailedKind(&k);
            if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) RunLater([] { Restart(); });
            else if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) RunLater([id] { if (Tab* t = FindTab(id)) if (t->wv) t->wv->Reload(); });
            return S_OK;
        }).Get(), &tok);

    ComPtr<ICoreWebView2_8> w8;
    if (SUCCEEDED(t->wv.As(&w8))) {
        auto audioChanged = [id](ICoreWebView2* w, IUnknown*) {
            InWin in(WinOfTab(id));
            Tab* t = FindTab(id); ComPtr<ICoreWebView2_8> x;
            if (t && SUCCEEDED(w->QueryInterface(IID_PPV_ARGS(&x)))) {
                BOOL p = FALSE, m = FALSE; x->get_IsDocumentPlayingAudio(&p); x->get_IsMuted(&m);
                t->audio = p; t->muted = m; SendTab(*t);
            }
            return S_OK;
        };
        w8->add_IsDocumentPlayingAudioChanged(Callback<ICoreWebView2IsDocumentPlayingAudioChangedEventHandler>(audioChanged).Get(), &tok);
        w8->add_IsMutedChanged(Callback<ICoreWebView2IsMutedChangedEventHandler>(audioChanged).Get(), &tok);
    }

    ComPtr<ICoreWebView2_15> w15;
    if (SUCCEEDED(t->wv.As(&w15))) {
        w15->add_FaviconChanged(Callback<ICoreWebView2FaviconChangedEventHandler>(
            [id](ICoreWebView2* w, IUnknown*) {
                InWin in(WinOfTab(id));
                ComPtr<ICoreWebView2_15> x;
                if (FAILED(w->QueryInterface(IID_PPV_ARGS(&x)))) return S_OK;
                LPWSTR fu; x->get_FaviconUri(&fu);
                if (Take(fu).empty()) { if (Tab* t = FindTab(id)) { t->favicon.clear(); SendTab(*t); } return S_OK; }
                x->GetFavicon(COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG, Callback<ICoreWebView2GetFaviconCompletedHandler>(
                    [id](HRESULT hr, IStream* st) {
                        InWin in(WinOfTab(id));
                        if (Tab* t = FindTab(id)) { t->favicon = (SUCCEEDED(hr) && st) ? StreamToDataUrl(st) : L""; SendTab(*t); }
                        return S_OK;
                    }).Get());
                return S_OK;
            }).Get(), &tok);
    }

    t->ctrl->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [id](ICoreWebView2Controller* c, ICoreWebView2AcceleratorKeyPressedEventArgs* a) { InWin in(WinOfTab(id)); return OnAccelerator(c, a, false); }).Get(), &tok);
    t->ctrl->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>(
        [id](ICoreWebView2Controller*, IUnknown*) { if (Win* w = WinOfTab(id)) w->focusChrome = false; return S_OK; }).Get(), &tok);
}

#include "identity.inc"

static void CreateWebView(Tab* t) {
    ComPtr<ICoreWebView2Environment> env = t->tor ? g_ghostEnv : g_env;
    if (!env || t->creating || t->ctrl) return;
    InWin in(t->win);
    t->creating = true;
    const int id = t->id;
    auto done = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [id](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
            InWin in(WinOfTab(id));
            Tab* t = FindTab(id);
            auto opener = (t && t->pendingUrl == L"\x01opener") ? TakeOpener(id) : nullptr;
            if (!t || FAILED(hr) || !c) {
                if (c) c->Close();
                if (auto o = TakeOpener(id)) o(nullptr);
                if (opener) opener(nullptr);
                if (t) { t->creating = false; SendTab(*t); }
                return S_OK;
            }
            Mark("tab view created");
            t->creating = false;
            t->ctrl = c;
            c->get_CoreWebView2(&t->wv);
            c->add_ZoomFactorChanged(Callback<ICoreWebView2ZoomFactorChangedEventHandler>([id](ICoreWebView2Controller* cc, IUnknown*) {
                InWin in(WinOfTab(id));
                double z = 1; cc->get_ZoomFactor(&z);
                if (Tab* x = FindTab(id)) if (std::abs(x->zoom - z) > 0.001) { x->zoom = z; SendTab(*x); }
                return S_OK;
            }).Get(), nullptr);
            ComPtr<ICoreWebView2Controller2> c2;
            if (SUCCEEDED(t->ctrl.As(&c2))) c2->put_DefaultBackgroundColor({255, 17, 17, 22});
            ConfigureContent(t);
            if (t->ghost) ApplyGhostProfiles();
            const bool active = t->id == g_w->activeId;
            c->put_ParentWindow(g_w->host);
            RECT rc; GetClientRect(g_w->host, &rc);
            c->put_Bounds(rc);
            c->put_IsVisible(active);
            if (!active) SetMemoryLow(t, true);
            ComPtr<ICoreWebView2_8> w8;
            if (t->muted && SUCCEEDED(t->wv.As(&w8))) w8->put_IsMuted(TRUE);
            ApplyWellZoom(t);
            Mark("tab configured");
            ApplyIdentity(t, [id, opener]() {
                InWin in(WinOfTab(id));
                Mark("tab identity set, navigating");
                Tab* t = FindTab(id);
                if (!t || !t->wv) { if (opener) opener(nullptr); return; }
                if (opener) {
                    t->pendingUrl.clear();
                    opener(t);
                } else {
                    std::wstring u = t->pendingUrl.empty() ? (t->ghost ? std::wstring(kNewTabUrl) + (t->tor ? L"?ghost&tor" : L"?ghost") : NewTabTarget()) : t->pendingUrl;
                    t->pendingUrl.clear();
                    if (t->url.empty()) t->url = u;
                    t->wv->Navigate(u.c_str());
                }
            });
            SendTab(*t);
            if (active) {
                SetWindowPos(g_w->host, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                JVal j = TabJson(*t);
                if (j.boolean(L"newtab")) FocusAddressBar(); else FocusContent();
            }
            return S_OK;
        });
    if (!t->ghost) { env->CreateCoreWebView2Controller(g_w->host, done.Get()); return; }
    ComPtr<ICoreWebView2Environment10> e10; ComPtr<ICoreWebView2ControllerOptions> o;
    if (SUCCEEDED(env.As(&e10)) && SUCCEEDED(e10->CreateCoreWebView2ControllerOptions(&o))) {
        o->put_ProfileName(L"Ghost");
        o->put_IsInPrivateModeEnabled(TRUE);
        if (SUCCEEDED(e10->CreateCoreWebView2ControllerWithOptions(g_w->host, o.Get(), done.Get()))) return;
    }
    done->Invoke(E_NOTIMPL, nullptr);
}

static size_t SlotFor(const Win* w, int index) {
    auto in = TabsIn(w);
    if (index >= 0 && index < (int)in.size()) return (size_t)IndexOf(in[index]->id);
    return g_tabs.size();
}
static int StripIndex(int id) {
    Win* w = WinOfTab(id);
    auto in = TabsIn(w);
    for (size_t i = 0; i < in.size(); ++i) if (in[i]->id == id) return (int)i;
    return -1;
}

static int CreateTab(const std::wstring& url, bool activate, int index, bool lazy, const std::wstring& title, bool ghost) {
    auto t = std::make_unique<Tab>();
    t->id = g_nextId++;
    t->win = g_w;
    t->ghost = ghost && !KidMode();
    if (t->ghost) { GhostOpened(); t->tor = GhostTorSession(); }
    t->pendingUrl = url;
    t->title = title;
    t->lastActive = GetTickCount64();
    int id = t->id;
    Tab* raw = t.get();
    g_tabs.insert(g_tabs.begin() + SlotFor(g_w, index), std::move(t));
    SendTab(*raw);
    SendOrder();
    if (!lazy) CreateWebView(raw);
    if (activate) Activate(id);
    return id;
}

static void Activate(int id) {
    Tab* t = FindTab(id);
    if (!t) return;
    InWin in(t->win);
    HideVault();
    Tab* prev = Active();
    if (prev && prev != t) {
        prev->lastActive = GetTickCount64();
        if (prev->ctrl) { prev->ctrl->put_IsVisible(FALSE); SetMemoryLow(prev, true); }
        if (g_w->htmlFullscreen) { g_w->htmlFullscreen = false; SetFullscreen(g_w->f11); }
    }
    g_w->activeId = id;
    t->lastActive = GetTickCount64();
    if (!t->ctrl) {
        CreateWebView(t);
    } else {
        RECT rc; GetClientRect(g_w->host, &rc);
        t->ctrl->put_Bounds(rc);
        t->ctrl->put_IsVisible(TRUE);
        SetMemoryLow(t, false);
        t->sleeping = false;
        JVal j = TabJson(*t);
        if (j.boolean(L"newtab")) FocusAddressBar(); else FocusContent();
    }
    if (KidMode()) RunLater(WellTick);
    SendTab(*t);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"active")); m.set(L"id", JVal::N(id)); Send(m);
    UpdateTitle();
}

static void TabLeft(int id, int pos) {
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"closed")); m.set(L"id", JVal::N(id)); Send(m);
    if (g_w->closingTabs) return;
    auto left = TabsIn(g_w);
    if (left.empty()) {
        if (g_kiosk) CreateTab(L"", true, -1, false);
        else PostMessageW(g_w->hwnd, WM_CLOSE, 0, 0);
        return;
    }
    if (id == g_w->activeId) {
        g_w->activeId = 0;
        Activate(left[std::min(pos, (int)left.size() - 1)]->id);
    }
    SendOrder();
}

static void CloseTab(int id) {
    int idx = IndexOf(id);
    if (idx < 0) return;
    Tab* t = g_tabs[idx].get();
    InWin in(t->win);
    const int pos = StripIndex(id);
    DropPermRequests(id);
    DropDownloads(id);
    KidForgetTab(id);
    std::wstring url = t->url.empty() ? t->pendingUrl : t->url;
    const bool ghost = t->ghost;
    if (!ghost && !url.empty() && !StartsWith(url, kOrigin) && url[0] != L'\x01') {
        g_closedStack.push_back(url);
        if (g_closedStack.size() > 25) g_closedStack.erase(g_closedStack.begin());
    }
    if (id == g_w->activeId && g_w->htmlFullscreen) { g_w->htmlFullscreen = false; SetFullscreen(g_w->f11); }
    if (t->ctrl) t->ctrl->Close();
    if (auto o = TakeOpener(id)) o(nullptr);
    g_tabs.erase(g_tabs.begin() + idx);
    if (ghost && !GhostTabs()) { GhostClosed(); SendSettingsState(); }
    TabLeft(id, pos);
}

static void MoveTab(int id, int index) {
    int from = IndexOf(id);
    if (from < 0) return;
    Win* w = g_tabs[from]->win;
    InWin in(w);
    index = std::max(0, std::min(index, (int)TabsIn(w).size() - 1));
    auto t = std::move(g_tabs[from]);
    g_tabs.erase(g_tabs.begin() + from);
    g_tabs.insert(g_tabs.begin() + SlotFor(w, index), std::move(t));
    SendOrder();
}

static void MoveTabToWindow(int id, Win* dest, int index) {
    int from = IndexOf(id);
    if (from < 0 || !Alive(dest) || g_tabs[from]->win == dest) return;
    Tab* t = g_tabs[from].get();
    Win* src = t->win;
    const int pos = StripIndex(id);
    {
        InWin in(src);
        if (id == g_w->activeId && g_w->htmlFullscreen) { g_w->htmlFullscreen = false; SetFullscreen(g_w->f11); }
    }
    if (t->ctrl) { t->ctrl->put_IsVisible(FALSE); t->ctrl->put_ParentWindow(dest->host); }
    auto own = std::move(g_tabs[from]);
    g_tabs.erase(g_tabs.begin() + from);
    t->win = dest;
    g_tabs.insert(g_tabs.begin() + SlotFor(dest, index), std::move(own));
    { InWin in(src); TabLeft(id, pos); }
    InWin in(dest);
    SendTab(*t);
    SendOrder();
    Activate(id);
}

static void CycleTab(int dir) {
    auto in = TabsIn(g_w);
    int n = (int)in.size(), i = StripIndex(g_w->activeId);
    if (i < 0 || !n) return;
    Activate(in[((i + dir) % n + n) % n]->id);
}

static void NavigateActive(const std::wstring& text) {
    HideVault();
    std::wstring url = ResolveInput(text);
    Tab* t = Active();
    if (url.empty() || !t) return;
    if (t->wv) { t->wv->Navigate(url.c_str()); FocusContent(); }
    else { t->pendingUrl = url; CreateWebView(t); }
}

static ComPtr<ICoreWebView2Profile> Profile() {
    ComPtr<ICoreWebView2_13> w13; ComPtr<ICoreWebView2Profile> p;
    if (auto c = AnyChrome(); c && SUCCEEDED(c.As(&w13))) w13->get_Profile(&p);
    return p;
}

static void ApplyProfileTo(ICoreWebView2Profile* p) {
    std::wstring cs = g_settings.str(L"colorScheme");
    p->put_PreferredColorScheme(cs == L"light" ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT
                              : cs == L"system" ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO
                                                : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK);
    std::wstring dl = g_settings.str(L"downloadFolder");
    if (!dl.empty() && PathIsDirectoryW(dl.c_str())) p->put_DefaultDownloadFolderPath(dl.c_str());
    ComPtr<ICoreWebView2Profile3> p3;
    if (SUCCEEDED(p->QueryInterface(IID_PPV_ARGS(&p3))))
        p3->put_PreferredTrackingPreventionLevel((COREWEBVIEW2_TRACKING_PREVENTION_LEVEL)(int)g_settings.num(L"trackingPrevention", 2));
    ComPtr<ICoreWebView2Profile6> p6;
    if (SUCCEEDED(p->QueryInterface(IID_PPV_ARGS(&p6)))) {
        p6->put_IsPasswordAutosaveEnabled(FALSE);
        p6->put_IsGeneralAutofillEnabled(g_settings.boolean(L"autofill"));
    }
}
static void ApplyProfileSettings() {
    auto p = Profile();
    if (!p) return;
    ApplyProfileTo(p.Get());
    ApplyGhostProfiles();
    for (auto& t : g_tabs) ApplyReputation(t.get());
}

static void TrimSiteCaches() {
    int mb = (int)g_settings.num(L"cacheLimitMb", 250);
    auto p = Profile(); LPWSTR path = nullptr;
    if (mb <= 0 || !p || FAILED(p->get_ProfilePath(&path))) return;
    std::wstring dir = Take(path) + L"\\Service Worker\\CacheStorage";
    std::thread([dir, mb] {
        std::error_code ec; unsigned long long total = 0;
        for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) total += it->file_size(ec);
        if (total <= ((unsigned long long)mb << 20)) return;
        RunLater([] {
            auto p = Profile(); ComPtr<ICoreWebView2Profile2> p2;
            if (p && SUCCEEDED(p.As(&p2)))
                p2->ClearBrowsingData(COREWEBVIEW2_BROWSING_DATA_KINDS_CACHE_STORAGE,
                    Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>([](HRESULT) { return S_OK; }).Get());
        });
    }).detach();
}

static bool HistOnClearData();
static void ClearBrowsingData() {
    auto p = Profile(); ComPtr<ICoreWebView2Profile2> p2;
    if (!p || FAILED(p.As(&p2))) return;
    const bool histCleared = HistOnClearData();
    p2->ClearBrowsingDataAll(Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>([histCleared](HRESULT hr) {
        Toast(FAILED(hr) ? L"Could not clear browsing data" : histCleared ? L"Browsing data cleared" : L"Browsing data cleared. History is locked, so it was kept.");
        return S_OK;
    }).Get());
    g_closedStack.clear();
}

static void PickDownloadFolder() {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    DWORD opts = 0; dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(L"Choose download folder");
    if (FAILED(dlg->Show(g_w->hwnd))) return;
    ComPtr<IShellItem> item; LPWSTR path = nullptr;
    if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        g_settings.set(L"downloadFolder", JVal::S(Take(path)));
        SaveSettings(); ApplyProfileSettings(); SendSettingsState();
    }
}

static JVal WindowSession(Win* w) {
    JVal e = JVal::O(), tabs = JVal::A();
    int active = 0;
    for (Tab* t : TabsIn(w)) {
        if (t->ghost) continue;
        std::wstring u = t->url.empty() ? t->pendingUrl : t->url;
        if (!u.empty() && u[0] == L'\x01') u.clear();
        if (StartsWith(u, kOrigin)) u.clear();
        std::wstring title = t->title;
        std::wstring lu = Lower(u);
        if (StartsWith(lu, L"about:") || StartsWith(lu, L"data:")) {
            u = t->wellShown ? t->wellReturn : L"";
            title.clear();
        }
        JVal x = JVal::O(); x.set(L"url", JVal::S(u)); x.set(L"title", JVal::S(title));
        if (t->id == w->activeId) active = (int)tabs.a.size();
        tabs.push(x);
    }
    e.set(L"tabs", tabs); e.set(L"active", JVal::N(active));
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (w->fullscreen) wp = w->prevPlacement; else GetWindowPlacement(w->hwnd, &wp);
    JVal p = JVal::O();
    p.set(L"l", JVal::N(wp.rcNormalPosition.left)); p.set(L"t", JVal::N(wp.rcNormalPosition.top));
    p.set(L"r", JVal::N(wp.rcNormalPosition.right)); p.set(L"b", JVal::N(wp.rcNormalPosition.bottom));
    p.set(L"max", JVal::B(wp.showCmd == SW_SHOWMAXIMIZED || (wp.flags & WPF_RESTORETOMAXIMIZED)));
    e.set(L"window", p);
    return e;
}

static void SaveSession() {
    JVal s = JVal::O(), more = JVal::A();
    bool first = true;
    for (auto& w : g_wins) {
        if (!w->hwnd) continue;
        JVal e = WindowSession(w.get());
        if (first) { for (auto& kv : e.o) s.set(kv.first, kv.second); first = false; }
        else if (!e.get(L"tabs")->a.empty()) more.push(e);
    }
    if (!more.a.empty()) s.set(L"windows", more);
    JVal origins = JVal::A(); for (auto& o : g_origins) origins.push(JVal::S(o));
    s.set(L"origins", origins);
    WriteAll(g_dataDir + (KidMode() ? L"\\kidsession.json" : L"\\session.json"), ToUtf8(s.dump()));
}

static void RestoreTabs(const JVal& e, bool activate) {
    const JVal* tabs = e.get(L"tabs");
    if (!tabs || tabs->t != JVal::Arr) return;
    int active = std::max(0, std::min((int)e.num(L"active", 0), (int)tabs->a.size() - 1));
    int activeId = 0;
    for (size_t i = 0; i < tabs->a.size(); ++i) {
        int id = CreateTab(tabs->a[i].str(L"url"), false, -1, true, tabs->a[i].str(L"title"));
        if ((int)i == active) activeId = id;
    }
    if (activate && activeId) Activate(activeId);
}

static Win* NewWindow(const RECT* where, bool maximized);
static bool SavedRect(const JVal* w, RECT& r);
static void OpenStartupTabs() {
    bool restore = g_settings.str(L"startup") == L"restore" || KidMode() || g_restarted;
    if (restore) {
        RestoreTabs(g_session, g_startUrls.empty());
        const JVal* more = g_session.get(L"windows");
        if (more && more->t == JVal::Arr && !KidMode())
            for (auto& e : more->a) {
                const JVal* tabs = e.get(L"tabs");
                if (!tabs || tabs->t != JVal::Arr || tabs->a.empty()) continue;
                RECT r; bool placed = SavedRect(e.get(L"window"), r);
                const JVal* p = e.get(L"window");
                Win* w = NewWindow(placed ? &r : nullptr, p && p->boolean(L"max"));
                InWin in(w);
                RestoreTabs(e, true);
            }
    }
    for (auto& u : g_startUrls) CreateTab(ResolveInput(u), true, -1, false);
    g_startUrls.clear();
    auto mine = TabsIn(g_w);
    if (mine.empty()) CreateTab(L"", true, -1, false);
    else if (!g_w->activeId) Activate(mine.back()->id);
    ApplyAwake();
}

static std::string LoadUiFile(const std::wstring& name) {
    if (!g_uiDir.empty()) { std::string s; ReadAll(g_uiDir + L"\\" + name, s); return s; }
    int id = name == L"shell.html" ? IDR_SHELL : name == L"newtab.html" ? IDR_NEWTAB : name == L"insecure.html" ? IDR_INSECURE : name == L"vault.html" ? IDR_VAULT : 0;
    if (!id) return {};
    static std::map<int, std::string> cache;
    auto it = cache.find(id);
    if (it == cache.end()) it = cache.emplace(id, Unpack(id)).first;
    return it->second;
}

static std::string KidTilesJson();
static std::string KidSearchMode();
static bool KidSearchApproved();
static HRESULT ServeUi(ICoreWebView2WebResourceRequestedEventArgs* args, int view, ICoreWebView2Environment* env) {
    if (!env) env = g_env.Get();
    ComPtr<ICoreWebView2WebResourceRequest> req; args->get_Request(&req);
    LPWSTR u; req->get_Uri(&u);
    std::wstring uri = Take(u);
    size_t slash = uri.find(L'/', uri.find(L"://") + 3);
    std::wstring path = slash == std::wstring::npos ? L"" : uri.substr(slash + 1);
    path = path.substr(0, path.find_first_of(L"?#"));
    std::string body; int status = 200;
    if (path == L"shell" && view == 1) { Mark("shell requested"); body = LoadUiFile(L"shell.html"); Mark("shell unpacked"); }
    else if ((path == L"newtab" || path == L"insecure") || (path == L"vault" && view == 2)) {
        body = LoadUiFile(path + L".html");
        std::string accent = ToUtf8(g_settings.str(L"accent", L"#8b7cff"));
        for (size_t p; (p = body.find("{{ACCENT}}")) != std::string::npos;) body.replace(p, 10, accent);
        if (path == L"newtab") {
            std::string tiles = KidTilesJson(), search = KidSearchMode();
            for (size_t p; (p = body.find("{{KIDSITES}}")) != std::string::npos;) body.replace(p, 12, tiles);
            for (size_t p; (p = body.find("{{KIDSEARCH}}")) != std::string::npos;) body.replace(p, 13, search);
        }
    }
    if (body.empty()) { status = 404; body = "Not found"; }
    ComPtr<IStream> st; st.Attach(SHCreateMemStream((const BYTE*)body.data(), (UINT)body.size()));
    ComPtr<ICoreWebView2WebResourceResponse> resp;
    std::wstring headers =
        L"Content-Type: text/html; charset=utf-8\r\n"
        L"Cache-Control: no-store\r\n"
        L"X-Content-Type-Options: nosniff\r\n"
        L"Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; font-src data:";
    env->CreateWebResourceResponse(st.Get(), status, status == 200 ? L"OK" : L"Not Found", headers.c_str(), &resp);
    args->put_Response(resp.Get());
    if (path == L"shell") Mark("shell served");
    return S_OK;
}

#include "vault_host.inc"
#include "bookmarks.inc"
#include "permissions.inc"
#include "perf.inc"
#include "leaks.inc"
#include "guard.inc"
#include "kid.inc"
#include "wellbeing.inc"
#include "kidlock.inc"
#include "family.inc"
#include "privacy.inc"
#include "defaultbrowser.inc"
#include "report.inc"
#include "update.inc"

static bool KidUiAllowed(const std::wstring& type) {
    static const wchar_t* const kid[] = {L"activate", L"back", L"forward", L"bookmarksSave", L"close", L"closeTab", L"focusContent",
        L"getPerms", L"layout", L"max", L"min", L"move", L"mute", L"navigate", L"newTab", L"permAnswer", L"preconnect", L"ready",
        L"reload", L"reopen", L"settings", L"stop", L"home", L"tabMenu", L"zoomReset", L"drawer", L"settingsPage"};
    for (auto k : kid) if (type == k) return true;
    if (!ParentActive()) return false;
    static const wchar_t* const parent[] = {L"setPerm", L"resetPerms", L"restart", L"pickDownloadFolder", L"popupAllow", L"downloadAnswer", L"bookmarkImport"};
    for (auto k : parent) if (type == k) return true;
    return false;
}

using Action = std::function<void()>;

static void ReopenClosed() {
    if (g_closedStack.empty()) return;
    auto u = g_closedStack.back(); g_closedStack.pop_back();
    CreateTab(u, true, -1, false);
}

static void OpenDownloads() {
    Tab* t = Active(); ComPtr<ICoreWebView2_9> w9;
    if (t && t->wv && SUCCEEDED(t->wv.As(&w9))) w9->OpenDefaultDownloadDialog();
}

static void TabMenu(int id) {
    Tab* t = FindTab(id); if (!t) return;
    InWin in(t->win);
    int idx = StripIndex(id), n = (int)TabsIn(g_w).size();
    enum { NEWTAB = 1, RELOAD, DUP, MUTE, NEWWIN, CLOSE, OTHERS, RIGHT, REOPEN };
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, NEWTAB, L"New tab to the right");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, RELOAD, L"Reload");
    AppendMenuW(m, MF_STRING | (t->url.empty() || StartsWith(t->url, kNewTabUrl) ? MF_GRAYED : 0), DUP, L"Duplicate");
    AppendMenuW(m, MF_STRING, MUTE, t->muted ? L"Unmute tab" : L"Mute tab");
    if (!KidMode()) AppendMenuW(m, MF_STRING | (n > 1 ? 0 : MF_GRAYED), NEWWIN, L"Move to new window");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CLOSE, L"Close tab	Ctrl+W");
    AppendMenuW(m, MF_STRING | (n > 1 ? 0 : MF_GRAYED), OTHERS, L"Close other tabs");
    AppendMenuW(m, MF_STRING | (idx >= 0 && idx < n - 1 ? 0 : MF_GRAYED), RIGHT, L"Close tabs to the right");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_closedStack.empty() ? MF_GRAYED : 0), REOPEN, L"Reopen closed tab	Ctrl+Shift+T");
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_w->hwnd);
    int cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, g_w->hwnd, nullptr);
    PostMessageW(g_w->hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    t = FindTab(id); if (!t) return;
    std::vector<int> close;
    switch (cmd) {
    case NEWTAB: CreateTab(L"", true, StripIndex(id) + 1, false); break;
    case RELOAD: if (t->wv) t->wv->Reload(); break;
    case DUP: CreateTab(t->url, true, StripIndex(id) + 1, false, L"", t->ghost); break;
    case MUTE: {
        ComPtr<ICoreWebView2_8> w8; t->muted = !t->muted;
        if (t->wv && SUCCEEDED(t->wv.As(&w8))) w8->put_IsMuted(t->muted);
        SendTab(*t); break;
    }
    case NEWWIN: TearOff(id, nullptr); break;
    case CLOSE: CloseTab(id); break;
    case OTHERS: for (Tab* x : TabsIn(g_w)) if (x->id != id) close.push_back(x->id); break;
    case RIGHT: { auto strip = TabsIn(g_w); for (int i = StripIndex(id) + 1; i < (int)strip.size(); ++i) close.push_back(strip[i]->id); break; }
    case REOPEN: ReopenClosed(); break;
    }
    if (!close.empty()) { Activate(id); for (int x : close) CloseTab(x); }
}

static void DarkMenus() {
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        using SetMode = int(WINAPI*)(int);
        using Flush = void(WINAPI*)();
        if (auto f = (SetMode)GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(2);
        if (auto g = (Flush)GetProcAddress(ux, MAKEINTRESOURCEA(136))) g();
    }
}

static bool StartFind(bool check) {
    Tab* t = Active();
    ComPtr<ICoreWebView2_28> w28; ComPtr<ICoreWebView2Find> find;
    ComPtr<ICoreWebView2Environment15> e15; ComPtr<ICoreWebView2FindOptions> opt;
    if (!t || !t->wv || FAILED(t->wv.As(&w28)) || FAILED(w28->get_Find(&find)) ||
        FAILED(EnvOf(g_w->activeId).As(&e15)) || FAILED(e15->CreateFindOptions(&opt))) return false;
    if (check) return true;
    opt->put_FindTerm(L"");
    find->Start(opt.Get(), Callback<ICoreWebView2FindStartCompletedHandler>([](HRESULT) { return S_OK; }).Get());
    return true;
}

static Action Shortcut(UINT key, bool ctrl, bool shift, bool alt, bool repeat, bool fromChrome) {
    auto activeWv = [] { Tab* t = Active(); return t ? t->wv : ComPtr<ICoreWebView2>(); };
    auto noop = [] {};
    if (ctrl && !alt) {
        switch (key) {
        case 'T':
            if (repeat) return noop;
            if (shift) return [] { ReopenClosed(); };
            return [] { CreateTab(L"", true, -1, false); };
        case 'N':
            if (repeat) return noop;
            if (shift) return [] { OpenGhostTab(L""); };
            if (KidMode()) return [] { CreateTab(L"", true, -1, false); };
            return [] { OpenNewWindow(); };
        case 'H':
            if (repeat || shift || KidMode()) return noop;
            return [] { JVal m = JVal::O(); m.set(L"type", JVal::S(L"openHistory")); Send(m); };
        case 'W': case VK_F4:
            if (repeat) return noop;
            if (g_w->settingsPage) return [] { JVal m = JVal::O(); m.set(L"type", JVal::S(L"closeSettingsTab")); Send(m); };
            return [] { if (Tab* t = Active()) CloseTab(t->id); };
        case VK_TAB: return [shift] { CycleTab(shift ? -1 : 1); };
        case VK_NEXT: return [] { CycleTab(1); };
        case VK_PRIOR: return [] { CycleTab(-1); };
        case 'L': return [] { FocusAddressBar(); };
        case 'D': if (repeat || shift) return noop; return [] { JVal m = JVal::O(); m.set(L"type", JVal::S(L"bookmarkToggle")); Send(m); };
        case VK_OEM_COMMA: return [] { JVal m = JVal::O(); m.set(L"type", JVal::S(L"toggleSettings")); Send(m); };
        case 'F':
            if (g_w->settingsPage) return [] { JVal m = JVal::O(); m.set(L"type", JVal::S(L"findSetting")); Send(m); };
            if (StartFind(true)) return [] { StartFind(false); }; return nullptr;
        case 'J': if (repeat || shift || KidMode()) return noop; return [] { OpenDownloads(); };
        case 'R': if (fromChrome) return [activeWv] { if (auto w = activeWv()) w->Reload(); }; return nullptr;
        }
        if (key >= '1' && key <= '9') {
            return [key] {
                auto in = TabsIn(g_w);
                if (in.empty()) return;
                int i = key == '9' ? (int)in.size() - 1 : (int)(key - '1');
                if (i < (int)in.size()) Activate(in[i]->id);
            };
        }
    }
    if ((alt && !ctrl && key == 'D') || (!ctrl && !alt && key == VK_F6)) return [] { FocusAddressBar(); };
    if (!ctrl && !alt && !shift && key == VK_ESCAPE && !fromChrome && g_w->drawerOpen)
        return [] { g_w->drawerOpen = false; JVal m = JVal::O(); m.set(L"type", JVal::S(L"closeDrawer")); Send(m); };
    if (!ctrl && !alt && key == VK_F11) {
        if (repeat) return noop;
        return [] { g_w->f11 = !g_w->fullscreen; SetFullscreen(g_w->f11); };
    }
    if (fromChrome) {
        if (key == VK_F5) return [activeWv] { if (auto w = activeWv()) w->Reload(); };
        if (alt && key == VK_LEFT) return [activeWv] { if (auto w = activeWv()) w->GoBack(); };
        if (alt && key == VK_RIGHT) return [activeWv] { if (auto w = activeWv()) w->GoForward(); };
    }
    return nullptr;
}

static HRESULT OnAccelerator(ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a, bool fromChrome) {
    COREWEBVIEW2_KEY_EVENT_KIND kind; a->get_KeyEventKind(&kind);
    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return S_OK;
    UINT key; a->get_VirtualKey(&key);
    COREWEBVIEW2_PHYSICAL_KEY_STATUS st{}; a->get_PhysicalKeyStatus(&st);
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    if (Action act = Shortcut(key, ctrl, shift, alt, st.WasKeyDown != FALSE, fromChrome)) {
        a->put_Handled(TRUE);
        RunLater(std::move(act));
    }
    return S_OK;
}

static bool KidUiAllowed(const std::wstring& type);
static void OnUiMessage(const JVal& m) {
    std::wstring type = m.str(L"type");
    if (type == L"kidMoreTime") { KidMoreTime(m.str(L"pass"), (int)m.num(L"minutes")); return; }
    if (type == L"kidGetUsage") { if (ParentActive() || !KidMode()) SendKidUsage(); return; }
    if (StartsWith(type, L"kid")) { KidMessage(type, m); return; }
    if (StartsWith(type, L"acct")) { AccountMessage(type, m); return; }
    if (StartsWith(type, L"fam")) { FamilyMessage(type, m); return; }
    if (StartsWith(type, L"hist") || StartsWith(type, L"ghost") || StartsWith(type, L"tor")) { PrivacyMessage(type, m); return; }
    if (KidMode() && !KidUiAllowed(type)) return;
    if (StartsWith(type, L"defBrowser")) { DefaultBrowserMessage(type); return; }
    if (type == L"reportFalseAlert" || type == L"showSelf") { ReportMessage(type); return; }
    if (StartsWith(type, L"upd")) { UpdateMessage(type); return; }
    int id = (int)m.num(L"id", 0);
    Tab* t = Active();
    if (type == L"ready") {
        Mark("shell ready");
        g_w->uiReady = true;
        FamilyStart();
        JVal init = JVal::O();
        init.set(L"type", JVal::S(L"init"));
        { JVal pub = g_settings; KidDecorate(pub); init.set(L"settings", pub); }
        init.set(L"bookmarks", g_bookmarks);
        init.set(L"importSources", BookmarkSourcesJson());
        init.set(L"version", JVal::S(g_version));
        init.set(L"appVersion", JVal::S(UMBRA_VERSION_WSTR));
        init.set(L"restartNeeded", JVal::B(StartupSignature() != g_runningSig));
        init.set(L"args", JVal::S(g_runningArgs));
        Send(init);
        BroadcastVaultState();
        for (Tab* tab : TabsIn(g_w)) SendTab(*tab);
        SendOrder();
        SendWindowState();
        if (!g_w->shown) SetTimer(g_w->hwnd, TIMER_SHOW, 1, nullptr);
    } else if (type == L"layout") {
        g_w->view[0] = m.num(L"x"); g_w->view[1] = m.num(L"y"); g_w->view[2] = m.num(L"w"); g_w->view[3] = m.num(L"h");
        g_w->strip = m.num(L"strip", 40);
        Layout();
    } else if (type == L"newTab") {
        std::wstring u = m.str(L"url");
        CreateTab(u.empty() ? L"" : ResolveInput(u), true, -1, false);
    } else if (type == L"closeTab") CloseTab(id);
    else if (type == L"activate") { if (WinOfTab(id) == g_w) Activate(id); }
    else if (type == L"move") { if (WinOfTab(id) == g_w) MoveTab(id, (int)m.num(L"index", 0)); }
    else if (type == L"tabDrag") { if (WinOfTab(id) == g_w) DragHint(id, m.boolean(L"out")); }
    else if (type == L"tabDrop") {
        if (WinOfTab(id) == g_w) { DragHint(id, false); POINT at; GetCursorPos(&at); DropTab(id, at); }
        JVal r = JVal::O(); r.set(L"type", JVal::S(L"dragDone")); r.set(L"id", JVal::N(id)); Send(r);
    }
    else if (type == L"navigate") NavigateActive(m.str(L"text"));
    else if (type == L"back") { if (t && t->wv) t->wv->GoBack(); }
    else if (type == L"forward") { if (t && t->wv) t->wv->GoForward(); }
    else if (type == L"reload") { if (t && t->wv) t->wv->Reload(); }
    else if (type == L"home") { if (t && t->wv) t->wv->Navigate(NewTabTarget().c_str()); }
    else if (type == L"stop") { if (t && t->wv) t->wv->Stop(); }
    else if (type == L"focusContent") FocusContent();
    else if (type == L"mute") {
        Tab* x = FindTab(id); ComPtr<ICoreWebView2_8> w8;
        if (x) {
            x->muted = !x->muted;
            if (x->wv && SUCCEEDED(x->wv.As(&w8))) w8->put_IsMuted(x->muted);
            SendTab(*x);
        }
    } else if (type == L"min") { if (!g_kiosk) ShowWindow(g_w->hwnd, SW_MINIMIZE); }
    else if (type == L"max") { if (!g_kiosk) ShowWindow(g_w->hwnd, IsZoomed(g_w->hwnd) ? SW_RESTORE : SW_MAXIMIZE); }
    else if (type == L"close") { if (!g_lockOn) PostMessageW(g_w->hwnd, WM_CLOSE, 0, 0); }
    else if (type == L"settings") {
        if (const JVal* s = m.get(L"settings")) if (MergeSettings(*s)) Toast(L"That value isn't valid");
        ApplyVaultCapture();
        SaveSettings();
        for (auto& w : g_wins) if (w->hwnd) { InWin in(w.get()); ApplyBackdrop(); }
        ApplyProfileSettings();
        SendSettingsState();
        ApplyAwake();
        UpdateAdHosts();
        RefreshWellFilter();
    } else if (type == L"restart") Restart();
    else if (type == L"preconnect") Preconnect(m.str(L"text"));
    else if (type == L"suggest") SendSuggestions(m.str(L"text"), m.num(L"seq"), m.boolean(L"fresh"));
    else if (type == L"popup") {
        g_w->popup[0] = m.num(L"x"); g_w->popup[1] = m.num(L"y"); g_w->popup[2] = m.num(L"w"); g_w->popup[3] = m.num(L"h");
        Layout();
    }
    else if (type == L"downloadAnswer") AnswerDownload((int)m.num(L"id"), m.boolean(L"keep"));
    else if (type == L"popupAllow") {
        std::wstring url = m.str(L"url"), site = m.str(L"site");
        if (m.boolean(L"always") && !site.empty() && ValidKeepList(site)) { AddToList(L"popupAllowSites", site); SaveSettings(); SendSettingsState(); }
        std::wstring l = Lower(url);
        Tab* from = FindTab((int)m.num(L"tab"));
        if (StartsWith(l, L"https://") || StartsWith(l, L"http://")) CreateTab(url, true, -1, false, L"", from && from->ghost);
    }
    else if (type == L"clearData") ClearBrowsingData();
    else if (type == L"pickDownloadFolder") RunLater(PickDownloadFolder);
    else if (type == L"reopen") ReopenClosed();
    else if (type == L"tabMenu") RunLater([id] { TabMenu(id); });
    else if (type == L"zoomReset") {
        if (t && t->ctrl) {
            double z = KidMode() ? g_settings.num(L"kidZoom", 100) / 100.0 : 1.0;
            t->ctrl->put_ZoomFactor(z);
            t->zoom = z; SendTab(*t);
        }
    }
    else if (type == L"downloads") OpenDownloads();
    else if (type == L"drawer") g_w->drawerOpen = m.boolean(L"open");
    else if (type == L"settingsPage") {
        g_w->settingsPage = m.boolean(L"on");
        if (g_w->settingsPage && g_w->chromeCtrl) g_w->chromeCtrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        else if (!g_w->settingsPage) FocusContent();
    }
    else if (type == L"openVault") {
        if (m.boolean(L"returnAfter") && g_vaultExists && !g_vault.Unlocked()) g_vaultReturnAfterUnlock = true;
        OpenVaultWindow();
    }
    else if (type == L"closeVault") HideVault();
    else if (type == L"permAnswer") AnswerPerms((int)m.num(L"tab"), m.str(L"origin"), m.str(L"choice"));
    else if (type == L"getPerms") SendPermSettings();
    else if (type == L"setPerm") SetSitePermission(m.str(L"origin"), m.str(L"kind"), m.str(L"state"));
    else if (type == L"resetPerms") ResetSitePermissions(m.str(L"origin"));
    else if (type == L"openVaultImport") { g_vaultPendingView = L"security"; OpenVaultWindow(); DeliverVaultView(); }
    else if (type == L"bookmarksSave") { if (const JVal* b = m.get(L"items")) SaveBookmarksFrom(*b); }
    else if (type == L"bookmarkImport") ImportBookmarks(m.str(L"source"));
    else if (type == L"lockVault") LockVault();
    else if (type == L"keyMenu") ShowKeyBar(g_w->activeId, false);
    else if (type == L"fill") FillEntry((int)m.num(L"tab"), m.str(L"entry"));
    else if (type == L"fillNew") FillNew((int)m.num(L"tab"), L"");
    else if (type == L"fillRotation" || type == L"fillChange") FillNew((int)m.num(L"tab"), m.str(L"entry"));
    else if (type == L"changePassword") StartRotation(m.str(L"entry"));
    else if (type == L"savePending") CommitPending((int)m.num(L"tab"), m.boolean(L"keep"), m.str(L"choice"));
    else if (type == L"dismissPending") DismissPending((int)m.num(L"tab"), m.boolean(L"never"), m.boolean(L"keep"));
    else if (type == L"keepSite" || type == L"neverAsk") {
        std::wstring site = SiteOf(m.str(L"site"));
        if (!site.empty() && site.size() < 256 && ValidKeepList(site) && site.find(L'.') != std::wstring::npos) {
            std::wstring idp;
            if (type == L"keepSite") idp = KeepSignIn((int)m.num(L"tab"), site);
            else AddToList(L"neverAskSites", site);
            SaveSettings();
            SendSettingsState();
            if (type == L"keepSite") Toast(L"You'll stay signed in on " + site + (idp.empty() ? L"" : L" and " + idp));
        }
    }
}

static void Fatal(const wchar_t* what, HRESULT hr) {
    wchar_t buf[512];
    swprintf(buf, 512, L"%s\n\nError 0x%08X", what, (unsigned)hr);
    MessageBoxW(g_w->hwnd, buf, L"Umbra", MB_ICONERROR);
    ExitProcess(1);
}

static void CreateChrome(Win* w) {
    g_env->CreateCoreWebView2Controller(w->hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [w](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
            if (!Alive(w) || !w->hwnd) { if (c) c->Close(); return S_OK; }
            InWin in(w);
            if ((FAILED(hr) || !c) && w == g_wins.front().get()) { Fatal(L"Could not create the browser UI.", hr); return S_OK; }
            if (FAILED(hr) || !c) {
                RunLater([w] { for (Tab* t : TabsIn(w)) MoveTabToWindow(t->id, g_wins.front().get(), -1); });
                return S_OK;
            }
            g_w->chromeCtrl = c;
            c->get_CoreWebView2(&g_w->chrome);
            ComPtr<ICoreWebView2Controller2> c2;
            if (SUCCEEDED(g_w->chromeCtrl.As(&c2))) c2->put_DefaultBackgroundColor({0, 0, 0, 0});

            ComPtr<ICoreWebView2Settings> s; g_w->chrome->get_Settings(&s);
            s->put_AreDevToolsEnabled(!g_uiDir.empty());
            s->put_IsStatusBarEnabled(FALSE);
            s->put_IsZoomControlEnabled(FALSE);
            s->put_AreHostObjectsAllowed(FALSE);
            s->put_IsBuiltInErrorPageEnabled(FALSE);
            ComPtr<ICoreWebView2Settings3> s3; if (SUCCEEDED(s.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
            ComPtr<ICoreWebView2Settings4> s4; if (SUCCEEDED(s.As(&s4))) { s4->put_IsGeneralAutofillEnabled(FALSE); s4->put_IsPasswordAutosaveEnabled(FALSE); }
            ComPtr<ICoreWebView2Settings5> s5; if (SUCCEEDED(s.As(&s5))) s5->put_IsPinchZoomEnabled(FALSE);
            ComPtr<ICoreWebView2Settings8> s8; if (SUCCEEDED(s.As(&s8))) s8->put_IsReputationCheckingRequired(FALSE);
            ComPtr<ICoreWebView2Settings6> s6; if (SUCCEEDED(s.As(&s6))) s6->put_IsSwipeNavigationEnabled(FALSE);
            ComPtr<ICoreWebView2Settings9> s9; if (SUCCEEDED(s.As(&s9))) s9->put_IsNonClientRegionSupportEnabled(TRUE);

            EventRegistrationToken tok;
            g_w->chrome->AddWebResourceRequestedFilter(L"https://umbra.invalid/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
            g_w->chrome->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* a) { return ServeUi(a, 1); }).Get(), &tok);
            g_w->chrome->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
                    LPWSTR v; a->get_Uri(&v);
                    if (Take(v) != kShellUrl) a->put_Cancel(TRUE);
                    return S_OK;
                }).Get(), &tok);
            g_w->chrome->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) { a->put_Handled(TRUE); return S_OK; }).Get(), &tok);
            g_w->chrome->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                [w](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
                    if (!Alive(w)) return S_OK;
                    InWin in(w);
                    LPWSTR src; a->get_Source(&src);
                    if (Take(src) != kShellUrl) return S_OK;
                    LPWSTR json; if (FAILED(a->get_WebMessageAsJson(&json))) return S_OK;
                    JVal m; if (JParse(Take(json), m) && m.t == JVal::Obj) {
                        auto copy = std::make_shared<JVal>(std::move(m));
                        RunLater([copy] { OnUiMessage(*copy); });
                    }
                    return S_OK;
                }).Get(), &tok);
            g_w->chrome->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
                [w](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) {
                    if (!Alive(w)) return S_OK;
                    InWin in(w);
                    COREWEBVIEW2_PROCESS_FAILED_KIND k; a->get_ProcessFailedKind(&k);
                    if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) RunLater([] { Restart(); });
                    else RunLater([] { g_w->uiReady = false; if (g_w->chrome) g_w->chrome->Reload(); });
                    return S_OK;
                }).Get(), &tok);
            ComPtr<ICoreWebView2_11> w11;
            if (SUCCEEDED(g_w->chrome.As(&w11)))
                w11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
                    [](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* a) {
                        ComPtr<ICoreWebView2ContextMenuTarget> target; BOOL editable = FALSE;
                        if (SUCCEEDED(a->get_ContextMenuTarget(&target))) target->get_IsEditable(&editable);
                        if (!editable && g_uiDir.empty()) a->put_Handled(TRUE);
                        return S_OK;
                    }).Get(), &tok);
            g_w->chromeCtrl->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                [w](ICoreWebView2Controller* c, ICoreWebView2AcceleratorKeyPressedEventArgs* a) {
                    if (!Alive(w)) return S_OK;
                    InWin in(w);
                    return OnAccelerator(c, a, true);
                }).Get(), &tok);
            g_w->chromeCtrl->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>(
                [w](ICoreWebView2Controller*, IUnknown*) { w->focusChrome = true; return S_OK; }).Get(), &tok);

            SetWindowPos(g_w->host, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            Mark("shell view created");
            if (w != g_wins.front().get()) {
                Layout();
                g_w->chrome->Navigate(kShellUrl);
                return S_OK;
            }
            ApplyProfileSettings();
            Mark("profile settings");
            TrimSiteCaches();
            Mark("site caches trimmed");
            RefreshBrowserRegistration();
            Mark("registration");
            Layout();
            g_w->chrome->Navigate(kShellUrl);
            OpenStartupTabs();
            Mark("startup tabs requested");
            UpdateAdHosts();
            return S_OK;
        }).Get());
}

static void CreateEnvironment() {
    auto opts = Make<CoreWebView2EnvironmentOptions>();
    g_runningArgs = (TestBare() & 1) ? L"" : BuildBrowserArgs();
    g_runningSig = StartupSignature();
    WriteDnsPrefs();
    WriteProfilePrefs();
    {
        std::error_code ec;
        std::filesystem::remove_all(g_dataDir + (KidMode() ? L"\\KidProfile" : L"\\Profile") + L"\\EBWebView\\WV2Profile_ghost", ec);
        std::filesystem::remove_all(g_dataDir + L"\\GhostTor", ec);
    }
    if (!g_runningArgs.empty()) opts->put_AdditionalBrowserArguments(g_runningArgs.c_str());
    std::wstring udf = g_dataDir + (KidMode() ? L"\\KidProfile" : L"\\Profile");
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.c_str(), opts.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(hr) || !env) {
                    if (++g_envAttempt < 20) SetTimer(g_app, TIMER_ENV_RETRY, 400, nullptr);
                    else Fatal(L"Could not start the browser engine.", hr);
                    return S_OK;
                }
                g_env = env;
                Mark("engine ready");
                LPWSTR v; env->get_BrowserVersionString(&v); g_version = Take(v);
                CreateChrome(g_wins.front().get());
                return S_OK;
            }).Get());
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
        MessageBoxW(nullptr, L"Umbra's browser engine is missing from this PC. Windows normally includes it.\n\nInstall it free from https://go.microsoft.com/fwlink/p/?LinkId=2124703",
                    L"Umbra", MB_ICONERROR);
        ExitProcess(1);
    } else if (FAILED(hr)) {
        if (++g_envAttempt < 20) SetTimer(g_app, TIMER_ENV_RETRY, 400, nullptr);
        else Fatal(L"Could not start the browser engine.", hr);
    }
}

static void Restart() {
    if (g_restarting) return;
    g_restarting = true;
    SaveSession();
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --restart-from " + std::to_wstring(GetCurrentProcessId());
    if (!g_uiDir.empty()) cmd += L" --ui-dir \"" + g_uiDir + L"\"";
    if (g_dev) cmd += L" --dev";
    if (g_kidShell) cmd += L" --kid-shell-run";
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    PostMessageW(g_app, WM_APP_QUIT, 0, 0);
}

static void FinishClose() {
    if (g_closeFinished) return;
    g_closeFinished = true;
    KillTimer(g_app, TIMER_CLOSE);
    HistOnClose();
    LockVault();
    ClearClipboardIfOurs();
    if (g_vaultWnd) DestroyWindow(g_vaultWnd);
    for (auto& t : g_tabs) if (t->ctrl) t->ctrl->Close();
    g_tabs.clear();
    std::vector<HWND> wins;
    for (auto& w : g_wins) { if (w->chromeCtrl) w->chromeCtrl->Close(); if (w->hwnd) wins.push_back(w->hwnd); }
    for (HWND h : wins) DestroyWindow(h);
    DestroyWindow(g_app);
}

static void WipeSiteData(std::function<void()> done) {
    ComPtr<ICoreWebView2_2> w2; ComPtr<ICoreWebView2CookieManager> cm;
    auto profile = Profile(); ComPtr<ICoreWebView2Profile2> p2;
    ComPtr<ICoreWebView2> chrome = AnyChrome();
    if (!chrome || FAILED(chrome.As(&w2)) || FAILED(w2->get_CookieManager(&cm)) || !profile || FAILED(profile.As(&p2))) { done(); return; }

    struct Join { int pending = 1; std::function<void()> done; void hit() { if (--pending == 0 && done) { auto d = std::move(done); done = nullptr; d(); } } };
    auto join = std::make_shared<Join>(); join->done = std::move(done);

    join->pending++;
    cm->GetCookies(nullptr, Callback<ICoreWebView2GetCookiesCompletedHandler>(
        [cm, join](HRESULT hr, ICoreWebView2CookieList* list) {
            UINT n = 0;
            if (SUCCEEDED(hr) && list) list->get_Count(&n);
            for (UINT i = 0; i < n; ++i) {
                ComPtr<ICoreWebView2Cookie> c; LPWSTR dom;
                if (FAILED(list->GetValueAtIndex(i, &c)) || FAILED(c->get_Domain(&dom))) continue;
                if (!HostKept(Take(dom))) cm->DeleteCookie(c.Get());
            }
            join->hit();
            return S_OK;
        }).Get());

    std::vector<std::wstring> kept;
    for (auto& o : g_origins) {
        if (HostKept(HostOf(o))) { kept.push_back(o); continue; }
        JVal params = JVal::O();
        params.set(L"origin", JVal::S(o));
        params.set(L"storageTypes", JVal::S(L"all"));
        join->pending++;
        chrome->CallDevToolsProtocolMethod(L"Storage.clearDataForOrigin", params.dump().c_str(),
            Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([join](HRESULT, LPCWSTR) { join->hit(); return S_OK; }).Get());
    }
    g_origins = kept;

    join->pending++;
    p2->ClearBrowsingData((COREWEBVIEW2_BROWSING_DATA_KINDS)(COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE |
                          COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY | COREWEBVIEW2_BROWSING_DATA_KINDS_DOWNLOAD_HISTORY),
        Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>([join](HRESULT) { join->hit(); return S_OK; }).Get());
    join->hit();
}

static void AppClose() {
    if (g_closing) return;
    if (g_lockOn && !g_restarting && !g_sessionEnding) return;
    if (g_lockOn) { g_lockOn = false; RemoveCovers(); ClipCursor(nullptr); }
    g_closing = true;
    for (auto& w : g_wins) if (w->fullscreen) { InWin in(w.get()); SetFullscreen(false); }
    if (g_settings.boolean(L"wipeOnClose") && !KidMode() && AnyChrome() && !g_restarting) {
        for (auto& w : g_wins) if (w->hwnd) ShowWindow(w->hwnd, SW_HIDE);
        SetTimer(g_app, TIMER_CLOSE, 8000, nullptr);
        WipeSiteData([] { SaveSession(); FinishClose(); });
    } else {
        SaveSession();
        FinishClose();
    }
}

static void CloseWindowOnly(Win* w) {
    InWin in(w);
    w->closingTabs = true;
    if (w->fullscreen) SetFullscreen(false);
    for (Tab* t : TabsIn(w)) CloseTab(t->id);
    if (w->chromeCtrl) w->chromeCtrl->Close();
    w->chromeCtrl.Reset(); w->chrome.Reset(); w->uiReady = false;
    DestroyWindow(w->hwnd);
    SaveSession();
}

static void FitOnScreen(RECT& r) {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& wa = mi.rcWork;
    LONG w = std::min(r.right - r.left, wa.right - wa.left), h = std::min(r.bottom - r.top, wa.bottom - wa.top);
    r.left = std::max(wa.left, std::min(r.left, wa.right - w));
    r.top = std::max(wa.top, std::min(r.top, wa.bottom - h));
    r.right = r.left + w; r.bottom = r.top + h;
}
static bool SavedRect(const JVal* sw, RECT& r) {
    if (!sw) return false;
    RECT s{(LONG)sw->num(L"l"), (LONG)sw->num(L"t"), (LONG)sw->num(L"r"), (LONG)sw->num(L"b")};
    if (s.right - s.left < 300 || s.bottom - s.top < 200 || !MonitorFromRect(&s, MONITOR_DEFAULTTONULL)) return false;
    r = s;
    return true;
}

static bool CreateBrowserWindow(Win* w, const RECT& r) {
    w->hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, g_wndClass.c_str(), L"Umbra",
                              WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
                              r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, g_inst, w);
    if (!w->hwnd) return false;
    InWin in(w);
    ApplyBackdrop();
    SetWindowPos(w->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    w->host = CreateWindowExW(0, kHostClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, w->hwnd, nullptr, g_inst, nullptr);
    SetTimer(w->hwnd, TIMER_SHOW, 2500, nullptr);
    return true;
}

static Win* NewWindow(const RECT* where, bool maximized) {
    RECT r;
    if (where) r = *where;
    else {
        WINDOWPLACEMENT wp{sizeof(wp)}; GetWindowPlacement(g_w->hwnd, &wp);
        r = g_w->fullscreen ? g_w->prevPlacement.rcNormalPosition : wp.rcNormalPosition;
        LONG step = (LONG)lround(32 * Scale());
        OffsetRect(&r, step, step);
    }
    FitOnScreen(r);
    g_wins.push_back(std::make_unique<Win>());
    Win* w = g_wins.back().get();
    w->showMax = maximized;
    if (!CreateBrowserWindow(w, r)) { g_wins.pop_back(); return nullptr; }
    if (g_env) CreateChrome(w);
    return w;
}

static void OpenNewWindow() {
    if (KidMode() || g_closing || !g_env) return;
    Win* w = NewWindow(nullptr, false);
    if (!w) return;
    InWin in(w);
    CreateTab(L"", true, -1, false);
}

static void TearOff(int id, const POINT* at) {
    Tab* t = FindTab(id);
    if (!t || KidMode() || g_kiosk || g_closing) return;
    Win* src = t->win;
    WINDOWPLACEMENT wp{sizeof(wp)}; GetWindowPlacement(src->hwnd, &wp);
    RECT r = src->fullscreen ? src->prevPlacement.rcNormalPosition : wp.rcNormalPosition;
    const LONG w = r.right - r.left, h = r.bottom - r.top;
    const double s = GetDpiForWindow(src->hwnd) / 96.0;
    if (at) { r.left = at->x - (LONG)lround(100 * s); r.top = at->y - (LONG)lround(20 * s); }
    else OffsetRect(&r, (LONG)lround(32 * s), (LONG)lround(32 * s));
    r.right = r.left + w; r.bottom = r.top + h;
    FitOnScreen(r);
    if (TabsIn(src).size() < 2) {
        if (!at) return;
        if (src->fullscreen) { InWin in(src); SetFullscreen(false); }
        if (IsZoomed(src->hwnd)) ShowWindow(src->hwnd, SW_RESTORE);
        SetWindowPos(src->hwnd, nullptr, r.left, r.top, w, h, SWP_NOZORDER);
        SetForegroundWindow(src->hwnd);
        return;
    }
    if (Win* dest = NewWindow(&r, false)) MoveTabToWindow(id, dest, -1);
}

static Win* StripAt(POINT at, double* x) {
    Win* w = WinOf(GetAncestor(WindowFromPoint(at), GA_ROOT));
    if (!w || !w->uiReady || IsIconic(w->hwnd) || w->fullscreen) return nullptr;
    POINT c = at; ScreenToClient(w->hwnd, &c);
    const double s = GetDpiForWindow(w->hwnd) / 96.0;
    InWin in(w);
    if (c.y < 0 || (c.y - TopResizeBand()) / s > w->strip) return nullptr;
    if (x) *x = c.x / s;
    return w;
}

static Win* g_hintWin = nullptr;
static void DragHint(int id, bool out) {
    POINT at; GetCursorPos(&at);
    double x = 0;
    Win* target = out ? StripAt(at, &x) : nullptr;
    if (target == WinOfTab(id)) target = nullptr;
    auto hint = [](Win* w, double x) {
        InWin in(w);
        JVal m = JVal::O(); m.set(L"type", JVal::S(L"dropHint")); m.set(L"x", JVal::N(x)); Send(m);
    };
    if (Alive(g_hintWin) && g_hintWin != target) hint(g_hintWin, -1);
    g_hintWin = target;
    if (target) hint(target, x);
}

static void DropTab(int id, POINT at) {
    Tab* t = FindTab(id);
    if (!t || KidMode() || g_kiosk || g_closing) return;
    double x = 0;
    Win* target = StripAt(at, &x);
    if (target == t->win) return;
    if (!target) { TearOff(id, &at); return; }
    MoveTabToWindow(id, target, -1);
    InWin in(target);
    JVal m = JVal::O(); m.set(L"type", JVal::S(L"dropAt")); m.set(L"id", JVal::N(id)); m.set(L"x", JVal::N(x)); Send(m);
    SetForegroundWindow(target->hwnd);
}

static LRESULT CALLBACK HostProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    InWin in(WinOf(GetParent(h)));
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        HBRUSH b = CreateSolidBrush(RGB(17, 17, 22)); FillRect(dc, &ps.rcPaint, b); DeleteObject(b);
        EndPaint(h, &ps); return 0;
    }
    case WM_SIZE:
        if (Tab* t = Active()) if (t->ctrl) { RECT rc{0, 0, LOWORD(lp), HIWORD(lp)}; t->ctrl->put_Bounds(rc); }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        Win* w = reinterpret_cast<Win*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
        if (w) w->hwnd = h;
    }
    Win* self = reinterpret_cast<Win*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, msg, wp, lp);
    InWin in(self);
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp && !g_w->fullscreen) {
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
            LONG top = p->rgrc[0].top;
            DefWindowProcW(h, msg, wp, lp);
            p->rgrc[0].top = top;
            if (IsZoomed(h)) {
                UINT dpi = GetDpiForWindow(h);
                p->rgrc[0].top += GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            }
            return 0;
        }
        if (wp && g_w->fullscreen) return 0;
        break;
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(h, msg, wp, lp);
        if (hit != HTCLIENT || g_w->fullscreen || g_kiosk || IsZoomed(h)) return hit;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(h, &pt);
        if (pt.y < TopResizeBand()) {
            RECT rc; GetClientRect(h, &rc);
            int corner = GetSystemMetricsForDpi(SM_CXSIZEFRAME, GetDpiForWindow(h)) * 2;
            if (pt.x < corner) return HTTOPLEFT;
            if (pt.x >= rc.right - corner) return HTTOPRIGHT;
            return HTTOP;
        }
        return hit;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        bool solid = g_settings.str(L"backdrop") == L"solid";
        HBRUSH b = CreateSolidBrush(solid ? RGB(17, 17, 22) : RGB(0, 0, 0));
        FillRect(dc, &ps.rcPaint, b); DeleteObject(b);
        EndPaint(h, &ps); return 0;
    }
    case WM_SIZE:
        Layout();
        if (wp != SIZE_MINIMIZED) SendWindowState();
        return 0;
    case WM_MOVE: case WM_MOVING:
        if (g_w->chromeCtrl) g_w->chromeCtrl->NotifyParentWindowPositionChanged();
        if (Tab* t = Active()) if (t->ctrl) t->ctrl->NotifyParentWindowPositionChanged();
        break;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        double s = Scale();
        mmi->ptMinTrackSize = {(LONG)(480 * s), (LONG)(320 * s)};
        return 0;
    }
    case WM_DPICHANGED: {
        auto* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_SYSCOMMAND:
        if (g_kiosk || g_lockOn)
            switch (wp & 0xFFF0) {
            case SC_MINIMIZE: case SC_MAXIMIZE: case SC_RESTORE: case SC_MOVE: case SC_SIZE: case SC_CLOSE:
            case SC_TASKLIST: case SC_PREVWINDOW: case SC_NEXTWINDOW: case SC_KEYMENU: case SC_MOUSEMENU:
                return 0;
            }
        break;
    case WM_ACTIVATEAPP:
        if (!wp && g_lockOn) RunLater([] { LockTick(); });
        break;
    case WM_DISPLAYCHANGE:
        if (g_lockOn) RunLater([] { CoverOtherMonitors(); LockTick(); });
        break;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) g_lastWin = self;
        if (LOWORD(wp) != WA_INACTIVE) DefaultOnActivate();
        if (LOWORD(wp) != WA_INACTIVE && !(LOWORD(wp) == WA_CLICKACTIVE && ClickInViews(h)))
            RunLater([] { if (!CanFocus()) return; if (g_w->focusChrome && g_w->chromeCtrl) g_w->chromeCtrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); else FocusContent(); });
        break;
    case WM_TIMER:
        if (wp == TIMER_SHOW) {
            KillTimer(h, wp);
            if (!g_w->shown) {
                Mark("window shown");
                g_w->shown = true;
                ShowWindow(h, g_w->showMax ? SW_SHOWMAXIMIZED : SW_SHOW);
                SetForegroundWindow(h);
            }
        }
        return 0;
    case WM_COPYDATA: {
        auto* cd = reinterpret_cast<COPYDATASTRUCT*>(lp);
        if (cd->dwData == 0x554D4252 && cd->cbData < 65536) {
            std::wstring u((const wchar_t*)cd->lpData, cd->cbData / sizeof(wchar_t));
            auto copy = u;
            InWin last(LastWin());
            RunLater([copy] { CreateTab(copy.empty() ? L"" : ResolveInput(copy), true, -1, false); });
        }
        if (HWND last = LastWin()->hwnd) {
            if (IsIconic(last)) ShowWindow(last, SW_RESTORE);
            SetForegroundWindow(last);
        }
        return TRUE;
    }
    case WM_CLOSE:
        if (g_closing) return 0;
        if (g_wins.size() > 1 && !g_lockOn) CloseWindowOnly(self);
        else AppClose();
        return 0;
    case WM_DESTROY:
        self->hwnd = nullptr; self->host = nullptr;
        if (g_hintWin == self) g_hintWin = nullptr;
        if (g_wins.size() > 1)
            for (auto it = g_wins.begin(); it != g_wins.end(); ++it)
                if (it->get() == self) { g_closedWins.push_back(std::move(*it)); g_wins.erase(it); break; }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK AppProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_SLEEP) { SleepIdleTabs(); RelieveMemory(); }
        if (wp == TIMER_KID) { WellTick(); ParentTick(); }
        if (wp == TIMER_IDENTITY) { KillTimer(h, TIMER_IDENTITY); IdentityProbe(); }
        if (wp == TIMER_UPDATE) { SetTimer(h, TIMER_UPDATE, 6 * 3600 * 1000, nullptr); UpdateCheck(false); }
        else if (wp == TIMER_LOCK) { ParentTick(); LockTick(); }
        else if (wp == TIMER_CLOSE) FinishClose();
        else if (wp == TIMER_VAULT) VaultTick();
        else if (wp == TIMER_CLIP) ClearClipboardIfOurs();
        else if (wp == TIMER_SAVE) { SaveSession(); GhostTick(); }
        else if (wp == TIMER_TOR) OnTorTimeout();
        else if (wp == TIMER_ENV_RETRY) { KillTimer(h, wp); CreateEnvironment(); }
        return 0;
    case WM_APP_RUN: {
        std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(lp));
        if (!g_closing) (*fn)();
        return 0;
    }
    case WM_APP_QUIT:
    case WM_CLOSE:
        AppClose();
        return 0;
    case WM_QUERYENDSESSION:
        g_sessionEnding = true;
        return TRUE;
    case WM_ENDSESSION:
        if (wp) { SaveSession(); ApplyUpdate(); }
        else g_sessionEnding = false;
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK || wp == WTS_CONSOLE_DISCONNECT || wp == WTS_REMOTE_DISCONNECT) LockVault();
        break;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMSUSPEND) LockVault();
        break;
    case WM_APP_TOR:
        OnTorMessage(wp, lp);
        return 0;
    case WM_APP_TRAY:
        if (LOWORD(lp) == NIN_BALLOONUSERCLICK || LOWORD(lp) == WM_LBUTTONUP) {
            InWin in(LastWin());
            if (IsIconic(g_w->hwnd)) ShowWindow(g_w->hwnd, SW_RESTORE);
            SetForegroundWindow(g_w->hwnd);
            JVal r = JVal::O(); r.set(L"type", JVal::S(L"openFamily")); Send(r);
        }
        return 0;
    case WM_DESTROY:
        FamTrayRemove();
        WTSUnRegisterSessionNotification(h);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void HardenProcess() {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetDllDirectoryW(L"");
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY il{};
    il.NoRemoteImages = 1; il.NoLowMandatoryLabelImages = 1; il.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &il, sizeof il);
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY ep{};
    ep.DisableExtensionPoints = 1;
    SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &ep, sizeof ep);
    PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY sig{};
    sig.MicrosoftSignedOnly = 1;
    SetProcessMitigationPolicy(ProcessSignaturePolicy, &sig, sizeof sig);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    HardenProcess();
    g_inst = inst;
    g_wins.push_back(std::make_unique<Win>());
    g_w = g_wins.front().get();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    DWORD restartFrom = 0;
    bool dev = false;
    std::wstring raw = GetCommandLineW();
    size_t single = raw.find(L" --single-argument ");
    if (single != std::wstring::npos) {
        std::wstring u = raw.substr(single + 19);
        if (!Trim(u).empty()) g_startUrls.push_back(StartArg(u));
    }
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (single != std::wstring::npos && a == L"--single-argument") break;
        if (a == L"--ui-dir" && i + 1 < argc) { g_uiDir = argv[++i]; dev = true; }
        else if (a == L"--dev") dev = true;
        else if (a == L"--kid-shell-run") g_kidShell = true;
        else if (a == L"--restart-from" && i + 1 < argc) { restartFrom = (DWORD)_wtoi(argv[++i]); g_restarted = true; }
        else if (!StartsWith(a, L"--")) g_startUrls.push_back(StartArg(a));
    }
    LocalFree(argv);
    g_dev = dev;

    if (!dev)
        for (auto v : {L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", L"WEBVIEW2_USER_DATA_FOLDER",
                       L"WEBVIEW2_RELEASE_CHANNELS", L"WEBVIEW2_CHANNEL_SEARCH_KIND", L"WEBVIEW2_WAIT_FOR_SCRIPT_DEBUGGER"})
            SetEnvironmentVariableW(v, nullptr);

    {
        int n = 0; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &n);
        std::wstring op = n > 1 ? av[1] : L"", arg = n > 2 ? av[2] : L"";
        LocalFree(av);
        if (op == L"--install-shared") return InstallShared();
        if (op == L"--lock-account") return AccountTool(true, arg);
        if (op == L"--unlock-account") return AccountTool(false, arg);
        if (op == L"--kid-shell") return KidShellWatch();
    }

    if (restartFrom) {
        if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, restartFrom)) { WaitForSingleObject(p, 15000); CloseHandle(p); }
    }

    const wchar_t* instance = dev && HasEnv(L"UMBRA_DATA_DIR") ? L"Local\\Umbra.Browser.Test" : L"Local\\Umbra.Browser.Instance";
    std::wstring instanceName = instance;
    if (dev && HasEnv(L"UMBRA_DATA_DIR") && HasEnv(L"UMBRA_TEST_INSTANCE")) instanceName += L"." + EnvVar(L"UMBRA_TEST_INSTANCE");
    if (dev && HasEnv(L"UMBRA_DATA_DIR")) g_wndClass = L"UmbraWindow." + instanceName.substr(6);
    HANDLE mutex = CreateMutexW(nullptr, TRUE, instanceName.c_str());
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND closing = FindWindowW(g_wndClass.c_str(), nullptr);
        if (closing && !IsWindowVisible(closing)) {
            DWORD pid = 0; GetWindowThreadProcessId(closing, &pid);
            if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid)) { WaitForSingleObject(p, 15000); CloseHandle(p); }
            CloseHandle(mutex);
            mutex = CreateMutexW(nullptr, TRUE, instance);
        }
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(g_wndClass.c_str(), nullptr)) {
            std::wstring u = g_startUrls.empty() ? L"" : g_startUrls[0];
            COPYDATASTRUCT cd{0x554D4252, (DWORD)(u.size() * sizeof(wchar_t)), (PVOID)u.data()};
            DWORD_PTR res;
            AllowSetForegroundWindow(ASFW_ANY);
            SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &res);
        }
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    DarkMenus();

    PWSTR local = nullptr;
    SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local);
    g_dataDir = Take(local) + L"\\Umbra";
    {
        JVal real; LoadJson(g_dataDir + L"\\settings.json", real);
        if (real.boolean(L"kidMode")) { g_dev = false; g_uiDir.clear(); }
    }
    if (g_dev) {
        wchar_t dir[MAX_PATH];
        if (GetEnvironmentVariableW(L"UMBRA_DATA_DIR", dir, MAX_PATH)) g_dataDir = dir;
    }
    CreateDirectoryW(g_dataDir.c_str(), nullptr);
    UpdateStartup();
    LoadJson(g_dataDir + L"\\settings.json", g_settings);
    g_kidRun = g_settings.boolean(L"kidMode");
    if (KidMode() && !(g_dev && HasEnv(L"UMBRA_TEST_KID"))) { g_dev = false; g_uiDir.clear(); }
    LoadBookmarks();
    LoadAdHosts();
    SettingsDefaults();
    if (g_settings.num(L"privacyRev", 0) < 1) {
        g_settings.set(L"smartScreen", JVal::B(false));
        g_settings.set(L"privacyRev", JVal::N(1));
        SaveSettings();
    }
    LoadJson(g_dataDir + (KidMode() ? L"\\kidsession.json" : L"\\session.json"), g_session);
    if (const JVal* o = g_session.get(L"origins"); o && o->t == JVal::Arr)
        for (auto& v : o->a) if (v.t == JVal::Str) g_origins.push_back(v.s);
    { uint8_t k[32]; uc::Random(k, 32); g_sessionKey.Set(k); uc::Wipe(k, 32); }
    if (!KidMode() && GetFileAttributesW(VaultPath().c_str()) != INVALID_FILE_ATTRIBUTES) {
        g_vaultExists = true;
        g_vaultDamaged = !LoadVaultHeader(g_vault.hdr);
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 16, 16, 0);
    wc.lpszClassName = g_wndClass.c_str();
    RegisterClassExW(&wc);
    WNDCLASSEXW ac{sizeof(ac)};
    ac.lpfnWndProc = AppProc;
    ac.hInstance = inst;
    ac.lpszClassName = kAppClass;
    RegisterClassExW(&ac);
    WNDCLASSEXW hc{sizeof(hc)};
    hc.lpfnWndProc = HostProc;
    hc.hInstance = inst;
    hc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hc.lpszClassName = kHostClass;
    RegisterClassExW(&hc);

    g_app = CreateWindowExW(WS_EX_TOOLWINDOW, kAppClass, L"Umbra", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_app) return 1;

    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = (wa.right - wa.left) * 3 / 4, hgt = (wa.bottom - wa.top) * 4 / 5;
    RECT r{wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - hgt) / 2, 0, 0};
    r.right = r.left + w; r.bottom = r.top + hgt;
    SavedRect(g_session.get(L"window"), r);
    if (const JVal* sw = g_session.get(L"window")) g_w->showMax = sw->boolean(L"max");
    if (!CreateBrowserWindow(g_w, r)) return 1;
    g_lastWin = g_w;
    SetTimer(g_app, TIMER_SLEEP, 30000, nullptr);
    SetTimer(g_app, TIMER_KID, KidMode() ? 5000 : 15000, nullptr);
    if (KidMode() || g_kidShell) SetTimer(g_app, TIMER_LOCK, 1000, nullptr);
    SetTimer(g_app, TIMER_SAVE, 60000, nullptr);
    SetTimer(g_app, TIMER_UPDATE, 60000, nullptr);
    SetTimer(g_app, TIMER_VAULT, 15000, nullptr);
    OpenUnlockedLevel();
    WTSRegisterSessionNotification(g_app, NOTIFY_FOR_THIS_SESSION);

    Mark("window created, starting engine");
    CreateEnvironment();
    Mark("engine requested");

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        g_w = LastWin();
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    for (auto& win : g_wins) { win->chrome.Reset(); win->chromeCtrl.Reset(); }
    g_env.Reset();
    CoUninitialize();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    if (!g_sessionEnding) ApplyUpdate();
    if (g_updRestart) {
        std::wstring exe = SelfExe(), cmd = L"\"" + exe + L"\" --restart-from " + std::to_wstring(GetCurrentProcessId());
        if (!g_uiDir.empty()) cmd += L" --ui-dir \"" + g_uiDir + L"\"";
        if (g_dev) cmd += L" --dev";
        if (g_kidShell) cmd += L" --kid-shell-run";
        STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    }
    if (g_kidShell && !g_restarting && !g_sessionEnding && !g_dev) ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
    return 0;
}
