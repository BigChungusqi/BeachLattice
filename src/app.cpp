#include "app.h"
#include <windows.h>
#include <algorithm>

namespace bl {

void AppState::log(const std::string &line) {
    logs.push_back(line);
    if (logs.size() > 500) logs.erase(logs.begin());
    if (onLog) onLog(line);
}

// 来自 exe/web3d/fxpreview.html 的 FX 表：文件名 → 帧数/fps/锚点/名称。
// 网页版把 fx_*.png 图集还原为这 9 组特效；这里直接用游戏原始文件名匹配。
static const FxAnimInfo kFxAnims[] = {
    {"FlashExplosion128x2048.tmap8", 16, 28, false, "命中闪光/枪口焰"},
    {"Blood128x1280.tmap8",          10, 26, false, "步兵中弹血花"},
    {"Fire64x4560.tmap8",            38, 16, true,  "燃烧火焰"},
    {"Tracer32x32.tmap8",             1, 0,  false, "曳光弹"},
    {"DirtHit128x1536.tmap8",        12, 28, true,  "地面土花"},
    {"ExplosionB128x1536.tmap8",     12, 26, true,  "地面爆炸"},
    {"Explosion128x4096.tmap8",      32, 30, false, "载具击毁大爆炸"},
    {"WaterExplosion128x2560.tmap8", 20, 22, true,  "水面爆炸水花"},
    {"BlackSmoke64x5400.tmap8",      60, 18, false, "黑烟/破片"},
};

const FxAnimInfo *findFxAnim(const std::string &fileName) {
    for (const auto &fx : kFxAnims)
        if (iequals(baseName(fileName), fx.file)) return &fx;
    return nullptr;
}

bool looksLikeModelFile(const std::string &path) {
    Bytes head;
    if (!readFile(path, head)) return false;
    if (head.size() < 16) return false;
    std::string text(reinterpret_cast<const char *>(head.data()),
                     std::min<size_t>(head.size(), 65536));
    bool hasBlock = text.find("/***") != std::string::npos;
    // 几何/贴图指令是模型独有的标志（关卡脚本 level_XX 只有 ObjectInc/Ammo/Time）
    bool hasGeometry = text.find("\nPart ") != std::string::npos ||
                       text.find("\r\nPart ") != std::string::npos ||
                       text.find("\nPolygon ") != std::string::npos ||
                       text.find("\r\nPolygon ") != std::string::npos ||
                       text.find("\nTexture ") != std::string::npos ||
                       text.find("\r\nTexture ") != std::string::npos ||
                       text.find("TextureMap") != std::string::npos ||
                       text.find("\nReflectanceMap") != std::string::npos;
    if (hasBlock && hasGeometry) return true;
    if ((istartsWith(text, "POLY") || text.find("TextureMap") != std::string::npos) &&
        hasGeometry) return true;
    return false;
}

bool isGameResourceFile(const std::string &path) {
    std::string name = baseName(path);
    std::string ext = lower(extension(name));
    // 9 种 Beachhead 2000 资源格式
    if (ext == "clut" || ext == "rgb" || ext == "rmap8" || ext == "tmap8" ||
        ext == "tmap32" || ext == "hmap" || ext == "pal" || ext == "spr" || ext == "3d")
        return true;
    // 无扩展名（或非常规扩展名）的游戏 3D 模型文本，如 ShapeData2
    if (ext.empty() || ext.size() > 6) return looksLikeModelFile(path);
    return false;
}

std::vector<std::string> listTextureFiles(const std::string &dir) {
    std::vector<std::string> out;
    std::error_code ec;
    std::string prefix = dir;
    if (!prefix.empty() && prefix.back() != '\\' && prefix.back() != '/') prefix += '\\';
    for (std::filesystem::directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec)) {
        if (it->is_directory(ec)) continue;
        std::string name = it->path().filename().string();
        std::string ext = lower(extension(name));
        // 先按扩展名快速过滤，避免对 wav/exe/dll/ini/log 等做全文件读取
        bool known = ext == "clut" || ext == "rgb" || ext == "rmap8" || ext == "tmap8" ||
                     ext == "tmap32" || ext == "hmap" || ext == "pal" || ext == "spr" || ext == "3d";
        bool noExt = ext.empty() || ext.size() > 6; // 无扩展名或长尾名（如 ShapeData2 无点则 ext 为空）
        if (!known && !noExt) continue;
        std::string full = prefix + name;
        if (known || isGameResourceFile(full)) out.push_back(full);
    }
    std::sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) { return lower(a) < lower(b); });
    return out;
}

