#include "texparser.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <regex>

// ---------------------------------------------------------------------------
// Small local helpers replacing the Qt utilities used by the original file.
// ---------------------------------------------------------------------------
namespace {

inline void txWarn(const char *msg) { std::fprintf(stderr, "[TexParser] %s\n", msg); }

// QByteArray::mid(pos, len) equivalent, clamped to the available bytes.
bl::Bytes midBytes(const bl::Bytes &d, size_t pos, size_t len)
{
    if (pos >= d.size()) return bl::Bytes();
    size_t n = std::min(len, d.size() - pos);
    return bl::Bytes(d.begin() + pos, d.begin() + pos + n);
}
bl::Bytes midBytes(const bl::Bytes &d, size_t pos)
{
    if (pos >= d.size()) return bl::Bytes();
    return bl::Bytes(d.begin() + pos, d.end());
}

// Shared PAL offset-table parser used by parsePAL / loadPalForSpr / loadExternalPal.
bool parsePalOffsets(const bl::Bytes &data,
                     std::vector<std::vector<uint32_t>> &pals,
                     int *offsetCount = nullptr)
{
    std::vector<uint32_t> offsets;
    size_t i = 0;
    while (i + 3 < data.size()) {
        uint32_t off = (uint32_t)data[i] | ((uint32_t)data[i + 1] << 8)
                     | ((uint32_t)data[i + 2] << 16) | ((uint32_t)data[i + 3] << 24);
        if (off >= data.size()) break;
        offsets.push_back(off);
        i += 4;
    }
    if (offsetCount) *offsetCount = (int)offsets.size();
    if (offsets.empty()) return false;

    pals.clear();
    for (size_t p = 0; p < offsets.size(); ++p) {
        size_t off = offsets[p];
        size_t nextOff = (p + 1 < offsets.size()) ? offsets[p + 1] : data.size();
        size_t palSize = nextOff - off;

        std::vector<uint32_t> palette(256, bl::rgb(0, 0, 0));
        int colorCount = 0;
        for (size_t c = 0; c < palSize / 3 && c < 256; ++c) {
            size_t pos = off + c * 3;
            if (pos + 2 >= data.size()) break;
            palette[c] = bl::rgb(data[pos], data[pos + 1], data[pos + 2]);
            ++colorCount;
        }
        (void)colorCount; // remaining entries stay black, as in the original
        pals.push_back(std::move(palette));
    }
    return !pals.empty();
}

// Bounds-safe variable-length count reader: mirrors the engine's inner loops
// (sub_41B160 seek / sub_412E00 converter): one byte, or two bytes forming
// ((b1<<8|b2) & 0x7FFF) when b1 has the high bit set. Returns false at EOF.
inline bool rdBhCount(const uint8_t *src, int len, int &p, uint32_t &val)
{
    if (p >= len) return false;
    uint32_t v = src[p++];
    if (v & 0x80) {
        if (p >= len) return false;
        v = ((v << 8) | src[p++]) & 0x7FFF;
    }
    val = v;
    return true;
}

} // namespace

TexParser::TexParser()
{
}

TextureFormat TexParser::detectFormat(const std::string &fileName)
{
    std::string ext = bl::lower(bl::extension(fileName));
    if (ext == "clut")  return TextureFormat::CLUT;
    if (ext == "rgb")   return TextureFormat::RGB;
    if (ext == "rmap8") return TextureFormat::RMAP8;
    if (ext == "tmap8") return TextureFormat::TMAP8;
    if (ext == "tmap32") return TextureFormat::TMAP32;
    if (ext == "hmap")  return TextureFormat::HMAP;
    if (ext == "pal")   return TextureFormat::PAL;
    if (ext == "spr")   return TextureFormat::SPR;
    return TextureFormat::Unknown;
}

std::string TexParser::formatToString(TextureFormat fmt)
{
    // 只返回与语言无关的技术标识符; 面向用户的说明文字由界面层按当前语言给出
    switch (fmt) {
    case TextureFormat::CLUT:   return "CLUT";
    case TextureFormat::RGB:    return "RGB555";
    case TextureFormat::RMAP8:  return "RMAP8";
    case TextureFormat::TMAP8:  return "TMAP8";
    case TextureFormat::TMAP32: return "TMAP32";
    case TextureFormat::HMAP:   return "HMAP";
    case TextureFormat::PAL:    return "PAL";
    case TextureFormat::SPR:    return "SPR";
    default:                    return "Unknown";
    }
}

bool TexParser::parseDimensionsFromFilename(const std::string &fileName, int &width, int &height)
{
    // Prefer the WxH immediately preceding the extension, e.g.
    // "B52x256x512.RGB" -> 256x512, "CH53x128x520.RGB" -> 128x520.
    // Anchoring to the extension is required because the leading "WxH"
    // (e.g. "52x256") overlaps the wanted trailing one and would otherwise
    // be matched first by the non-overlapping regex engine.
    static const std::regex anchored(R"((\d+)[xX](\d+)(?=\.[A-Za-z]+))");
    std::smatch m;
    if (std::regex_search(fileName, m, anchored)) {
        return bl::toInt(m[1].str(), width) && bl::toInt(m[2].str(), height);
    }

    // Fallback: any WxH pair (last one)
    static const std::regex any(R"((\d+)[xX](\d+))");
    std::smatch last;
    bool found = false;
    for (std::sregex_iterator it(fileName.begin(), fileName.end(), any), end; it != end; ++it) {
        last = *it;
        found = true;
    }
    if (found)
        return bl::toInt(last[1].str(), width) && bl::toInt(last[2].str(), height);
    return false;
}

bool TexParser::tryLoadClut(const std::string &filePath, std::vector<uint32_t> &palette)
{
    bl::Bytes data;
    if (!bl::readFile(filePath, data))
        return false;

    // CLUT is exactly 768 bytes: 256 entries * 3 bytes (RGB)
    if (data.size() != 768)
        return false;

    palette.resize(256);
    for (int i = 0; i < 256; ++i) {
        palette[i] = bl::rgb(data[i * 3 + 0], data[i * 3 + 1], data[i * 3 + 2]);
    }
    return true;
}

