#pragma once
#include "crypto.h"
#include "json.h"
#include <cmath>
#include <string_view>
#include <ctime>

namespace vault {
const std::vector<std::string_view>& WordList();
inline constexpr unsigned kWordCount = 7772;

using uc::Bytes;

inline std::string U8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring W(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
inline std::wstring WB64(const Bytes& b) { return W(uc::B64(b)); }
inline bool UnWB64(const std::wstring& s, Bytes& out) { return uc::UnB64(U8(s), out); }
inline double Now() { return (double)time(nullptr); }
inline std::wstring HexId() {
    uint8_t r[12]; uc::Random(r, 12);
    std::wstring s; const wchar_t* h = L"0123456789abcdef";
    for (uint8_t b : r) { s += h[b >> 4]; s += h[b & 15]; }
    return s;
}

class ProtectedKey {
    uint8_t *masked_ = nullptr, *pad_ = nullptr; bool set_ = false;
    static uint8_t* Page() {
        auto p = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) VirtualLock(p, 4096);
        return p;
    }
public:
    ProtectedKey() : masked_(Page()), pad_(Page()) {}
    ~ProtectedKey() {
        Clear();
        for (auto p : {masked_, pad_}) if (p) { VirtualUnlock(p, 4096); VirtualFree(p, 0, MEM_RELEASE); }
    }
    ProtectedKey(const ProtectedKey&) = delete; ProtectedKey& operator=(const ProtectedKey&) = delete;
    bool IsSet() const { return set_; }
    void Set(const uint8_t key[32]) {
        uc::Random(pad_, 32);
        for (int i = 0; i < 32; ++i) masked_[i] = key[i] ^ pad_[i];
        set_ = true;
    }
    void Clear() { if (masked_) uc::Wipe(masked_, 32); if (pad_) uc::Wipe(pad_, 32); set_ = false; }
    template <class F> auto With(F&& fn) {
        struct Tmp { uint8_t k[32]; ~Tmp() { crypto_wipe(k, 32); } } t;
        for (int i = 0; i < 32; ++i) t.k[i] = masked_[i] ^ pad_[i];
        return fn((const uint8_t*)t.k);
    }
};

struct Entry {
    std::wstring id, origin, username, notes;
    Bytes pw;
    uint8_t fp[16] = {};
    double created = 0, changed = 0;
    int strength = 0;
    struct Old { Bytes pw; double changed = 0; };
    std::vector<Old> history;
    int leaks = -1;
    double leakAt = 0;
    bool dateUnknown = false;
    std::vector<std::wstring> okBreaches;
};

inline int Strength(const std::wstring& pw) {
    if (pw.size() < 8) return 0;
    static const wchar_t* common[] = {L"password", L"123456", L"qwerty", L"letmein", L"welcome", L"admin", L"iloveyou",
                                      L"monkey", L"dragon", L"football", L"baseball", L"abc123", L"111111", L"passw0rd", L"login"};
    std::wstring low; for (wchar_t c : pw) low += (wchar_t)towlower(c);
    for (auto c : common) if (low.find(c) != std::wstring::npos) return 0;
    bool lo = false, up = false, dg = false, sy = false, other = false;
    for (wchar_t c : pw) {
        if (c >= L'a' && c <= L'z') lo = true; else if (c >= L'A' && c <= L'Z') up = true;
        else if (c >= L'0' && c <= L'9') dg = true; else if (c < 128) sy = true; else other = true;
    }
    double pool = (lo ? 26 : 0) + (up ? 26 : 0) + (dg ? 10 : 0) + (sy ? 33 : 0) + (other ? 100 : 0);
    std::vector<wchar_t> uniq(pw.begin(), pw.end()); std::sort(uniq.begin(), uniq.end());
    size_t distinct = std::unique(uniq.begin(), uniq.end()) - uniq.begin();
    size_t runs = 0;
    for (size_t i = 1; i < pw.size(); ++i) if (pw[i] == pw[i - 1] || pw[i] == pw[i - 1] + 1 || pw[i] == pw[i - 1] - 1) runs++;
    double effective = std::min((double)pw.size() - runs * 0.75, distinct * 1.5);
    double bits = std::max(0.0, effective) * std::log2(std::max(pool, 2.0));
    uc::Wipe(low);
    return bits < 28 ? 0 : bits < 40 ? 1 : bits < 60 ? 2 : bits < 80 ? 3 : 4;
}

inline std::wstring Passphrase(int words) {
    words = std::clamp(words, 6, 20);
    const uint32_t n = kWordCount, lim = 0xFFFFFFFFu - (0xFFFFFFFFu % n);
    std::wstring out;
    out.reserve((size_t)words * 10);
    for (int i = 0; i < words; ++i) {
        uint32_t r;
        do uc::Random(&r, 4); while (r >= lim);
        if (i) out += L'-';
        for (char c : WordList()[r % n]) out += (wchar_t)c;
        uc::Wipe(&r, sizeof r);
    }
    return out;
}

inline std::wstring Generate(int length, bool symbols) {
    length = std::clamp(length, 8, 128);
    const std::wstring lower = L"abcdefghijkmnopqrstuvwxyz", upper = L"ABCDEFGHJKLMNPQRSTUVWXYZ", digits = L"23456789",
                       sym = L"!@#$%^&*-_=+?.:~";
    std::vector<const std::wstring*> classes = {&lower, &upper, &digits};
    if (symbols) classes.push_back(&sym);
    std::wstring all; for (auto c : classes) all += *c;
    auto pick = [&] {
        uint32_t lim = 0xFFFFFFFFu - (0xFFFFFFFFu % (uint32_t)all.size()), r;
        do uc::Random(&r, 4); while (r >= lim);
        return all[r % all.size()];
    };
    for (;;) {
        std::wstring out;
        for (int i = 0; i < length; ++i) out += pick();
        bool every = true;
        for (auto c : classes) if (out.find_first_of(*c) == std::wstring::npos) every = false;
        if (every) return out;
        uc::Wipe(out);
    }
}

inline std::wstring NewRecoveryCode() {
    const char* A = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    uint8_t r[20]; uc::Random(r, 20);
    std::wstring out; uint32_t v = 0; int bits = 0, n = 0;
    for (uint8_t b : r) {
        v = v << 8 | b; bits += 8;
        while (bits >= 5) { bits -= 5; if (n && n % 4 == 0) out += L'-'; out += (wchar_t)A[(v >> bits) & 31]; n++; }
    }
    uc::Wipe(r, 20);
    return out;
}
inline std::string NormalizeRecovery(const std::wstring& code) {
    std::string s;
    for (wchar_t c : code) {
        c = (wchar_t)towupper(c);
        if (c == L'-' || c == L' ') continue;
        if (c == L'O') c = L'0'; else if (c == L'I' || c == L'L') c = L'1';
        s += (char)c;
    }
    return s;
}

static const char* kKeyFileMagic = "UMBRA VAULT KEY FILE v1";

inline std::string KeyFileText(const uint8_t secret[32]) {
    return std::string(kKeyFileMagic) + "\r\n"
           "This file is one of the two things needed to open your Umbra Vault (the other is your\r\n"
           "master password). Keep it on a USB drive and keep a backup copy somewhere safe.\r\n"
           "Do not edit it.\r\n\r\n" + uc::B64(secret, 32) + "\r\n";
}
inline bool ParseKeyFile(const std::string& text, uint8_t secret[32]) {
    if (text.compare(0, strlen(kKeyFileMagic), kKeyFileMagic) != 0) return false;
    size_t end = text.find_last_not_of("\r\n ");
    if (end == std::string::npos) return false;
    size_t start = text.find_last_of("\n", end);
    Bytes b;
    if (!uc::UnB64(text.substr(start + 1, end - start), b) || b.size() != 32) return false;
    memcpy(secret, b.data(), 32); uc::Wipe(b);
    return true;
}
inline void KeyCheck(const uint8_t secret[32], uint8_t out[16]) { uc::Kdf(secret, 32, "umbra keyfile check", nullptr, 0, out, 16); }

struct Header {
    int v = 2;
    std::wstring id, keyHint;
    std::wstring level = L"keyfile";
    uint32_t m = 262144, t = 4, p = 4;
    Bytes salt, keyCheck, wrapKey, wrapRecovery, wrapPassword, openKey, data;

