#pragma once

#include <QString>
#include <QVector>
#include <QMap>

// A texture referenced by the model's texture table (from TextureMap / TextureMapRGB /
// ReflectanceMap lines). The actual pixel data lives in an external file next to the .3D.
struct ModelTextureRef {
    int     index    = -1;   // texture-table slot used by geometry "Texture N" lines
    QString fileName;        // e.g. SkyTop1024x1024.tmap8 / Barge256x256.RGB
    QString format;          // "tmap8" | "rgb" | "rmap8" (derived from extension)
    int     bpp      = 0;
    int     width    = 0;
    int     height   = 0;
    QString clutFile;        // palette file, e.g. SkyCylinder.clut (empty for .RGB)
    QString clutMode;        // "", "GenAlpha", "Expand", ... (Clut* directive prefix)
    QString reflectanceFile; // ReflectanceMap living in the SAME slot (may be empty)
    bool    animated = false;
    int     animFrames = 0;
};

// A single vertex: position (xyz) + texture coords (uv, in texture pixels).
struct Vertex {
    float x = 0, y = 0, z = 0;
    float u = 0, v = 0;
};

// A single polygon group inside a model object.
struct ModelPart {
    QString name;            // sub-part comment after "//" (may be empty)
    QString polyType;        // Textured8PP, Textured8, BoundingVol, ...
    int     textureIndex = -1; // -1 if this part is not textured
    int     polygonCount = 0;
    int     vertexCount  = 0;
    QVector<QVector<Vertex>> polygons; // each polygon = its vertex list
};

// One named model ("/*** Name ***/" block) = a collection of polygon groups.
struct ModelObject {
    QString name;            // from /*** ... */
    int     objectId = -1;   // from ObjectN
    QVector<ModelPart> parts;
    int     totalPolygons = 0;
    int     totalVertices  = 0;
    bool    hasBounds = false;
    float   minX = 0, minY = 0, minZ = 0;
    float   maxX = 0, maxY = 0, maxZ = 0;

    // v1.0.4: Beachhead.3D 里大量对象只是 "Instance N" / "Copy N" 形式的实例槽,
    // 本身不带几何。解析时已把这些引用解到真实几何上, 这两个字段记录来源,
    // 便于界面显示"几何继承自 X", 也用于确认不再出现空模型。
    bool    geometryInherited = false;
    QString inheritedFrom;   // 继承来源的模型名 (自有几何时为空)

    // Unique texture-table indices used by this model (textured parts only).
    QVector<int> textureIndices() const;
};

// Parsed representation of a Beachhead .3D model file.
struct Model3D {
    QString fileName;
    QVector<ModelObject> objects;          // the models (list entries)
    QMap<int, ModelTextureRef> textures;   // texture table, keyed by index

    bool parse(const QString &path);
};

// Locate a texture file inside the directory that holds the .3D file.
// 1) exact name recorded in the .3D (case-insensitive on Windows)
// 2) same stem with another texture extension
// 3) stem with trailing size groups peeled off (Brass256x256 -> Brass)
// Returns an absolute path, or an empty string when nothing matches.
QString resolveModelTexturePath(const QString &dir, const QString &fileName);
