#include <windows.h>
#include <compressapi.h>
#include <cstdio>
#include <vector>
#pragma comment(lib, "cabinet.lib")

static bool ReadFileAll(const wchar_t* path, std::vector<BYTE>& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"rb") || !f) return false;
    BYTE buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) { fwprintf(stderr, L"usage: pack <input> <output>\n"); return 2; }
    std::vector<BYTE> in;
    if (!ReadFileAll(argv[1], in) || in.empty()) { fwprintf(stderr, L"pack: can't read %s\n", argv[1]); return 1; }
    COMPRESSOR_HANDLE c = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &c)) { fwprintf(stderr, L"pack: no compressor\n"); return 1; }
    SIZE_T need = 0;
    Compress(c, in.data(), in.size(), nullptr, 0, &need);
    std::vector<BYTE> out(need);
    if (!Compress(c, in.data(), in.size(), out.data(), out.size(), &need)) { fwprintf(stderr, L"pack: compress failed\n"); return 1; }
    CloseCompressor(c);
    out.resize(need);
    DECOMPRESSOR_HANDLE d = nullptr; std::vector<BYTE> back(in.size()); SIZE_T got = 0;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &d) ||
        !Decompress(d, out.data(), out.size(), back.data(), back.size(), &got) || got != in.size() || back != in) {
        fwprintf(stderr, L"pack: round trip failed for %s\n", argv[1]); return 1;
    }
    CloseDecompressor(d);
    FILE* f = nullptr;
    if (_wfopen_s(&f, argv[2], L"wb") || !f) { fwprintf(stderr, L"pack: can't write %s\n", argv[2]); return 1; }
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    return 0;
}