    std::string Aad(const char* what) const { return "umbra-vault-v1|" + U8(id) + "|" + what; }
    bool Locked() const { return level != L"open"; }

    void TakeLocks(const Header& o) {
        v = o.v; level = o.level; m = o.m; t = o.t; p = o.p; salt = o.salt; keyCheck = o.keyCheck;
        wrapKey = o.wrapKey; wrapRecovery = o.wrapRecovery; wrapPassword = o.wrapPassword;
        uc::Wipe(openKey); openKey = o.openKey;
    }

    JVal ToJson() const {
        JVal j = JVal::O();
        j.set(L"format", JVal::S(L"umbra-vault")); j.set(L"v", JVal::N(v));
        j.set(L"id", JVal::S(id));
        j.set(L"cipher", JVal::S(v >= 2 ? L"xchacha20-poly1305+aes-256-ctr-blake2b" : L"xchacha20-poly1305"));
        if (v >= 2) j.set(L"level", JVal::S(level));
        if (Locked()) {
            JVal k = JVal::O();
            k.set(L"alg", JVal::S(L"argon2id")); k.set(L"m", JVal::N(m)); k.set(L"t", JVal::N(t)); k.set(L"p", JVal::N(p));
            k.set(L"salt", JVal::S(WB64(salt)));
            j.set(L"kdf", k);
        }
        JVal w = JVal::O();
        if (level == L"keyfile") {
            JVal kf = JVal::O(); kf.set(L"check", JVal::S(WB64(keyCheck))); kf.set(L"hint", JVal::S(keyHint));
            j.set(L"keyfile", kf);
            w.set(L"keyfile", JVal::S(WB64(wrapKey))); w.set(L"recovery", JVal::S(WB64(wrapRecovery)));
        } else if (level == L"password") {
            w.set(L"password", JVal::S(WB64(wrapPassword)));
        } else {
            j.set(L"open", JVal::S(WB64(openKey)));
        }
        j.set(L"wrap", w);
        j.set(L"data", JVal::S(WB64(data)));
        return j;
    }
    bool FromJson(const JVal& j) {
        if (j.str(L"format") != L"umbra-vault") return false;
        v = (int)j.num(L"v");
        if (v != 1 && v != 2) return false;
        level = v >= 2 ? j.str(L"level") : L"keyfile";
        if (level != L"open" && level != L"password" && level != L"keyfile") return false;
        id = j.str(L"id");
        const JVal* w = j.get(L"wrap");
        if (!w || !UnWB64(j.str(L"data"), data)) return false;
        if (level == L"open") return UnWB64(j.str(L"open"), openKey) && openKey.size() == 32;
        const JVal* k = j.get(L"kdf");
        if (!k || k->str(L"alg") != L"argon2id") return false;
        m = (uint32_t)k->num(L"m"); t = (uint32_t)k->num(L"t"); p = (uint32_t)k->num(L"p");
        if (m < 65536 || t < 3 || p < 1 || p > 16 || m > 4194304 || t > 64) return false;
        if (!UnWB64(k->str(L"salt"), salt) || salt.size() != 16) return false;
        if (level == L"password") return UnWB64(w->str(L"password"), wrapPassword);
        const JVal* kf = j.get(L"keyfile");
        if (!kf) return false;
        keyHint = kf->str(L"hint");
        return UnWB64(kf->str(L"check"), keyCheck) && keyCheck.size() == 16 &&
               UnWB64(w->str(L"keyfile"), wrapKey) && UnWB64(w->str(L"recovery"), wrapRecovery);
    }
};

inline bool PasswordKey(const std::wstring& password, const Header& h, uint8_t out[32]) {
    std::string pw = U8(password);
    bool ok = uc::Argon2id((const uint8_t*)pw.data(), pw.size(), h.salt.data(), h.salt.size(), h.m, h.t, h.p, out, 32);
    uc::Wipe(pw);
    return ok;
}
inline void KeyFileKek(const uint8_t pwKey[32], const uint8_t secret[32], uint8_t out[32]) {
    uc::Kdf(pwKey, 32, "umbra kek keyfile", secret, 32, out, 32);
}
inline void RecoveryKek(const uint8_t pwKey[32], const std::string& code, uint8_t out[32]) {
    uc::Kdf(pwKey, 32, "umbra kek recovery", (const uint8_t*)code.data(), code.size(), out, 32);
}
inline void PasswordKek(const uint8_t pwKey[32], uint8_t out[32]) { uc::Kdf(pwKey, 32, "umbra kek password", nullptr, 0, out, 32); }

inline bool LayerRecovery(const uint8_t pwKey[32], const Bytes& inner, const std::string& aad, Bytes& out) {
    uint8_t k[32]; uc::Kdf(pwKey, 32, "umbra recovery layer", nullptr, 0, k, 32);
    bool ok = uc::Layer(k, inner, aad.data(), aad.size(), out);
    uc::Wipe(k, 32);
    return ok;
}
inline bool UnlayerRecovery(const uint8_t pwKey[32], const Bytes& in, const std::string& aad, Bytes& inner) {
    uint8_t k[32]; uc::Kdf(pwKey, 32, "umbra recovery layer", nullptr, 0, k, 32);
    bool ok = uc::Unlayer(k, in, aad.data(), aad.size(), inner);
    uc::Wipe(k, 32);
    return ok;
}

inline bool BuildLocks(const std::wstring& level, const std::wstring& password, Header& h, const uint8_t dataKey[32],
                       uint8_t secret[32], bool keepSecret, std::wstring& recovery) {
    h.v = 2; h.level = level;
    h.salt.clear(); h.keyCheck.clear(); h.wrapKey.clear(); h.wrapRecovery.clear(); h.wrapPassword.clear(); uc::Wipe(h.openKey);
    uc::Wipe(recovery);
    if (level == L"open") { h.openKey.assign(dataKey, dataKey + 32); return uc::CpuHasAes(); }
    h.salt = uc::Random(16); h.m = 262144; h.t = 4; h.p = 4;
    uint8_t pwKey[32];
    if (!PasswordKey(password, h, pwKey)) return false;
    bool ok = false;
    if (level == L"password") {
        uint8_t kek[32]; PasswordKek(pwKey, kek);
        std::string a = h.Aad("password");
        ok = uc::Seal2(kek, dataKey, 32, a.data(), a.size(), h.wrapPassword);
        uc::Wipe(kek, 32);
    } else {
        if (!keepSecret) uc::Random(secret, 32);
        uint8_t check[16]; KeyCheck(secret, check); h.keyCheck.assign(check, check + 16);
        recovery = NewRecoveryCode();
        uint8_t kek[32], kekRec[32];
        KeyFileKek(pwKey, secret, kek);
        std::string code = NormalizeRecovery(recovery);
        RecoveryKek(pwKey, code, kekRec);
        std::string a1 = h.Aad("keyfile"), a2 = h.Aad("recovery");
        Bytes inner; uc::Seal(kekRec, dataKey, 32, a2.data(), a2.size(), inner);
        ok = uc::Seal2(kek, dataKey, 32, a1.data(), a1.size(), h.wrapKey) && LayerRecovery(pwKey, inner, a2, h.wrapRecovery);
        uc::Wipe(inner); uc::Wipe(kek, 32); uc::Wipe(kekRec, 32); uc::Wipe(code);
    }
    uc::Wipe(pwKey, 32);
    return ok;
}

inline bool CreateKeys(const std::wstring& level, const std::wstring& password, Header& h, uint8_t dataKey[32], uint8_t secret[32], std::wstring& recovery) {
    h.id = HexId();
    uc::Random(dataKey, 32);
    return BuildLocks(level, password, h, dataKey, secret, false, recovery);
}

enum class Fail { None, Password, KeyFile, Memory };

inline bool TakeKey(Bytes& dk, uint8_t dataKey[32]) {
    bool ok = dk.size() == 32;
    if (ok) memcpy(dataKey, dk.data(), 32);
    uc::Wipe(dk);
    return ok;
}

inline Fail UnlockOpen(const Header& h, uint8_t dataKey[32]) {
    if (h.openKey.size() != 32) return Fail::Password;
    memcpy(dataKey, h.openKey.data(), 32);
    return Fail::None;
}

inline Fail UnlockPassword(const std::wstring& password, const Header& h, uint8_t dataKey[32]) {
    uint8_t pwKey[32], kek[32];
    if (!PasswordKey(password, h, pwKey)) return Fail::Memory;
    PasswordKek(pwKey, kek);
    std::string aad = h.Aad("password");
    Bytes dk;
    bool ok = uc::Open2(kek, h.wrapPassword, aad.data(), aad.size(), dk) && TakeKey(dk, dataKey);
    uc::Wipe(dk); uc::Wipe(pwKey, 32); uc::Wipe(kek, 32);
    return ok ? Fail::None : Fail::Password;
}

inline Fail UnlockKeyFile(const std::wstring& password, const Header& h, const uint8_t secret[32], uint8_t dataKey[32], Header* up = nullptr) {
    uint8_t check[16]; KeyCheck(secret, check);
    if (h.keyCheck.size() != 16 || !uc::Equal16(check, h.keyCheck.data())) return Fail::KeyFile;
    uint8_t pwKey[32], kek[32];
    if (!PasswordKey(password, h, pwKey)) return Fail::Memory;
    KeyFileKek(pwKey, secret, kek);
    std::string aad = h.Aad("keyfile");
    Bytes dk;
    bool ok = (h.v >= 2 ? uc::Open2(kek, h.wrapKey, aad.data(), aad.size(), dk) : uc::Open(kek, h.wrapKey, aad.data(), aad.size(), dk)) && TakeKey(dk, dataKey);
    if (ok && up && h.v < 2) {
        *up = h; up->v = 2;
        ok = uc::Layer(kek, h.wrapKey, aad.data(), aad.size(), up->wrapKey) && LayerRecovery(pwKey, h.wrapRecovery, h.Aad("recovery"), up->wrapRecovery);
        if (!ok) uc::Wipe(dataKey, 32);
    }
    uc::Wipe(dk); uc::Wipe(pwKey, 32); uc::Wipe(kek, 32);
    return ok ? Fail::None : Fail::Password;
}

inline Fail Recover(const std::wstring& password, const std::wstring& recovery, const Header& h, uint8_t dataKey[32], uint8_t newSecret[32], Header& up) {
    if (h.level != L"keyfile") return Fail::Password;
    uint8_t pwKey[32], kekRec[32], kek[32];
    if (!PasswordKey(password, h, pwKey)) return Fail::Memory;
    std::string code = NormalizeRecovery(recovery);
    RecoveryKek(pwKey, code, kekRec);
    std::string aad = h.Aad("recovery");
    Bytes dk, inner;
    bool ok = h.v >= 2 ? UnlayerRecovery(pwKey, h.wrapRecovery, aad, inner) && uc::Open(kekRec, inner, aad.data(), aad.size(), dk)
                       : uc::Open(kekRec, h.wrapRecovery, aad.data(), aad.size(), dk);
    ok = ok && TakeKey(dk, dataKey);
    if (ok) {
        up = h; up.v = 2;
        uc::Random(newSecret, 32);
        uint8_t check[16]; KeyCheck(newSecret, check); up.keyCheck.assign(check, check + 16);
        KeyFileKek(pwKey, newSecret, kek);
        std::string a1 = h.Aad("keyfile");
        ok = uc::Seal2(kek, dataKey, 32, a1.data(), a1.size(), up.wrapKey) &&
             (h.v >= 2 || LayerRecovery(pwKey, h.wrapRecovery, aad, up.wrapRecovery));
        if (!ok) uc::Wipe(dataKey, 32);
    }
    uc::Wipe(dk); uc::Wipe(inner); uc::Wipe(pwKey, 32); uc::Wipe(kekRec, 32); uc::Wipe(kek, 32); uc::Wipe(code);
    return ok ? Fail::None : Fail::Password;
}

inline Fail Prove(const std::wstring& password, const Header& h, const uint8_t* secret, uint8_t dataKey[32]) {
    if (h.level == L"open") return UnlockOpen(h, dataKey);
    if (h.level == L"password") return UnlockPassword(password, h, dataKey);
    if (!secret) return Fail::KeyFile;
    return UnlockKeyFile(password, h, secret, dataKey);
}

class Store {
public:
    Header hdr;
    std::vector<Entry> entries;
    std::vector<std::wstring> never;
    ProtectedKey key;

