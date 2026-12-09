#include "../src/crypto.h"
#include <cstdio>
#include <chrono>

static std::string Hex(const uint8_t* p, size_t n) {
    std::string s; char b[3];
    for (size_t i = 0; i < n; ++i) { snprintf(b, 3, "%02x", p[i]); s += b; }
    return s;
}
static int fails = 0;
static void Check(const char* name, bool ok, const std::string& detail = "") {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) { if (!detail.empty()) printf("  %s\n", detail.c_str()); fails++; }
}

int main() {
    uint8_t out[64];
    crypto_blake2b(out, 64, (const uint8_t*)"abc", 3);
    Check("BLAKE2b-512(\"abc\") RFC 7693", Hex(out, 64) ==
          "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923");

    uint8_t pwd[32], salt[16], secret[8], ad[12], tag[32];
    memset(pwd, 1, 32); memset(salt, 2, 16); memset(secret, 3, 8); memset(ad, 4, 12);
    std::vector<uint8_t> work(32 * 1024);
    crypto_argon2(tag, 32, work.data(), {CRYPTO_ARGON2_ID, 32, 3, 4}, {pwd, salt, 32, 16}, {secret, ad, 8, 12});
    Check("Argon2id RFC 9106 test vector", Hex(tag, 32) == "0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659", Hex(tag, 32));

    uint8_t key[32]; uc::Random(key, 32);
    uc::Bytes ct, pt;
    uc::Seal(key, "secret", 6, "aad", 3, ct);
    bool opened = uc::Open(key, ct, "aad", 3, pt) && std::string(pt.begin(), pt.end()) == "secret";
    bool wrongAad = !uc::Open(key, ct, "bad", 3, pt);
    ct.back() ^= 1;
    bool tamper = !uc::Open(key, ct, "aad", 3, pt);
    Check("XChaCha20-Poly1305 round trip, wrong-AAD and tamper rejection", opened && wrongAad && tamper);

    uint8_t a[32], b[32]; uc::Random(a, 32); uc::Random(b, 32);
    Check("RNG produces distinct output", memcmp(a, b, 32) != 0);
    printf("     CPU RDSEED %s, RDRAND %s\n", uc::CpuHasRdseed() ? "yes" : "no", uc::CpuHasRdrand() ? "yes" : "no");

    for (uint32_t t : {3u, 4u}) {
        auto t0 = std::chrono::steady_clock::now();
        uc::Argon2id((const uint8_t*)"correct horse", 13, salt, 16, 262144, t, 4, tag, 32);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        printf("     Argon2id 256 MiB, %u passes: %lld ms\n", t, (long long)ms);
    }
    printf(fails ? "\n%d FAILED\n" : "\nAll passed\n", fails);
    return fails;
}
