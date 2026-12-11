#include "../src/crypto.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using uc::Bytes;
static const char kMagic[8] = {'U', 'M', 'B', 'R', 'A', 'S', 'K', '1'};

static std::string Hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef"; std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}
static bool Unhex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != n * 2) return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned v; if (sscanf_s(s.substr(i * 2, 2).c_str(), "%2x", &v) != 1) return false; out[i] = (uint8_t)v;
    }
    return true;
}
static bool ReadAll(const char* path, std::string& out) {
    std::ifstream f(path, std::ios::binary); if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf(); out = ss.str(); return true;
}
static bool WriteAll(const char* path, const void* p, size_t n) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc); if (!f) return false;
    f.write((const char*)p, (std::streamsize)n); return (bool)f;
}

static std::string Prompt(const char* label) {
    char* t = nullptr; size_t tn = 0;
    if (!_dupenv_s(&t, &tn, "UMBRA_SIGN_TEST_PASS") && t) { std::string s = t; free(t); return s; }
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE); DWORD mode = 0;
    if (!GetConsoleMode(in, &mode)) { fprintf(stderr, "umbra-sign: run this in a console window (the passphrase is typed, not piped)\n"); exit(2); }
    fprintf(stderr, "%s", label);
    SetConsoleMode(in, mode & ~ENABLE_ECHO_INPUT);
    wchar_t buf[512]; DWORD got = 0;
    ReadConsoleW(in, buf, 511, &got, nullptr);
    SetConsoleMode(in, mode); fprintf(stderr, "\n");
    while (got && (buf[got - 1] == L'\n' || buf[got - 1] == L'\r')) --got;
    int n = WideCharToMultiByte(CP_UTF8, 0, buf, (int)got, nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, buf, (int)got, s.data(), n, nullptr, nullptr);
    uc::Wipe(buf, sizeof buf);
    return s;
}

static void PassKey(const std::string& pass, const uint8_t salt[16], uint8_t key[32]) {
    crypto_argon2_config cfg = {CRYPTO_ARGON2_ID, 262144, 3, 1};
    crypto_argon2_inputs in = {(const uint8_t*)pass.data(), salt, (uint32_t)pass.size(), 16};
    void* work = malloc((size_t)cfg.nb_blocks * 1024);
    if (!work) { fprintf(stderr, "umbra-sign: out of memory\n"); exit(2); }
    crypto_argon2(key, 32, work, cfg, in, crypto_argon2_no_extras);
    crypto_wipe(work, (size_t)cfg.nb_blocks * 1024); free(work);
}

static int Keygen(const char* path) {
    std::string a = Prompt("New passphrase for the release key: "), b = Prompt("Type it again: ");
    if (a != b) { fprintf(stderr, "umbra-sign: the passphrases don't match\n"); return 1; }
    if (a.size() < 12) { fprintf(stderr, "umbra-sign: use at least 12 characters\n"); return 1; }
    uint8_t seed[32], sk[64], pk[32], salt[16], nonce[24], key[32], mac[16], ct[64];
    uc::Random(seed, 32); uc::Random(salt, 16); uc::Random(nonce, 24);
    crypto_eddsa_key_pair(sk, pk, seed);
    PassKey(a, salt, key); uc::Wipe(a); uc::Wipe(b);
    crypto_aead_lock(ct, mac, key, nonce, (const uint8_t*)kMagic, 8, sk, 64);
    Bytes file(kMagic, kMagic + 8);
    file.insert(file.end(), salt, salt + 16); file.insert(file.end(), nonce, nonce + 24);
    file.insert(file.end(), mac, mac + 16); file.insert(file.end(), ct, ct + 64);
    crypto_wipe(sk, 64); crypto_wipe(key, 32);
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) { fprintf(stderr, "umbra-sign: %s already exists; not overwriting it\n", path); return 1; }
    if (!WriteAll(path, file.data(), file.size())) { fprintf(stderr, "umbra-sign: can't write %s\n", path); return 1; }
    std::string pub = Hex(pk, 32);
    WriteAll((std::string(path) + ".pub").c_str(), pub.data(), pub.size());
    printf("%s\n", pub.c_str());
    fprintf(stderr, "Saved %s (encrypted) and %s.pub. Back up the key file and remember the passphrase:\n"
                    "without both, no further automatic update can be published.\n", path, path);
    return 0;
}

