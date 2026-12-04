// BeachLattice — Win32 native UI, no Qt, no ui-template.
#include "app.h"
#include "render3d.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <memory>

#pragma comment(lib, "comctl32.lib")

using namespace bl;

namespace {

constexpr int ID_LIST = 1001;
constexpr int ID_PREVIEW = 1002;
constexpr int ID_PROPS = 1003;
constexpr int ID_LOG = 1004;
constexpr int ID_STATUS = 1005;
constexpr int ID_MENU_OPEN = 2001;
constexpr int ID_MENU_SCAN = 2002;
constexpr int ID_MENU_EXPORT_PNG = 2003;
constexpr int ID_MENU_EXPORT_OBJ = 2004;
constexpr int ID_MENU_LANG = 2005;
constexpr int ID_MENU_WIRE = 2006;
constexpr int ID_MENU_ONLY = 2007;
constexpr int ID_MENU_RESET = 2008;
constexpr int ID_MENU_ABOUT = 2009;
constexpr int ID_MENU_ZOOM_IN = 2010;
constexpr int ID_MENU_ZOOM_OUT = 2011;
constexpr int ID_MENU_ZOOM_FIT = 2012;
constexpr int ID_MENU_ZOOM_ACTUAL = 2013;
constexpr int ID_TIMER = 3001;
constexpr int ID_PAGER_PREV = 4001;
constexpr int ID_PAGER_NEXT = 4002;
constexpr int ID_PAGER_LIST = 4003;
constexpr int ID_ANIM_TOGGLE = 4101;
constexpr int ID_ANIM_PREVFRAME = 4102;
constexpr int ID_ANIM_NEXTFRAME = 4103;
constexpr int ID_ANIM_FPSDOWN = 4104;
constexpr int ID_ANIM_FPSUP = 4105;
constexpr int ID_ANIM_LABEL = 4106;
constexpr int ID_TIMER_ANIM = 4201;
constexpr int PAGER_H = 30;   // 分页栏高度
constexpr int ANIM_H = 30;    // 动画播放条高度

struct WindowState {
    AppState app;
    HWND hwnd = nullptr, hList = nullptr, hPreview = nullptr, hProps = nullptr, hLog = nullptr, hStatus = nullptr;
    HWND hPagerPrev = nullptr, hPagerNext = nullptr, hPagerLabel = nullptr, hPagerCanvas = nullptr;
    HWND hAnimToggle = nullptr, hAnimPrev = nullptr, hAnimNext = nullptr;
    HWND hAnimFpsDown = nullptr, hAnimFpsUp = nullptr, hAnimLabel = nullptr;
    bool playing = false;
    double speed = 1.0;      // 网页版 state.speed（0.25/0.5/1/2）
    double clock = 0.0;      // 网页版 state.clock（秒）
    ULONGLONG lastTick = 0;  // 上一帧时间戳（ms）
    bool bottomAnchor = false; // 当前特效锚点：底边对齐 vs 居中
    std::string lastAnimPath;  // 检测文件切换以重置播放时钟
    HFONT hFont = nullptr;
    HBRUSH hListBg = nullptr, hPreviewBg = nullptr, hPropsBg = nullptr;
    std::unique_ptr<Render3D> renderer;
    bl::Image previewImage;
    bool dragging = false;
    POINT lastPt{0, 0};
    int previewW = 1, previewH = 1;
};

WindowState g;

std::wstring toWide(const std::string &s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(n > 0 ? n - 1 : 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
std::string toNarrow(const wchar_t *s) {
    if (!s) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

void setText(HWND h, const std::string &s) { SetWindowTextW(h, toWide(s).c_str()); }
std::wstring trW(const char *zh, const char *en) { return toWide(g.app.tr(zh, en)); }
void refreshPager();
static bl::Image currentImageSource();
static bool isAnimationFile();
static const FxAnimInfo *currentFx();
static void setPlaying(bool on);
static void refreshAnim();

void appendLog(const std::string &line) {
    if (!g.hLog) return;
    int len = GetWindowTextLengthW(g.hLog);
    SendMessageW(g.hLog, EM_SETSEL, len, len);
    std::wstring w = toWide(line) + L"\r\n";
    SendMessageW(g.hLog, EM_REPLACESEL, FALSE, (LPARAM)w.c_str());
}

void refreshList() {
    SendMessageW(g.hList, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g.app.items.size(); ++i) {
        const auto &it = g.app.items[i];
        std::string mark = it.status == ItemStatus::Ok ? "[+]" :
                           it.status == ItemStatus::MissingPalette ? "[?]" : "[!]";
        SendMessageW(g.hList, LB_ADDSTRING, 0, (LPARAM)toWide(mark + " " + it.name).c_str());
    }
    if (!g.app.items.empty()) SendMessageW(g.hList, LB_SETCURSEL, 0, 0);
}

void refreshProps() {
    std::string s;
    const auto &a = g.app;
    s += a.tr("文件：", "File: ") + baseName(a.currentPath) + "\r\n";
    if (a.isModel) {
        const PreviewPage *pg = a.currentPage();
        int objIdx = pg ? pg->dataIndex : -1;
        s += a.tr("类型：3D 模型", "Type: 3D model") + "\r\n";
        s += a.tr("对象数：", "Objects: ") + std::to_string(a.model.objects.size()) + "\r\n";
        s += a.tr("当前页：", "Page: ") + (pg ? pg->title : "-") + "\r\n";
        s += a.tr("选中：", "Selected: ");
        if (objIdx >= 0 && size_t(objIdx) < a.model.objects.size())
            s += a.model.objects[size_t(objIdx)].name;
        else s += a.tr("全部", "All");
        s += "\r\n";
        if (objIdx >= 0 && size_t(objIdx) < a.model.objects.size()) {
            const auto &o = a.model.objects[size_t(objIdx)];
            s += a.tr("部件：", "Parts: ") + std::to_string(o.parts.size()) +
                 "  " + a.tr("多边形：", "Polygons: ") + std::to_string(o.totalPolygons) +
                 "  " + a.tr("顶点：", "Vertices: ") + std::to_string(o.totalVertices) + "\r\n";
            if (o.hasBounds) {
                s += a.tr("包围盒：", "BBox: ") + "(" + std::to_string(o.minX) + "," + std::to_string(o.minY) + "," +
                     std::to_string(o.minZ) + ") - (" + std::to_string(o.maxX) + "," +
                     std::to_string(o.maxY) + "," + std::to_string(o.maxZ) + ")\r\n";
            }
            if (o.geometryInherited) s += a.tr("几何继承自：", "Geometry from: ") + o.inheritedFrom + "\r\n";
        }
        s += a.tr("相机：", "Camera: ") + std::to_string(int(a.azimuth)) + "° / " +
             std::to_string(int(a.elevation)) + "°  " + a.tr("距离=", "dist=") + std::to_string(a.distance) + "\r\n";
    } else {
        const auto &inf = a.tex.getInfo();
        s += a.tr("格式：", "Format: ") + TexParser::formatToString(inf.format) + "\r\n";
        s += a.tr("尺寸：", "Size: ") + std::to_string(inf.width) + " x " + std::to_string(inf.height) + "\r\n";
        s += a.tr("色深：", "Depth: ") + std::to_string(inf.colorDepth) + "  " +
             a.tr("头部：", "Header: ") + std::to_string(inf.headerSize) + "\r\n";
        s += a.tr("帧数：", "Frames: ") + std::to_string(inf.frameCount) +
             "  " + a.tr("Alpha：", "Alpha: ") + a.tr(inf.hasAlpha ? "是" : "否", inf.hasAlpha ? "Yes" : "No") + "\r\n";
        if (inf.palCount) s += a.tr("调色板：", "Palettes: ") + std::to_string(inf.palCount) + "\r\n";
        s += a.tr("缩放：", "Zoom: ") + std::to_string(int(a.zoom * 100)) + "%\r\n";
    }
    setText(g.hProps, s);
}

// 计算图像在预览区的绘制矩形（含缩放与平移），渲染和鼠标交互共用。
// fitScale 为"适应窗口"时的倍率。
struct ImagePlacement {
    int x = 0, y = 0, w = 1, h = 1;   // 绘制位置与大小
    double fitScale = 1.0;
    bool valid = false;
};
static ImagePlacement computePlacement(const bl::Image &src, int viewW, int viewH) {
    ImagePlacement pl;
    if (src.isNull() || viewW <= 0 || viewH <= 0) return pl;
    double aspect = double(src.w) / double(src.h);
    int availW = viewW - 24, availH = viewH - 24;
    if (availW <= 0 || availH <= 0) { availW = viewW; availH = viewH; }
    double fit = 1.0;
    if (double(availW) / double(availH) > aspect) fit = double(availH) / double(src.h);
    else fit = double(availW) / double(src.w);
    pl.fitScale = fit;
    double scale = fit;
    if (g.app.zoomMode == AppState::ZoomMode::Actual) scale = 1.0;
    else if (g.app.zoomMode == AppState::ZoomMode::Custom) scale = fit * g.app.zoom;
    pl.w = std::max(1, int(src.w * scale));
    pl.h = std::max(1, int(src.h * scale));
    if (g.app.zoomMode == AppState::ZoomMode::Fit) {
        pl.x = (viewW - pl.w) / 2;
        pl.y = (viewH - pl.h) / 2;
    } else {
        pl.x = (viewW - pl.w) / 2 + g.app.panX;
        pl.y = (viewH - pl.h) / 2 + g.app.panY;
    }
    // 特效底边锚点（fxpreview.html: anchor==='bottom' → dy = H*0.82 - dh）
    if (g.bottomAnchor && isAnimationFile() && g.app.zoomMode == AppState::ZoomMode::Fit)
        pl.y = int(viewH * 0.82 - pl.h);
    pl.valid = true;
    return pl;
}

void refreshStatus() {
    std::string s;
    if (g.app.isModel) {
        s = g.app.tr("贴图 ", "Textures ") +
            std::to_string(g.app.texturePtrs.size()) + "/" + std::to_string(g.app.model.textures.size()) +
            "    " + g.app.tr("左键旋转 · 滚轮调整距离", "Drag rotate · Wheel zoom distance");
    } else {
        s = g.app.tr("就绪", "Ready") + "    " + g.app.tr("文件 ", "Files ") +
            std::to_string(g.app.items.size());
        const PreviewPage *pg = g.app.currentPage();
        if (pg && pg->kind == PreviewKind::Image) {
            bl::Image src = currentImageSource();
            RECT rc; GetClientRect(g.hPreview, &rc);
            if (!src.isNull() && rc.right > 0) {
                ImagePlacement pl = computePlacement(src, int(rc.right), int(rc.bottom));
                double pct = pl.valid ? (double(pl.w) / double(src.w) * 100.0) : 0.0;
                char buf[32];
                snprintf(buf, sizeof(buf), "%.0f%%", pct);
                s += "    " + g.app.tr("缩放：", "Zoom: ") + buf;
                if (g.app.zoomMode == AppState::ZoomMode::Fit)
                    s += g.app.tr("（适应窗口）", " (fit)");
                else if (g.app.zoomMode == AppState::ZoomMode::Actual)
                    s += g.app.tr("（1:1）", " (1:1)");
            }
        }
    }
    setText(g.hStatus, s);
}

// 调色板色块预览：把 N 个颜色画成网格色块，附索引标注所需的边距。
static bl::Image renderPalettePage(const std::vector<uint32_t> &pal, int w, int h) {
    bl::Image img(w, h, 0xFF202020);
    if (pal.empty() || w <= 8 || h <= 8) return img;
    const int n = int(pal.size());
    const int cols = 16;
    const int rows = (n + cols - 1) / cols;
    int availW = w - 16, availH = h - 16;
    int cell = std::max(4, std::min(availW / cols, availH / std::max(1, rows)));
    cell = std::min(cell, 48); // 不让色块过大
    int gw = cols * cell, gh = rows * cell;
    int ox = (w - gw) / 2, oy = (h - gh) / 2;
    for (int i = 0; i < n; ++i) {
        int cx = ox + (i % cols) * cell, cy = oy + (i / cols) * cell;
        if (cx < 0 || cy < 0) continue;
        uint32_t c = pal[size_t(i)];
        for (int y = 0; y < cell && cy + y < h; ++y)
            for (int x = 0; x < cell && cx + x < w; ++x)
                img.at(cx + x, cy + y) = c;
        // 色块间画细线分隔（深灰）
        if (cell >= 8) {
            if (cx + cell - 1 < w)
                for (int y = 0; y < cell && cy + y < h; ++y) img.at(cx + cell - 1, cy + y) = 0xFF505050;
            if (cy + cell - 1 < h)
                for (int x = 0; x < cell && cx + x < w; ++x) img.at(cx + x, cy + cell - 1) = 0xFF505050;
        }
    }
    return img;
}

void renderPreview() {
    // 文件切换：停止播放、时钟归零、记录锚点（网页版 openModal 行为）
    if (g.app.currentPath != g.lastAnimPath) {
        g.lastAnimPath = g.app.currentPath;
        if (g.playing) setPlaying(false);
        g.clock = 0.0;
        const FxAnimInfo *fx = currentFx();
        g.bottomAnchor = fx ? fx->bottomAnchor : false;
    }
    RECT rc;
    GetClientRect(g.hPreview, &rc);
    int w = std::max(1, (int)rc.right), h = std::max(1, (int)rc.bottom);
    if (w != g.previewW || h != g.previewH) {
        g.previewW = w; g.previewH = h;
    }
    const PreviewPage *pg = g.app.currentPage();
    PreviewKind kind = pg ? pg->kind : (g.app.isModel ? PreviewKind::Model : PreviewKind::Image);
    int dataIdx = pg ? pg->dataIndex : 0;

    if (kind == PreviewKind::Model) {
        if (!g.renderer) g.renderer = std::make_unique<Render3D>(w, h);
        else g.renderer->resize(w, h);
        g.renderer->setCamera(g.app.azimuth, g.app.elevation, g.app.distance,
                              g.app.camX, g.app.camY, g.app.camZ, g.app.camRadius);
        g.renderer->setWireframe(g.app.wireframe);
        g.renderer->clear(0xFF101820);
        std::vector<ModelObject *> objs;
        if (dataIdx >= 0 && size_t(dataIdx) < g.app.model.objects.size()) {
            objs.push_back(&g.app.model.objects[size_t(dataIdx)]);
        } else {
            for (auto &o : g.app.model.objects) objs.push_back(&o);
        }
        g.renderer->draw(objs, g.app.texturePtrs);
        g.previewImage = g.renderer->framebuffer();
    } else if (kind == PreviewKind::Palette) {
        const std::vector<uint32_t> *pal = nullptr;
        std::vector<uint32_t> fallback;
        if (g.app.tex.getInfo().format == TextureFormat::PAL) {
            const auto &pals = g.app.tex.getPalPalettes();
            int idx = std::max(0, dataIdx);
            if (idx < int(pals.size())) pal = &pals[size_t(idx)];
        } else {
            fallback = g.app.tex.getClutPalette();
            pal = &fallback;
        }
        g.previewImage = renderPalettePage(pal ? *pal : fallback, w, h);
    } else {
        bl::Image src = currentImageSource();
        ImagePlacement pl = computePlacement(src, w, h);
        g.previewImage = bl::Image(w, h, 0xFF202020);
        if (pl.valid) {
            bl::Image scaled = src.scaledNearest(pl.w, pl.h);
            for (int y = 0; y < pl.h && pl.y + y >= 0 && pl.y + y < h; ++y)
                for (int x = 0; x < pl.w && pl.x + x >= 0 && pl.x + x < w; ++x)
                    g.previewImage.at(pl.x + x, pl.y + y) = scaled.at(x, y);
        }
    }
    InvalidateRect(g.hPreview, nullptr, FALSE);
    refreshPager();
    refreshAnim();
}

// 分页导航条刷新
void refreshPager() {
    if (!g.hPagerLabel) return;
    int n = g.app.pageCount();
    std::string label;
    if (n <= 0) {
        label = g.app.tr("无预览", "No preview");
    } else {
        const PreviewPage *pg = g.app.currentPage();
        label = std::to_string(g.app.page + 1) + " / " + std::to_string(n) +
                "  " + (pg ? pg->title : "");
    }
    setText(g.hPagerLabel, label);
    EnableWindow(g.hPagerPrev, g.app.page > 0);
    EnableWindow(g.hPagerNext, n > 0 && g.app.page < n - 1);
}

void gotoPage(int p) {
    int n = g.app.pageCount();
    if (n <= 0) return;
    p = std::max(0, std::min(n - 1, p));
    if (p == g.app.page) return;
    g.app.page = p;
    // 图像页同步动画帧号，供属性面板/导出使用
    const PreviewPage *pg = g.app.currentPage();
    if (pg && pg->kind == PreviewKind::Image) g.app.frame = pg->dataIndex;
    g.app.panX = g.app.panY = 0; // 换页重置平移
    renderPreview(); refreshProps();
}

// ---- 动画播放：严格参考网页版 exe/web3d/fxpreview.html ----
// 网页版模型：state.clock += dt*speed; frameOf(fx,t)=floor(t*fx.fps)%frames。
// 每个特效有独立 fps / 锚点（bottom/center），按文件名查表（fxpreview.html 的 FX 表）。
// Win32 版把"帧"映射为分页（每个动画帧一页），播放即自动 gotoPage。
static const FxAnimInfo *currentFx() {
    if (g.app.isModel || g.app.currentPath.empty()) return nullptr;
    return findFxAnim(g.app.currentPath);
}
static bool isAnimationFile() {
    const FxAnimInfo *fx = currentFx();
    return fx && fx->frames > 1 && fx->fps > 0;
}
static int animFrameCount() {
    const FxAnimInfo *fx = currentFx();
    return fx ? fx->frames : 0;
}
// frameOf(fx, t) = floor(t*fx.fps) % frames
static int frameOfClock(const FxAnimInfo *fx, double t) {
    if (!fx || fx->frames <= 1 || fx->fps <= 0) return 0;
    return int(std::floor(t * fx->fps)) % fx->frames;
}
static void refreshAnim() {
    if (!g.hAnimToggle) return;
    bool anim = isAnimationFile();
    ShowWindow(g.hAnimToggle, anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hAnimPrev, anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hAnimNext, anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hAnimFpsDown, anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hAnimFpsUp, anim ? SW_SHOW : SW_HIDE);
    ShowWindow(g.hAnimLabel, anim ? SW_SHOW : SW_HIDE);
    if (!anim) return;
    const FxAnimInfo *fx = currentFx();
    setText(g.hAnimToggle, g.app.tr(g.playing ? "暂停" : "播放",
                                    g.playing ? "Pause" : "Play"));
    char buf[80];
    snprintf(buf, sizeof(buf), "%s  %d@%gfps  %.2gx  帧 %d/%d",
             fx->label, fx->frames, fx->fps, g.speed, g.app.page + 1, fx->frames);
    setText(g.hAnimLabel, buf);
}
static void setPlaying(bool on) {
    g.playing = on;
    if (on) {
        g.lastTick = GetTickCount64();
        SetTimer(g.hwnd, ID_TIMER_ANIM, 30, nullptr);
    } else KillTimer(g.hwnd, ID_TIMER_ANIM);
    refreshAnim();
}
static void animStep(int delta) {
    int n = animFrameCount();
    if (n <= 0) return;
    setPlaying(false); // 网页版：手动切帧即停止自动播放
    int p = (g.app.page + delta) % n;
    if (p < 0) p += n;
    gotoPage(p);
    refreshAnim();
}

// 当前图像页的源图像（用于缩放计算）。
// 对 FX 特效：若解析器只产出 1 帧而 FX 表记录多帧，则从大图按帧高裁切。
static bl::Image currentImageSource() {
    const PreviewPage *pg = g.app.currentPage();
    if (!pg || pg->kind != PreviewKind::Image) return bl::Image();
    bl::Image src = g.app.tex.getFrame(pg->dataIndex);
    if (src.isNull()) src = g.app.tex.getFrame(0);
    if (src.isNull()) return src;

    const FxAnimInfo *fx = currentFx();
    if (fx && fx->frames > 1) {
        // 解析器帧数不足（如 BlackSmoke64x5400 只解析出 1 帧），按 FX 帧高切
        int parsedFrames = g.app.tex.getFrameCount();
        if (parsedFrames <= 1 && g.app.tex.getInfo().height >= fx->frames) {
            int frameH = g.app.tex.getInfo().height / fx->frames;
            if (frameH > 0 && pg->dataIndex >= 0 && pg->dataIndex < fx->frames) {
                int sy = pg->dataIndex * frameH;
                if (sy + frameH <= src.h) {
                    bl::Image cut(src.w, frameH);
                    for (int y = 0; y < frameH; ++y)
                        for (int x = 0; x < src.w; ++x)
                            cut.at(x, y) = src.at(x, sy + y);
                    return cut;
                }
            }
        }
    }
    return src;
}

// 切换缩放时保持视口中心（或指定锚点）在图上的位置不变
static void setZoom(double newZoom, int anchorX = -1, int anchorY = -1) {
    bl::Image src = currentImageSource();
    if (src.isNull()) return;
    RECT rc; GetClientRect(g.hPreview, &rc);
    int vw = std::max(1, (int)rc.right), vh = std::max(1, (int)rc.bottom);
    double fit = computePlacement(src, vw, vh).fitScale;
    newZoom = std::max(0.05, std::min(64.0, newZoom));
    if (g.app.zoomMode == AppState::ZoomMode::Fit && std::abs(newZoom - 1.0) < 1e-6) {
        g.app.panX = g.app.panY = 0;
        g.app.zoomMode = AppState::ZoomMode::Fit;
    } else {
        // 锚点在旧缩放下对应的图像坐标
        int ax = anchorX >= 0 ? anchorX : vw / 2;
        int ay = anchorY >= 0 ? anchorY : vh / 2;
        ImagePlacement old = computePlacement(src, vw, vh);
        double imgX = (ax - old.x) / double(old.w);
        double imgY = (ay - old.y) / double(old.h);
        g.app.zoomMode = AppState::ZoomMode::Custom;
        g.app.zoom = newZoom;
        // 先按新倍率算出居中位置，再反推 pan 使锚点回到原屏幕位置
        double nw = src.w * fit * newZoom, nh = src.h * fit * newZoom;
        g.app.panX = int(ax - ((vw - nw) / 2 + imgX * nw));
        g.app.panY = int(ay - ((vh - nh) / 2 + imgY * nh));
    }
    renderPreview(); refreshProps(); refreshStatus();
}

void zoomStep(double factor) {
    double cur = 1.0;
    if (g.app.zoomMode == AppState::ZoomMode::Custom) cur = g.app.zoom;
    else if (g.app.zoomMode == AppState::ZoomMode::Actual) {
        bl::Image src = currentImageSource();
        RECT rc; GetClientRect(g.hPreview, &rc);
        if (!src.isNull()) cur = 1.0 / std::max(1e-6, computePlacement(src, std::max(1,(int)rc.right), std::max(1,(int)rc.bottom)).fitScale);
    }
    setZoom(cur * factor);
}

void zoomFit() {
    g.app.zoomMode = AppState::ZoomMode::Fit;
    g.app.zoom = 1.0; g.app.panX = g.app.panY = 0;
    renderPreview(); refreshProps(); refreshStatus();
}

void zoomActual() {
    g.app.panX = g.app.panY = 0;
    g.app.zoomMode = AppState::ZoomMode::Actual;
    renderPreview(); refreshProps(); refreshStatus();
}

void paintPreview() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g.hPreview, &ps);
    if (!g.previewImage.isNull()) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = g.previewImage.w;
        bi.bmiHeader.biHeight = -g.previewImage.h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, g.previewW, g.previewH, 0, 0, g.previewImage.w, g.previewImage.h,
                      g.previewImage.pixels.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    }
    EndPaint(g.hPreview, &ps);
}

void selectIndex(int idx) {
    if (idx < 0 || size_t(idx) >= g.app.items.size()) return;
    g.app.currentIndex = idx;
    if (g.app.loadFile(g.app.items[size_t(idx)].path)) {
        renderPreview();
        refreshPager();
        refreshProps();
        refreshStatus();
    }
    InvalidateRect(g.hList, nullptr, TRUE);
}

void setMenuItem(HMENU m, UINT id, const char *zh, const char *en) {
    ModifyMenuW(m, id, MF_BYCOMMAND | MF_STRING, id, trW(zh, en).c_str());
}

void rebuildMenu() {
    HMENU m = GetMenu(g.hwnd);
    if (!m) return;
    // Top-level menus — use MF_POPUP with the existing submenu handle, otherwise
    // ModifyMenu would destroy the attached popup.
    ModifyMenuW(m, 0, MF_BYPOSITION | MF_POPUP | MF_STRING, (UINT_PTR)GetSubMenu(m, 0), trW("文件", "File").c_str());
    ModifyMenuW(m, 1, MF_BYPOSITION | MF_POPUP | MF_STRING, (UINT_PTR)GetSubMenu(m, 1), trW("视图", "View").c_str());
    ModifyMenuW(m, 2, MF_BYPOSITION | MF_POPUP | MF_STRING, (UINT_PTR)GetSubMenu(m, 2), trW("语言", "Language").c_str());
    // File menu
    setMenuItem(m, ID_MENU_OPEN,      "打开文件…",     "Open file...");
    setMenuItem(m, ID_MENU_SCAN,      "扫描文件夹…",   "Scan folder...");
    setMenuItem(m, ID_MENU_EXPORT_PNG,"导出 PNG…",     "Export PNG...");
    setMenuItem(m, ID_MENU_EXPORT_OBJ,"导出 OBJ…",     "Export OBJ...");
    setMenuItem(m, ID_MENU_ABOUT,     "关于…",         "About...");
    // View menu
    setMenuItem(m, ID_MENU_WIRE,  "线框模式", "Wireframe");
    setMenuItem(m, ID_MENU_ONLY,  "仅选中对象", "Selected only");
    setMenuItem(m, ID_MENU_ZOOM_IN,    "放大 +",        "Zoom in +");
    setMenuItem(m, ID_MENU_ZOOM_OUT,   "缩小 -",        "Zoom out -");
    setMenuItem(m, ID_MENU_ZOOM_FIT,   "适应窗口",      "Fit to window");
    setMenuItem(m, ID_MENU_ZOOM_ACTUAL,"实际大小 (1:1)", "Actual size (1:1)");
    setMenuItem(m, ID_MENU_RESET, "重置视图", "Reset view");
    CheckMenuItem(m, ID_MENU_ZOOM_FIT, MF_BYCOMMAND | (g.app.zoomMode == AppState::ZoomMode::Fit ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, ID_MENU_ZOOM_ACTUAL, MF_BYCOMMAND | (g.app.zoomMode == AppState::ZoomMode::Actual ? MF_CHECKED : MF_UNCHECKED));
    // Language menu — shows the current language
    setMenuItem(m, ID_MENU_LANG,
                g.app.lang == Lang::Chinese ? "当前：中文 (点击切换英文)" : "Current: English (click for Chinese)",
                g.app.lang == Lang::Chinese ? "当前：中文 (点击切换英文)" : "Current: English (click for Chinese)");
    CheckMenuItem(m, ID_MENU_WIRE, MF_BYCOMMAND | (g.app.wireframe ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, ID_MENU_ONLY, MF_BYCOMMAND | (g.app.onlySelected ? MF_CHECKED : MF_UNCHECKED));
    DrawMenuBar(g.hwnd);
    setText(g.hwnd, g.app.tr("BeachLattice — 资源查看器 (Win32 / 软件渲染)",
                             "BeachLattice — Resource Viewer (Win32 / software renderer)"));
}

void onCommand(WORD id) {
    switch (id) {
    case ID_PAGER_PREV: gotoPage(g.app.page - 1); refreshAnim(); return;
    case ID_PAGER_NEXT: gotoPage(g.app.page + 1); refreshAnim(); return;
    case ID_ANIM_TOGGLE: setPlaying(!g.playing); return;
    case ID_ANIM_PREVFRAME: animStep(-1); return;
    case ID_ANIM_NEXTFRAME: animStep(1); return;
    case ID_ANIM_FPSDOWN:   // 减速：0.25 / 0.5 / 1 / 2 / 4
        g.speed = std::max(0.25, g.speed / 2.0); refreshAnim(); return;
    case ID_ANIM_FPSUP:
        g.speed = std::min(4.0, g.speed * 2.0); refreshAnim(); return;
    case ID_MENU_OPEN: {
        wchar_t buf[1024]{};
        OPENFILENAMEW of{};
        of.lStructSize = sizeof(of);
        of.hwndOwner = g.hwnd;
        of.lpstrFile = buf;
        of.nMaxFile = 1024;
        // 按游戏资源类型检索：每类格式一个过滤项，双 NUL 结尾，wstring 保证生命周期。
        std::wstring filter;
        auto addFilter = [&filter](const std::wstring &label, const std::wstring &pattern) {
            filter += label; filter += L'\0';
            filter += pattern; filter += L'\0';
        };
        addFilter(trW("所有游戏资源", "All game resources"),
                  L"*.clut;*.rgb;*.rmap8;*.tmap8;*.tmap32;*.hmap;*.pal;*.spr;*.3d");
        addFilter(trW("CLUT 颜色表 (*.clut)", "CLUT color tables (*.clut)"), L"*.clut");
        addFilter(trW("PAL 调色板 (*.pal)", "PAL palettes (*.pal)"), L"*.pal");
        addFilter(trW("RGB 纹理 (*.rgb)", "RGB textures (*.rgb)"), L"*.rgb");
        addFilter(trW("RMAP8 纹理 (*.rmap8)", "RMAP8 textures (*.rmap8)"), L"*.rmap8");
        addFilter(trW("TMAP8 精灵 (*.tmap8)", "TMAP8 sprites (*.tmap8)"), L"*.tmap8");
        addFilter(trW("TMAP32 精灵 (*.tmap32)", "TMAP32 sprites (*.tmap32)"), L"*.tmap32");
        addFilter(trW("HMAP 高度图 (*.hmap)", "HMAP heightmaps (*.hmap)"), L"*.hmap");
        addFilter(trW("SPR 精灵包 (*.spr)", "SPR sprite packs (*.spr)"), L"*.spr");
        addFilter(trW("3D 模型 (*.3d)", "3D models (*.3d)"), L"*.3d");
        addFilter(trW("所有文件 (*.*)", "All files (*.*)"), L"*.*");
        filter += L'\0'; // 列表结束的第二个 NUL
        of.lpstrFilter = filter.c_str();
        of.nFilterIndex = 1;
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&of)) {
            std::string selected = toNarrow(buf);
            if (!isGameResourceFile(selected)) {
                MessageBoxW(g.hwnd,
                            trW("这不是 Beachhead 2000 的游戏资源文件。\n只支持：CLUT / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP / PAL / SPR / .3D，以及无扩展名的 3D 模型数据文件。",
                                "This is not a Beachhead 2000 game resource.\nSupported: CLUT / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP / PAL / SPR / .3D, plus extensionless 3D model data.").c_str(),
                            trW("无法加载", "Cannot load").c_str(), MB_ICONWARNING);
                break;
            }
            g.app.loadFile(selected);
            g.app.items.push_back({selected, baseName(selected), TextureFormat::Unknown,
                                   ItemStatus::Ok, "", ""});
            g.app.currentIndex = int(g.app.items.size()) - 1;
            refreshList(); renderPreview(); refreshProps(); refreshStatus();
        }
        break;
    }
    case ID_MENU_SCAN: {
        wchar_t path[MAX_PATH]{};
        BROWSEINFOW bi{};
        bi.hwndOwner = g.hwnd;
        std::wstring folderTitle = trW("选择资源文件夹", "Select resource folder");
        bi.lpszTitle = folderTitle.c_str();
        LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
        if (pidl && SHGetPathFromIDListW(pidl, path)) {
            g.app.scanDirectory(toNarrow(path));
            refreshList(); refreshStatus();
        }
        if (pidl) CoTaskMemFree(pidl);
        break;
    }
    case ID_MENU_EXPORT_PNG: {
        if (g.previewImage.isNull()) break;
        wchar_t buf[1024]{};
        OPENFILENAMEW of{};
        of.lStructSize = sizeof(of);
        of.hwndOwner = g.hwnd;
        of.lpstrFile = buf; of.nMaxFile = 1024;
        std::wstring pngFilter = L"PNG\0*.png\0";
        of.lpstrFilter = pngFilter.c_str();
        of.lpstrDefExt = L"png";
        of.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&of)) g.app.exportPng(toNarrow(buf), g.previewImage);
        break;
    }
    case ID_MENU_EXPORT_OBJ: {
        if (!g.app.isModel) break;
        wchar_t path[MAX_PATH]{};
        BROWSEINFOW bi{}; bi.hwndOwner = g.hwnd;
        std::wstring outTitle = trW("选择导出目录", "Select output folder");
        bi.lpszTitle = outTitle.c_str();
        LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
        if (pidl && SHGetPathFromIDListW(pidl, path)) {
            g.app.exportObj(toNarrow(path));
            refreshStatus();
        }
        if (pidl) CoTaskMemFree(pidl);
        break;
    }
    case ID_MENU_LANG:
        g.app.lang = g.app.lang == Lang::Chinese ? Lang::English : Lang::Chinese;
        rebuildMenu(); refreshProps(); refreshStatus();
        break;
    case ID_MENU_WIRE:
        g.app.wireframe = !g.app.wireframe; rebuildMenu(); renderPreview(); break;
    case ID_MENU_ONLY:
        g.app.onlySelected = !g.app.onlySelected; rebuildMenu(); renderPreview(); break;
    case ID_MENU_ZOOM_IN:    zoomStep(1.25); rebuildMenu(); break;
    case ID_MENU_ZOOM_OUT:   zoomStep(1.0 / 1.25); rebuildMenu(); break;
    case ID_MENU_ZOOM_FIT:   zoomFit(); rebuildMenu(); break;
    case ID_MENU_ZOOM_ACTUAL:zoomActual(); rebuildMenu(); break;
    case ID_MENU_RESET:
        g.app.azimuth = 35; g.app.elevation = 20;
        g.app.distance = g.app.camRadius * 2.6;
        zoomFit(); refreshProps(); break;
    case ID_MENU_ABOUT:
        MessageBoxW(g.hwnd,
                    trW("BeachLattice Win32\n\n彻底移除 Qt / OpenGL / SDL2，使用原生 Win32 GDI +\nortiz 软件光栅化渲染器。\n\n支持 CLUT / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP / PAL / SPR / .3D\n旧版 Qt 源码保存在 _legacy_qt/ 目录。",
                        "BeachLattice Win32\n\nQt / OpenGL / SDL2 free. Native Win32 GDI +\nthe ortiz software rasterizer.\n\nSupports CLUT / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP / PAL / SPR / .3D\nLegacy Qt sources are in _legacy_qt/.").c_str(),
                    trW("关于 BeachLattice", "About BeachLattice").c_str(), MB_OK);
        break;
    }
}

