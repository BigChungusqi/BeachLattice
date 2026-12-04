#include "modelparser.h"
#include "bl_types.h"

#include <climits>
#include <regex>
#include <filesystem>
#include <system_error>
#include <algorithm>

namespace fs = std::filesystem;

std::vector<int> ModelObject::textureIndices() const
{
    std::vector<int> out;
    for (const ModelPart &p : parts) {
        if (p.textureIndex >= 0 &&
            std::find(out.begin(), out.end(), p.textureIndex) == out.end())
            out.push_back(p.textureIndex);
    }
    return out;
}

namespace {

const char *kTextureExts[] = { "tmap8", "rmap8", "rgb", "tmap32", "hmap" };

constexpr int kNoRef = INT_MIN;   // Instance/Copy 未指定
constexpr int kMaxPolygonVerts = 100000; // reserve 钳制上限 (P0)

// Convert a path to a UTF-8 std::string (matches bl::u8path usage elsewhere).
static std::string pathUtf8(const fs::path &p)
{
    return p.u8string();
}

// Join dir + name and make it absolute (QDir::absoluteFilePath equivalent).
static std::string absJoin(const std::string &dir, const std::string &name)
{
    std::error_code ec;
    fs::path p = name;
    if (p.is_absolute())
        return pathUtf8(p.lexically_normal());
    fs::path a = fs::absolute(dir / p, ec);
    if (ec) return std::string();
    return pathUtf8(a.lexically_normal());
}

// Peel a trailing [xX]<digits> or <digits> group (Qt regex [xX]\d+$ / \d+$).
static std::string peelSizeGroup(const std::string &n)
{
    static const std::regex reX(R"([xX][0-9]+$)");
    static const std::regex reD(R"([0-9]+$)");
    std::smatch m;
    if (std::regex_search(n, m, reX)) return n.substr(0, m.position());
    if (std::regex_search(n, m, reD)) return n.substr(0, m.position());
    return n;
}

} // namespace

std::string resolveModelTexturePath(const std::string &dir, const std::string &fileName)
{
    if (fileName.empty())
        return std::string();

    const std::string direct = absJoin(dir, fileName);
    if (!direct.empty() && bl::fileExists(direct))
        return direct;

    // Case-insensitive lookup against the real directory listing.
    std::vector<std::string> entries;
    bool listed = false;
    auto findInDir = [&](const std::string &name) -> std::string {
        if (!listed) {
            std::error_code ec;
            fs::directory_iterator it(dir, ec);
            fs::directory_iterator end;
            for (; !ec && it != end; it.increment(ec)) {
                if (it->is_regular_file(ec))
                    entries.push_back(it->path().filename().u8string());
            }
            listed = true;
        }
        for (const std::string &e : entries)
            if (bl::iequals(e, name))
                return absJoin(dir, e);
        return std::string();
    };

    if (std::string hit = findInDir(fileName); !hit.empty())
        return hit;

    const std::string stem = bl::withoutExtension(bl::baseName(fileName));
    auto tryExts = [&](const std::string &base) -> std::string {
        for (const char *e : kTextureExts) {
            const std::string r = findInDir(base + "." + std::string(e));
            if (!r.empty())
                return r;
        }
        return std::string();
    };

    if (std::string r = tryExts(stem); !r.empty())
        return r;

    // Peel trailing size groups: Brass256x256 -> Brass256 -> Brass
    std::string n = stem;
    for (int guard = 0; guard < 8; ++guard) {
        const std::string next = peelSizeGroup(n);
        if (next.empty() || next == n)
            break;
        if (std::string r = tryExts(next); !r.empty())
            return r;
        n = next;
    }

    return std::string();
}