bool TexParser::parseFile(const std::string &filePath)
{
    return parseFile(filePath, std::string());
}

bool TexParser::parseFile(const std::string &filePath, const std::string &clutPath)
{
    m_frames.clear();
    m_clutPalette.clear();
    m_palPalettes.clear();
    m_info = TextureInfo();

    m_baseDir = bl::dirName(filePath);
    m_info.fileName = bl::baseName(filePath);
    bl::Bytes sizeProbe;
    if (bl::readFile(filePath, sizeProbe)) m_info.fileSize = (int64_t)sizeProbe.size();
    m_info.format = detectFormat(filePath);
    m_info.formatName = formatToString(m_info.format);

    if (m_info.format == TextureFormat::Unknown) {
        std::fprintf(stderr, "[TexParser] Unknown texture format: %s\n", filePath.c_str());
        return false;
    }

    bl::Bytes data;
    if (!bl::readFile(filePath, data)) {
        std::fprintf(stderr, "[TexParser] Cannot open file: %s\n", filePath.c_str());
        return false;
    }

    // Load CLUT if provided or try to find matching CLUT.
    // Only palette-indexed formats need one: RGB / TMAP32 carry their own colours,
    // and running the directory-wide fallback search on them produced bogus
    // info-panel entries such as "M48x512x512.RGB -> Ocean.clut".
    const bool paletteIndexed = m_info.format == TextureFormat::CLUT
                             || m_info.format == TextureFormat::RMAP8
                             || m_info.format == TextureFormat::TMAP8
                             || m_info.format == TextureFormat::HMAP;
    if (!clutPath.empty()) {
        tryLoadClut(clutPath, m_clutPalette);
    } else if (paletteIndexed) {
        loadClutForFile(filePath);
    }

    bool success = false;
    switch (m_info.format) {
    case TextureFormat::CLUT:   success = parseCLUT(data); break;
    case TextureFormat::RGB:    success = parseRGB(data); break;
    case TextureFormat::RMAP8:  success = parseRMAP8(data); break;
    case TextureFormat::TMAP8:  success = parseTMAP8(data); break;
    case TextureFormat::TMAP32: success = parseTMAP32(data); break;
    case TextureFormat::HMAP:   success = parseHMAP(data); break;
    case TextureFormat::PAL:    success = parsePAL(data); break;
    case TextureFormat::SPR:    success = parseSPR(data); break;
    default: break;
    }

    return success;
}

bool TexParser::loadClutForFile(const std::string &filePath)
{
    const std::string baseName = bl::withoutExtension(filePath);
    const std::string dir = bl::dirName(filePath);

    // List of CLUT type suffixes supported by Beachhead 2000 engine
    // Based on analysis of Beachhead16.exe.lst:
    // Clut, ClutGenAlpha, ClutGenAlpha2, ClutExpand, ClutExpand555, ClutShaded
    const std::vector<std::string> clutTypes = {
        "",              // Base CLUT (e.g., Ocean.clut)
        "GenAlpha",      // ClutGenAlpha
        "GenAlpha2",     // ClutGenAlpha2
        "Expand",        // ClutExpand
        "Expand555",     // ClutExpand555
        "Shaded",        // ClutShaded
    };

    // Try each CLUT type with the base name
    for (const std::string &type : clutTypes) {
        std::string clutName = baseName + type;
        std::string clutPath = dir + "/" + clutName + ".clut";
        if (tryLoadClut(clutPath, m_clutPalette)) {
            m_info.usesClut = true;
            m_info.clutFile = clutPath;
            return true;
        }

        // Try lowercase
        clutPath = dir + "/" + bl::lower(clutName) + ".clut";
        if (tryLoadClut(clutPath, m_clutPalette)) {
            m_info.usesClut = true;
            m_info.clutFile = clutPath;
            return true;
        }
    }

    // Progressively strip trailing dimension groups from the base name and try
    // each candidate. This lets "Terrain1024x1024" find "Terrain1024.clut"
    // (peel "x1024" first -> "Terrain1024"), and "Brass256x256" find "Brass.clut"
    // (peel "x256" -> "Brass256", then "256" -> "Brass").
    std::vector<std::string> nameCandidates;
    {
        std::string n = baseName;
        nameCandidates.push_back(n);
        static const std::regex reXDim(R"([xX]\d+$)");
        static const std::regex reWxH(R"((\d+[xX]\d+)$)");
        static const std::regex reNum(R"(\d+$)");
        std::smatch m;
        for (int guard = 0; guard < 8; ++guard) {
            std::string next;
            if (std::regex_search(n, m, reXDim))
                next = n.substr(0, m.position());
            else if (std::regex_search(n, m, reWxH))
                next = n.substr(0, m.position());
            else if (std::regex_search(n, m, reNum))
                next = n.substr(0, m.position());
            else
                break;
            if (next.empty() || std::find(nameCandidates.begin(), nameCandidates.end(), next)
                                != nameCandidates.end())
                break;
            nameCandidates.push_back(next);
            n = next;
        }
    }
    for (const std::string &cand : nameCandidates) {
        for (const std::string &type : clutTypes) {
            std::string clutPath = dir + "/" + cand + type + ".clut";
            if (tryLoadClut(clutPath, m_clutPalette)) {
                m_info.usesClut = true;
                m_info.clutFile = clutPath;
                return true;
            }
            clutPath = dir + "/" + bl::lower(cand + type) + ".clut";
            if (tryLoadClut(clutPath, m_clutPalette)) {
                m_info.usesClut = true;
                m_info.clutFile = clutPath;
                return true;
            }
        }
    }

    // Try common CLUT names in the directory
    const std::vector<std::string> commonCluts = {
        "Ocean", "Ocean256x256", "Ocean128x128",
        "Grass", "Grass256x256",
        "Sand", "Sand256x256",
        "Dirt", "Dirt256x256",
        "Rock", "Rock256x256",
        "Snow", "Snow256x256",
    };
    for (const std::string &clutName : commonCluts) {
        std::string clutPath = dir + "/" + clutName + ".clut";
        if (tryLoadClut(clutPath, m_clutPalette)) {
            m_info.usesClut = true;
            m_info.clutFile = clutPath;
            return true;
        }
    }

    return false;
}