    bool Unlocked() const { return key.IsSet(); }

    void Lock() {
        key.Clear();
        for (auto& e : entries) { uc::Wipe(e.pw); for (auto& o : e.history) uc::Wipe(o.pw); }
        entries.clear(); never.clear();
    }

    Bytes SealText(const std::wstring& text, const std::wstring& aad) {
        std::string pt = U8(text), a = U8(aad);
        Bytes out;
        key.With([&](const uint8_t* k) { uc::Seal(k, pt.data(), pt.size(), a.data(), a.size(), out); return 0; });
        uc::Wipe(pt);
        return out;
    }
    bool OpenText(const Bytes& ct, const std::wstring& aad, std::wstring& out) {
        std::string a = U8(aad); Bytes pt;
        bool ok = key.With([&](const uint8_t* k) { return uc::Open(k, ct, a.data(), a.size(), pt); });
        if (ok) out = W(std::string(pt.begin(), pt.end()));
        uc::Wipe(pt);
        return ok;
    }
    void Fingerprint(const std::wstring& pw, uint8_t out[16]) {
        std::string s = U8(pw);
        key.With([&](const uint8_t* k) { uc::Kdf(k, 32, "umbra fingerprint", (const uint8_t*)s.data(), s.size(), out, 16); return 0; });
        uc::Wipe(s);
    }