bool AppState::scanDirectory(const std::string &dir, const std::string &filter) {
    auto files = listTextureFiles(dir);
    items.clear();
    int ok = 0, warn = 0, fail = 0;
    for (const auto &p : files) {
        ResourceItem it;
        it.path = p;
        it.name = baseName(p);
        it.format = TexParser::detectFormat(it.name);
        if (!filter.empty() && !iendsWith(it.name, filter)) continue;
        TexParser probe;
        if (probe.parseFile(p)) {
            const auto &inf = probe.getInfo();
            if (it.format == TextureFormat::SPR && inf.usesClut && inf.palCount == 0) {
                it.status = ItemStatus::MissingPalette;
                it.statusText = tr("缺调色板", "no palette");
                ++warn;
            } else {
                it.status = ItemStatus::Ok;
                it.statusText = tr("正常", "ok");
                ++ok;
            }
            it.infoText = std::to_string(inf.width) + "x" + std::to_string(inf.height) +
                          "  " + TexParser::formatToString(it.format);
        } else {
            it.status = ItemStatus::Failed;
            it.statusText = tr("解析失败", "failed");
            it.infoText = TexParser::formatToString(it.format);
            ++fail;
        }
        items.push_back(std::move(it));
    }
    log(tr("扫描完成：共 ", "Scan done: ") + std::to_string(items.size()) +
        tr(" 个，正常 ", " files, ok ") + std::to_string(ok) +
        tr("，缺调色板 ", ", no palette ") + std::to_string(warn) +
        tr("，失败 ", ", failed ") + std::to_string(fail));
    return true;
}

bool AppState::loadFile(const std::string &path) {
    if (!isGameResourceFile(path)) {
        log(tr("拒绝加载非游戏资源文件：", "Rejected non-game file: ") + path);
        return false;
    }
    currentPath = path;
    // 扩展名为 .3d，或无扩展名但内容是 3D 模型文本（如 ShapeData2），都走模型分支
    std::string ext = lower(extension(path));
    isModel = (ext == "3d") || (ext.empty() && TexParser::detectFormat(path) == TextureFormat::Unknown && looksLikeModelFile(path));
    modelTextures.clear();
    texturePtrs.clear();

    if (isModel) {
        if (!model.parse(path)) {
            log(tr("模型解析失败：", "Model parse failed: ") + path);
            return false;
        }
        log(tr("模型载入：", "Model loaded: ") + baseName(path) +
            tr("，对象数 ", ", objects ") + std::to_string(model.objects.size()));

        int found = 0, total = 0;
        std::string dir = dirName(path);
        modelTextures.resize(model.textures.size() + 1);
        for (const auto &kv : model.textures) {
            const auto &ref = kv.second;
            if (ref.fileName.empty()) continue;
            ++total;
            std::string tp = resolveModelTexturePath(dir, ref.fileName);
            if (tp.empty()) continue;
            auto img = std::make_unique<bl::Image>();
            TexParser tp2;
            if (!tp2.parseFile(tp)) continue;
            *img = tp2.getImage(0);
            if (img->isNull()) continue;
            ++found;
            size_t slot = size_t(kv.first);
            if (slot >= modelTextures.size()) modelTextures.resize(slot + 1);
            modelTextures[slot] = std::move(img);
        }
        for (size_t i = 0; i < modelTextures.size(); ++i)
            if (modelTextures[i]) texturePtrs[int(i)] = modelTextures[i].get();
        log(tr("贴图命中 ", "Textures found ") + std::to_string(found) + "/" + std::to_string(total));

        if (!model.objects.empty()) {
            const auto &b = model.objects.front();
            camX = (b.minX + b.maxX) * 0.5f;
            camY = (b.minY + b.maxY) * 0.5f;
            camZ = (b.minZ + b.maxZ) * 0.5f;
            camRadius = std::max(1.0f, std::max(b.maxX - b.minX, std::max(b.maxY - b.minY, b.maxZ - b.minZ)));
            distance = camRadius * 2.6;
        }
        azimuth = 35; elevation = 20;
        frameCount = 1; frame = 0;
    } else {
        if (!tex.parseFile(path)) {
            log(tr("资源解析失败：", "Resource parse failed: ") + path);
            return false;
        }
        frameCount = std::max(1, tex.getFrameCount());
        frame = 0;
        log(tr("资源载入：", "Resource loaded: ") + baseName(path) +
            "  " + TexParser::formatToString(tex.getInfo().format));
    }
    buildPages();
    log(tr("预览分页：", "Preview pages: ") + std::to_string(pageCount()));
    return true;
}