bl::Image TexParser::indexedToImage(const bl::Bytes &indexedData, int width, int height) const
{
    return indexedToImage(indexedData, width, height, m_clutPalette);
}

bl::Image TexParser::indexedToImage(const bl::Bytes &indexedData, int width, int height,
                                    const std::vector<uint32_t> &palette) const
{
    if (width <= 0 || height <= 0)
        return bl::Image();

    std::vector<uint32_t> pal;
    if (palette.size() == 256) {
        pal = palette;
    } else {
        // Fallback: grayscale palette
        pal.resize(256);
        for (int i = 0; i < 256; ++i)
            pal[i] = bl::rgb((uint8_t)i, (uint8_t)i, (uint8_t)i);
    }

    bl::Image img(width, height);
    // Original: img.fill(0) on an Indexed8 image fills index 0. Here the
    // palette is expanded to RGBA immediately, so fill with palette[0].
    img.fill(pal[0]);

    // Tolerate slightly short data (e.g. SkyTop1024x1024.tmap8 is 128 bytes
    // short of a full frame): copy what is available and pad the rest with 0.
    // Pixel-by-pixel expansion also avoids Qt's row-stride padding pitfall.
    const size_t need = (size_t)width * (size_t)height;
    const size_t n = std::min(indexedData.size(), need);
    for (size_t i = 0; i < n; ++i) {
        const int x = (int)(i % (size_t)width);
        const int y = (int)(i / (size_t)width);
        img.at(x, y) = pal[indexedData[i]];
    }
    return img;
}

bool TexParser::parseCLUT(const bl::Bytes &data)
{
    if (data.size() != 768) {
        std::fprintf(stderr, "[TexParser] CLUT file should be exactly 768 bytes, got %zu\n", data.size());
        return false;
    }

    m_clutPalette.resize(256);
    for (int i = 0; i < 256; ++i) {
        m_clutPalette[i] = bl::rgb(data[i * 3 + 0], data[i * 3 + 1], data[i * 3 + 2]);
    }

    // Display as 256x1 palette strip, scaled up for visibility
    bl::Image paletteImg(256, 1);
    for (int i = 0; i < 256; ++i)
        paletteImg.at(i, 0) = m_clutPalette[i];

    m_info.width = 256;
    m_info.height = 1;
    m_info.colorDepth = 24;
    m_info.headerSize = 0;
    m_info.frameCount = 1;
    m_info.frameHeight = 1;
    m_info.hasAlpha = false;

    m_frames.push_back(paletteImg);
    return true;
}

bool TexParser::parseRGB(const bl::Bytes &data)
{
    const int RGB_HEADER_SIZE = 12;

    // Check for "RAW RGB " header
    bool hasHeader = false;
    int width = 0, height = 0;

    static const uint8_t tag[8] = {'R', 'A', 'W', ' ', 'R', 'G', 'B', ' '};
    if (data.size() >= RGB_HEADER_SIZE)
        hasHeader = (std::memcmp(data.data(), tag, 8) == 0);

    // Beachhead .RGB is a *big-endian* container in every field:
    //   "RAW RGB " | u16 width (BE) | u16 height (BE) | pixels (16-bit BE)
    // Reading the header big-endian reproduces the real dimensions of all 13
    // shipped files exactly (Barge256x256 -> 256x256, B52x256x512 -> 256x512,
    // IconMissile8x30 -> 8x32, ...).
    int headerWidth = 0, headerHeight = 0;
    if (hasHeader) {
        headerWidth  = bl::rd16be(data.data() + 8);
        headerHeight = bl::rd16be(data.data() + 10);
    }

    int nameWidth = 0, nameHeight = 0;
    const bool hasNameDims =
        parseDimensionsFromFilename(m_info.fileName, nameWidth, nameHeight);

    const int pixelDataOffset = hasHeader ? RGB_HEADER_SIZE : 0;
    const int pixelDataSize = (int)data.size() - pixelDataOffset;
    const int bytesPerPixel = 2; // 16-bit

    // Prefer whichever source describes the payload exactly. The header wins
    // ties because file names are frequently wrong: IconMissile8x30.RGB is
    // really 8x32 (Beachhead.3D declares 30 rows but the file stores 32).
    const bool headerExact = headerWidth > 0 && headerHeight > 0
                          && headerWidth * headerHeight * bytesPerPixel == pixelDataSize;
    const bool nameExact = hasNameDims
                        && nameWidth * nameHeight * bytesPerPixel == pixelDataSize;

    if (headerExact) {
        width  = headerWidth;
        height = headerHeight;
    } else if (nameExact) {
        width  = nameWidth;
        height = nameHeight;
    } else if (headerWidth > 0 && headerHeight > 0
               && headerWidth * headerHeight * bytesPerPixel <= pixelDataSize) {
        width  = headerWidth;
        height = headerHeight;
    } else if (hasNameDims) {
        width  = nameWidth;
        height = nameHeight;
    } else {
        std::fprintf(stderr, "[TexParser] Cannot determine RGB dimensions for: %s\n",
                     m_info.fileName.c_str());
        return false;
    }

    const int expectedSize = width * height * bytesPerPixel;

    if (pixelDataSize < expectedSize) {
        std::fprintf(stderr, "[TexParser] RGB file too small: %zu header:%d expected pixels:%d\n",
                     data.size(), pixelDataOffset, expectedSize);
        return false;
    }

    bl::Image img(width, height);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int offset = pixelDataOffset + (y * width + x) * 2;

            // Stored big-endian, XRGB1555 (bit 15 unused; it is 0 in every
            // shipped file - which is exactly why reading the word
            // little-endian as RGB565 produced rainbow garbage).
            const uint16_t stored = bl::rd16be(data.data() + offset);

            // Byte-for-byte what the engine does after loading (Beachhead16.exe
            // .text:00432926, the FixTMap16 / FixRMap16 handler):
            //     and  bx, 1Fh        ; b = stored[4:0]
            //     shl  ax, 1
            //     and  ax, 0FFE0h     ; bit 15 is shifted out and discarded
            //     or   ax, bx
            // i.e. 555 -> 565: red and blue move up one bit, green gains one LSB.
            const uint16_t pixel = (uint16_t)(((stored << 1) & 0xFFE0) | (stored & 0x001F));

            const int r5 = (pixel >> 11) & 0x1F;
            const int g6 = (pixel >> 5)  & 0x3F;
            const int b5 = pixel & 0x1F;

            // Expand to 8-bit
            const int r = (r5 << 3) | (r5 >> 2);
            const int g = (g6 << 2) | (g6 >> 4);
            const int b = (b5 << 3) | (b5 >> 2);

            img.at(x, y) = bl::rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }

    m_info.width = width;
    m_info.height = height;
    m_info.colorDepth = 16;
    m_info.headerSize = hasHeader ? RGB_HEADER_SIZE : 0;
    m_info.frameCount = 1;
    m_info.frameHeight = height;
    m_info.hasAlpha = false;

    m_frames.push_back(img);
    return true;
}

