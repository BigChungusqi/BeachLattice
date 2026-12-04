#include "modelparser.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStringList>
#include <QRegularExpression>
#include <climits>

QVector<int> ModelObject::textureIndices() const
{
    QVector<int> out;
    for (const ModelPart &p : parts) {
        if (p.textureIndex >= 0 && !out.contains(p.textureIndex))
            out.append(p.textureIndex);
    }
    return out;
}

namespace {

const char *kTextureExts[] = { "tmap8", "rmap8", "rgb", "tmap32", "hmap" };

} // namespace

QString resolveModelTexturePath(const QString &dir, const QString &fileName)
{
    if (fileName.isEmpty())
        return QString();

    QDir d(dir);
    const QString direct = d.absoluteFilePath(fileName);
    if (QFileInfo::exists(direct))
        return direct;

    // Case-insensitive lookup against the real directory listing.
    QStringList entries;
    bool listed = false;
    auto findInDir = [&](const QString &name) -> QString {
        if (!listed) { entries = d.entryList(QDir::Files | QDir::NoDotAndDotDot); listed = true; }
        for (const QString &e : entries)
            if (e.compare(name, Qt::CaseInsensitive) == 0)
                return d.absoluteFilePath(e);
        return QString();
    };

    if (QString hit = findInDir(fileName); !hit.isEmpty())
        return hit;

    const QString stem = QFileInfo(fileName).completeBaseName();
    auto tryExts = [&](const QString &base) -> QString {
        for (const char *e : kTextureExts) {
            const QString r = findInDir(base + "." + QString::fromLatin1(e));
            if (!r.isEmpty())
                return r;
        }
        return QString();
    };

    if (QString r = tryExts(stem); !r.isEmpty())
        return r;

    // Peel trailing size groups: Brass256x256 -> Brass256 -> Brass
    QString n = stem;
    for (int guard = 0; guard < 8; ++guard) {
        QString next;
        QRegularExpressionMatch m;
        if ((m = QRegularExpression(R"([xX]\d+$)").match(n)).hasMatch())
            next = n.left(m.capturedStart());
        else if ((m = QRegularExpression(R"(\d+$)").match(n)).hasMatch())
            next = n.left(m.capturedStart());
        else
            break;
        if (next.isEmpty() || next == n)
            break;
        if (QString r = tryExts(next); !r.isEmpty())
            return r;
        n = next;
    }

    return QString();
}

