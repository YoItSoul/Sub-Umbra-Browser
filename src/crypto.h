#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <immintrin.h>
#include <intrin.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
extern "C" {
#include "../deps/monocypher/monocypher.h"
}

namespace uc {

using Bytes = std::vector<uint8_t>;

inline void Wipe(void* p, size_t n) { if (p && n) crypto_wipe(p, n); }
inline void Wipe(Bytes& b) { Wipe(b.data(), b.size()); b.clear(); }
inline void Wipe(std::string& s) { Wipe(s.data(), s.size()); s.clear(); }
inline void Wipe(std::wstring& s) { Wipe(s.data(), s.size() * sizeof(wchar_t)); s.clear(); }

extern "C" BOOLEAN NTAPI SystemFunction036(PVOID, ULONG);
#pragma comment(lib, "advapi32.lib")

inline bool CpuHasRdseed() { int r[4]; __cpuidex(r, 7, 0); return (r[1] >> 18) & 1; }
inline bool CpuHasRdrand() { int r[4]; __cpuid(r, 1); return (r[2] >> 30) & 1; }

inline bool Random(void* out, size_t n) {
    static const bool seed = CpuHasRdseed(), rdrand = CpuHasRdrand();
    uint8_t* o = (uint8_t*)out;
    while (n) {
        uint8_t pool[64 + 64 + 16];
        if (!SystemFunction036(pool, 64)) return false;
        for (int i = 0; i < 8; ++i) {
            unsigned long long v = 0;
            for (int tries = 0; tries < 32; ++tries) {
                if (seed && _rdseed64_step(&v)) break;
                if (rdrand && _rdrand64_step(&v)) break;
            }
            memcpy(pool + 64 + 8 * i, &v, 8);
        }
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        unsigned long long tsc = __rdtsc();
        memcpy(pool + 128, &q, 8); memcpy(pool + 136, &tsc, 8);
        uint8_t h[64];
        crypto_blake2b(h, 64, pool, sizeof pool);
        size_t take = std::min<size_t>(n, 64);
        memcpy(o, h, take); o += take; n -= take;
        crypto_wipe(pool, sizeof pool); crypto_wipe(h, sizeof h);
    }
    return true;
}
inline Bytes Random(size_t n) { Bytes b(n); Random(b.data(), n); return b; }

inline void Kdf(const uint8_t* key, size_t keylen, const char* label, const uint8_t* data, size_t n, uint8_t* out, size_t outlen) {
    Bytes msg(label, label + strlen(label)); msg.push_back(0);
    msg.insert(msg.end(), data, data + n);
    crypto_blake2b_keyed(out, outlen, key, keylen, msg.data(), msg.size());
    Wipe(msg);
}

inline bool Argon2id(const uint8_t* pwd, size_t pwdlen, const uint8_t* salt, size_t saltlen,
                     uint32_t mKiB, uint32_t passes, uint32_t lanes, uint8_t* out, uint32_t outlen) {
    size_t bytes = (size_t)mKiB * 1024;
    void* work = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!work) return false;
    crypto_argon2_config cfg{CRYPTO_ARGON2_ID, mKiB, passes, lanes};
    crypto_argon2_inputs in{pwd, salt, (uint32_t)pwdlen, (uint32_t)saltlen};
    crypto_argon2(out, outlen, work, cfg, in, crypto_argon2_no_extras);
    crypto_wipe(work, bytes);
    VirtualFree(work, 0, MEM_RELEASE);
    return true;
}

inline void Seal(const uint8_t key[32], const void* pt, size_t ptlen, const void* aad, size_t aadlen, Bytes& out) {
    out.assign(40 + ptlen, 0);
    Random(out.data(), 24);
    crypto_aead_lock(out.data() + 40, out.data() + 24, key, out.data(), (const uint8_t*)aad, aadlen, (const uint8_t*)pt, ptlen);
}
inline bool Open(const uint8_t key[32], const uint8_t* in, size_t inlen, const void* aad, size_t aadlen, Bytes& out) {
    out.clear();
    if (inlen < 40) return false;
    out.resize(inlen - 40);
    if (crypto_aead_unlock(out.data(), in + 24, key, in, (const uint8_t*)aad, aadlen, in + 40, inlen - 40) != 0) { Wipe(out); return false; }
    return true;
}
inline bool Open(const uint8_t key[32], const Bytes& in, const void* aad, size_t aadlen, Bytes& out) {
    return Open(key, in.data(), in.size(), aad, aadlen, out);
}

inline bool Equal16(const uint8_t a[16], const uint8_t b[16]) { return crypto_verify16(a, b) == 0; }

inline bool CpuHasAes() { int r[4]; __cpuid(r, 1); return (r[2] >> 25) & 1; }