bool TexParser::parseRMAP8(const bl::Bytes &data)
{
    const int headerSize = 128;
    if (data.size() <= (size_t)headerSize) {
        std::fprintf(stderr, "[TexParser] RMAP8 file too small: %zu\n", data.size());
        return false;
    }

    bl::Bytes pixelData = midBytes(data, headerSize);

    int width = 0, height = 0;
    if (!parseDimensionsFromFilename(m_info.fileName, width, height)) {
        // Fallback: try to guess dimensions from data size
        int pixelCount = (int)pixelData.size();
        // Common sizes for RMAP8
        const std::vector<std::pair<int,int>> commonSizes = {
            {256, 256}, {128, 128}, {64, 64}, {512, 512},
            {256, 128}, {128, 256}, {64, 128}, {1024, 1024}
        };
        for (const auto &sz : commonSizes) {
            if (sz.first * sz.second == pixelCount) {
                width = sz.first;
                height = sz.second;
                break;
            }
        }
        if (width == 0 || height == 0) {
            std::fprintf(stderr, "[TexParser] Cannot determine RMAP8 dimensions for: %s\n",
                         m_info.fileName.c_str());
            return false;
        }
    }

    bl::Image img = indexedToImage(pixelData, width, height);
    if (img.isNull()) return false;

    m_info.width = width;
    m_info.height = height;
    m_info.colorDepth = 8;
    m_info.headerSize = headerSize;
    m_info.frameCount = 1;
    m_info.frameHeight = height;
    m_info.hasAlpha = false;

    m_frames.push_back(img);
    return true;
}

bool TexParser::parseTMAP8(const bl::Bytes &data)
{
    const int headerSize = 128;
    if (data.size() <= (size_t)headerSize) {
        std::fprintf(stderr, "[TexParser] TMAP8 file too small: %zu\n", data.size());
        return false;
    }

    bl::Bytes pixelData = midBytes(data, headerSize);

    int width = 0, height = 0;
    if (!parseDimensionsFromFilename(m_info.fileName, width, height)) {
        std::fprintf(stderr, "[TexParser] Cannot parse dimensions from TMAP8 filename: %s\n",
                     m_info.fileName.c_str());
        return false;
    }

    // P0 fix: guard against division by zero when the filename yields a
    // degenerate width/height (e.g. "0x0.tmap8").
    if (width <= 0 || height <= 0) {
        std::fprintf(stderr, "[TexParser] TMAP8 invalid dimensions %dx%d\n", width, height);
        return false;
    }

    int totalPixels = (int)pixelData.size();
    int singleFramePixels = width * height;

    // Detect animation: if total pixels > single frame, it's animated
    int frameCount = totalPixels / singleFramePixels;
    if (frameCount < 1) frameCount = 1;
    if (totalPixels % singleFramePixels != 0) {
        // Not exact multiple, treat as single frame
        frameCount = 1;
    }

    // Auto-detect animation for textures where height >> width
    if (frameCount == 1 && height > width * 2) {
        // Might be an animated texture stored as tall strip
        // Check if height is multiple of a reasonable frame height
        int possibleFrameHeight = width; // Assume square frames
        if (possibleFrameHeight > 0 && height % possibleFrameHeight == 0) {
            frameCount = height / possibleFrameHeight;
            height = possibleFrameHeight;
        }
    }

    // The frame height may have changed above, so recompute the per-frame pixel
    // count and never claim more frames than the available pixel data holds.
    singleFramePixels = width * height;
    if (frameCount > 1)
        frameCount = std::min(frameCount, totalPixels / singleFramePixels);
    if (frameCount < 1) frameCount = 1;

    m_info.isAnimated = (frameCount > 1);
    m_info.frameCount = frameCount;
    m_info.frameHeight = height;
    m_info.width = width;
    m_info.height = height * frameCount; // Total height
    m_info.colorDepth = 8;
    m_info.headerSize = headerSize;
    m_info.hasAlpha = false;

    // Parse frames
    for (int f = 0; f < frameCount; ++f) {
        bl::Bytes frameData = midBytes(pixelData, (size_t)f * singleFramePixels,
                                       (size_t)singleFramePixels);
        bl::Image frame = indexedToImage(frameData, width, height);
        if (frame.isNull()) {
            std::fprintf(stderr, "[TexParser] Failed to parse TMAP8 frame %d\n", f);
            continue;
        }
        m_frames.push_back(frame);
    }

    return !m_frames.empty();
}