bool Model3D::parse(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QByteArray data = f.readAll();
    f.close();

    fileName = QFileInfo(path).fileName();
    objects.clear();
    textures.clear();

    // 几何段是 ASCII 文本, 像素数据在同目录外部文件中。
    QString text = QString::fromLatin1(data.constData(), data.size());
    QStringList lines = text.split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts);

    // ------------------------------------------------------------------
    // Beachhead.3D 的书写方式: 一个 /*** 名字 ***/ 块里含 1..N 个对象
    // (Object / ObjectInc ... ObjectEnd)。对象要么自带几何 (PolyType/Polygon),
    // 要么只写一句 "Instance N" / "Copy N" 复用另一个对象的几何:
    //     N >= 0 -> 文件顺序的绝对对象号
    //     N <  0 -> 相对当前对象的回退量 (-1 = 上一个对象)
    // 先把全部对象按出现顺序收集, 再解引用, 最后每块合成一个模型。
    //
    // 注意: 全程只用"下标"引用 subs / objects, 不保存指向容器元素的指针,
    // 以免 QVector 扩容后指针失效 (曾因此出现只在特定内存布局下才复现的崩溃)。
    // ------------------------------------------------------------------
    struct SubObj {
        int     ref       = INT_MIN;   // Instance/Copy 原始值
        bool    refIsCopy = false;
        bool    visible   = true;
        QString link;
        QString inheritFrom;           // 几何继承来源 (空 = 自有几何)
        QVector<ModelPart> parts;      // 该对象自带的几何 (可能为空)
    };

    QVector<SubObj> subs;            // 文件顺序的全部对象
    QVector<int>    subBlockOf;      // 对象下标 -> 所属 /*** 块下标
    QVector<int>    blockSubFirst;   // 块 -> 第一个对象下标 (-1 = 无)
    QVector<int>    blockSubCount;

    int     curBlock  = -1;          // 当前 /*** 块
    int     curSub    = -1;          // 当前对象 (subs 下标)
    int     lastPart  = -1;          // 当前对象内最后一个部件 (parts 下标)
    QString pendingComment;
    // "Clut X.clut" / "ClutGenAlpha X.clut" 是状态指令: 作用于其后的纹理条目,
    // 直到下一个 Clut 出现 (Rotor/Prop/VehicleShadow/HeliShadow 复用 WindowGlass.clut)。
    QString currentClut;
    QString currentClutMode;

    QRegularExpression reBlock(R"(/\*\*\*\s*(.*?)\s*\*\*\*/)");

    auto beginSub = [&]() {
        subs.append(SubObj());
        subBlockOf.append(curBlock);
        if (curBlock >= 0) {
            if (blockSubFirst[curBlock] < 0)
                blockSubFirst[curBlock] = subs.size() - 1;
            blockSubCount[curBlock] += 1;
        }
        curSub   = subs.size() - 1;
        lastPart = -1;
    };

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines[i].trimmed();
        if (line.isEmpty())
            continue;

        // /*** Model Name ***/
        QRegularExpressionMatch bm = reBlock.match(line);
        if (bm.hasMatch()) {
            objects.append(ModelObject());
            curBlock = objects.size() - 1;
            objects[curBlock].name = bm.captured(1).trimmed();
            blockSubFirst.append(-1);
            blockSubCount.append(0);
            curSub   = -1;
            lastPart = -1;
            pendingComment.clear();
            continue;
        }

        // ---- 对象边界 ----
        if (line.compare("ObjectEnd", Qt::CaseInsensitive) == 0) {
            curSub   = -1;
            lastPart = -1;
            continue;
        }
        if (line.startsWith("ObjectInc", Qt::CaseInsensitive)) {
            beginSub();
            continue;
        }
        if (line.startsWith("Object", Qt::CaseInsensitive)) {
            const QString rest = line.mid(6).trimmed();
            bool ok = false;
            const int id = rest.toInt(&ok);
            if (ok) {
                if (curBlock >= 0) objects[curBlock].objectId = id;
                beginSub();
            }
            continue;
        }

        if (line.startsWith("//")) {
            pendingComment = line.mid(2).trimmed();
            continue;
        }

        // ---- 实例 / 复制 ----
        {
            static const QRegularExpression reInst(
                R"(^Instance\s+(-?\d+)\b)", QRegularExpression::CaseInsensitiveOption);
            const QRegularExpressionMatch im = reInst.match(line);
            if (im.hasMatch()) {
                if (curSub >= 0) subs[curSub].ref = im.captured(1).toInt();
                continue;
            }
            static const QRegularExpression reCopy(
                R"(^Copy\s+(-?\d+)\b)", QRegularExpression::CaseInsensitiveOption);
            const QRegularExpressionMatch cm = reCopy.match(line);
            if (cm.hasMatch()) {
                if (curSub >= 0) { subs[curSub].ref = cm.captured(1).toInt(); subs[curSub].refIsCopy = true; }
                continue;
            }
        }

        if (line.startsWith("Visible", Qt::CaseInsensitive)) {
            if (curSub >= 0) {
                bool ok = false;
                const int v = line.mid(7).trimmed().toInt(&ok);
                if (ok) subs[curSub].visible = (v != 0);
            }
            continue;
        }
        if (line.startsWith("Link", Qt::CaseInsensitive)) {
            if (curSub >= 0) subs[curSub].link = line.mid(4).trimmed();
            continue;
        }

        // 这些指令不影响几何, 跳过
        if (line.startsWith("Color", Qt::CaseInsensitive))     continue;
        if (line.startsWith("BBox", Qt::CaseInsensitive))      continue;
        if (line.startsWith("Translate", Qt::CaseInsensitive)) continue;
        if (line.startsWith("Rotate", Qt::CaseInsensitive))    continue;
        if (line.startsWith("Scale", Qt::CaseInsensitive))     continue;
        if (line == "POLY") continue;

        // ---- 纹理表 (TextureMap / TextureMapRGB / ReflectanceMap) ----
        // 必须在 "Texture N" 之前判定, 否则 "TextureMap ..." 会被吞掉。
        {
            bool diffuse = false, refl = false;
            if (line.startsWith("TextureMap", Qt::CaseInsensitive))
                diffuse = true;
            else if (line.startsWith("ReflectanceMap", Qt::CaseInsensitive))
                refl = true;

            if (diffuse || refl) {
                const QStringList tok = line.split(QRegularExpression("\\s+"),
                                                   Qt::SkipEmptyParts);
                if (tok.size() >= 6) {
                    ModelTextureRef &r = textures[tok[2].toInt()];
                    r.index = tok[2].toInt();
                    if (diffuse) {
                        r.fileName = tok[1];
                        r.bpp      = tok[3].toInt();
                        r.width    = tok[4].toInt();
                        r.height   = tok[5].toInt();
                        const QString ext = QFileInfo(r.fileName).suffix().toLower();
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

        if (line.startsWith("PolyType", Qt::CaseInsensitive)) {
            if (curBlock < 0) continue;
            if (curSub < 0) beginSub();      // 兜底: 几何未被 Object 包住
            ModelPart p;
            p.polyType = line.mid(8).trimmed();
            p.name = pendingComment;
            pendingComment.clear();
            subs[curSub].parts.append(p);
            lastPart = subs[curSub].parts.size() - 1;
            continue;
        }

        // Per-part texture slot: only "Texture <int>"
        {
            static const QRegularExpression reSlot(
                R"(^Texture\s+(\d+)\b)",
                QRegularExpression::CaseInsensitiveOption);
            const QRegularExpressionMatch tm = reSlot.match(line);
            if (tm.hasMatch()) {
                if (curSub >= 0 && lastPart >= 0 && lastPart < subs[curSub].parts.size())
                    subs[curSub].parts[lastPart].textureIndex = tm.captured(1).toInt();
                continue;
            }
        }

        if (line.startsWith("Polygon", Qt::CaseInsensitive)) {
            const QString rest = line.mid(7).trimmed();
            bool ok = false;
            const int k = rest.toInt(&ok);
            if (ok && curSub >= 0 && lastPart >= 0 && lastPart < subs[curSub].parts.size()) {
                QVector<Vertex> poly;
                poly.reserve(k);
                for (int v = 0; v < k && (i + 1) < lines.size(); ++v) {
                    ++i;
                    const QStringList cc = lines[i].trimmed().split(
                        QRegularExpression("\\s+"), Qt::SkipEmptyParts);
                    if (cc.size() >= 3) {
                        bool ox, oy, oz;
                        const float x = cc[0].toFloat(&ox);
                        const float y = cc[1].toFloat(&oy);
                        const float z = cc[2].toFloat(&oz);
                        if (ox && oy && oz) {
                            const float uu = (cc.size() >= 4) ? cc[3].toFloat() : 0.0f;
                            const float vv = (cc.size() >= 5) ? cc[4].toFloat() : 0.0f;
                            poly.append(Vertex{x, y, z, uu, vv});
                        }
                    }
                }
                if (!poly.isEmpty()) {
                    ModelPart &mp = subs[curSub].parts[lastPart];
                    mp.polygons.append(poly);
                    mp.polygonCount += 1;            // 面数
                    mp.vertexCount  += poly.size();  // 顶点数
                }
            }
            continue;
        }

        // Clut / ClutGenAlpha / ClutExpand ... : 设置"当前调色板"
        {
            static const QRegularExpression reClut(
                R"(^Clut([A-Za-z0-9]*)\s+(\S+)\s*$)",
                QRegularExpression::CaseInsensitiveOption);
            const QRegularExpressionMatch cm = reClut.match(line);
            if (cm.hasMatch()) {
                currentClutMode = cm.captured(1);
                currentClut     = cm.captured(2).trimmed();
                continue;
            }
        }

        if (line.startsWith("Animated", Qt::CaseInsensitive)) {
            const QStringList tok = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
            if (tok.size() >= 3) {
                const int idx    = tok[1].toInt();
                const int frames = tok[2].toInt();
                auto it = textures.find(idx);
                if (it != textures.end()) {
                    it->animated   = true;
                    it->animFrames = frames;
                }
            }
            continue;
        }
        // InstanceTxtr / InstanceRfct / 其它指令: 忽略
    }

    // ------------------------------------------------------------------
    // 第二遍: 解引用 Instance / Copy, 让每个对象都拿到几何 (链式, 迭代收敛)
    // ------------------------------------------------------------------
    const int nSub = subs.size();
    QVector<int> srcOf(nSub, -1);
    for (int i = 0; i < nSub; ++i)
        if (!subs[i].parts.isEmpty())
            srcOf[i] = i;

    for (int pass = 0; pass < 64; ++pass) {
        bool changed = false;
        for (int i = 0; i < nSub; ++i) {
            if (srcOf[i] >= 0) continue;
            const int ref = subs[i].ref;
            if (ref == INT_MIN) continue;
            const int t = (ref >= 0) ? ref : i + ref;
            if (t >= 0 && t < nSub && t != i && srcOf[t] >= 0) {
                srcOf[i] = srcOf[t];
                changed = true;
            }
        }
        if (!changed) break;
    }

    // 记录哪些对象在源文件里"自带几何"(不含下面的兜底复制)
    QVector<bool> ownGeo(nSub, false);
    for (int i = 0; i < nSub; ++i)
        ownGeo[i] = !subs[i].parts.isEmpty();

    // 引用解出的对象, 标注继承来源 (供界面显示)
    for (int i = 0; i < nSub; ++i) {
        if (srcOf[i] < 0 || srcOf[i] == i) continue;
        const int sb = subBlockOf[srcOf[i]];
        if (sb >= 0 && sb < objects.size())
            subs[i].inheritFrom = objects[sb].name;
    }

    // 源文件里就是空壳的对象 (Cobra Shadow* / ShipA / ShipB / CanonMount /
    // Bunker Shield / Bunker Gun): 按名字前缀就近借用同类模型"整块"的几何
    // (复制而非只取第一个子对象), 保证不出现空条目。
    for (int i = 0; i < nSub; ++i) {
        if (srcOf[i] >= 0) continue;
        const int myBlock = subBlockOf[i];
        const QString myName = (myBlock >= 0 && myBlock < objects.size())
                             ? objects[myBlock].name : QString();
        if (myName.isEmpty()) continue;

        int bestBlock = -1, bestLen = 0;
        for (int b = 0; b < objects.size(); ++b) {
            if (b == myBlock) continue;
            const QString other = objects[b].name;
            int l = 0;
            while (l < myName.size() && l < other.size() && myName[l] == other[l]) ++l;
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
            const QVector<ModelPart> &sp = subs[src].parts;   // 源 (另一块)
            for (int q = 0; q < sp.size(); ++q)               // 下标遍历, 不用迭代器
                subs[i].parts.append(sp[q]);
        }
        if (!subs[i].parts.isEmpty()) {
            srcOf[i] = i;
            subs[i].inheritFrom = objects[bestBlock].name;
        }
    }

    // ------------------------------------------------------------------
    // 第三遍: 每个 /*** 块合成一个模型 (合并其对象解引用后的几何, 按来源去重)
    // ------------------------------------------------------------------
    for (int b = 0; b < objects.size(); ++b) {
        ModelObject &o = objects[b];
        QVector<int> srcs;
        bool hasOwn = false;
        for (int k = 0; k < blockSubCount[b]; ++k) {
            const int s = blockSubFirst[b] + k;
            if (s < 0 || s >= nSub) continue;
            if (ownGeo[s]) hasOwn = true;
            const int src = srcOf[s];
            if (src >= 0 && !srcs.contains(src)) srcs.append(src);
        }

        for (int si = 0; si < srcs.size(); ++si) {
            const QVector<ModelPart> &sp = subs[srcs[si]].parts;
            for (int q = 0; q < sp.size(); ++q)
                o.parts.append(sp[q]);
        }

        o.totalPolygons = 0;
        o.totalVertices = 0;
        o.hasBounds = false;
        for (int pi = 0; pi < o.parts.size(); ++pi) {
            const ModelPart &p = o.parts[pi];
            o.totalPolygons += p.polygons.size();   // 多边形(面)数
            for (int qi = 0; qi < p.polygons.size(); ++qi) {
                const QVector<Vertex> &poly = p.polygons[qi];
                for (int vi = 0; vi < poly.size(); ++vi) {
                    const Vertex &v = poly[vi];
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
        if (!hasOwn && !srcs.isEmpty()) {
            QString from;
            for (int k = 0; k < blockSubCount[b] && from.isEmpty(); ++k) {
                const int s = blockSubFirst[b] + k;
                if (s >= 0 && s < nSub) from = subs[s].inheritFrom;
            }
            if (from.isEmpty()) {
                const int s0 = srcs.first();
                const int srcBlock = (s0 >= 0 && s0 < subBlockOf.size()) ? subBlockOf[s0] : -1;
                if (srcBlock >= 0 && srcBlock != b && srcBlock < objects.size())
                    from = objects[srcBlock].name;
            }
            if (!from.isEmpty()) {
                o.geometryInherited = true;
                o.inheritedFrom     = from;
            }
        }
    }

    // 最后兜底: 万一还有空模型, 借用文件里上一个非空模型的几何。
    int lastNonEmpty = -1;
    for (int b = 0; b < objects.size(); ++b) {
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
    }

    return !objects.isEmpty();
}
