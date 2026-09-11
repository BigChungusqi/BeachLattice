#include "modelparser.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStringList>
#include <QRegularExpression>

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

    // The geometry section is ASCII text; the pixel data is in external files.
    QString text = QString::fromLatin1(data.constData(), data.size());
    QStringList lines = text.split(QRegularExpression("[\r\n]+"), Qt::SkipEmptyParts);

    ModelObject       *cur       = nullptr;
    ModelPart         *lastPart  = nullptr;
    QString            pendingComment;
    ModelTextureRef   *lastTex   = nullptr;
    // "Clut X.clut" / "ClutGenAlpha X.clut" are state directives: they set the
    // palette used by the texture entries that FOLLOW, and stay in effect until
    // the next one (Rotor/Prop/VehicleShadow/HeliShadow reuse WindowGlass.clut).
    QString            currentClut;
    QString            currentClutMode;

    QRegularExpression reBlock(R"(/\*\*\*\s*(.*?)\s*\*\*\*/)");

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines[i].trimmed();
        if (line.isEmpty())
            continue;

        // /*** Model Name ***/
        QRegularExpressionMatch bm = reBlock.match(line);
        if (bm.hasMatch()) {
            objects.append(ModelObject());
            cur = &objects.last();
            cur->name = bm.captured(1).trimmed();
            lastPart = nullptr;
            pendingComment.clear();
            lastTex = nullptr;
            continue;
        }

        if (line.startsWith("Object", Qt::CaseInsensitive)) {
            QString rest = line.mid(6).trimmed();
            bool ok = false;
            int id = rest.toInt(&ok);
            if (ok && cur) cur->objectId = id;
            continue;
        }

        if (line.startsWith("//")) {
            pendingComment = line.mid(2).trimmed();
            continue;
        }

        if (line.startsWith("Color", Qt::CaseInsensitive))
            continue;
        if (line == "POLY")
            continue;

        // ---- Texture table (TextureMap / TextureMapRGB / ReflectanceMap) ----
        // Must be tested BEFORE the per-part "Texture N" directive, because
        // "TextureMap ..." also starts with "Texture" (that swallowing bug made
        // the whole table invisible and left every model flat-shaded).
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
                        // ReflectanceMap shares the slot index with the diffuse
                        // map (e.g. 14 = Barge256x256.RGB + ShadeE256x256.rmap8);
                        // keep it alongside instead of overwriting the diffuse file.
                        r.reflectanceFile = tok[1];
                    }
                    lastTex = &r;
                }
                continue;
            }
        }

        if (line.startsWith("PolyType", Qt::CaseInsensitive)) {
            if (!cur) continue;
            ModelPart p;
            p.polyType = line.mid(8).trimmed();
            p.name = pendingComment;
            pendingComment.clear();
            cur->parts.append(p);
            lastPart = &cur->parts.last();
            continue;
        }

        // Per-part texture slot: only "Texture <int>"
        {
            static const QRegularExpression reSlot(
                R"(^Texture\s+(\d+)\b)",
                QRegularExpression::CaseInsensitiveOption);
            const QRegularExpressionMatch tm = reSlot.match(line);
            if (tm.hasMatch()) {
                if (lastPart) lastPart->textureIndex = tm.captured(1).toInt();
                continue;
            }
        }

        if (line.startsWith("Polygon", Qt::CaseInsensitive)) {
            QString rest = line.mid(7).trimmed();
            bool ok = false;
            int k = rest.toInt(&ok);
            if (ok && lastPart && cur) {
                lastPart->polygonCount += k;
                cur->totalPolygons += k;
                QVector<Vertex> poly;
                poly.reserve(k);
                for (int v = 0; v < k && (i + 1) < lines.size(); ++v) {
                    ++i;
                    QStringList cc = lines[i].trimmed().split(QRegularExpression("\\s+"),
                                                              Qt::SkipEmptyParts);
                    if (cc.size() >= 3) {
                        bool ox, oy, oz;
                        float x = cc[0].toFloat(&ox);
                        float y = cc[1].toFloat(&oy);
                        float z = cc[2].toFloat(&oz);
                        if (ox && oy && oz) {
                            float uu = (cc.size() >= 4) ? cc[3].toFloat() : 0.0f;
                            float vv = (cc.size() >= 5) ? cc[4].toFloat() : 0.0f;
                            poly.append(Vertex{x, y, z, uu, vv});
                            if (!cur->hasBounds) {
                                cur->minX = cur->maxX = x;
                                cur->minY = cur->maxY = y;
                                cur->minZ = cur->maxZ = z;
                                cur->hasBounds = true;
                            } else {
                                if (x < cur->minX) cur->minX = x;
                                if (x > cur->maxX) cur->maxX = x;
                                if (y < cur->minY) cur->minY = y;
                                if (y > cur->maxY) cur->maxY = y;
                                if (z < cur->minZ) cur->minZ = z;
                                if (z > cur->maxZ) cur->maxZ = z;
                            }
                            lastPart->vertexCount++;
                            cur->totalVertices++;
                        }
                    }
                }
                if (!poly.isEmpty())
                    lastPart->polygons.append(poly);
            }
            continue;
        }

        // Clut / ClutGenAlpha / ClutExpand ... : 设置"当前调色板", 供其后的纹理条目使用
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
            QStringList tok = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
            if (tok.size() >= 3) {
                int idx = tok[1].toInt();
                int frames = tok[2].toInt();
                auto it = textures.find(idx);
                if (it != textures.end()) {
                    it->animated = true;
                    it->animFrames = frames;
                }
            }
            continue;
        }
        // InstanceTxtr / InstanceRfct / other directives: ignored
    }

    return !objects.isEmpty();
}