bool TexParser::parseTMAP32(const bl::Bytes &data)
{
    int width = 0, height = 0;
    if (!parseDimensionsFromFilename(m_info.fileName, width, height)) {
        std::fprintf(stderr, "[TexParser] Cannot parse dimensions from TMAP32 filename: %s\n",
                     m_info.fileName.c_str());
        return false;
    }

    size_t expectedSize = (size_t)width * (size_t)height * 4; // 32-bit ARGB (byte order A,R,G,B)
    if (data.size() < expectedSize) {
        std::fprintf(stderr, "[TexParser] TMAP32 file too small: %zu expected %zu\n",
                     data.size(), expectedSize);
        return false;
    }

    // 真实文件（如 Soldier64x143.tmap32）前面带标签容器头（文件名长度前缀 +
    // 'TMAP8BIM' 等标记），像素数据位于文件末尾 w*h*4 字节。与网页版
    // exe/web3d/bhres.js 及 exe/tools/gen_world_models.py 的解码保持一致：
    // data = b[-n*4:]。旧实现从偏移 0 读，把容器头当像素，图像全错。
    size_t pixelStart = data.size() - expectedSize;
    int headerSize = (int)pixelStart;

    bl::Image img(width, height);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            // Source byte order is A,R,G,B - confirmed against the engine's
            // FixTMap32A handler (Beachhead16.exe .text:00432958), which loads
            // [EDI]=alpha, [EDI+1]=red, [EDI+2]=green, [EDI+3]=blue and then
            // premultiplies (c * (a + 1)) >> 11 / >> 10 into RGB565.
            // Reading it as BGRA swapped red and blue.
            size_t offset = pixelStart + ((size_t)y * (size_t)width + (size_t)x) * 4;
            uint8_t a = data[offset + 0];
            uint8_t r = data[offset + 1];
            uint8_t g = data[offset + 2];
            uint8_t b = data[offset + 3];
            img.at(x, y) = bl::rgb(r, g, b, a);
        }
    }

    m_info.width = width;
    m_info.height = height;
    m_info.colorDepth = 32;
    m_info.headerSize = headerSize;
    m_info.frameCount = 1;
    m_info.frameHeight = height;
    m_info.hasAlpha = true;

    m_frames.push_back(img);
    return true;
}

bool TexParser::parseHMAP(const bl::Bytes &data)
{
    const int hmapWidth = 1501;
    const int hmapHeight = 751;
    const int expectedPixels = hmapWidth * hmapHeight;

    int headerSize = (int)data.size() - expectedPixels;
    if (headerSize < 0) {
        std::fprintf(stderr, "[TexParser] HMAP file too small: %zu expected at least %d\n",
                     data.size(), expectedPixels);
        return false;
    }

    bl::Bytes pixelData = midBytes(data, (size_t)headerSize, (size_t)expectedPixels);

    bl::Image img(hmapWidth, hmapHeight);

    // Build terrain-like color palette
    std::vector<uint32_t> terrainPalette(256);
    for (int i = 0; i < 256; ++i) {
        float t = i / 255.0f;
        int r, g, b;
        if (t < 0.2f) {
            // Deep water
            r = 0; g = 0; b = 100 + (int)(t / 0.2f * 80);
        } else if (t < 0.35f) {
            // Shallow water
            float s = (t - 0.2f) / 0.15f;
            r = 0; g = (int)(s * 100); b = 180 + (int)(s * 40);
        } else if (t < 0.4f) {
            // Beach/sand
            float s = (t - 0.35f) / 0.05f;
            r = 180 + (int)(s * 60); g = 170 + (int)(s * 50); b = 100 + (int)(s * 40);
        } else if (t < 0.7f) {
            // Grass/land
            float s = (t - 0.4f) / 0.3f;
            r = 30 + (int)(s * 50); g = 120 + (int)(s * 40); b = 20 + (int)(s * 20);
        } else if (t < 0.85f) {
            // Hills/mountains
            float s = (t - 0.7f) / 0.15f;
            r = 100 + (int)(s * 60); g = 80 + (int)(s * 30); b = 40 + (int)(s * 30);
        } else {
            // Snow/peaks
            float s = (t - 0.85f) / 0.15f;
            r = 180 + (int)(s * 70); g = 180 + (int)(s * 70); b = 190 + (int)(s * 60);
        }
        auto clamp8 = [](int v) -> uint8_t { return (uint8_t)std::max(0, std::min(v, 255)); };
        terrainPalette[i] = bl::rgb(clamp8(r), clamp8(g), clamp8(b));
    }

    // P0 fix: bl::Image stores interleaved RGBA with no row padding, so the
    // original memcpy(img.bits(), ...) into a stride-padded Indexed8 buffer
    // cannot be reused. Write one RGBA pixel at a time for all 1501x751 pixels.
    for (int y = 0; y < hmapHeight; ++y) {
        for (int x = 0; x < hmapWidth; ++x) {
            const size_t p = (size_t)y * (size_t)hmapWidth + (size_t)x;
            img.at(x, y) = terrainPalette[pixelData[p]];
        }
    }

    m_info.width = hmapWidth;
    m_info.height = hmapHeight;
    m_info.colorDepth = 8;
    m_info.headerSize = headerSize;
    m_info.frameCount = 1;
    m_info.frameHeight = hmapHeight;
    m_info.hasAlpha = false;

    m_frames.push_back(img);
    return true;
}

bl::Image TexParser::getImage(int frame) const
{
    if (m_frames.empty()) return bl::Image();
    if (frame >= 0 && frame < (int)m_frames.size())
        return m_frames[frame];
    return m_frames.front();
}

bl::Image TexParser::getFrame(int index) const
{
    if (index >= 0 && index < (int)m_frames.size())
        return m_frames[index];
    return bl::Image();
}

bool TexParser::parsePAL(const bl::Bytes &data)
{
    // PAL format: offset table followed by RGB palette data
    // Each offset points to a palette; palette size = next_offset - current_offset
    // Colors are stored as RGB triplets
    int offsetCount = 0;
    if (!parsePalOffsets(data, m_palPalettes, &offsetCount)) {
        txWarn("PAL: no valid offsets found");
        return false;
    }

    // Display each palette as a horizontal strip
    const int stripHeight = 20;
    const int numPalettes = (int)m_palPalettes.size();
    bl::Image palImg(256, numPalettes * stripHeight);
    palImg.fill(bl::rgb(0, 0, 0));

    for (int p = 0; p < numPalettes; ++p) {
        for (int x = 0; x < 256; ++x) {
            for (int y = 0; y < stripHeight; ++y)
                palImg.at(x, p * stripHeight + y) = m_palPalettes[p][x];
        }
    }

    m_info.width = 256;
    m_info.height = numPalettes * stripHeight;
    m_info.colorDepth = 24;
    m_info.headerSize = offsetCount * 4;
    m_info.frameCount = numPalettes;
    m_info.frameHeight = stripHeight;
    m_info.hasAlpha = false;
    m_info.palCount = numPalettes;

    m_frames.push_back(palImg);
    return true;
}