static bool isImagePage() {
    const PreviewPage *pg = g.app.currentPage();
    return pg && pg->kind == PreviewKind::Image;
}

LRESULT CALLBACK previewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: paintPreview(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        g.dragging = true; g.lastPt = {LOWORD(lp), HIWORD(lp)};
        SetCapture(h); return 0;
    case WM_MOUSEMOVE:
        if (g.dragging) {
            int x = LOWORD(lp), y = HIWORD(lp);
            int dx = x - g.lastPt.x, dy = y - g.lastPt.y;
            if (isImagePage()) {
                // 图片页：拖动平移（fit 模式下先切到 custom）
                if (g.app.zoomMode == AppState::ZoomMode::Fit) {
                    g.app.zoomMode = AppState::ZoomMode::Custom;
                    g.app.zoom = 1.0;
                }
                g.app.panX += dx; g.app.panY += dy;
                renderPreview();
            } else {
                // 3D 页：旋转
                g.app.azimuth += float(dx) * 0.6f;
                g.app.elevation = std::max(-89.0f, std::min(89.0f, g.app.elevation + float(dy) * 0.6f));
                renderPreview(); refreshProps();
            }
            g.lastPt = {x, y};
        }
        return 0;
    case WM_LBUTTONUP:
        g.dragging = false; ReleaseCapture(); return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (isImagePage()) {
            // 图片页：滚轮缩放。Ctrl 强制缩放，无 Ctrl 在图片页也缩放（3D 页才调距离）
            POINT pt = {LOWORD(lp), HIWORD(lp)};
            ScreenToClient(h, &pt);
            double factor = delta > 0 ? 1.15 : 1.0 / 1.15;
            double cur = 1.0;
            if (g.app.zoomMode == AppState::ZoomMode::Custom) cur = g.app.zoom;
            else if (g.app.zoomMode == AppState::ZoomMode::Actual) {
                bl::Image src = currentImageSource();
                RECT rc; GetClientRect(h, &rc);
                if (!src.isNull()) cur = 1.0 / std::max(1e-6, computePlacement(src, std::max(1,(int)rc.right), std::max(1,(int)rc.bottom)).fitScale);
            }
            setZoom(cur * factor, pt.x, pt.y);
        } else {
            // 3D 页：滚轮调整相机距离
            g.app.distance = std::max(0.1, g.app.distance * (delta > 0 ? 0.9 : 1.1));
            renderPreview(); refreshProps();
        }
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g.hwnd = h;
        INITCOMMONCONTROLSEX ic{}; ic.dwSize = sizeof(ic); ic.dwICC = ICC_LISTVIEW_CLASSES;
        InitCommonControlsEx(&ic);
        g.hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        g.hListBg = CreateSolidBrush(RGB(255, 255, 255));
        g.hPreviewBg = CreateSolidBrush(RGB(32, 32, 32));
        g.hPropsBg = CreateSolidBrush(RGB(240, 240, 240));

        HMENU menu = CreateMenu();
        HMENU f = CreatePopupMenu();
        AppendMenuW(f, MF_STRING, ID_MENU_OPEN, L"placeholder");
        AppendMenuW(f, MF_STRING, ID_MENU_SCAN, L"placeholder");
        AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(f, MF_STRING, ID_MENU_EXPORT_PNG, L"placeholder");
        AppendMenuW(f, MF_STRING, ID_MENU_EXPORT_OBJ, L"placeholder");
        AppendMenuW(f, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(f, MF_STRING, ID_MENU_ABOUT, L"placeholder");
        HMENU v = CreatePopupMenu();
        AppendMenuW(v, MF_STRING, ID_MENU_WIRE, L"placeholder");
        AppendMenuW(v, MF_STRING, ID_MENU_ONLY, L"placeholder");
        AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(v, MF_STRING, ID_MENU_ZOOM_IN, L"placeholder");
        AppendMenuW(v, MF_STRING, ID_MENU_ZOOM_OUT, L"placeholder");
        AppendMenuW(v, MF_STRING, ID_MENU_ZOOM_FIT, L"placeholder");
        AppendMenuW(v, MF_STRING, ID_MENU_ZOOM_ACTUAL, L"placeholder");
        AppendMenuW(v, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(v, MF_STRING, ID_MENU_RESET, L"placeholder");
        HMENU l = CreatePopupMenu();
        AppendMenuW(l, MF_STRING, ID_MENU_LANG, L"placeholder");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)f, L"placeholder");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)v, L"placeholder");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)l, L"placeholder");
        SetMenu(h, menu);
        rebuildMenu(); // apply real localized text right after creation

        g.hList = CreateWindowExW(0, L"LISTBOX", nullptr, WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_STANDARD | LBS_NOTIFY,
                                  0, 0, 260, 400, h, (HMENU)(INT_PTR)ID_LIST, nullptr, nullptr);
        g.hProps = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                   0, 0, 280, 400, h, (HMENU)(INT_PTR)ID_PROPS, nullptr, nullptr);
        g.hLog = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
                                 0, 0, 800, 120, h, (HMENU)(INT_PTR)ID_LOG, nullptr, nullptr);
        g.hStatus = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                    0, 0, 800, 24, h, (HMENU)(INT_PTR)ID_STATUS, nullptr, nullptr);

        WNDCLASSEXW pc{};
        pc.cbSize = sizeof(pc);
        pc.lpfnWndProc = previewProc;
        pc.hInstance = GetModuleHandle(nullptr);
        pc.lpszClassName = L"BeachLatticePreview";
        pc.hbrBackground = g.hPreviewBg;
        RegisterClassExW(&pc);
        g.hPreview = CreateWindowExW(WS_EX_CLIENTEDGE, L"BeachLatticePreview", nullptr,
                                     WS_CHILD | WS_VISIBLE, 0, 0, 600, 400, h,
                                     (HMENU)(INT_PTR)ID_PREVIEW, nullptr, nullptr);

        // 分页导航条：位于预览区上方
        g.hPagerPrev = CreateWindowExW(0, L"BUTTON", L"<", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                       0, 0, 34, PAGER_H - 4, h, (HMENU)(INT_PTR)ID_PAGER_PREV, nullptr, nullptr);
        g.hPagerNext = CreateWindowExW(0, L"BUTTON", L">", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                       0, 0, 34, PAGER_H - 4, h, (HMENU)(INT_PTR)ID_PAGER_NEXT, nullptr, nullptr);
        g.hPagerLabel = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE,
                                        0, 0, 200, PAGER_H - 4, h, (HMENU)(INT_PTR)ID_PAGER_LIST, nullptr, nullptr);

        // 动画播放控制条（仅动画文件显示）
        g.hAnimToggle = CreateWindowExW(0, L"BUTTON", L"play", WS_CHILD | BS_PUSHBUTTON,
                                        0, 0, 74, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_TOGGLE, nullptr, nullptr);
        g.hAnimPrev = CreateWindowExW(0, L"BUTTON", L"|<", WS_CHILD | BS_PUSHBUTTON,
                                      0, 0, 32, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_PREVFRAME, nullptr, nullptr);
        g.hAnimNext = CreateWindowExW(0, L"BUTTON", L">|", WS_CHILD | BS_PUSHBUTTON,
                                      0, 0, 32, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_NEXTFRAME, nullptr, nullptr);
        g.hAnimFpsDown = CreateWindowExW(0, L"BUTTON", L"-", WS_CHILD | BS_PUSHBUTTON,
                                         0, 0, 28, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_FPSDOWN, nullptr, nullptr);
        g.hAnimFpsUp = CreateWindowExW(0, L"BUTTON", L"+", WS_CHILD | BS_PUSHBUTTON,
                                       0, 0, 28, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_FPSUP, nullptr, nullptr);
        g.hAnimLabel = CreateWindowExW(0, L"STATIC", nullptr, WS_CHILD | SS_CENTER | SS_CENTERIMAGE,
                                       0, 0, 160, ANIM_H - 4, h, (HMENU)(INT_PTR)ID_ANIM_LABEL, nullptr, nullptr);

        for (HWND w : {g.hList, g.hProps, g.hLog, g.hStatus, g.hPreview,
                       g.hPagerPrev, g.hPagerNext, g.hPagerLabel,
                       g.hAnimToggle, g.hAnimPrev, g.hAnimNext,
                       g.hAnimFpsDown, g.hAnimFpsUp, g.hAnimLabel}) SendMessageW(w, WM_SETFONT, (WPARAM)g.hFont, TRUE);
        DragAcceptFiles(h, TRUE);
        g.app.onLog = [](const std::string &line) { appendLog(line); };
        g.app.log(g.app.tr("BeachLattice Win32 — 就绪", "BeachLattice Win32 — ready"));
        g.app.log(g.app.tr("界面语言：中文（菜单“语言”可切换英文）",
                           "UI language: English (use Language menu for Chinese)"));
        refreshProps(); refreshStatus();
        return 0;
    }
    case WM_SIZE: {
        int W = LOWORD(lp), H = HIWORD(lp);
        int listW = 260, propsW = 280, logH = 120, statusH = 24;
        int viewX = listW + 10, viewW = W - listW - propsW - 22;
        int viewY = 4 + PAGER_H, viewH = H - logH - statusH - 12 - PAGER_H - ANIM_H;
        MoveWindow(g.hList, 4, 4, listW, H - logH - statusH - 12, TRUE);
        MoveWindow(g.hPagerPrev, viewX, 4, 34, PAGER_H - 4, TRUE);
        MoveWindow(g.hPagerNext, viewX + viewW - 34, 4, 34, PAGER_H - 4, TRUE);
        MoveWindow(g.hPagerLabel, viewX + 40, 4, viewW - 80, PAGER_H - 4, TRUE);
        MoveWindow(g.hPreview, viewX, viewY, viewW, viewH, TRUE);
        // 动画条：预览区正下方
        int ay = viewY + viewH + 2;
        MoveWindow(g.hAnimToggle, viewX, ay, 74, ANIM_H - 4, TRUE);
        MoveWindow(g.hAnimPrev, viewX + 80, ay, 32, ANIM_H - 4, TRUE);
        MoveWindow(g.hAnimNext, viewX + 116, ay, 32, ANIM_H - 4, TRUE);
        MoveWindow(g.hAnimFpsDown, viewX + 154, ay, 28, ANIM_H - 4, TRUE);
        MoveWindow(g.hAnimFpsUp, viewX + 186, ay, 28, ANIM_H - 4, TRUE);
        MoveWindow(g.hAnimLabel, viewX + 220, ay, viewW - 224, ANIM_H - 4, TRUE);
        MoveWindow(g.hProps, W - propsW - 4, 4, propsW, H - logH - statusH - 12, TRUE);
        MoveWindow(g.hLog, 4, H - logH - statusH - 4, W - 8, logH, TRUE);
        MoveWindow(g.hStatus, 0, H - statusH, W, statusH, TRUE);
        renderPreview();
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(wp) == LBN_SELCHANGE && LOWORD(wp) == ID_LIST) {
            int idx = int(SendMessageW(g.hList, LB_GETCURSEL, 0, 0));
            selectIndex(idx);
        } else onCommand(LOWORD(wp));
        return 0;
    case WM_TIMER:
        if (wp == ID_TIMER_ANIM && g.playing && isAnimationFile()) {
            // 网页版 loop：dt=min(0.1,(now-last)/1000); clock += dt*speed;
            //              frame = frameOf(fx, clock) = floor(clock*fps)%frames
            ULONGLONG now = GetTickCount64();
            double dt = std::min(0.1, double(now - g.lastTick) / 1000.0);
            g.lastTick = now;
            g.clock += dt * g.speed;
            const FxAnimInfo *fx = currentFx();
            int f = frameOfClock(fx, g.clock);
            if (f != g.app.page) { gotoPage(f); refreshAnim(); }
        }
        return 0;
    case WM_KEYDOWN:
        // 键盘翻页：左右方向键 / PageUp / PageDown / Home / End
        if (wp == VK_LEFT || wp == VK_PRIOR) { gotoPage(g.app.page - 1); refreshAnim(); return 0; }
        if (wp == VK_RIGHT || wp == VK_NEXT) { gotoPage(g.app.page + 1); refreshAnim(); return 0; }
        if (wp == VK_HOME) { gotoPage(0); refreshAnim(); return 0; }
        if (wp == VK_END)  { gotoPage(g.app.pageCount() - 1); refreshAnim(); return 0; }
        // 空格：播放/暂停
        if (wp == VK_SPACE && isAnimationFile()) { setPlaying(!g.playing); return 0; }
        return 0;
    case WM_DROPFILES: {
        HDROP hd = (HDROP)wp;
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
        if (n > 0) {
            wchar_t buf[1024]{};
            DragQueryFileW(hd, 0, buf, 1024);
            std::string p = toNarrow(buf);
            DWORD attr = GetFileAttributesW(buf);
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                g.app.scanDirectory(p); refreshList(); refreshStatus();
            } else if (isGameResourceFile(p)) {
                g.app.loadFile(p);
                g.app.items.push_back({p, baseName(p), TextureFormat::Unknown, ItemStatus::Ok, "", ""});
                g.app.currentIndex = int(g.app.items.size()) - 1;
                refreshList(); renderPreview(); refreshProps(); refreshStatus();
            } else {
                g.app.log(g.app.tr("已忽略非游戏资源文件：", "Ignored non-game file: ") + baseName(p));
                refreshStatus();
            }
        }
        DragFinish(hd);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g.hProps) { SetBkColor((HDC)wp, RGB(240,240,240)); return (LRESULT)g.hPropsBg; }
        return (LRESULT)GetStockObject(WHITE_BRUSH);
    case WM_DESTROY:
        KillTimer(h, ID_TIMER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int cmdShow) {
    INITCOMMONCONTROLSEX ic{}; ic.dwSize = sizeof(ic); ic.dwICC = ICC_WIN95_CLASSES;
    InitCommonControlsEx(&ic);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"BeachLatticeMain";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(COLOR_BTNFACE + 1);
    RegisterClassExW(&wc);
    HWND h = CreateWindowExW(0, L"BeachLatticeMain", L"BeachLattice",
                             WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820,
                             nullptr, nullptr, hInst, nullptr);
    ShowWindow(h, cmdShow);
    UpdateWindow(h);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
