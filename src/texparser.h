#pragma once
// BeachLattice texture resource parser - pure standard C++17 port.
// No Qt, no SDL. Depends only on bl_types.h from this directory.
#include "bl_types.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

enum class TextureFormat {
    Unknown,
    CLUT,
    RGB,
    RMAP8,
    TMAP8,
    TMAP32,
    HMAP,
    PAL,
    SPR
};

struct TextureInfo {
    TextureFormat format = TextureFormat::Unknown;
    std::string formatName;
    std::string fileName;
    int width = 0;
    int height = 0;
    int colorDepth = 0;
    int headerSize = 0;
    int frameCount = 1;
    int frameHeight = 0;
    int64_t fileSize = 0;
    bool hasAlpha = false;
    bool isAnimated = false;
    bool usesClut = false;
    std::string clutFile;
    int palIndex = 0;
    int palCount = 0;
};

class TexParser
{
public:
    TexParser();

    static TextureFormat detectFormat(const std::string &fileName);
    static std::string formatToString(TextureFormat fmt);

    bool parseFile(const std::string &filePath);
    bool parseFile(const std::string &filePath, const std::string &clutPath);

    bl::Image getImage(int frame = 0) const;
    bl::Image getFrame(int index) const;
    int getFrameCount() const { return m_info.frameCount; }
    const TextureInfo &getInfo() const { return m_info; }

    const std::vector<uint32_t> &getClutPalette() const { return m_clutPalette; }
    const std::vector<std::vector<uint32_t>> &getPalPalettes() const { return m_palPalettes; }

    bool loadExternalPal(const std::string &palPath);
    bool reparseSprWithPal(const std::string &sprPath, const std::string &palPath);

    static bool tryLoadClut(const std::string &filePath, std::vector<uint32_t> &palette);
    static bool parseDimensionsFromFilename(const std::string &fileName, int &width, int &height);

private:
    bool parseCLUT(const bl::Bytes &data);
    bool parseRGB(const bl::Bytes &data);
    bool parseRMAP8(const bl::Bytes &data);
    bool parseTMAP8(const bl::Bytes &data);
    bool parseTMAP32(const bl::Bytes &data);
    bool parseHMAP(const bl::Bytes &data);
    bool parsePAL(const bl::Bytes &data);
    bool parseSPR(const bl::Bytes &data);

    // Bh.exe (2000-05-08 build) tagged-container SPR/.PAL format
    bool parseSPR_Bh(const bl::Bytes &data);
    bool parsePal_Bh(const bl::Bytes &data);
    bool loadPalForSpr_Bh(const std::string &sprPath);
    static bool isBhSpr(const bl::Bytes &data);
    // Sprite pixel stream of Bh.exe SPR files: one continuous RLE sequence of
    //   SKIP, RUN, RUN x 8-bit palette indices
    // triplets filling width*height pixels in raster order. Counts are 1 byte,
    // or 2 bytes ((b1<<8|b2)&0x7FFF) when the first byte has the high bit set.
    // A trailing lone SKIP terminates the stream (rest stays transparent),
    // exactly how Bh.exe's blitter (sub_41B160/sub_41B3D0) consumes it.
    // Skipped pixels are emitted fully transparent because the engine leaves
    // the destination untouched there.
    static bool decodeBhSpriteRle(const bl::Bytes &data, int srcOff, int srcLen,
                                  int pixelsNeeded, const std::vector<uint32_t> *palette,
                                  std::vector<uint32_t> &out);

    bool loadClutForFile(const std::string &filePath);
    bool loadPalForSpr(const std::string &sprPath);
    bl::Image indexedToImage(const bl::Bytes &indexedData, int width, int height) const;
    bl::Image indexedToImage(const bl::Bytes &indexedData, int width, int height,
                             const std::vector<uint32_t> &palette) const;

    TextureInfo m_info;
    std::vector<bl::Image> m_frames;
    std::vector<uint32_t> m_clutPalette;
    std::vector<std::vector<uint32_t>> m_palPalettes;
    std::string m_baseDir;
};
