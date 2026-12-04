#include "bl_types.h"

namespace {

uint32_t crc32Update(uint32_t crc, const uint8_t *data, size_t len) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    crc ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

void put32(bl::Bytes &b, uint32_t v) {
    b.push_back(uint8_t(v >> 24));
    b.push_back(uint8_t(v >> 16));
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v));
}

void chunk(bl::Bytes &out, const char *type, const bl::Bytes &payload) {
    bl::Bytes c;
    c.push_back(uint8_t(type[0])); c.push_back(uint8_t(type[1]));
    c.push_back(uint8_t(type[2])); c.push_back(uint8_t(type[3]));
    c.insert(c.end(), payload.begin(), payload.end());
    uint32_t crc = crc32Update(0, c.data(), c.size());
    put32(out, uint32_t(payload.size()));
    out.insert(out.end(), c.begin(), c.end());
    put32(out, crc);
}

} // namespace

namespace bl {

bool Image::savePNG(const std::string &path) const {
    if (isNull()) return false;
    Bytes ihdr;
    put32(ihdr, uint32_t(w));
    put32(ihdr, uint32_t(h));
    ihdr.push_back(8);   // bit depth
    ihdr.push_back(6);   // RGBA
    ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);

    // Raw scanlines: filter byte 0 + RGBA pixels
    Bytes raw;
    raw.reserve(size_t(w) * size_t(h) * 4 + size_t(h));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            uint32_t c = at(x, y);
            raw.push_back(uint8_t((c >> 16) & 0xFF));
            raw.push_back(uint8_t((c >> 8) & 0xFF));
            raw.push_back(uint8_t(c & 0xFF));
            raw.push_back(uint8_t((c >> 24) & 0xFF));
        }
    }

    // zlib stream with stored (uncompressed) DEFLATE blocks, max 65535 bytes each
    Bytes zl;
    zl.push_back(0x78); zl.push_back(0x01); // CMF/FLG
    size_t pos = 0;
    do {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        uint8_t hdr = (pos + n == raw.size()) ? 1 : 0;
        zl.push_back(hdr);
        zl.push_back(uint8_t(n & 0xFF));
        zl.push_back(uint8_t((n >> 8) & 0xFF));
        uint16_t inv = uint16_t(~n);
        zl.push_back(uint8_t(inv & 0xFF));
        zl.push_back(uint8_t((inv >> 8) & 0xFF));
        zl.insert(zl.end(), raw.begin() + std::ptrdiff_t(pos), raw.begin() + std::ptrdiff_t(pos + n));
        pos += n;
    } while (pos < raw.size());
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    uint32_t adler = (b << 16) | a;
    put32(zl, adler);

    Bytes png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", zl);
    Bytes iend;
    chunk(png, "IEND", iend);
    return writeFile(path, png);
}

} // namespace bl
