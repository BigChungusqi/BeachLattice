#pragma once
// Application state: file scanning, resource loading, export. No Qt.
#include "bl_types.h"
#include "texparser.h"
#include "modelparser.h"
#include <string>
#include <vector>
#include <memory>

namespace bl {

enum class ItemStatus { Ok, MissingPalette, Failed };

struct ResourceItem {
    std::string path;
    std::string name;
    TextureFormat format = TextureFormat::Unknown;
    ItemStatus status = ItemStatus::Ok;
    std::string statusText;
    std::string infoText;
};

enum class Lang { Chinese, English };

// 预览页：不同文件类型呈现不同界面，文件内的多个子项各占一页。
enum class PreviewKind { Image, Palette, Model };
struct PreviewPage {
    PreviewKind kind = PreviewKind::Image;
    std::string title;   // 页标题，如 "帧 2/8"、"调色板 1"、"对象: Barge1"
    int dataIndex = 0;   // 帧号 / 调色板号 / 对象号（-1 = 全部对象）
};

struct AppState {
    Lang lang = Lang::Chinese;
    std::vector<ResourceItem> items;
    int currentIndex = -1;

    TexParser tex;
    Model3D model;
    bool isModel = false;
    std::string currentPath;
    std::vector<std::unique_ptr<bl::Image>> modelTextures; // indexed by slot
    std::map<int, bl::Image *> texturePtrs;

    // 3D camera
    float azimuth = 35.0f, elevation = 20.0f;
    double distance = 1.0;
    float camX = 0, camY = 0, camZ = 0, camRadius = 1;
    bool onlySelected = false, wireframe = false;

    // SPR animation
    int frame = 0, frameCount = 1;
    double zoom = 1.0;
    // 图片缩放浏览：fit=适应窗口, actual=100% 实际像素, custom=自由倍率
    enum class ZoomMode { Fit, Actual, Custom };
    ZoomMode zoomMode = ZoomMode::Fit;
    int panX = 0, panY = 0;   // 平移偏移（像素，屏幕坐标）

    // --- 分页预览：载入文件后按类型生成页列表 ---
    std::vector<PreviewPage> pages;
    int page = 0;                       // 当前页下标
    void buildPages();                  // loadFile 成功后调用
    const PreviewPage *currentPage() const {
        return (page >= 0 && size_t(page) < pages.size()) ? &pages[size_t(page)] : nullptr;
    }
    int pageCount() const { return int(pages.size()); }

    std::vector<std::string> logs;
    void (*onLog)(const std::string &) = nullptr;

    void log(const std::string &line);
    bool scanDirectory(const std::string &dir, const std::string &filter = "");
    bool loadFile(const std::string &path);
    bool exportPng(const std::string &path, const bl::Image &img);
    bool exportObj(const std::string &dirPath);

    std::string tr(const char *zh, const char *en) const { return lang == Lang::Chinese ? zh : en; }
};

// 特效动画参数（来自网页版 exe/web3d/fxpreview.html 的 FX 表）。
// 每个特效有独立 fps 与锚点对齐方式，播放时按文件查表。
struct FxAnimInfo {
    const char *file;   // 资源文件名（大小写不敏感匹配）
    int frames;         // 帧数
    double fps;         // 每秒帧数
    bool bottomAnchor;  // true=底边对齐（水花/土花/爆炸），false=居中
    const char *label;  // 中文名
};
// 按文件名查找特效动画参数；非特效返回 nullptr。
const FxAnimInfo *findFxAnim(const std::string &fileName);

// 只接受属于 Beachhead 2000 的游戏资源文件：9 种已知扩展名 +
// 无扩展名的游戏 3D 模型文本（如 ShapeData2）。wav/exe/dll/ini/日志等一律拒绝。
bool isGameResourceFile(const std::string &path);
bool looksLikeModelFile(const std::string &path);   // 无扩展名的 .3D 文本（如 ShapeData2）
std::vector<std::string> listTextureFiles(const std::string &dir);

} // namespace bl