bool TexParser::loadPalForSpr(const std::string &sprPath)
{
    const std::string baseName = bl::withoutExtension(sprPath);
    // callers may pass a bare file name; fall back to the opened file's dir
    std::string dir;
    {
        std::string d = bl::dirName(sprPath);
        dir = (d.empty() || d == ".") && !m_baseDir.empty() ? m_baseDir : d;
    }

    // Try matching PAL file with same base name
    std::string palPath = dir + "/" + baseName + ".PAL";
    if (!bl::fileExists(palPath))
        palPath = dir + "/" + bl::lower(baseName) + ".pal";

    if (!bl::fileExists(palPath))
        return false;

    bl::Bytes data;
    if (!bl::readFile(palPath, data))
        return false;

    // Parse PAL file inline (same logic as parsePAL but store to m_palPalettes)
    return parsePalOffsets(data, m_palPalettes);
}

bool TexParser::loadExternalPal(const std::string &palPath)
{
    bl::Bytes data;
    if (!bl::readFile(palPath, data))
        return false;

    // Parse PAL file
    return parsePalOffsets(data, m_palPalettes);
}

bool TexParser::reparseSprWithPal(const std::string &sprPath, const std::string &palPath)
{
    // Load the external PAL first
    if (!palPath.empty())
        loadExternalPal(palPath);

    // Re-parse the SPR file
    bl::Bytes data;
    if (!bl::readFile(sprPath, data))
        return false;

    m_frames.clear();
    m_info = TextureInfo();

    m_baseDir = bl::dirName(sprPath);
    m_info.fileName = bl::baseName(sprPath);
    {
        std::error_code ec;
        uintmax_t sz = std::filesystem::file_size(sprPath, ec);
        m_info.fileSize = ec ? 0 : (int64_t)sz;
    }
    m_info.format = TextureFormat::SPR;
    m_info.formatName = formatToString(m_info.format);

    return parseSPR(data);
}

bool TexParser::parseSPR(const bl::Bytes &data)
{
    // SPR format:
    // - 4 bytes: number of sprites
    // - 4 bytes each: offsets to sprite data
    // Each sprite:
    // - byte 0: type (0x05)
    // - bytes 1-2: width (little-endian)
    // - bytes 3-4: height (little-endian)
    // - bytes 5-7: unknown flags
    // - remaining: raw 8-bit indexed pixel data

    if (data.size() < 4) {
        txWarn("SPR file too small");
        return false;
    }

    // Bh.exe (2000-05-08 build) uses a tagged container; detect & dispatch.
    if (isBhSpr(data))
        return parseSPR_Bh(data);

    uint32_t numSprites = bl::rd32le(data.data());

    std::vector<uint32_t> offsets;
    for (uint32_t j = 0; j < numSprites && (uint64_t)4 + (uint64_t)j * 4 + 3 < data.size(); ++j) {
        uint32_t off = bl::rd32le(data.data() + 4 + j * 4);
        if (off > 0 && off < data.size())
            offsets.push_back(off);
        else
            break;
    }

    if (offsets.empty()) {
        txWarn("SPR: no valid sprite offsets found");
        return false;
    }

    // Load matching PAL file
    if (m_palPalettes.empty())
        loadPalForSpr(m_info.fileName);

    int validSprites = 0;
    int totalWidth = 0;
    int maxHeight = 0;

    // First pass: collect valid sprite dimensions and their palette indices
    struct SpriteInfo { int width; int height; int offset; int size; int palIndex; };
    std::vector<SpriteInfo> sprites;

    for (size_t s = 0; s < offsets.size(); ++s) {
        size_t off = offsets[s];
        size_t nextOff = (s + 1 < offsets.size()) ? offsets[s + 1] : data.size();
        int spriteSize = (int)(nextOff - off);

        if (spriteSize < 8)
            continue;

        int width = bl::rd16le(data.data() + off + 1);
        int height = bl::rd16le(data.data() + off + 3);
        int palIdx = data[off + 5]; // Palette index from sprite header

        if (width <= 0 || height <= 0 || width > 2048 || height > 2048)
            continue;

        sprites.push_back({width, height, (int)off, spriteSize, palIdx});
        totalWidth += width;
        maxHeight = std::max(maxHeight, height);
    }

    if (sprites.empty()) {
        txWarn("SPR: no valid sprites found");
        return false;
    }

    // Render all sprites into a single atlas image
    // Use ARGB32 format to support per-sprite palette switching
    bl::Image atlas(totalWidth, maxHeight);
    atlas.fill(0); // transparent

    int xPos = 0;
    for (const auto &spr : sprites) {
        int width = spr.width;
        int height = spr.height;
        int off = spr.offset;
        int palIdx = spr.palIndex;

        // Select palette for this sprite
        std::vector<uint32_t> spritePalette;
        if (!m_palPalettes.empty() && palIdx >= 0 && palIdx < (int)m_palPalettes.size()) {
            spritePalette = m_palPalettes[palIdx];
        } else if (!m_palPalettes.empty()) {
            spritePalette = m_palPalettes[0];
        }

        bl::Bytes pixelData = midBytes(data, (size_t)off + 8, (size_t)width * (size_t)height);
        if (pixelData.size() < (size_t)width * (size_t)height) {
            // Try 6-byte header
            pixelData = midBytes(data, (size_t)off + 6, (size_t)width * (size_t)height);
        }

        if (pixelData.size() >= (size_t)width * (size_t)height && spritePalette.size() == 256) {
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    uint8_t idx = pixelData[(size_t)y * (size_t)width + (size_t)x];
                    uint32_t rgb = spritePalette[idx];
                    // Treat palette index 0 as transparent
                    if (idx == 0) {
                        atlas.at(xPos + x, y) = 0;
                    } else {
                        atlas.at(xPos + x, y) = bl::rgb(bl::red(rgb), bl::green(rgb), bl::blue(rgb));
                    }
                }
            }
        } else if (pixelData.size() >= (size_t)width * (size_t)height) {
            // Grayscale fallback
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    uint8_t idx = pixelData[(size_t)y * (size_t)width + (size_t)x];
                    if (idx == 0) {
                        atlas.at(xPos + x, y) = 0;
                    } else {
                        atlas.at(xPos + x, y) = bl::rgb(idx, idx, idx);
                    }
                }
            }
        }
        xPos += width;
        validSprites++;
    }

    m_info.width = totalWidth;
    m_info.height = maxHeight;
    m_info.colorDepth = 8;
    m_info.headerSize = (int)(4 + numSprites * 4);
    m_info.frameCount = validSprites;
    m_info.frameHeight = maxHeight;
    m_info.hasAlpha = false;

    m_frames.push_back(atlas);
    return true;
}

