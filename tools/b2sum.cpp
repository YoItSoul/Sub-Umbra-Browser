#include <cstdio>
#include <cstring>
extern "C" {
#include "../deps/monocypher/monocypher.h"
}
int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: b2sum <file> [expected]\n"); return 2; }
    FILE* f = nullptr;
    if (fopen_s(&f, argv[1], "rb") || !f) { std::fprintf(stderr, "b2sum: can't open %s\n", argv[1]); return 2; }
    crypto_blake2b_ctx ctx; crypto_blake2b_init(&ctx, 64);
    static unsigned char buf[1 << 16]; size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) crypto_blake2b_update(&ctx, buf, n);
    std::fclose(f);
    unsigned char h[64]; crypto_blake2b_final(&ctx, h);
    char hex[129]; for (int i = 0; i < 64; ++i) std::snprintf(hex + i * 2, 3, "%02x", h[i]);
    if (argc < 3) { std::printf("%s\n", hex); return 0; }
    if (std::strcmp(hex, argv[2]) == 0) return 0;
    std::fprintf(stderr, "b2sum: %s does not match\n  got      %s\n  expected %s\n", argv[1], hex, argv[2]);
    return 1;
}