class Aes256 {
    __m128i rk_[15];
    static __m128i Mix(__m128i a, __m128i b) {
        a = _mm_xor_si128(a, _mm_slli_si128(a, 4));
        a = _mm_xor_si128(a, _mm_slli_si128(a, 8));
        return _mm_xor_si128(a, b);
    }
    template <int Rcon> void Pair(int i) {
        rk_[i] = Mix(rk_[i - 2], _mm_shuffle_epi32(_mm_aeskeygenassist_si128(rk_[i - 1], Rcon), 0xff));
        if (i + 1 < 15) rk_[i + 1] = Mix(rk_[i - 1], _mm_shuffle_epi32(_mm_aeskeygenassist_si128(rk_[i], 0), 0xaa));
    }
public:
    explicit Aes256(const uint8_t key[32]) {
        rk_[0] = _mm_loadu_si128((const __m128i*)key);
        rk_[1] = _mm_loadu_si128((const __m128i*)(key + 16));
        Pair<0x01>(2); Pair<0x02>(4); Pair<0x04>(6); Pair<0x08>(8); Pair<0x10>(10); Pair<0x20>(12); Pair<0x40>(14);
    }
    ~Aes256() { crypto_wipe(rk_, sizeof rk_); }
    Aes256(const Aes256&) = delete; Aes256& operator=(const Aes256&) = delete;
    void Block(const uint8_t in[16], uint8_t out[16]) const {
        __m128i b = _mm_xor_si128(_mm_loadu_si128((const __m128i*)in), rk_[0]);
        for (int i = 1; i < 14; ++i) b = _mm_aesenc_si128(b, rk_[i]);
        _mm_storeu_si128((__m128i*)out, _mm_aesenclast_si128(b, rk_[14]));
    }
    void Ctr(const uint8_t iv[16], const uint8_t* in, uint8_t* out, size_t n) const {
        uint8_t ctr[16], ks[16]; memcpy(ctr, iv, 16);
        for (size_t off = 0; off < n; off += 16) {
            Block(ctr, ks);
            size_t m = std::min<size_t>(16, n - off);
            for (size_t i = 0; i < m; ++i) out[off + i] = in[off + i] ^ ks[i];
            for (int i = 15; i >= 0 && ++ctr[i] == 0; --i) {}
        }
        crypto_wipe(ctr, 16); crypto_wipe(ks, 16);
    }
};

inline void LayerKeys(const uint8_t key[32], uint8_t enc[32], uint8_t mac[32]) {
    Kdf(key, 32, "umbra layer aes", nullptr, 0, enc, 32);
    Kdf(key, 32, "umbra layer mac", nullptr, 0, mac, 32);
}
inline void LayerTag(const uint8_t mac[32], const void* aad, size_t aadlen, const uint8_t* ivct, size_t n, uint8_t tag[32]) {
    crypto_blake2b_ctx c; crypto_blake2b_keyed_init(&c, 32, mac, 32);
    uint64_t len = aadlen; crypto_blake2b_update(&c, (const uint8_t*)&len, 8);
    crypto_blake2b_update(&c, (const uint8_t*)aad, aadlen);
    crypto_blake2b_update(&c, ivct, n);
    crypto_blake2b_final(&c, tag);
}
inline bool Layer(const uint8_t key[32], const Bytes& in, const void* aad, size_t aadlen, Bytes& out) {
    if (!CpuHasAes()) return false;
    uint8_t enc[32], mac[32]; LayerKeys(key, enc, mac);
    out.assign(16 + in.size() + 32, 0);
    Random(out.data(), 16);
    { Aes256 aes(enc); aes.Ctr(out.data(), in.data(), out.data() + 16, in.size()); }
    LayerTag(mac, aad, aadlen, out.data(), 16 + in.size(), out.data() + 16 + in.size());
    crypto_wipe(enc, 32); crypto_wipe(mac, 32);
    return true;
}
inline bool Unlayer(const uint8_t key[32], const Bytes& in, const void* aad, size_t aadlen, Bytes& out) {
    out.clear();
    if (in.size() < 48 || !CpuHasAes()) return false;
    uint8_t enc[32], mac[32], tag[32]; LayerKeys(key, enc, mac);
    size_t n = in.size() - 48;
    LayerTag(mac, aad, aadlen, in.data(), 16 + n, tag);
    bool ok = crypto_verify32(tag, in.data() + 16 + n) == 0;
    if (ok) { out.resize(n); Aes256 aes(enc); aes.Ctr(in.data(), in.data() + 16, out.data(), n); }
    crypto_wipe(enc, 32); crypto_wipe(mac, 32);
    return ok;
}
inline bool Seal2(const uint8_t key[32], const void* pt, size_t ptlen, const void* aad, size_t aadlen, Bytes& out) {
    Bytes inner; Seal(key, pt, ptlen, aad, aadlen, inner);
    bool ok = Layer(key, inner, aad, aadlen, out);
    Wipe(inner);
    return ok;
}
inline bool Open2(const uint8_t key[32], const Bytes& in, const void* aad, size_t aadlen, Bytes& out) {
    Bytes inner;
    bool ok = Unlayer(key, in, aad, aadlen, inner) && Open(key, inner, aad, aadlen, out);
    Wipe(inner);
    return ok;
}

inline std::string B64(const uint8_t* p, size_t n) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += T[v >> 18 & 63]; o += T[v >> 12 & 63];
        o += i + 1 < n ? T[v >> 6 & 63] : '='; o += i + 2 < n ? T[v & 63] : '=';
    }
    return o;
}
inline std::string B64(const Bytes& b) { return B64(b.data(), b.size()); }
inline bool UnB64(const std::string& s, Bytes& out) {
    out.clear(); uint32_t v = 0; int bits = 0;
    for (char c : s) {
        if (c == '\r' || c == '\n' || c == ' ') continue;
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' ? 62 : c == '/' ? 63 : c == '=' ? -2 : -1;
        if (d == -2) break;
        if (d < 0) return false;
        v = v << 6 | d; bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((uint8_t)(v >> bits)); }
    }
    return true;
}

}