    Entry* Find(const std::wstring& id) {
        for (auto& e : entries) if (e.id == id) return &e;
        return nullptr;
    }
    std::wstring Password(const Entry& e) { std::wstring s; OpenText(e.pw, L"pw|" + e.id, s); return s; }

    std::vector<const Entry*> UsersOf(const uint8_t fp[16], const std::wstring& except = L"") const {
        std::vector<const Entry*> out;
        for (auto& e : entries) if (e.id != except && uc::Equal16(e.fp, fp)) out.push_back(&e);
        return out;
    }

    void SetPassword(Entry& e, const std::wstring& pw) {
        if (!e.pw.empty()) {
            e.history.insert(e.history.begin(), Entry::Old{});
            std::wstring old = Password(e);
            e.history[0].pw = SealText(old, L"old|" + e.id);
            e.history[0].changed = e.changed;
            uc::Wipe(old);
            while (e.history.size() > 10) { uc::Wipe(e.history.back().pw); e.history.pop_back(); }
        }
        e.pw = SealText(pw, L"pw|" + e.id);
        Fingerprint(pw, e.fp);
        e.strength = Strength(pw);
        e.changed = Now();
        e.leaks = -1; e.leakAt = 0; e.dateUnknown = false; e.okBreaches.clear();
    }
    Entry& Add(const std::wstring& origin, const std::wstring& username, const std::wstring& pw) {
        Entry e; e.id = HexId(); e.origin = origin; e.username = username; e.created = Now();
        entries.push_back(std::move(e));
        SetPassword(entries.back(), pw);
        return entries.back();
    }
    bool Remove(const std::wstring& id) {
        for (auto it = entries.begin(); it != entries.end(); ++it)
            if (it->id == id) { uc::Wipe(it->pw); for (auto& o : it->history) uc::Wipe(o.pw); entries.erase(it); return true; }
        return false;
    }