static bool LoadKey(const char* path, uint8_t sk[64]) {
    std::string f;
    if (!ReadAll(path, f) || f.size() != 8 + 16 + 24 + 16 + 64 || memcmp(f.data(), kMagic, 8)) { fprintf(stderr, "umbra-sign: %s is not a release key\n", path); return false; }
    const uint8_t* p = (const uint8_t*)f.data();
    std::string pass = Prompt("Release key passphrase: ");
    uint8_t key[32]; PassKey(pass, p + 8, key); uc::Wipe(pass);
    int bad = crypto_aead_unlock(sk, p + 48, key, p + 24, (const uint8_t*)kMagic, 8, p + 64, 64);
    crypto_wipe(key, 32);
    if (bad) fprintf(stderr, "umbra-sign: wrong passphrase\n");
    return !bad;
}

static std::string Body(const std::string& version, const std::string& exe) {
    uint8_t h[64]; crypto_blake2b(h, 64, (const uint8_t*)exe.data(), exe.size());
    return "umbra-update 1\nversion " + version + "\nsize " + std::to_string(exe.size()) + "\nblake2b " + Hex(h, 64) + "\n";
}

static int Sign(const char* keyPath, int n, char** jobs) {
    std::vector<std::string> bodies;
    for (int i = 0; i < n; ++i) {
        const char *exePath = jobs[i * 3], *version = jobs[i * 3 + 1];
        std::string exe;
        if (!ReadAll(exePath, exe) || exe.size() < 4096 || exe[0] != 'M' || exe[1] != 'Z') { fprintf(stderr, "umbra-sign: %s is not an exe\n", exePath); return 1; }
        for (const char* c = version; *c; ++c) if (!isdigit((unsigned char)*c) && *c != '.') { fprintf(stderr, "umbra-sign: version must look like 0.1.2\n"); return 1; }
        bodies.push_back(Body(version, exe));
    }
    uint8_t sk[64];
    if (!LoadKey(keyPath, sk)) return 1;
    for (int i = 0; i < n; ++i) {
        uint8_t sig[64]; crypto_eddsa_sign(sig, sk, (const uint8_t*)bodies[i].data(), bodies[i].size());
        std::string file = bodies[i] + "sig " + Hex(sig, 64) + "\n";
        const char* out = jobs[i * 3 + 2];
        if (!WriteAll(out, file.data(), file.size())) { crypto_wipe(sk, 64); fprintf(stderr, "umbra-sign: can't write %s\n", out); return 1; }
        fprintf(stderr, "Signed %s %s -> %s\n", jobs[i * 3], jobs[i * 3 + 1], out);
    }
    crypto_wipe(sk, 64);
    return 0;
}

static int Verify(const char* pubHex, const char* updPath, const char* exePath) {
    uint8_t pk[32], sig[64]; std::string upd, exe;
    if (!Unhex(pubHex, pk, 32) || !ReadAll(updPath, upd) || !ReadAll(exePath, exe)) { fprintf(stderr, "umbra-sign: bad arguments\n"); return 2; }
    size_t s = upd.rfind("sig ");
    if (s == std::string::npos || !Unhex(upd.substr(s + 4, 128), sig, 64)) { fprintf(stderr, "umbra-sign: no signature\n"); return 1; }
    std::string body = upd.substr(0, s);
    if (crypto_eddsa_check(sig, pk, (const uint8_t*)body.data(), body.size())) { fprintf(stderr, "umbra-sign: signature does not match\n"); return 1; }
    size_t v = body.find("version "); std::string ver = body.substr(v + 8, body.find('\n', v) - v - 8);
    if (Body(ver, exe) != body) { fprintf(stderr, "umbra-sign: the exe does not match the update file\n"); return 1; }
    printf("OK %s\n", ver.c_str());
    return 0;
}

int main(int argc, char** argv) {
    std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "keygen" && argc == 3) return Keygen(argv[2]);
    if (cmd == "sign" && argc >= 6 && (argc - 3) % 3 == 0) return Sign(argv[2], (argc - 3) / 3, argv + 3);
    if (cmd == "verify" && argc == 5) return Verify(argv[2], argv[3], argv[4]);
    fprintf(stderr, "usage:\n  umbra-sign keygen <keyfile>\n  umbra-sign sign <keyfile> <Umbra.exe> <version> <out> [<exe> <version> <out>]...\n  umbra-sign verify <public-hex> <update-file> <Umbra.exe>\n");
    return 2;
}