// ----------------------------------------------------------------------------
// Bh.exe (2000-05-08 build) tagged-container SPR / .PAL loader.
//
// SPR file layout (little-endian), reverse-engineered from Bh.exe.lst:
//   u32  [0]        = directory byte size, which doubles as offset[0]: the
//                     first sprite sits right behind the table
//   u32  [i*4]      = offset[i]      (entry count = dword[0] >> 2)
//   sprite[offset]:
//     u8  +0  type     shipped files use 5 only; 5/21 are the drawable records
//                      in sub_411990; bit1 marks palette-mapped images, bit0
//                      the keyed variant; type 8 = named external PCX ref
//     u16 +1  width
//     u16 +3  height
//     u8  +5  palette index (selects a block in the matching .PAL)
//     ...+6  continuous RLE stream: [SKIP][RUN][RUN x indices] triplets,
//            see decodeBhSpriteRle()
// .PAL file layout:
//   u32  [0]        = F'              (M' = F'>>2 directory entries)
//   u32  [i*4]      = blockOffset[i]
//   block[blockOffset]:
//     u16 header word: bit15 = alternate-CLUT flag, bits 0..14 = color count
//     count * 3 bytes  => 24-bit RGB palette
// The engine converts blocks to RGB565 on demand using the current display
// mode's shift/mask globals; sprites map indices through palette[palIdx].
// Skipped RLE spans render transparent because the blitter leaves the
// destination untouched there.
// ----------------------------------------------------------------------------

bool TexParser::isBhSpr(const bl::Bytes &data)
{
    if (data.size() < 8) return false;
    uint32_t F = bl::rd32le(data.data());
    if (F < 4 || (F & 3) != 0) return false;
    uint32_t M = F >> 2;
    if ((uint64_t)M * 4 > (uint64_t)data.size()) return false;
    // P0 fix: the original read data[F], rd16(F+1) and rd16(F+3) with no
    // bounds check beyond the directory table, so a truncated file caused an
    // out-of-bounds read. Guard the whole record-0 header (8 bytes) first.
    if ((uint64_t)F + 8 > (uint64_t)data.size()) return false;
    uint8_t t = data[F];
    if (t != 2 && t != 3 && t != 4 && t != 5 && t != 8 && t != 20 && t != 21) return false;
    int w = bl::rd16le(data.data() + F + 1);
    int h = bl::rd16le(data.data() + F + 3);
    if (w <= 0 || w > 2048 || h <= 0 || h > 2048) return false;
    return true;
}

bool TexParser::decodeBhSpriteRle(const bl::Bytes &data, int srcOff, int srcLen,
                                  int pixelsNeeded, const std::vector<uint32_t> *palette,
                                  std::vector<uint32_t> &out)
{
    out.clear();
    // P0 fix: use a non-underflowing bounds check (size_t subtraction in the
    // Qt version could wrap when srcLen was bogus).
    if (pixelsNeeded <= 0 || srcLen <= 0 || srcOff < 0
        || (size_t)srcOff + (size_t)srcLen > data.size())
        return false;
    out.reserve(pixelsNeeded);

    const uint8_t *src = data.data() + srcOff;

    auto colorAt = [&](uint8_t idx) -> uint32_t {
        if (!palette || palette->empty())
            return bl::rgb(idx, idx, idx);                     // no palette: grayscale (debug)
        return (*palette)[std::min<int>(idx, (int)palette->size() - 1)];
    };

    int p = 0;
    while ((int)out.size() < pixelsNeeded) {
        uint32_t skip;
        if (!rdBhCount(src, srcLen, p, skip))
            break;                                          // stream end; rest transparent

        for (uint32_t k = 0; k < skip && (int)out.size() < pixelsNeeded; ++k)
            out.push_back(0);                               // skipped pixels stay transparent

        if ((int)out.size() >= pixelsNeeded)
            break;                                          // terminal tail skip reached W*H

        uint32_t run;
        if (!rdBhCount(src, srcLen, p, run)) {
            std::fprintf(stderr, "[TexParser] decodeBhSpriteRle: truncated run count at %d\n", p);
            break;
        }
        if (p + (int)run > srcLen) {                        // malformed/clipped literals
            std::fprintf(stderr, "[TexParser] decodeBhSpriteRle: literal run %u overflows %d bytes, clipping\n",
                         run, srcLen - p);
            run = (uint32_t)(srcLen - p);
        }
        while (run-- > 0 && (int)out.size() < pixelsNeeded) {
            const uint8_t idx = src[p++];
            out.push_back(colorAt(idx));
        }
    }

    while ((int)out.size() < pixelsNeeded)                  // safety pad
        out.push_back(0);
    return true;
}