    bool Install(const uint8_t dataKey[32]) {
        Lock();
        key.Set(dataKey);
        std::string aad = hdr.Aad("data");
        Bytes pt;
        if (!(hdr.v >= 2 ? uc::Open2(dataKey, hdr.data, aad.data(), aad.size(), pt) : uc::Open(dataKey, hdr.data, aad.data(), aad.size(), pt))) { key.Clear(); return false; }
        JVal j; std::wstring text = W(std::string(pt.begin(), pt.end()));
        uc::Wipe(pt);
        bool parsed = JParse(text, j) && j.t == JVal::Obj;
        uc::Wipe(text);
        if (!parsed) { key.Clear(); return false; }
        if (const JVal* list = j.get(L"entries"); list && list->t == JVal::Arr)
            for (auto& x : list->a) {
                Entry e;
                e.id = x.str(L"id"); e.origin = x.str(L"origin"); e.username = x.str(L"username"); e.notes = x.str(L"notes");
                e.created = x.num(L"created"); e.changed = x.num(L"changed"); e.strength = (int)x.num(L"strength");
                e.leaks = (int)x.num(L"leaks", -1); e.leakAt = x.num(L"leakAt"); e.dateUnknown = x.boolean(L"dateUnknown");
                if (const JVal* ob = x.get(L"okBreaches"); ob && ob->t == JVal::Arr)
                    for (auto& b : ob->a) if (b.t == JVal::Str) e.okBreaches.push_back(b.s);
                if (e.id.empty() || !UnWB64(x.str(L"pw"), e.pw)) continue;
                if (const JVal* hs = x.get(L"history"); hs && hs->t == JVal::Arr)
                    for (auto& o : hs->a) { Entry::Old old; old.changed = o.num(L"changed"); if (UnWB64(o.str(L"pw"), old.pw)) e.history.push_back(std::move(old)); }
                std::wstring pw = Password(e);
                Fingerprint(pw, e.fp);
                uc::Wipe(pw);
                entries.push_back(std::move(e));
            }
        if (const JVal* nv = j.get(L"never"); nv && nv->t == JVal::Arr)
            for (auto& x : nv->a) if (x.t == JVal::Str) never.push_back(x.s);
        return true;
    }