void AppState::buildPages() {
    pages.clear();
    page = 0;
    if (isModel) {
        // 3D：全部对象一页 + 每个对象单独一页
        PreviewPage all;
        all.kind = PreviewKind::Model;
        all.title = tr("全部对象", "All objects");
        all.dataIndex = -1;
        pages.push_back(all);
        for (size_t i = 0; i < model.objects.size(); ++i) {
            PreviewPage p;
            p.kind = PreviewKind::Model;
            p.title = model.objects[i].name.empty()
                        ? tr("对象 ", "Object ") + std::to_string(i + 1)
                        : model.objects[i].name;
            p.dataIndex = int(i);
            pages.push_back(p);
        }
        return;
    }

    const auto &inf = tex.getInfo();
    const int frames = std::max(1, tex.getFrameCount());
    auto imagePage = [&](int idx, const std::string &title) {
        PreviewPage p; p.kind = PreviewKind::Image; p.dataIndex = idx; p.title = title;
        pages.push_back(p);
    };
    auto palettePage = [&](int idx, const std::string &title) {
        PreviewPage p; p.kind = PreviewKind::Palette; p.dataIndex = idx; p.title = title;
        pages.push_back(p);
    };

    switch (inf.format) {
    case TextureFormat::CLUT:
        // CLUT 本身是一张颜色表
        palettePage(0, tr("CLUT 颜色表", "CLUT color table"));
        break;
    case TextureFormat::PAL: {
        // PAL 内含多张调色板
        const auto &pals = tex.getPalPalettes();
        int n = int(pals.size());
        if (n <= 1) {
            palettePage(0, tr("调色板 1", "Palette 1"));
        } else {
            for (int i = 0; i < n; ++i)
                palettePage(i, tr("调色板 ", "Palette ") + std::to_string(i + 1) + "/" + std::to_string(n));
        }
        break;
    }
    case TextureFormat::TMAP8:
    case TextureFormat::SPR: {
        // 动画/精灵：逐帧分页。已知特效以 FX 表帧数为准（网页版 fxpreview.html）：
        // 例如 BlackSmoke64x5400 帧高 90px，解析器自动探测只得到 1 帧，但 FX 表记录 60 帧。
        int n = frames;
        const FxAnimInfo *fx = findFxAnim(currentPath);
        if (fx && fx->frames > 1) n = fx->frames;
        if (n <= 1) {
            imagePage(0, tr("图像", "Image"));
        } else {
            for (int i = 0; i < n; ++i)
                imagePage(i, tr("帧 ", "Frame ") + std::to_string(i + 1) + "/" + std::to_string(n));
        }
        break;
    }
    default:
        // RGB / RMAP8 / TMAP32 / HMAP 等：单图像页
        imagePage(0, tr("图像", "Image"));
        break;
    }
    frameCount = frames;
}

bool AppState::exportPng(const std::string &path, const bl::Image &img) {
    bool ok = img.savePNG(path);
    log((ok ? tr("已导出 PNG：", "Exported PNG: ") : tr("PNG 导出失败：", "PNG export failed: ")) + path);
    return ok;
}

bool AppState::exportObj(const std::string &dirPath) {
    if (!isModel) return false;
    std::string base = dirPath + (dirPath.back() == '\\' ? "" : "\\") + withoutExtension(baseName(currentPath));
    std::string objPath = base + ".obj", mtlPath = base + ".mtl";
    std::string obj, mtl;
    obj += "# BeachLattice OBJ export\nmtllib " + baseName(mtlPath) + "\n";
    int vBase = 1;
    for (size_t oi = 0; oi < model.objects.size(); ++oi) {
        const auto &obj3d = model.objects[oi];
        obj += "o " + obj3d.name + "\n";
        for (const auto &part : obj3d.parts) {
            if (part.textureIndex >= 0)
                obj += "usemtl tex" + std::to_string(part.textureIndex) + "\n";
            for (const auto &poly : part.polygons) {
                for (const auto &v : poly)
                    obj += "v " + std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z) + "\n";
                for (const auto &v : poly)
                    obj += "vt " + std::to_string(v.u) + " " + std::to_string(v.v) + "\n";
                if (poly.size() >= 3) {
                    obj += "f";
                    for (size_t k = 0; k < poly.size(); ++k)
                        obj += " " + std::to_string(vBase + int(k)) + "/" + std::to_string(vBase + int(k));
                    obj += "\n";
                }
                vBase += int(poly.size());
            }
        }
    }
    for (const auto &kv : texturePtrs) {
        mtl += "newmtl tex" + std::to_string(kv.first) + "\nKd 1 1 1\nmap_Kd tex" +
               std::to_string(kv.first) + ".png\n";
        bl::Image copy = *kv.second;
        exportPng(base + "_tex" + std::to_string(kv.first) + ".png", copy);
    }
    bool ok = writeFile(objPath, Bytes(obj.begin(), obj.end())) &&
              writeFile(mtlPath, Bytes(mtl.begin(), mtl.end()));
    log((ok ? tr("已导出 OBJ：", "Exported OBJ: ") : tr("OBJ 导出失败：", "OBJ export failed: ")) + objPath);
    return ok;
}

} // namespace bl