bool TexParser::parsePal_Bh(const bl::Bytes &data)
{
    m_palPalettes.clear();
    if (data.size() < 4) return false;
    uint32_t F = bl::rd32le(data.data());
    uint32_t M = F >> 2;
    for (uint32_t i = 0; i < M; ++i) {
        if ((uint64_t)i * 4 + 4 > (uint64_t)data.size()) break;
        uint32_t blockOff = bl::rd32le(data.data() + i * 4);
        if ((uint64_t)blockOff + 2 > (uint64_t)data.size()) break;
        // u16 header word: bit15 is the engine's alternate-CLUT flag
        // (sub_40E770 vs sub_40E630); the color count lives in bits 0..14.
        // Shipped .PAL blocks are flagged 0x8100 = 256 RGB triplets.
        const uint16_t raw = bl::rd16le(data.data() + blockOff);
        const uint32_t numColors = raw & 0x7FFFu;
        std::vector<uint32_t> pal(256, bl::rgb(0, 0, 0));
        const uint32_t count = std::min<uint32_t>(numColors, 256);
        for (uint32_t c = 0; c < count; ++c) {
            const uint64_t p = (uint64_t)blockOff + 2 + (uint64_t)c * 3;
            if (p + 2 >= (uint64_t)data.size()) break;
            pal[c] = bl::rgb(data[p], data[p + 1], data[p + 2]);
        }
        if (numColors > 256 || numColors == 0)
            std::fprintf(stderr, "[TexParser] parsePal_Bh: block %u has odd color count %u (raw=0x%04X)\n",
                         i, numColors, raw);
        m_palPalettes.push_back(std::move(pal));
    }
    return !m_palPalettes.empty();
}

bool TexParser::loadPalForSpr_Bh(const std::string &sprPath)
{
    std::string d = bl::dirName(sprPath);
    // callers may pass a bare file name; fall back to the opened file's dir
    const std::string dir = (d.empty() || d == ".") && !m_baseDir.empty() ? m_baseDir : d;
    const std::string baseName = bl::withoutExtension(sprPath);

    auto tryPal = [&](const std::string &path) -> bool {
        if (!bl::fileExists(path)) return false;
        bl::Bytes data;
        if (!bl::readFile(path, data)) return false;
        return parsePal_Bh(data);
    };

    // 1) Same-basename palette, several common casings.
    if (tryPal(dir + "/" + baseName + ".PAL")) return true;
    if (tryPal(dir + "/" + baseName + ".pal")) return true;
    if (tryPal(dir + "/" + baseName + ".Pal")) return true;

    // 2) Fallback: first *.pal in the same directory (a folder often ships one
    //    shared palette used by many sprites, or the stem differs).
    std::vector<std::string> pals;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && bl::iequals(bl::extension(it->path().u8string()), "pal"))
            pals.push_back(it->path().u8string());
    }
    if (!pals.empty()) {
        std::sort(pals.begin(), pals.end());
        return tryPal(pals.front());
    }

    return false;
}

bool TexParser::parseSPR_Bh(const bl::Bytes &data)
{
    m_frames.clear();
    if (m_palPalettes.empty())
        loadPalForSpr_Bh(m_info.fileName);

    uint32_t F = bl::rd32le(data.data());
    uint32_t M = F >> 2;
    std::vector<uint32_t> offsets;
    for (uint32_t i = 0; i < M; ++i) {
        if ((uint64_t)i * 4 + 4 > (uint64_t)data.size()) break;
        uint32_t o = bl::rd32le(data.data() + i * 4);
        if (o < data.size())
            offsets.push_back(o);
        else
            break;
    }
    if (offsets.empty()) return false;

    int maxW = 0, maxH = 0;
    for (size_t s = 0; s < offsets.size(); ++s) {
        const uint32_t off = offsets[s];
        if (off < 6) continue;                 // null directory slot

        // Directory offsets are stored ascending; the next strictly greater
        // one (or EOF) bounds this sprite's pixel stream. Null slots and
        // shared/duplicate offsets must not terminate the region early.
        size_t j = s + 1;
        while (j < offsets.size() && offsets[j] <= off) ++j;
        const uint32_t nxt = (j < offsets.size()) ? offsets[j] : (uint32_t)data.size();
        if ((uint64_t)off + 6 > (uint64_t)data.size() || nxt <= off + 6) continue;

        const uint8_t type = data[off];
        // Drawable records drawn by sub_411990 are 5/21 (plus unkeyed 4/20).
        // Types 2/3 are the legacy palette-mapped family whose streams carry
        // 16-bit indices (sub_412E00); none ship in the released files.
        switch (type) {
        case 4: case 5: case 20: case 21:
            break;
        case 2: case 3:
            std::fprintf(stderr, "[TexParser] parseSPR_Bh: entry %zu uses legacy type %u, skipped\n",
                         s, (unsigned)type);
            continue;
        case 8:                                 // named external PCX reference
            continue;
        default:
            continue;
        }
        const int w = bl::rd16le(data.data() + off + 1);
        const int h = bl::rd16le(data.data() + off + 3);
        const int palIdx = data[off + 5];
        if (w <= 0 || h <= 0 || w > 2048 || h > 2048) continue;

        const std::vector<uint32_t> *pal =
            (palIdx >= 0 && palIdx < (int)m_palPalettes.size()) ? &m_palPalettes[palIdx]
                                                               : nullptr;
        std::vector<uint32_t> px;
        if (!decodeBhSpriteRle(data, (int)(off + 6), (int)(nxt - off - 6),
                               w * h, pal, px))
            continue;

        bl::Image img(w, h);
        for (int i = 0; i < w * h; ++i) {
            const uint32_t c = px[i];
            img.pixels[i] = c ? (c | 0xFF000000u) : 0u;   // alpha only where painted
        }

        m_frames.push_back(img);
        maxW = std::max(maxW, w);
        maxH = std::max(maxH, h);
    }

    if (m_frames.empty()) return false;
    m_info.format = TextureFormat::SPR;
    m_info.formatName = "SPR";
    m_info.width = maxW;
    m_info.height = maxH;
    m_info.colorDepth = 8;
    m_info.headerSize = (int)(4 + M * 4);
    m_info.frameCount = (int)m_frames.size();
    m_info.frameHeight = maxH;
    m_info.isAnimated = m_frames.size() > 1;
    m_info.hasAlpha = true;
    m_info.palCount = (int)m_palPalettes.size();
    return true;
}
