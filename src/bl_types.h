#pragma once
// BeachLattice std-C++ core types. No Qt, no external dependencies.
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <filesystem>
#include <cstdio>
#include <cctype>

namespace bl {

using Bytes = std::vector<uint8_t>;
using u8 = uint8_t;
using u32 = uint32_t;
using i32 = int32_t;
using i64 = int64_t;

inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
}
inline uint8_t red(uint32_t c)   { return uint8_t((c >> 16) & 0xFF); }
inline uint8_t green(uint32_t c) { return uint8_t((c >> 8) & 0xFF); }
inline uint8_t blue(uint32_t c)  { return uint8_t(c & 0xFF); }
inline uint8_t alpha(uint32_t c) { return uint8_t((c >> 24) & 0xFF); }

// ---------- string helpers (UTF-8 internally) ----------
inline std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
inline bool startsWith(const std::string &s, const std::string &p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
inline bool istartsWith(const std::string &s, const std::string &p) {
    return startsWith(lower(s), lower(p));
}
inline bool endsWith(const std::string &s, const std::string &p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}
inline bool iendsWith(const std::string &s, const std::string &p) {
    return endsWith(lower(s), lower(p));
}
inline bool iequals(const std::string &a, const std::string &b) { return lower(a) == lower(b); }
inline std::string trimmed(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
inline std::vector<std::string> splitWhitespace(const std::string &s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
        size_t a = i;
        while (i < s.size() && !std::isspace((unsigned char)s[i])) ++i;
        if (i > a) out.push_back(s.substr(a, i - a));
    }
    return out;
}
inline std::vector<std::string> splitLines(const std::string &s) {
    std::vector<std::string> out;
    size_t a = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '\n') {
            std::string line = s.substr(a, i - a);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out.push_back(line);
            a = i + 1;
        }
    }
    return out;
}
inline bool toInt(const std::string &s, int &out) {
    try { size_t p = 0; long long v = std::stoll(trimmed(s), &p, 10); if (p != trimmed(s).size()) return false; out = int(v); return true; }
    catch (...) { return false; }
}
inline bool toFloat(const std::string &s, float &out) {
    try { size_t p = 0; float v = std::stof(trimmed(s), &p); if (p != trimmed(s).size()) return false; out = v; return true; }
    catch (...) { return false; }
}
inline std::string baseName(const std::string &path) {
    size_t p = path.find_last_of("\\/");
    return p == std::string::npos ? path : path.substr(p + 1);
}
inline std::string dirName(const std::string &path) {
    size_t p = path.find_last_of("\\/");
    return p == std::string::npos ? std::string(".") : path.substr(0, p);
}
inline std::string extension(const std::string &path) {
    std::string n = baseName(path);
    size_t p = n.find_last_of('.');
    return p == std::string::npos ? std::string() : n.substr(p + 1);
}
inline std::string withoutExtension(const std::string &path) {
    std::string n = baseName(path);
    size_t p = n.find_last_of('.');
    return p == std::string::npos ? n : n.substr(0, p);
}
inline bool fileExists(const std::string &p) { return std::filesystem::exists(p); }

// ---------- byte readers ----------
inline uint16_t rd16le(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
inline uint16_t rd16be(const uint8_t *p) { return (uint16_t(p[0]) << 8) | uint16_t(p[1]); }
inline uint32_t rd32le(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline uint32_t rd32be(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// ---------- image ----------
struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> pixels; // RGBA8888, top-down

    Image() = default;
    Image(int width, int height, uint32_t fill = 0xFF000000u)
        : w(width), h(height), pixels(size_t(std::max(0, width)) * size_t(std::max(0, height)), fill) {}
    bool isNull() const { return w <= 0 || h <= 0 || pixels.empty(); }
    uint32_t &at(int x, int y) { return pixels[size_t(y) * size_t(w) + size_t(x)]; }
    uint32_t at(int x, int y) const { return pixels[size_t(y) * size_t(w) + size_t(x)]; }
    void fill(uint32_t c) { std::fill(pixels.begin(), pixels.end(), c); }
    Image scaledNearest(int nw, int nh) const {
        Image out(nw, nh);
        if (isNull() || nw <= 0 || nh <= 0) return out;
        for (int y = 0; y < nh; ++y) {
            int sy = std::min(h - 1, y * h / nh);
            for (int x = 0; x < nw; ++x) {
                int sx = std::min(w - 1, x * w / nw);
                out.at(x, y) = at(sx, sy);
            }
        }
        return out;
    }
    // PNG writer: uncompressed DEFLATE stored blocks (valid PNG, no zlib needed)
    bool savePNG(const std::string &path) const;
};

// Read entire file
inline bool readFile(const std::string &path, Bytes &out) {
    // Use C stdio: MinGW's std::ifstream crashes after heavy directory
    // enumeration in this GCC 16 toolchain. fread is stable here.
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize(size_t(n));
    size_t got = size_t(n) ? std::fread(out.data(), 1, size_t(n), f) : 0;
    std::fclose(f);
    return got == size_t(n);
}
inline bool writeFile(const std::string &path, const Bytes &data) {
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
    std::fclose(f);
    return ok;
}

} // namespace bl
