#pragma once
#include <string>
#include <vector>
#include <utility>
#include <cstdio>
#include <cmath>

struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::wstring s;
    std::vector<JVal> a;
    std::vector<std::pair<std::wstring, JVal>> o;

    static JVal B(bool v) { JVal j; j.t = Bool; j.b = v; return j; }
    static JVal N(double v) { JVal j; j.t = Num; j.n = v; return j; }
    static JVal S(std::wstring v) { JVal j; j.t = Str; j.s = std::move(v); return j; }
    static JVal O() { JVal j; j.t = Obj; return j; }
    static JVal A() { JVal j; j.t = Arr; return j; }

    const JVal* get(const std::wstring& k) const {
        if (t != Obj) return nullptr;
        for (auto& p : o) if (p.first == k) return &p.second;
        return nullptr;
    }
    JVal& set(const std::wstring& k, JVal v) {
        if (t != Obj) { *this = O(); }
        for (auto& p : o) if (p.first == k) { p.second = std::move(v); return p.second; }
        o.emplace_back(k, std::move(v));
        return o.back().second;
    }
    void push(JVal v) { if (t != Arr) *this = A(); a.push_back(std::move(v)); }

    std::wstring str(const std::wstring& k, const std::wstring& def = L"") const {
        auto v = get(k); return (v && v->t == Str) ? v->s : def;
    }
    double num(const std::wstring& k, double def = 0) const {
        auto v = get(k); return (v && v->t == Num) ? v->n : def;
    }
    bool boolean(const std::wstring& k, bool def = false) const {
        auto v = get(k); return (v && v->t == Bool) ? v->b : def;
    }

    std::wstring dump() const { std::wstring out; dumpTo(out); return out; }

    static void esc(const std::wstring& in, std::wstring& out) {
        out += L'"';
        for (wchar_t c : in) {
            switch (c) {
            case L'"': out += L"\\\""; break;
            case L'\\': out += L"\\\\"; break;
            case L'\n': out += L"\\n"; break;
            case L'\r': out += L"\\r"; break;
            case L'\t': out += L"\\t"; break;
            default:
                if (c < 0x20 || c == 0x2028 || c == 0x2029) {
                    wchar_t buf[8]; swprintf(buf, 8, L"\\u%04x", (unsigned)c); out += buf;
                } else out += c;
            }
        }
        out += L'"';
    }

    void dumpTo(std::wstring& out) const {
        switch (t) {
        case Null: out += L"null"; break;
        case Bool: out += b ? L"true" : L"false"; break;
        case Num: {
            if (!s.empty()) { out += s; break; }
            wchar_t buf[40];
            if (!std::isfinite(n)) { out += L"0"; break; }
            if (std::floor(n) == n && std::fabs(n) < 1e15) swprintf(buf, 40, L"%lld", (long long)n);
            else swprintf(buf, 40, L"%.17g", n);
            out += buf; break;
        }
        case Str: esc(s, out); break;
        case Arr:
            out += L'[';
            for (size_t i = 0; i < a.size(); ++i) { if (i) out += L','; a[i].dumpTo(out); }
            out += L']'; break;
        case Obj:
            out += L'{';
            for (size_t i = 0; i < o.size(); ++i) {
                if (i) out += L',';
                esc(o[i].first, out); out += L':'; o[i].second.dumpTo(out);
            }
            out += L'}'; break;
        }
    }
};

class JParser {
    const std::wstring& src; size_t i = 0; int depth = 0;
    void ws() { while (i < src.size() && (src[i] == L' ' || src[i] == L'\t' || src[i] == L'\n' || src[i] == L'\r')) ++i; }
    bool lit(const wchar_t* w) {
        size_t k = 0; while (w[k]) { if (i + k >= src.size() || src[i + k] != w[k]) return false; ++k; }
        i += k; return true;
    }
    static int hex(wchar_t c) {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        return -1;
    }
    bool str(std::wstring& out) {
        if (i >= src.size() || src[i] != L'"') return false;
        ++i;
        size_t end = i;
        while (end < src.size() && src[end] != L'"') end += (src[end] == L'\\') ? 2 : 1;
        out.reserve(out.size() + (end - i));
        while (i < src.size()) {
            wchar_t c = src[i++];
            if (c == L'"') return true;
            if (c != L'\\') { out += c; continue; }
            if (i >= src.size()) return false;
            wchar_t e = src[i++];
            switch (e) {
            case L'"': out += L'"'; break; case L'\\': out += L'\\'; break; case L'/': out += L'/'; break;
            case L'b': out += L'\b'; break; case L'f': out += L'\f'; break; case L'n': out += L'\n'; break;
            case L'r': out += L'\r'; break; case L't': out += L'\t'; break;
            case L'u': {
                if (i + 4 > src.size()) return false;
                int v = 0;
                for (int k = 0; k < 4; ++k) { int h = hex(src[i + k]); if (h < 0) return false; v = v * 16 + h; }
                i += 4; out += (wchar_t)v; break;
            }
            default: return false;
            }
        }
        return false;
    }
public:
    explicit JParser(const std::wstring& s) : src(s) {}
    bool value(JVal& v) {
        if (++depth > 64) return false;
        ws();
        if (i >= src.size()) return false;
        wchar_t c = src[i];
        bool ok = false;
        if (c == L'{') {
            ++i; v = JVal::O(); ws();
            if (i < src.size() && src[i] == L'}') { ++i; ok = true; }
            else for (;;) {
                ws(); std::wstring k;
                if (!str(k)) break;
                ws(); if (i >= src.size() || src[i] != L':') break; ++i;
                JVal child; if (!value(child)) break;
                v.o.emplace_back(std::move(k), std::move(child));
                ws(); if (i >= src.size()) break;
                if (src[i] == L',') { ++i; continue; }
                if (src[i] == L'}') { ++i; ok = true; }
                break;
            }
        } else if (c == L'[') {
            ++i; v = JVal::A(); ws();
            if (i < src.size() && src[i] == L']') { ++i; ok = true; }
            else for (;;) {
                JVal child; if (!value(child)) break;
                v.a.push_back(std::move(child));
                ws(); if (i >= src.size()) break;
                if (src[i] == L',') { ++i; continue; }
                if (src[i] == L']') { ++i; ok = true; }
                break;
            }
        } else if (c == L'"') {
            v = JVal::S(L""); ok = str(v.s);
        } else if (lit(L"true")) { v = JVal::B(true); ok = true; }
        else if (lit(L"false")) { v = JVal::B(false); ok = true; }
        else if (lit(L"null")) { v = JVal(); ok = true; }
        else {
            size_t st = i;
            while (i < src.size() && (iswdigit(src[i]) || src[i] == L'-' || src[i] == L'+' || src[i] == L'.' || src[i] == L'e' || src[i] == L'E')) ++i;
            if (i > st) {
                std::wstring num = src.substr(st, i - st);
                wchar_t* end = nullptr;
                double d = wcstod(num.c_str(), &end);
                if (end && *end == 0) { v = JVal::N(d); v.s = num; ok = true; }
            }
        }
        --depth;
        return ok;
    }
    bool parse(JVal& v) { if (!value(v)) return false; ws(); return i == src.size(); }
};

inline bool JParse(const std::wstring& s, JVal& out) { JParser p(s); return p.parse(out); }
