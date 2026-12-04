#pragma once

// Pure C++17 port of the Beachhead .3D model parser (no Qt / SDL).
// Type mapping: QString->std::string, QVector<T>->std::vector<T>, QMap<int,T>->std::map<int,T>.

#include <string>
#include <vector>
#include <map>

// A texture referenced by the model's texture table (from TextureMap / TextureMapRGB /
// ReflectanceMap lines). The actual pixel data lives in an external file next to the .3D.
struct ModelTextureRef {
    int         index = -1;   // texture-table slot used by geometry "Texture N" lines
    std::string fileName;     // e.g. SkyTop1024x1024.tmap8 / Barge256x256.RGB
    std::string format;       // "tmap8" | "rgb" | "rmap8" | "tmap32" | "hmap"
    int         bpp = 0;
    int         width = 0;
    int         height = 0;
    std::string clutFile;     // palette file, e.g. SkyCylinder.clut (empty for .RGB)
    std::string clutMode;     // "", "GenAlpha", "Expand", ... (Clut* directive prefix)
    std::string reflectanceFile; // ReflectanceMap living in the SAME slot (may be empty)
    bool        animated = false;
    int         animFrames = 0;
};

// A single vertex: position (xyz) + texture coords (uv, in texture pixels).
struct Vertex {
    float x = 0, y = 0, z = 0;
    float u = 0, v = 0;
};

// Translate / Rotate / Scale instance directives.
// The original parser skipped these, which misplaces instances.  We now record
// them (values preserved verbatim).  Units: translation/scale in file units,
// rotation in degrees.  Scale defaults to 1 so an unset transform is identity.
struct ModelTransform {
    float tx = 0, ty = 0, tz = 0;
    float rx = 0, ry = 0, rz = 0;
    float sx = 1, sy = 1, sz = 1;
    bool  hasTranslate = false;
    bool  hasRotate = false;
    bool  hasScale = false;
    bool  isIdentity() const { return !hasTranslate && !hasRotate && !hasScale; }
};

// A single polygon group inside a model object.
struct ModelPart {
    std::string name;             // sub-part comment after "//" (may be empty)
    std::string polyType;         // Textured8PP, Textured8, BoundingVol, ...
    int         textureIndex = -1; // -1 if this part is not textured
    int         polygonCount = 0;
    int         vertexCount = 0;
    std::vector<std::vector<Vertex>> polygons; // each polygon = its vertex list
    ModelTransform transform;     // transform active when this part was declared
};

// One named model ("/*** Name ***/" block) = a collection of polygon groups.
struct ModelObject {
    std::string name;             // from /*** ... */
    int         objectId = -1;    // from ObjectN
    std::vector<ModelPart> parts;
    int         totalPolygons = 0;
    int         totalVertices = 0;
    bool        hasBounds = false;
    float       minX = 0, minY = 0, minZ = 0;
    float       maxX = 0, maxY = 0, maxZ = 0;

    // v1.0.4: Beachhead.3D 里大量对象只是 "Instance N" / "Copy N" 形式的实例槽,
    // 本身不带几何。解析时已把这些引用解到真实几何上, 这两个字段记录来源,
    // 便于界面显示"几何继承自 X", 也用于确认不再出现空模型。
    bool        geometryInherited = false;
    std::string inheritedFrom;    // 继承来源的模型名 (自有几何时为空)

    // Transform directives (Translate/Rotate/Scale) seen for this object.
    // Kept so instance placement is not silently lost; consumers may apply it.
    ModelTransform transform;

    // Unique texture-table indices used by this model (textured parts only).
    std::vector<int> textureIndices() const;
};

// Parsed representation of a Beachhead .3D model file.
struct Model3D {
    std::string fileName;
    std::vector<ModelObject> objects;          // the models (list entries)
    std::map<int, ModelTextureRef> textures;   // texture table, keyed by index

    bool parse(const std::string &path);
};

// Locate a texture file inside the directory that holds the .3D file.
// 1) exact name recorded in the .3D (case-insensitive on Windows)
// 2) same stem with another texture extension
// 3) stem with trailing size groups peeled off (Brass256x256 -> Brass)
// Returns an absolute path, or an empty string when nothing matches.
std::string resolveModelTexturePath(const std::string &dir, const std::string &fileName);