bool Model3D::parse(const std::string &path)
{
    bl::Bytes data;
    if (!bl::readFile(path, data))
        return false;

    fileName = bl::baseName(path);
    objects.clear();
    textures.clear();

    // 几何段是 ASCII 文本, 像素数据在同目录外部文件中。
    std::string text(reinterpret_cast<const char *>(data.data()), data.size());
    std::vector<std::string> lines = bl::splitLines(text);

    // ------------------------------------------------------------------
    // Beachhead.3D 的书写方式: 一个 /*** 名字 ***/ 块里含 1..N 个对象
    // (Object / ObjectInc ... ObjectEnd)。对象要么自带几何 (PolyType/Polygon),
    // 要么只写一句 "Instance N" / "Copy N" 复用另一个对象的几何。
    // 先把全部对象按出现顺序收集, 再解引用, 最后每块合成一个模型。
    //
    // 注意: 全程只用"下标"引用 subs / objects, 不保存指向容器元素的指针,
    // 以免 vector 扩容后指针失效 (曾因此出现只在特定内存布局下才复现的崩溃)。
    // ------------------------------------------------------------------
    struct SubObj {
        int     ref       = kNoRef;   // Instance/Copy 原始值
        bool    refIsCopy = false;
        bool    visible   = true;
        std::string link;
        std::string inheritFrom;      // 几何继承来源 (空 = 自有几何)
        std::vector<ModelPart> parts; // 该对象自带的几何 (可能为空)
        ModelTransform transform;     // 该对象的 Translate/Rotate/Scale
    };

    std::vector<SubObj> subs;            // 文件顺序的全部对象
    std::vector<int>    subBlockOf;      // 对象下标 -> 所属 /*** 块下标
    std::vector<int>    blockSubFirst;   // 块 -> 第一个对象下标 (-1 = 无)
    std::vector<int>    blockSubCount;

    int         curBlock  = -1;          // 当前 /*** 块
    int         curSub    = -1;          // 当前对象 (subs 下标)
    int         lastPart  = -1;          // 当前对象内最后一个部件 (parts 下标)
    std::string pendingComment;
    // "Clut X.clut" / "ClutGenAlpha X.clut" 是状态指令: 作用于其后的纹理条目,
    // 直到下一个 Clut 出现。P0 修复: 遇到新块时重置, 避免跨模型泄漏。
    std::string currentClut;
    std::string currentClutMode;
    ModelTransform pendingTransform;     // 对象尚未开始时的变换指令

    const std::regex reBlock(R"(/\*\*\*\s*(.*?)\s*\*\*\*/)");

    auto beginSub = [&]() {
        subs.emplace_back();
        subs.back().transform = pendingTransform; // 继承对象开始前的变换指令
        pendingTransform = ModelTransform();
        subBlockOf.push_back(curBlock);
        if (curBlock >= 0) {
            if (blockSubFirst[curBlock] < 0)
                blockSubFirst[curBlock] = static_cast<int>(subs.size()) - 1;
            blockSubCount[curBlock] += 1;
        }
        curSub   = static_cast<int>(subs.size()) - 1;
        lastPart = -1;
    };

    // 数值解析辅助: 支持 Translate/Rotate/Scale 的三元向量。
    auto parseVec3 = [](const std::string &line, float &a, float &b, float &c) -> bool {
        const std::vector<std::string> t = bl::splitWhitespace(line);
        return t.size() >= 4 && bl::toFloat(t[1], a) && bl::toFloat(t[2], b) && bl::toFloat(t[3], c);
    };

    const std::regex reInst(R"(^Instance\s+(-?[0-9]+)\b)", std::regex::icase);
    const std::regex reCopy(R"(^Copy\s+(-?[0-9]+)\b)", std::regex::icase);
    const std::regex reSlot(R"(^Texture\s+([0-9]+)\b)", std::regex::icase);
    const std::regex reClut(R"(^Clut([A-Za-z0-9]*)\s+(\S+)\s*$)", std::regex::icase);

    for (size_t li = 0; li < lines.size(); ++li) {
        std::string line = bl::trimmed(lines[li]);
        if (line.empty())
            continue;

        // /*** Model Name ***/
        std::smatch bm;
        if (std::regex_search(line, bm, reBlock)) {
            objects.emplace_back();
            curBlock = static_cast<int>(objects.size()) - 1;
            objects[curBlock].name = bl::trimmed(bm[1].str());
            blockSubFirst.push_back(-1);
            blockSubCount.push_back(0);
            curSub   = -1;
            lastPart = -1;
            pendingComment.clear();
            // P0 修复: 调色板状态不得跨块泄漏。
            currentClut.clear();
            currentClutMode.clear();
            pendingTransform = ModelTransform();
            continue;
        }

        // ---- 对象边界 ----
        if (bl::iequals(line, "ObjectEnd")) {
            curSub   = -1;
            lastPart = -1;
            continue;
        }
        if (bl::istartsWith(line, "ObjectInc")) {
            beginSub();
            continue;
        }
        if (bl::istartsWith(line, "Object")) {
            const std::string rest = bl::trimmed(line.substr(6));
            int id = 0;
            if (bl::toInt(rest, id)) {
                if (curBlock >= 0) objects[curBlock].objectId = id;
                beginSub();
            }
            continue;
        }

        if (bl::startsWith(line, "//")) {
            pendingComment = bl::trimmed(line.substr(2));
            continue;
        }

        // ---- 实例 / 复制 ----
        {
            std::smatch im;
            if (std::regex_search(line, im, reInst)) {
                int v = 0;
                if (curSub >= 0 && bl::toInt(im[1].str(), v))
                    subs[curSub].ref = v;
                continue;
            }
            std::smatch cm;
            if (std::regex_search(line, cm, reCopy)) {
                int v = 0;
                if (curSub >= 0 && bl::toInt(cm[1].str(), v)) {
                    subs[curSub].ref = v;
                    subs[curSub].refIsCopy = true;
                }
                continue;
            }
        }

        if (bl::istartsWith(line, "Visible")) {
            if (curSub >= 0) {
                int v = 0;
                if (bl::toInt(bl::trimmed(line.substr(7)), v))
                    subs[curSub].visible = (v != 0);
            }
            continue;
        }
        if (bl::istartsWith(line, "Link")) {
            if (curSub >= 0)
                subs[curSub].link = bl::trimmed(line.substr(4));
            continue;
        }

        // ---- 变换指令 (原实现直接跳过, 导致实例错位) ----
        // 记录到当前对象; 若对象尚未开始则暂存, 供紧随其后的 Object 使用。
        if (bl::istartsWith(line, "Translate")) {
            float x = 0, y = 0, z = 0;
            if (parseVec3(line, x, y, z)) {
                if (curSub >= 0) {
                    subs[curSub].transform.tx = x;
                    subs[curSub].transform.ty = y;
                    subs[curSub].transform.tz = z;
                    subs[curSub].transform.hasTranslate = true;
                } else {
                    pendingTransform.tx = x; pendingTransform.ty = y; pendingTransform.tz = z;
                    pendingTransform.hasTranslate = true;
                }
            }
            continue;
        }
        if (bl::istartsWith(line, "Rotate")) {
            float x = 0, y = 0, z = 0;
            if (parseVec3(line, x, y, z)) {
                if (curSub >= 0) {
                    subs[curSub].transform.rx = x;
                    subs[curSub].transform.ry = y;
                    subs[curSub].transform.rz = z;
                    subs[curSub].transform.hasRotate = true;
                } else {
                    pendingTransform.rx = x; pendingTransform.ry = y; pendingTransform.rz = z;
                    pendingTransform.hasRotate = true;
                }
            }
            continue;
        }
        if (bl::istartsWith(line, "Scale")) {
            float x = 0, y = 0, z = 0;
            if (parseVec3(line, x, y, z)) {
                if (curSub >= 0) {
                    subs[curSub].transform.sx = x;
                    subs[curSub].transform.sy = y;
                    subs[curSub].transform.sz = z;
                    subs[curSub].transform.hasScale = true;
                } else {
                    pendingTransform.sx = x; pendingTransform.sy = y; pendingTransform.sz = z;
                    pendingTransform.hasScale = true;
                }
            }
            continue;
        }

        // 这些指令不影响几何, 跳过
        if (bl::istartsWith(line, "Color"))  continue;
        if (bl::istartsWith(line, "BBox"))   continue;
        if (bl::iequals(line, "POLY"))       continue;

        // ---- 纹理表 (TextureMap / TextureMapRGB / ReflectanceMap) ----
        // 必须在 "Texture N" 之前判定, 否则 "TextureMap ..." 会被吞掉。
        {
            bool diffuse = false, refl = false;
            if (bl::istartsWith(line, "TextureMap"))
                diffuse = true;
            else if (bl::istartsWith(line, "ReflectanceMap"))
                refl = true;

            if (diffuse || refl) {
                const std::vector<std::string> tok = bl::splitWhitespace(line);
                int slot = 0;
                // P0 修复: 槽号必须可解析且落在 0..1023, 否则不进 map。
                if (tok.size() >= 6 && bl::toInt(tok[2], slot) && slot >= 0 && slot <= 1023) {
                    ModelTextureRef &r = textures[slot];
                    r.index = slot;
                    if (diffuse) {
                        r.fileName = tok[1];
                        bl::toInt(tok[3], r.bpp);
                        bl::toInt(tok[4], r.width);
                        bl::toInt(tok[5], r.height);
                        const std::string ext = bl::lower(bl::extension(r.fileName));
                        if (ext == "rgb")          r.format = "rgb";
                        else if (ext == "rmap8")   r.format = "rmap8";
                        else if (ext == "tmap32")  r.format = "tmap32";
                        else if (ext == "hmap")    r.format = "hmap";
                        else                       r.format = "tmap8";
                        // 只有 8 位索引格式需要调色板; RGB565/TMAP32 自带颜色
                        if (r.format == "tmap8" || r.format == "rmap8" || r.format == "hmap") {
                            r.clutFile = currentClut;
                            r.clutMode = currentClutMode;
                        }
                    } else {
                        // ReflectanceMap 与漫反射共用槽位号, 并存不覆盖
                        r.reflectanceFile = tok[1];
                    }
                }
                continue;
            }
        }

        if (bl::istartsWith(line, "PolyType")) {
            if (curBlock < 0) continue;
            if (curSub < 0) beginSub();      // 兜底: 几何未被 Object 包住
            ModelPart p;
            p.polyType = bl::trimmed(line.substr(8));
            p.name = pendingComment;
            p.transform = subs[curSub].transform;
            pendingComment.clear();
            subs[curSub].parts.push_back(std::move(p));
            lastPart = static_cast<int>(subs[curSub].parts.size()) - 1;
            continue;
        }

        // Per-part texture slot: only "Texture <int>"
        {
            std::smatch tm;
            if (std::regex_search(line, tm, reSlot)) {
                int v = 0;
                if (curSub >= 0 && lastPart >= 0 &&
                    lastPart < static_cast<int>(subs[curSub].parts.size()) &&
                    bl::toInt(tm[1].str(), v))
                    subs[curSub].parts[lastPart].textureIndex = v;
                continue;
            }
        }

        if (bl::istartsWith(line, "Polygon")) {
            const std::string rest = bl::trimmed(line.substr(7));
            int k = 0;
            if (bl::toInt(rest, k) && curSub >= 0 && lastPart >= 0 &&
                lastPart < static_cast<int>(subs[curSub].parts.size())) {
                // P0 修复: k 钳制到 [0,100000], 防止 reserve 负数/超大值导致 OOM。
                k = std::max(0, std::min(k, kMaxPolygonVerts));
                std::vector<Vertex> poly;
                poly.reserve(static_cast<size_t>(k));
                for (int v = 0; v < k && (li + 1) < lines.size(); ++v) {
                    ++li;
                    const std::vector<std::string> cc =
                        bl::splitWhitespace(bl::trimmed(lines[li]));
                    if (cc.size() >= 3) {
                        float x = 0, y = 0, z = 0;
                        if (bl::toFloat(cc[0], x) && bl::toFloat(cc[1], y) && bl::toFloat(cc[2], z)) {
                            float uu = 0.0f, vv = 0.0f;
                            if (cc.size() >= 4) bl::toFloat(cc[3], uu);
                            if (cc.size() >= 5) bl::toFloat(cc[4], vv);
                            Vertex vx;
                            vx.x = x; vx.y = y; vx.z = z; vx.u = uu; vx.v = vv;
                            poly.push_back(vx);
                        }
                    }
                }
                if (!poly.empty()) {
                    ModelPart &mp = subs[curSub].parts[lastPart];
                    mp.polygons.push_back(std::move(poly));
                    mp.polygonCount += 1;            // 面数
                    mp.vertexCount  += static_cast<int>(mp.polygons.back().size()); // 顶点数
                }
            }
            continue;
        }

        // Clut / ClutGenAlpha / ClutExpand ... : 设置"当前调色板"
        {
            std::smatch cm;
            if (std::regex_search(line, cm, reClut)) {
                currentClutMode = cm[1].str();
                currentClut     = bl::trimmed(cm[2].str());
                continue;
            }
        }

        if (bl::istartsWith(line, "Animated")) {
            const std::vector<std::string> tok = bl::splitWhitespace(line);
            if (tok.size() >= 3) {
                int idx = 0, frames = 0;
                if (bl::toInt(tok[1], idx) && bl::toInt(tok[2], frames)) {
                    auto it = textures.find(idx);
                    if (it != textures.end()) {
                        it->second.animated = true;
                        it->second.animFrames = frames;
                    }
                }
            }
            continue;
        }
        // InstanceTxtr / InstanceRfct / 其它指令: 忽略
    }

    // ------------------------------------------------------------------
    // 第二遍: 解引用 Instance / Copy, 让每个对象都拿到几何 (链式, 迭代收敛)
    // ------------------------------------------------------------------
    const int nSub = static_cast<int>(subs.size());
    std::vector<int> srcOf(nSub, -1);
    for (int i = 0; i < nSub; ++i)
        if (!subs[i].parts.empty())
            srcOf[i] = i;

    for (int pass = 0; pass < 64; ++pass) {
        bool changed = false;
        for (int i = 0; i < nSub; ++i) {
            if (srcOf[i] >= 0) continue;
            const int ref = subs[i].ref;
            if (ref == kNoRef) continue;
            const int t = (ref >= 0) ? ref : i + ref;
            if (t >= 0 && t < nSub && t != i && srcOf[t] >= 0) {
                srcOf[i] = srcOf[t];
                changed = true;
            }
        }
        if (!changed) break;
    }

    // 记录哪些对象在源文件里"自带几何"(不含下面的兜底复制)
    std::vector<bool> ownGeo(nSub, false);
    for (int i = 0; i < nSub; ++i)
        ownGeo[i] = !subs[i].parts.empty();

    // 引用解出的对象, 标注继承来源 (供界面显示)
    for (int i = 0; i < nSub; ++i) {
        if (srcOf[i] < 0 || srcOf[i] == i) continue;
        const int sb = subBlockOf[srcOf[i]];
        if (sb >= 0 && sb < static_cast<int>(objects.size()))
            subs[i].inheritFrom = objects[sb].name;
    }

    // 源文件里就是空壳的对象 (Cobra Shadow* / ShipA / ShipB / CanonMount /
    // Bunker Shield / Bunker Gun): 按名字前缀就近借用同类模型"整块"的几何
    // (复制而非只取第一个子对象), 保证不出现空条目。
    for (int i = 0; i < nSub; ++i) {
        if (srcOf[i] >= 0) continue;
        const int myBlock = subBlockOf[i];
        const std::string myName = (myBlock >= 0 && myBlock < static_cast<int>(objects.size()))
                                 ? objects[myBlock].name : std::string();
        if (myName.empty()) continue;

        int bestBlock = -1, bestLen = 0;
        for (int b = 0; b < static_cast<int>(objects.size()); ++b) {
            if (b == myBlock) continue;
            const std::string &other = objects[b].name;
            int l = 0;
            while (l < static_cast<int>(myName.size()) && l < static_cast<int>(other.size()) &&
                   myName[l] == other[l]) ++l;
            if (l < 4 || l <= bestLen) continue;
            bool usable = false;
            for (int k = 0; k < blockSubCount[b]; ++k) {
                const int s = blockSubFirst[b] + k;
                if (s >= 0 && s < nSub && srcOf[s] >= 0) { usable = true; break; }
            }
            if (usable) { bestLen = l; bestBlock = b; }
        }
        if (bestBlock < 0) continue;

        for (int k = 0; k < blockSubCount[bestBlock]; ++k) {
            const int src = srcOf[blockSubFirst[bestBlock] + k];
            if (src < 0) continue;
            const std::vector<ModelPart> &sp = subs[src].parts;   // 源 (另一块)
            for (const ModelPart &part : sp)                      // 逐值复制
                subs[i].parts.push_back(part);
        }
        if (!subs[i].parts.empty()) {
            srcOf[i] = i;
            subs[i].inheritFrom = objects[bestBlock].name;
        }
    }

    // ------------------------------------------------------------------
    // 第三遍: 每个 /*** 块合成一个模型 (合并其对象解引用后的几何, 按来源去重)
    // ------------------------------------------------------------------
    for (int b = 0; b < static_cast<int>(objects.size()); ++b) {
        ModelObject &o = objects[b];
        std::vector<int> srcs;
        bool hasOwn = false;
        for (int k = 0; k < blockSubCount[b]; ++k) {
            const int s = blockSubFirst[b] + k;
            if (s < 0 || s >= nSub) continue;
            if (ownGeo[s]) hasOwn = true;
            const int src = srcOf[s];
            if (src >= 0 && std::find(srcs.begin(), srcs.end(), src) == srcs.end())
                srcs.push_back(src);
        }

        for (int si = 0; si < static_cast<int>(srcs.size()); ++si) {
            const std::vector<ModelPart> &sp = subs[srcs[si]].parts;
            for (const ModelPart &part : sp)
                o.parts.push_back(part);
        }

        // 保留首个有变换的子对象的值 (优先自有几何的子对象), 不静默丢弃。
        for (int k = 0; k < blockSubCount[b]; ++k) {
            const int s = blockSubFirst[b] + k;
            if (s < 0 || s >= nSub) continue;
            if (!subs[s].transform.isIdentity()) { o.transform = subs[s].transform; break; }
        }
        if (o.transform.isIdentity()) {
            for (int k = 0; k < blockSubCount[b]; ++k) {
                const int s = blockSubFirst[b] + k;
                if (s < 0 || s >= nSub) continue;
                if (ownGeo[s]) { o.transform = subs[s].transform; break; }
            }
        }

        o.totalPolygons = 0;
        o.totalVertices = 0;
        o.hasBounds = false;
        for (const ModelPart &p : o.parts) {
            o.totalPolygons += static_cast<int>(p.polygons.size());   // 多边形(面)数
            for (const std::vector<Vertex> &poly : p.polygons) {
                for (const Vertex &v : poly) {
                    o.totalVertices++;                  // 顶点数
                    if (!o.hasBounds) {
                        o.minX = o.maxX = v.x;
                        o.minY = o.maxY = v.y;
                        o.minZ = o.maxZ = v.z;
                        o.hasBounds = true;
                    } else {
                        if (v.x < o.minX) o.minX = v.x;
                        if (v.x > o.maxX) o.maxX = v.x;
                        if (v.y < o.minY) o.minY = v.y;
                        if (v.y > o.maxY) o.maxY = v.y;
                        if (v.z < o.minZ) o.minZ = v.z;
                        if (v.z > o.maxZ) o.maxZ = v.z;
                    }
                }
            }
        }

        o.geometryInherited = false;
        o.inheritedFrom.clear();
        if (!hasOwn && !srcs.empty()) {
            std::string from;
            for (int k = 0; k < blockSubCount[b] && from.empty(); ++k) {
                const int s = blockSubFirst[b] + k;
                if (s >= 0 && s < nSub) from = subs[s].inheritFrom;
            }
            if (from.empty()) {
                const int s0 = srcs.front();
                const int srcBlock = (s0 >= 0 && s0 < static_cast<int>(subBlockOf.size()))
                                   ? subBlockOf[s0] : -1;
                if (srcBlock >= 0 && srcBlock != b && srcBlock < static_cast<int>(objects.size()))
                    from = objects[srcBlock].name;
            }
            if (!from.empty()) {
                o.geometryInherited = true;
                o.inheritedFrom     = from;
            }
        }
    }

    // 最后兜底: 万一还有空模型, 借用文件里上一个非空模型的几何。
    int lastNonEmpty = -1;
    for (int b = 0; b < static_cast<int>(objects.size()); ++b) {
        ModelObject &o = objects[b];
        if (o.totalVertices > 0) { lastNonEmpty = b; continue; }
        if (lastNonEmpty < 0) continue;
        const ModelObject &src = objects[lastNonEmpty];
        o.parts         = src.parts;
        o.totalPolygons = src.totalPolygons;
        o.totalVertices = src.totalVertices;
        o.hasBounds     = src.hasBounds;
        o.minX = src.minX; o.maxX = src.maxX;
        o.minY = src.minY; o.maxY = src.maxY;
        o.minZ = src.minZ; o.maxZ = src.maxZ;
        o.geometryInherited = true;
        o.inheritedFrom     = src.name;
        o.transform         = src.transform;
    }

    return !objects.empty();
}
