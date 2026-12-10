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

    {
        auto unhex = [](const char* h) { uc::Bytes b; for (; h[0] && h[1]; h += 2) b.push_back((uint8_t)std::stoi(std::string(h, 2), nullptr, 16)); return b; };
        uc::Bytes k = unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"), p = unhex("00112233445566778899aabbccddeeff");
        uint8_t o[16]; uc::Aes256(k.data()).Block(p.data(), o);
        Check("AES-256 FIPS-197 C.3", Hex(o, 16) == "8ea2b7ca516745bfeafc49904b496089", Hex(o, 16));
        uc::Bytes k2 = unhex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"), iv = unhex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"),
                  pt2 = unhex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710"),
                  c2(pt2.size());
        uc::Aes256(k2.data()).Ctr(iv.data(), pt2.data(), c2.data(), pt2.size());
        Check("AES-256-CTR SP 800-38A F.5.5", Hex(c2.data(), c2.size()) ==
              "601ec313775789a5b7a7f504bbf3d228f443e3ca4d62b59aca84e990cacaf5c52b0930daa23de94ce87017ba2d84988ddfc9c58db67aada613c2dd08457941a6", Hex(c2.data(), c2.size()));
        uint8_t ff[16], zero[16] = {}, two[32] = {}, ctr2[32], z[16]; memset(ff, 0xff, 16);
        uc::Aes256 a2(k2.data()); a2.Ctr(ff, two, ctr2, 32); a2.Block(zero, z);
        Check("AES-CTR counter carries across all 128 bits", memcmp(ctr2 + 16, z, 16) == 0);

        uc::Bytes ct2, pt3;
        bool ok2 = uc::Seal2(key, "secret", 6, "aad", 3, ct2) && uc::Open2(key, ct2, "aad", 3, pt3) && std::string(pt3.begin(), pt3.end()) == "secret";
        bool wrong2 = !uc::Open2(key, ct2, "bad", 3, pt3);
        bool t1 = (ct2[20] ^= 1, !uc::Open2(key, ct2, "aad", 3, pt3)); ct2[20] ^= 1;
        bool t2 = (ct2.back() ^= 1, !uc::Open2(key, ct2, "aad", 3, pt3)); ct2.back() ^= 1;
        uc::Bytes inner; bool peeled = uc::Unlayer(key, ct2, "aad", 3, inner) && inner.size() == 40 + 6;
        Check("Two-layer seal: round trip, wrong-AAD, tamper inside and on the tag", ok2 && wrong2 && t1 && t2 && peeled);
        printf("     CPU AES instructions %s\n", uc::CpuHasAes() ? "yes" : "no");
    }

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