    bool Seal() {
        JVal j = JVal::O(), list = JVal::A();
        for (auto& e : entries) {
            JVal x = JVal::O();
            x.set(L"id", JVal::S(e.id)); x.set(L"origin", JVal::S(e.origin)); x.set(L"username", JVal::S(e.username));
            x.set(L"notes", JVal::S(e.notes)); x.set(L"pw", JVal::S(WB64(e.pw)));
            x.set(L"created", JVal::N(e.created)); x.set(L"changed", JVal::N(e.changed)); x.set(L"strength", JVal::N(e.strength));
            JVal hs = JVal::A();
            for (auto& o : e.history) { JVal y = JVal::O(); y.set(L"pw", JVal::S(WB64(o.pw))); y.set(L"changed", JVal::N(o.changed)); hs.push(y); }
            x.set(L"history", hs);
            x.set(L"leaks", JVal::N(e.leaks)); x.set(L"leakAt", JVal::N(e.leakAt));
            if (e.dateUnknown) x.set(L"dateUnknown", JVal::B(true));
            if (!e.okBreaches.empty()) { JVal ob = JVal::A(); for (auto& b : e.okBreaches) ob.push(JVal::S(b)); x.set(L"okBreaches", ob); }
            list.push(x);
        }
        j.set(L"entries", list);
        JVal nv = JVal::A(); for (auto& s : never) nv.push(JVal::S(s));
        j.set(L"never", nv);
        std::string pt = U8(j.dump()), aad = hdr.Aad("data");
        Bytes out;
        bool ok = key.With([&](const uint8_t* k) {
            if (hdr.v >= 2) return uc::Seal2(k, pt.data(), pt.size(), aad.data(), aad.size(), out);
            uc::Seal(k, pt.data(), pt.size(), aad.data(), aad.size(), out); return true;
        });
        uc::Wipe(pt);
        if (ok) hdr.data = std::move(out);
        return ok;
    }
};

}
