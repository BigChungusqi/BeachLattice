#include "mainwindow.h"
#include "worldview.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QImageWriter>
#include <QDir>
#include <QWheelEvent>
#include <QSplitter>
#include <QGroupBox>
#include <QAction>
#include <QMenuBar>
#include <QPushButton>
#include <QStyle>
#include <QApplication>
#include <QPainter>
#include <QScreen>
#include <QRegularExpression>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTextStream>
#include <QSet>
#include <QVector3D>
#include <QTime>
#include <QScrollBar>
#include <QLocale>
#include <QFontMetrics>
#include <QFontDatabase>
#include <QFontInfo>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QFrame>
#include <QWindow>
#include <QShowEvent>
#include <QResizeEvent>
#include <cmath>

namespace {

// ============================================================
// Wavefront OBJ / MTL 导出 (模型导出功能, v1.0.4)
//   把解析后的 Model3D 几何写出为 .obj + .mtl;
//   引用的贴图从 .3D 所在目录解析并解码为 .png 一并导出。
// ============================================================

// 逐对象把几何写入 OBJ 流。返回该对象写入的顶点/法线基线偏移。
struct ObjCounters { int v = 0; int vt = 0; int vn = 0; };

// 计算多边形法线 (Newell 法, 对 n 边形稳健)。退化时返回 (0,1,0)。
QVector3D polygonNormal(const QVector<Vertex> &poly)
{
    QVector3D n(0, 0, 0);
    const int n3 = poly.size();
    if (n3 < 3) return QVector3D(0, 1, 0);
    for (int i = 0; i < n3; ++i) {
        const Vertex &a = poly[i];
        const Vertex &b = poly[(i + 1) % n3];
        n += QVector3D(
            (a.y - b.y) * (a.z + b.z),
            (a.z - b.z) * (a.x + b.x),
            (a.x - b.x) * (a.y + b.y));
    }
    const float len = n.length();
    return (len > 1e-9f) ? (n / len) : QVector3D(0, 1, 0);
}

// 把 OBJ 顶点/纹理坐标/法线洗数据写入流 (每个面独立顶点, 便于逐面法线)。
void writePartGeometry(QTextStream &out, const ModelPart &part, ObjCounters &c)
{
    // 贴图坐标以像素为单位 -> 归一化。取该部件内 uv 的最大值作为尺寸基准。
    float uMax = 1.0f, vMax = 1.0f;
    for (const QVector<Vertex> &poly : part.polygons) {
        for (const Vertex &vt : poly) {
            if (vt.u > uMax) uMax = vt.u;
            if (vt.v > vMax) vMax = vt.v;
        }
    }

    for (const QVector<Vertex> &poly : part.polygons) {
        const int base = c.v;
        for (const Vertex &vt : poly) {
            out << "v " << QString::number(vt.x, 'f', 4) << " "
                << QString::number(vt.y, 'f', 4) << " "
                << QString::number(vt.z, 'f', 4) << "\n";
            // OBJ 的 V 轴向下, 与纹理像素坐标一致, 故直接归一化。
            if (part.textureIndex >= 0) {
                out << "vt " << QString::number(vt.u / (uMax > 0 ? uMax : 1.0f), 'f', 6) << " "
                    << QString::number(1.0f - vt.v / (vMax > 0 ? vMax : 1.0f), 'f', 6) << "\n";
            }
            ++c.v;
        }
        const QVector3D nrm = polygonNormal(poly);
        out << "vn " << QString::number(nrm.x(), 'f', 4) << " "
            << QString::number(nrm.y(), 'f', 4) << " "
            << QString::number(nrm.z(), 'f', 4) << "\n";
        const int nIdx = ++c.vn;

        out << "f";
        const int cnt = poly.size();
        for (int i = 0; i < cnt; ++i) {
            const int vi = base + i + 1;           // OBJ 索引从 1 开始
            out << " " << vi;
            if (part.textureIndex >= 0) out << "/" << vi;
            out << "/" << nIdx;
        }
        out << "\n";
    }
}

// 生成安全的文件名片段 (替换非法字符)。
QString sanitizeFileName(const QString &name, const QString &fallback)
{
    QString s = name.trimmed();
    if (s.isEmpty()) s = fallback;
    s.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    return s;
}

} // namespace

// ============================================================
// 经典 Win9x 主题常量 (与 applyClassicTheme 中的样式表保持同一套值)
// ============================================================
namespace classic {
constexpr const char *kFace    = "#c0c0c0";   // ButtonFace
constexpr const char *kHi      = "#ffffff";   // 3D 高光
constexpr const char *kLo      = "#dfdfdf";   // 次级高光
constexpr const char *kSh      = "#808080";   // 3D 投影
constexpr const char *kSh2     = "#404040";   // 最深投影
constexpr const char *kNavy    = "#000080";   // Hilight
constexpr const char *kNavy2   = "#1084d0";   // 标题渐变末端
constexpr const char *kInk     = "#000000";
constexpr const char *kTerm    = "#3ad98c";
constexpr const char *kDeep    = "#0a1119";   // 视口 / 终端底

// 界面字体: 优先取系统中真实存在的宋体家族 (英文名或本地化名)
QFont uiFont(int pt = 9)
{
    static QString family;
    if (family.isEmpty()) {
        const QStringList all = QFontDatabase::families();
        const QStringList prefer = {
            QStringLiteral("SimSun"),
            QString::fromUtf8("\xe5\xae\x8b\xe4\xbd\x93"),   // 宋体
            QStringLiteral("NSimSun"),
            QStringLiteral("SimSun-ExtB"),
        };
        for (const QString &p : prefer) {
            for (const QString &f : all) {
                if (f.compare(p, Qt::CaseInsensitive) == 0) { family = f; break; }
            }
            if (!family.isEmpty()) break;
        }
        if (family.isEmpty()) {
            for (const QString &f : all) {
                if (f.contains(QLatin1String("Sun"), Qt::CaseInsensitive)
                    || f.contains(QString::fromUtf8("\xe5\xae\x8b"))) { family = f; break; }
            }
        }
        if (family.isEmpty()) family = QStringLiteral("SimSun");
    }
    return QFont(family, pt);
}
} // namespace classic

// ============================================================
// ZoomScrollArea implementation
// ============================================================

ZoomScrollArea::ZoomScrollArea(QWidget *parent)
    : QScrollArea(parent)
    , m_zoomLevel(1.0)
    , m_imageLabel(nullptr)
{
    setWidgetResizable(false);
    setAlignment(Qt::AlignCenter);
    setBackgroundRole(QPalette::Dark);
    setFrameShape(QFrame::NoFrame);
    viewport()->setAutoFillBackground(true);
    QPalette pal = viewport()->palette();
    pal.setColor(QPalette::Window, QColor(classic::kDeep));
    viewport()->setPalette(pal);
}

void ZoomScrollArea::setOriginalImage(const QImage &image)
{
    m_originalImage = image.copy();
    applyZoom();
}

void ZoomScrollArea::setZoomLevel(double level)
{
    m_zoomLevel = qBound(0.05, level, 32.0);
    applyZoom();
    emit zoomChanged(m_zoomLevel);
}

void ZoomScrollArea::applyZoom()
{
    if (m_originalImage.isNull()) return;
    if (!widget()) return;

    QLabel *label = qobject_cast<QLabel*>(widget());
    if (!label) return;

    QSize scaledSize(
        qRound(m_originalImage.width() * m_zoomLevel),
        qRound(m_originalImage.height() * m_zoomLevel)
    );

    if (scaledSize.width() < 1) scaledSize.setWidth(1);
    if (scaledSize.height() < 1) scaledSize.setHeight(1);

    // 像素艺术贴图: 用最近邻缩放, 避免插值糊化
    QImage scaled = m_originalImage.scaled(scaledSize, Qt::KeepAspectRatio, Qt::FastTransformation);
    label->setPixmap(QPixmap::fromImage(scaled));
    label->resize(scaledSize);
}

void ZoomScrollArea::fitToImage(const QImage &image)
{
    if (image.isNull()) return;
    if (!widget()) return;

    m_originalImage = image.copy();

    QSize viewportSize = viewport()->size();
    double scaleX = (double)viewportSize.width() / image.width();
    double scaleY = (double)viewportSize.height() / image.height();
    m_zoomLevel = qMin(scaleX, scaleY) * 0.95;

    applyZoom();
}

void ZoomScrollArea::fitToWindow()
{
    if (m_originalImage.isNull()) return;
    fitToImage(m_originalImage);
}

void ZoomScrollArea::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        double factor = (event->angleDelta().y() > 0) ? 1.15 : 1.0 / 1.15;
        setZoomLevel(m_zoomLevel * factor);
        event->accept();
    } else {
        QScrollArea::wheelEvent(event);
    }
}

// ============================================================
// ClassicTitleBar implementation —— 无边框窗口的经典深蓝标题栏
// ============================================================

ClassicTitleBar::ClassicTitleBar(QWidget *parent)
    : QWidget(parent)
{
    setFixedHeight(26);
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
}

void ClassicTitleBar::setDocument(const QString &doc)
{
    if (m_doc == doc) return;
    m_doc = doc;
    update();
}

QRect ClassicTitleBar::buttonRect(int index) const
{
    const int w = 18, h = 16;
    const int x = width() - 3 - (3 - index) * w - (2 - index) * 2;
    return QRect(x, (height() - h) / 2 + 1, w, h);
}

int ClassicTitleBar::buttonAt(const QPoint &pos) const
{
    for (int i = 0; i < 3; ++i)
        if (buttonRect(i).contains(pos)) return i;
    return -1;
}

void ClassicTitleBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    // 标题栏渐变: 深蓝 -> 亮蓝 (Windows 98/2000 活动窗口)
    QLinearGradient g(0, 0, width(), 0);
    g.setColorAt(0.0, QColor("#000060"));
    g.setColorAt(0.55, QColor(classic::kNavy));
    g.setColorAt(1.0, QColor(classic::kNavy2));
    p.fillRect(rect(), g);

    // 顶部 1px 高光, 底部 1px 深线
    p.fillRect(QRect(0, 0, width(), 1), QColor(255, 255, 255, 60));
    p.fillRect(QRect(0, height() - 1, width(), 1), QColor("#000000"));

    // 应用图标 (小调色板)
    const int iy = (height() - 16) / 2;
    QRect ir(4, iy, 16, 16);
    p.fillRect(ir, QColor("#24334d"));
    p.setPen(QColor("#000000"));
    p.drawRect(ir.adjusted(0, 0, -1, -1));
    p.fillRect(QRect(ir.x() + 2, ir.y() + 2, 5, 5), QColor("#c8643c"));
    p.fillRect(QRect(ir.x() + 8, ir.y() + 2, 5, 4), QColor("#7fa8d8"));
    p.fillRect(QRect(ir.x() + 2, ir.y() + 9, 11, 4), QColor("#5d7a5a"));

    // 标题文字
    QFont bold = classic::uiFont();
    bold.setBold(true);
    QFont plain = classic::uiFont();

    const QString brand = "BeachLattice";
    const QString sep   = QString::fromUtf8("  ·  ") + L("app_subtitle");
    const QString doc   = m_doc.isEmpty()
                            ? QString::fromUtf8("  —  ") + L("title_no_asset")
                            : QString::fromUtf8("  —  ") + m_doc;

    QFontMetrics fmBold(bold);
    QFontMetrics fmPlain(plain);

    int x = ir.right() + 7;
    const int ty = (height() + fmBold.ascent() - fmBold.descent()) / 2;

    p.setPen(QColor(0, 0, 0, 110));
    p.setFont(bold);
    p.drawText(x + 1, ty + 1, brand);
    p.setPen(QColor("#ffffff"));
    p.drawText(x, ty, brand);
    x += fmBold.horizontalAdvance(brand);

    p.setFont(plain);
    const int restY = (height() + fmPlain.ascent() - fmPlain.descent()) / 2;
    p.setPen(QColor(0, 0, 0, 100));
    p.drawText(x + 1, restY + 1, sep + doc);
    p.setPen(QColor("#e8f0ff"));
    p.drawText(x, restY, sep + doc);

    // 右侧按钮
    for (int i = 0; i < 3; ++i) {
        const QRect r = buttonRect(i);
        const bool pressed = false;
        const bool hot = (m_hover == i);
        p.fillRect(r, QColor(hot ? "#d4d4d4" : classic::kFace));
        p.setPen(QColor(classic::kHi));
        p.drawLine(r.topLeft(), r.topRight());
        p.drawLine(r.topLeft(), r.bottomLeft());
        p.setPen(QColor(classic::kSh2));
        p.drawLine(r.bottomLeft(), r.bottomRight());
        p.drawLine(r.topRight(), r.bottomRight());
        Q_UNUSED(pressed);

        p.setPen(QColor(classic::kInk));
        const QPoint c = r.center();
        if (i == 0) {              // 最小化
            p.fillRect(QRect(c.x() - 3, c.y() + 3, 7, 2), QColor(classic::kInk));
        } else if (i == 1) {       // 最大化
            QRect b(c.x() - 4, c.y() - 4, 9, 8);
            p.fillRect(QRect(b.x(), b.y(), b.width(), 2), QColor(classic::kInk));
            p.drawRect(b);
        } else {                   // 关闭
            for (int k = 0; k < 7; ++k) {
                p.fillRect(c.x() - 3 + k, c.y() - 3 + k, 1, 1, QColor(classic::kInk));
                p.fillRect(c.x() + 3 - k, c.y() - 3 + k, 1, 1, QColor(classic::kInk));
            }
        }
    }
}

namespace {
// 无边框窗口的最大化/还原: 不走窗口管理器, 直接铺满可用工作区,
// 避免 Qt frameless 最大化后盖住任务栏。
void toggleClassicMaximize(QWidget *w)
{
    if (!w) return;
    const bool maxed = w->property("classicMaximized").toBool();
    if (maxed) {
        const QRect g = w->property("classicNormalGeom").toRect();
        w->setProperty("classicMaximized", false);
        w->showNormal();
        if (g.isValid() && g.width() > 200) w->setGeometry(g);
    } else {
        w->setProperty("classicNormalGeom", w->geometry());
        w->setProperty("classicMaximized", true);
        QScreen *sc = w->screen();
        if (sc) w->setGeometry(sc->availableGeometry());
    }
    if (auto *mw = qobject_cast<MainWindow*>(w)) mw->layoutEdgeHandles();
}
} // namespace

void ClassicTitleBar::mousePressEvent(QMouseEvent *event)
{
    const int btn = buttonAt(event->position().toPoint());
    if (btn >= 0) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        QWidget *w = window();
        if (w->property("classicMaximized").toBool()) return;  // 最大化时不允许拖动
        m_dragging = true;
        m_pressGlobal = event->globalPosition().toPoint();
        m_pressWindow = w->pos();
        event->accept();
    }
}

void ClassicTitleBar::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        const QPoint delta = event->globalPosition().toPoint() - m_pressGlobal;
        window()->move(m_pressWindow + delta);
        event->accept();
        return;
    }
    const int hover = buttonAt(event->position().toPoint());
    if (hover != m_hover) {
        m_hover = hover;
        update();
    }
}

void ClassicTitleBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging) {
        m_dragging = false;
        event->accept();
        return;
    }
    const int btn = buttonAt(event->position().toPoint());
    if (event->button() != Qt::LeftButton || btn < 0) return;

    QWidget *w = window();
    if (btn == 0) {
        w->showMinimized();
    } else if (btn == 1) {
        toggleClassicMaximize(w);
    } else {
        w->close();
    }
    update();
}

void ClassicTitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (buttonAt(event->position().toPoint()) >= 0) return;
    toggleClassicMaximize(window());
}

void ClassicTitleBar::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    if (m_hover != -1) {
        m_hover = -1;
        update();
    }
}

// ============================================================
// TextureThumb implementation —— 棋盘底缩略图
// ============================================================

namespace {
QPixmap checkerPattern()
{
    static QPixmap pm;
    if (pm.isNull()) {
        pm = QPixmap(16, 16);
        QPainter pp(&pm);
        pp.fillRect(0, 0, 16, 16, QColor("#2a2a2a"));
        pp.fillRect(0, 0, 8, 8, QColor("#3a3a3a"));
        pp.fillRect(8, 8, 8, 8, QColor("#3a3a3a"));
    }
    return pm;
}
} // namespace

TextureThumb::TextureThumb(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(96, 96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void TextureThumb::setImage(const QImage &image)
{
    m_image = image;
    update();
}

void TextureThumb::setScale(double scale)
{
    m_scale = qBound(0.1, scale, 8.0);
    update();
}

void TextureThumb::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);

    p.fillRect(rect(), QBrush(checkerPattern()));

    if (m_image.isNull()) {
        p.setPen(QColor("#7c8b99"));
        p.drawText(rect(), Qt::AlignCenter, QString::fromUtf8("—"));
        return;
    }

    QSize target(qRound(m_image.width() * m_scale),
                 qRound(m_image.height() * m_scale));
    target = target.boundedTo(QSize(qMax(1, width() - 6), qMax(1, height() - 6)));
    if (target.width() < 1) target.setWidth(1);
    if (target.height() < 1) target.setHeight(1);

    QImage scaled = m_image.scaled(target, Qt::KeepAspectRatio, Qt::FastTransformation);
    QRect r(QPoint((width() - scaled.width()) / 2, (height() - scaled.height()) / 2),
            scaled.size());
    p.drawImage(r, scaled);
    p.setPen(QColor("#000000"));
    p.drawRect(r.adjusted(-1, -1, 0, 0));
}

// ============================================================
// EdgeHandle implementation —— 无边框窗口的四边/四角缩放
// ============================================================

EdgeHandle::EdgeHandle(Qt::Edges edges, QWidget *parent)
    : QWidget(parent)
    , m_edges(edges)
{
    setMouseTracking(true);
    const bool l = edges & Qt::LeftEdge;
    const bool r = edges & Qt::RightEdge;
    const bool t = edges & Qt::TopEdge;
    const bool b = edges & Qt::BottomEdge;

    Qt::CursorShape cur = Qt::ArrowCursor;
    if ((l && t) || (r && b))      cur = Qt::SizeFDiagCursor;
    else if ((r && t) || (l && b)) cur = Qt::SizeBDiagCursor;
    else if (l || r)               cur = Qt::SizeHorCursor;
    else if (t || b)               cur = Qt::SizeVerCursor;
    setCursor(cur);
}

void EdgeHandle::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    QWindow *wh = window()->windowHandle();
    if (wh) wh->startSystemResize(m_edges);
    event->accept();
}

void MainWindow::createEdgeHandles()
{
    struct Def { Qt::Edges e; };
    const QVector<Qt::Edges> defs = {
        Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge,
        Qt::TopEdge    | Qt::LeftEdge,
        Qt::TopEdge    | Qt::RightEdge,
        Qt::BottomEdge | Qt::LeftEdge,
        Qt::BottomEdge | Qt::RightEdge,
    };
    for (Qt::Edges e : defs) {
        EdgeHandle *h = new EdgeHandle(e, this);
        m_edgeHandles.append(h);
        h->show();
    }
    layoutEdgeHandles();
}

void MainWindow::layoutEdgeHandles()
{
    if (m_edgeHandles.isEmpty()) return;
    const int m = 5;
    const int w = width(), h = height();
    m_edgeHandles[0]->setGeometry(0, 0, w, m);
    m_edgeHandles[1]->setGeometry(0, h - m, w, m);
    m_edgeHandles[2]->setGeometry(0, m, m, h - 2 * m);
    m_edgeHandles[3]->setGeometry(w - m, m, m, h - 2 * m);
    m_edgeHandles[4]->setGeometry(0, 0, m + 2, m + 2);
    m_edgeHandles[5]->setGeometry(w - m - 2, 0, m + 2, m + 2);
    m_edgeHandles[6]->setGeometry(0, h - m - 2, m + 2, m + 2);
    m_edgeHandles[7]->setGeometry(w - m - 2, h - m - 2, m + 2, m + 2);

    const bool maxed = property("classicMaximized").toBool();
    for (EdgeHandle *e : m_edgeHandles) {
        e->setVisible(!maxed);
        if (!maxed) e->raise();
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    layoutEdgeHandles();
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (m_edgeHandles.isEmpty()) createEdgeHandles();
    layoutEdgeHandles();
}


// ============================================================
// MainWindow implementation
// ============================================================

// ============================================================
// MainWindow implementation
// ============================================================

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_currentFrame(0)
    , m_zoomLevel(1.0)
    , m_isPlaying(false)
{
    // 界面语言跟随系统
    const QString sysLang = QLocale::system().name();
    Localization::instance().loadLanguage(sysLang.startsWith("zh") ? "zh" : "en");

    setWindowTitle(L("app_title"));
    // 无边框窗口: 自绘 Windows 98/2000 经典标题栏
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    resize(1320, 880);
    setMinimumSize(1000, 700);
    setAcceptDrops(true);

    setupUI();
    setupToolBar();
    setupMenuBar();
    setupConnections();
    applyClassicTheme();

    appendLog(L("log_boot"), QStringLiteral("ok"));
    appendLog(QStringLiteral("font=%1").arg(QFontInfo(font()).family()),
              QStringLiteral("info"));
}

MainWindow::~MainWindow()
{
}

// ------------------------------------------------------------
// 面板头: 渐变底 + 深蓝加粗标题 + 右侧附加控件
// ------------------------------------------------------------
QWidget *MainWindow::createPanelHeader(const QString &title, QWidget *parent,
                                       QLabel **titleOut, QWidget *extra)
{
    QFrame *head = new QFrame(parent);
    head->setObjectName("panelHead");
    head->setFixedHeight(22);

    QHBoxLayout *hl = new QHBoxLayout(head);
    hl->setContentsMargins(8, 0, 6, 0);
    hl->setSpacing(8);

    QLabel *t = new QLabel(title, head);
    t->setObjectName("panelTitle");
    hl->addWidget(t);
    if (titleOut) *titleOut = t;

    hl->addStretch(1);
    if (extra) hl->addWidget(extra);

    return head;
}

// ------------------------------------------------------------
// 左栏: 资源浏览器
// ------------------------------------------------------------
QWidget *MainWindow::createAssetPanel(QWidget *parent)
{
    QFrame *panel = new QFrame(parent);
    panel->setObjectName("panel");
    panel->setFixedWidth(268);

    QVBoxLayout *v = new QVBoxLayout(panel);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    m_assetsCount = new QLabel(QStringLiteral("0"), panel);
    m_assetsCount->setObjectName("panelCount");

    v->addWidget(createPanelHeader(L("panel_assets"), panel, &m_assetsTitle, m_assetsCount));
    m_fileListLabel = m_assetsTitle;

    QWidget *listWrap = new QWidget(panel);
    QVBoxLayout *lw = new QVBoxLayout(listWrap);
    lw->setContentsMargins(5, 5, 5, 3);
    lw->setSpacing(0);

    m_fileList = new QListWidget(listWrap);
    m_fileList->setObjectName("assetList");
    m_fileList->setIconSize(QSize(9, 9));
    m_fileList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_fileList->setWordWrap(false);
    lw->addWidget(m_fileList);

    v->addWidget(listWrap, 1);

    QFrame *foot = new QFrame(panel);
    foot->setObjectName("panelFoot");
    QHBoxLayout *fl = new QHBoxLayout(foot);
    fl->setContentsMargins(7, 4, 7, 5);
    fl->setSpacing(0);
    QLabel *footHint = new QLabel(L("panel_foot_hint"), foot);
    footHint->setObjectName("footHint");
    fl->addWidget(footHint);
    v->addWidget(foot);

    return panel;
}

// ------------------------------------------------------------
// 中栏: 预览舞台 + 2D 贴图检视条
// ------------------------------------------------------------
QWidget *MainWindow::createStagePanel(QWidget *parent)
{
    QFrame *panel = new QFrame(parent);
    panel->setObjectName("panel");

    QVBoxLayout *v = new QVBoxLayout(panel);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // ---- 面板头: 标题 + 视图工具 ----
    QFrame *head = new QFrame(panel);
    head->setObjectName("panelHead");
    head->setFixedHeight(26);
    QHBoxLayout *hl = new QHBoxLayout(head);
    hl->setContentsMargins(8, 0, 6, 0);
    hl->setSpacing(3);

    m_stageTitle = new QLabel(L("panel_stage"), head);
    m_stageTitle->setObjectName("panelTitle");
    hl->addWidget(m_stageTitle);
    hl->addSpacing(10);

    m_worldWireBtn = new QPushButton(L("world_wireframe"), head);
    m_worldWireBtn->setObjectName("stageTool");
    m_worldWireBtn->setCheckable(true);
    m_worldWireBtn->setFocusPolicy(Qt::NoFocus);

    m_worldSelBtn = new QPushButton(L("world_selected_only"), head);
    m_worldSelBtn->setObjectName("stageTool");
    m_worldSelBtn->setCheckable(true);
    m_worldSelBtn->setChecked(true);
    m_worldSelBtn->setFocusPolicy(Qt::NoFocus);

    m_worldResetBtn = new QPushButton(L("world_reset"), head);
    m_worldResetBtn->setObjectName("stageTool");
    m_worldResetBtn->setFocusPolicy(Qt::NoFocus);

    hl->addWidget(m_worldWireBtn);
    hl->addWidget(m_worldSelBtn);
    hl->addWidget(m_worldResetBtn);
    hl->addStretch(1);

    QLabel *stageHint = new QLabel(L("stage_hint"), head);
    stageHint->setObjectName("stageHint");
    hl->addWidget(stageHint);

    v->addWidget(head);

    // ---- 视口 ----
    QWidget *stageWrap = new QWidget(panel);
    QVBoxLayout *sl = new QVBoxLayout(stageWrap);
    sl->setContentsMargins(5, 5, 5, 4);
    sl->setSpacing(0);

    m_previewStack = new QStackedWidget(stageWrap);
    m_previewStack->setObjectName("stage");

    // page 0: 空态提示
    m_hintLabel = new QLabel(L("drag_hint"), m_previewStack);
    m_hintLabel->setObjectName("hintLabel");
    m_hintLabel->setAlignment(Qt::AlignCenter);
    m_hintLabel->setWordWrap(true);
    m_previewStack->addWidget(m_hintLabel);

    // page 1: 图像预览 (可缩放滚动)
    m_imageLabel = new QLabel(m_previewStack);
    m_imageLabel->setAlignment(Qt::AlignCenter);
    m_imageLabel->setMinimumSize(200, 150);
    m_imageLabel->setStyleSheet(QStringLiteral("background:transparent;"));

    m_scrollArea = new ZoomScrollArea(m_previewStack);
    m_scrollArea->setObjectName("stageScroll");
    m_scrollArea->setWidget(m_imageLabel);
    m_previewStack->addWidget(m_scrollArea);

    // page 2: 3D 世界 (嵌入预览区渲染)
    m_worldPage = new QWidget(m_previewStack);
    m_worldLayout = new QVBoxLayout(m_worldPage);
    m_worldLayout->setContentsMargins(0, 0, 0, 0);
    m_worldLayout->setSpacing(0);
    m_previewStack->addWidget(m_worldPage);

    sl->addWidget(m_previewStack, 1);
    v->addWidget(stageWrap, 1);

    // ---- 2D 贴图检视条 ----
    QFrame *strip = new QFrame(panel);
    strip->setObjectName("texStrip");
    strip->setFixedHeight(160);
    m_animWidget = strip;

    QVBoxLayout *sv = new QVBoxLayout(strip);
    sv->setContentsMargins(5, 0, 5, 5);
    sv->setSpacing(0);

    QFrame *sh = new QFrame(strip);
    sh->setObjectName("stripHead");
    sh->setFixedHeight(20);
    QHBoxLayout *shl = new QHBoxLayout(sh);
    shl->setContentsMargins(6, 0, 5, 0);
    shl->setSpacing(6);

    m_texStripTitle = new QLabel(L("tex_inspect"), sh);
    m_texStripTitle->setObjectName("stripTitle");
    shl->addWidget(m_texStripTitle);
    shl->addStretch(1);

    m_zoomBadge = new QLabel(QStringLiteral("100%"), sh);
    m_zoomBadge->setObjectName("zoomBadge");
    m_zoomBadge->setMinimumWidth(46);
    m_zoomBadge->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    shl->addWidget(m_zoomBadge);

    QPushButton *zOut = new QPushButton(QString::fromUtf8("\xe2\x88\x92"), sh);
    zOut->setObjectName("zoomBtn");
    zOut->setFocusPolicy(Qt::NoFocus);
    zOut->setFixedWidth(20);
    QPushButton *zOne = new QPushButton(QStringLiteral("1:1"), sh);
    zOne->setObjectName("zoomBtn");
    zOne->setFocusPolicy(Qt::NoFocus);
    zOne->setFixedWidth(28);
    QPushButton *zIn = new QPushButton(QStringLiteral("+"), sh);
    zIn->setObjectName("zoomBtn");
    zIn->setFocusPolicy(Qt::NoFocus);
    zIn->setFixedWidth(20);

    shl->addWidget(zOut);
    shl->addWidget(zOne);
    shl->addWidget(zIn);
    connect(zOut, &QPushButton::clicked, this, &MainWindow::onZoomOut);
    connect(zOne, &QPushButton::clicked, this, &MainWindow::onFitToWindow);
    connect(zIn, &QPushButton::clicked, this, &MainWindow::onZoomIn);

    sv->addWidget(sh);

    QWidget *sbody = new QWidget(strip);
    QHBoxLayout *sbl = new QHBoxLayout(sbody);
    sbl->setContentsMargins(0, 4, 0, 0);
    sbl->setSpacing(6);

    // 缩略图 (棋盘底)
    QFrame *thumbFrame = new QFrame(sbody);
    thumbFrame->setObjectName("thumbFrame");
    thumbFrame->setFixedWidth(128);
    QVBoxLayout *tfl = new QVBoxLayout(thumbFrame);
    tfl->setContentsMargins(1, 1, 1, 1);
    tfl->setSpacing(0);
    m_thumb = new TextureThumb(thumbFrame);
    tfl->addWidget(m_thumb);
    sbl->addWidget(thumbFrame);

    // 元数据 + 动画控制
    QWidget *meta = new QWidget(sbody);
    QVBoxLayout *ml = new QVBoxLayout(meta);
    ml->setContentsMargins(0, 0, 0, 0);
    ml->setSpacing(2);

    auto metaRow = [&](const QString &key, QLabel **out) {
        QFrame *row = new QFrame(meta);
        row->setObjectName("metaRow");
        row->setFixedHeight(19);
        QHBoxLayout *rl = new QHBoxLayout(row);
        rl->setContentsMargins(5, 0, 5, 0);
        rl->setSpacing(4);
        QLabel *k = new QLabel(key, row);
        k->setObjectName("metaKey");
        k->setFixedWidth(34);
        m_metaKeys.append(k);
        QLabel *val = new QLabel(QString::fromUtf8("\xe2\x80\x94"), row);
        val->setObjectName("metaVal");
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        rl->addWidget(k);
        rl->addWidget(val, 1);
        *out = val;
        ml->addWidget(row);
    };

    metaRow(L("meta_target"), &m_thumbTarget);
    metaRow(L("meta_size"),   &m_thumbSize);
    metaRow(L("meta_format"), &m_thumbFmt);

    // 动画控制行
    QFrame *animRow = new QFrame(meta);
    animRow->setObjectName("metaRow");
    animRow->setFixedHeight(23);
    QHBoxLayout *al = new QHBoxLayout(animRow);
    al->setContentsMargins(4, 0, 4, 0);
    al->setSpacing(4);

    m_playPauseBtn = new QPushButton(L("play"), animRow);
    m_playPauseBtn->setObjectName("animBtn");
    m_playPauseBtn->setFixedWidth(50);
    m_playPauseBtn->setFocusPolicy(Qt::NoFocus);
    m_playPauseBtn->setEnabled(false);

    m_stopBtn = new QPushButton(L("stop"), animRow);
    m_stopBtn->setObjectName("animBtn");
    m_stopBtn->setFixedWidth(44);
    m_stopBtn->setFocusPolicy(Qt::NoFocus);
    m_stopBtn->setEnabled(false);

    m_frameSlider = new QSlider(Qt::Horizontal, animRow);
    m_frameSlider->setRange(0, 0);
    m_frameSlider->setEnabled(false);
    m_frameSlider->setFocusPolicy(Qt::NoFocus);

    m_frameLabel = new QLabel(QStringLiteral("0 / 0"), animRow);
    m_frameLabel->setObjectName("metaVal");
    m_frameLabel->setMinimumWidth(52);
    m_frameLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    al->addWidget(m_playPauseBtn);
    al->addWidget(m_stopBtn);
    al->addWidget(m_frameSlider, 1);
    al->addWidget(m_frameLabel);
    ml->addWidget(animRow);

    sbl->addWidget(meta, 1);
    sv->addWidget(sbody, 1);

    v->addWidget(strip);

    return panel;
}

// ------------------------------------------------------------
// 右栏: 属性检视器
// ------------------------------------------------------------
QWidget *MainWindow::createInspectorPanel(QWidget *parent)
{
    QFrame *panel = new QFrame(parent);
    panel->setObjectName("panel");
    panel->setFixedWidth(292);

    QVBoxLayout *v = new QVBoxLayout(panel);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    m_inspCaption = new QLabel(QStringLiteral("0"), panel);
    m_inspCaption->setObjectName("panelCount");

    v->addWidget(createPanelHeader(L("panel_inspector"), panel, &m_inspTitle, m_inspCaption));

    QWidget *wrap = new QWidget(panel);
    QVBoxLayout *wl = new QVBoxLayout(wrap);
    wl->setContentsMargins(5, 5, 5, 5);
    wl->setSpacing(0);

    m_infoPanel = new QTextEdit(wrap);
    m_infoPanel->setObjectName("inspector");
    m_infoPanel->setReadOnly(true);
    m_infoPanel->setFrameShape(QFrame::NoFrame);
    wl->addWidget(m_infoPanel);

    v->addWidget(wrap, 1);

    QFrame *foot = new QFrame(panel);
    foot->setObjectName("panelFoot");
    QHBoxLayout *fl = new QHBoxLayout(foot);
    fl->setContentsMargins(5, 4, 5, 5);
    fl->setSpacing(4);

    QPushButton *btnPng = new QPushButton(L("export_png_short"), foot);
    btnPng->setObjectName("footBtn");
    btnPng->setFocusPolicy(Qt::NoFocus);
    QPushButton *btnObj = new QPushButton(L("export_model_short"), foot);
    btnObj->setObjectName("footBtn");
    btnObj->setFocusPolicy(Qt::NoFocus);

    fl->addWidget(btnPng, 1);
    fl->addWidget(btnObj, 1);
    v->addWidget(foot);

    connect(btnPng, &QPushButton::clicked, this, &MainWindow::onExportPng);
    connect(btnObj, &QPushButton::clicked, this, &MainWindow::onExportModel);

    return panel;
}

// ------------------------------------------------------------
// 底部: 操作日志 / CONSOLE
// ------------------------------------------------------------
QWidget *MainWindow::createLogBar(QWidget *parent)
{
    QFrame *bar = new QFrame(parent);
    bar->setObjectName("logBar");
    bar->setFixedHeight(118);

    QVBoxLayout *v = new QVBoxLayout(bar);
    v->setContentsMargins(2, 0, 2, 2);
    v->setSpacing(0);

    QFrame *head = new QFrame(bar);
    head->setObjectName("logHead");
    head->setFixedHeight(19);
    QHBoxLayout *hl = new QHBoxLayout(head);
    hl->setContentsMargins(8, 0, 6, 0);
    hl->setSpacing(7);

    QLabel *dot = new QLabel(head);
    dot->setObjectName("logDot");
    dot->setFixedSize(6, 6);

    m_logTitle = new QLabel(L("log_title"), head);
    m_logTitle->setObjectName("logTitle");

    m_logCount = new QLabel(QStringLiteral("0"), head);
    m_logCount->setObjectName("logCount");

    QPushButton *clear = new QPushButton(L("log_clear"), head);
    clear->setObjectName("logClear");
    clear->setFixedHeight(15);
    clear->setFocusPolicy(Qt::NoFocus);

    hl->addWidget(dot);
    hl->addWidget(m_logTitle);
    hl->addStretch(1);
    hl->addWidget(m_logCount);
    hl->addWidget(clear);

    v->addWidget(head);

    m_logView = new QTextEdit(bar);
    m_logView->setObjectName("logView");
    m_logView->setReadOnly(true);
    m_logView->setFrameShape(QFrame::NoFrame);
    m_logView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    v->addWidget(m_logView, 1);

    connect(clear, &QPushButton::clicked, this, &MainWindow::onLogClear);

    return bar;
}

void MainWindow::setupUI()
{
    QWidget *central = new QWidget(this);
    central->setObjectName("centralRoot");
    setCentralWidget(central);

    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(2, 2, 2, 0);
    root->setSpacing(0);

    // 自绘标题栏 (无边框窗口)
    m_titleBar = new ClassicTitleBar(central);
    root->addWidget(m_titleBar);

    // 菜单栏 (作为普通控件参与垂直布局, 避免 QMainWindow 菜单区压缩标题栏)
    m_menuBar = new QMenuBar(central);
    m_menuBar->setObjectName("mainMenuBar");
    m_menuBar->setFixedHeight(22);
    m_menuBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_menuBar->setNativeMenuBar(false);
    root->addWidget(m_menuBar);

    // 工具栏容器 (内容在 setupToolBar 中填充)
    m_toolBar = new QToolBar(central);
    m_toolBar->setObjectName("mainToolBar");
    m_toolBar->setFixedHeight(38);
    m_toolBar->setMovable(false);
    m_toolBar->setFloatable(false);
    m_toolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_toolBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    root->addWidget(m_toolBar);

    // 三栏工作区
    QWidget *workspace = new QWidget(central);
    QHBoxLayout *ws = new QHBoxLayout(workspace);
    ws->setContentsMargins(2, 3, 2, 3);
    ws->setSpacing(4);

    ws->addWidget(createAssetPanel(workspace), 0);
    ws->addWidget(createStagePanel(workspace), 1);
    ws->addWidget(createInspectorPanel(workspace), 0);

    root->addWidget(workspace, 1);
    root->addWidget(createLogBar(central), 0);

    // 属性面板初始提示
    if (m_infoPanel) {
        m_infoPanel->setHtml(QString("<div style='color:#4d4d4d;padding:8px;line-height:1.7;'>%1</div>")
                                 .arg(L("inspector_hint").toHtmlEscaped().replace("\n", "<br>")));
    }

    // 状态栏分格
    QStatusBar *sb = statusBar();
    sb->setSizeGripEnabled(true);
    sb->setFixedHeight(22);

    QLabel *verLabel = new QLabel(QStringLiteral("v%1").arg(QString::fromLatin1(APP_VERSION)), sb);
    verLabel->setObjectName("statusCell");
    verLabel->setMinimumWidth(58);
    verLabel->setAlignment(Qt::AlignCenter);

    QLabel *fmtLabel = new QLabel(QStringLiteral("UTF-8"), sb);
    fmtLabel->setObjectName("statusCell");
    fmtLabel->setMinimumWidth(58);
    fmtLabel->setAlignment(Qt::AlignCenter);

    sb->addPermanentWidget(verLabel);
    sb->addPermanentWidget(fmtLabel);

    // 动画定时器
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(ANIM_INTERVAL_MS);
}

// ------------------------------------------------------------
// 日志
// ------------------------------------------------------------
void MainWindow::appendLog(const QString &text, const QString &kind)
{
    if (!m_logView) return;

    QString color = QStringLiteral("#3ad98c");
    if (kind == QLatin1String("warn"))      color = QStringLiteral("#e0b95a");
    else if (kind == QLatin1String("err"))  color = QStringLiteral("#e0625a");
    else if (kind == QLatin1String("ok"))   color = QStringLiteral("#9ff5c6");
    else if (kind == QLatin1String("info")) color = QStringLiteral("#7fb4e8");

    const QString ts = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    m_logView->append(QStringLiteral("<span style='color:#5c7d95'>[%1]</span> "
                                     "<span style='color:%2'>%3</span>")
                          .arg(ts, color, text.toHtmlEscaped()));

    ++m_logLines;
    if (m_logCount) m_logCount->setText(QString::number(m_logLines));
    m_logView->verticalScrollBar()->setValue(m_logView->verticalScrollBar()->maximum());
}

void MainWindow::onLogClear()
{
    if (!m_logView) return;
    m_logView->clear();
    m_logLines = 0;
    if (m_logCount) m_logCount->setText(QStringLiteral("0"));
    appendLog(L("log_cleared"), QStringLiteral("info"));
}

void MainWindow::updateTitleBarDocument()
{
    if (!m_titleBar) return;
    if (m_modelMode) {
        m_titleBar->setDocument(QFileInfo(m_modelPath).fileName());
    } else if (!m_parser.getInfo().fileName.isEmpty()) {
        m_titleBar->setDocument(m_parser.getInfo().fileName);
    } else if (!m_currentDir.isEmpty()) {
        m_titleBar->setDocument(QFileInfo(m_currentDir).fileName());
    } else {
        m_titleBar->setDocument(QString());
    }
}

void MainWindow::setupToolBar()
{
    m_openFileAct = m_toolBar->addAction(L("open_file"));
    m_openFileAct->setToolTip(L("open_file_tip"));
    m_openDirAct  = m_toolBar->addAction(L("open_directory"));
    m_openDirAct->setToolTip(L("open_directory_tip"));

    m_toolBar->addSeparator();

    m_zoomInAct   = m_toolBar->addAction(L("zoom_in"));
    m_zoomOutAct  = m_toolBar->addAction(L("zoom_out"));
    m_fitWindowAct = m_toolBar->addAction(L("fit_window"));

    m_toolBar->addSeparator();

    m_exportPngAct = m_toolBar->addAction(L("export_png"));
    m_exportModelAct = m_toolBar->addAction(L("export_model"));

    // 右侧状态指示: 贴图命中 / 缩放 / 运行灯
    QWidget *spacer = new QWidget(m_toolBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolBar->addWidget(spacer);

    m_hudTex = new QLabel(m_toolBar);
    m_hudTex->setObjectName("hudStat");
    m_toolBar->addWidget(m_hudTex);

    m_hudZoom = new QLabel(QStringLiteral("100%"), m_toolBar);
    m_hudZoom->setObjectName("hudStat");
    m_toolBar->addWidget(m_hudZoom);

    QLabel *led = new QLabel(m_toolBar);
    led->setObjectName("led");
    led->setFixedSize(9, 9);
    m_toolBar->addWidget(led);
}

void MainWindow::setupMenuBar()
{
    QMenuBar *menuBar = m_menuBar;
    if (!menuBar) return;

    // 文件
    m_fileMenu = menuBar->addMenu(L("menu_file"));
    m_fileMenu->addAction(m_openFileAct);
    m_fileMenu->addAction(m_openDirAct);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_exportPngAct);
    m_fileMenu->addAction(m_exportModelAct);
    m_fileMenu->addSeparator();
    m_exitAct = m_fileMenu->addAction(L("exit"));
    m_exitAct->setShortcut(QKeySequence::Quit);
    connect(m_exitAct, &QAction::triggered, this, &QMainWindow::close);

    // 视图
    m_viewMenu = menuBar->addMenu(L("menu_view"));
    m_viewMenu->addAction(m_zoomInAct);
    m_viewMenu->addAction(m_zoomOutAct);
    m_viewMenu->addAction(m_fitWindowAct);

    // 工具
    m_toolMenu = menuBar->addMenu(L("menu_tools"));
    m_wireAct = m_toolMenu->addAction(L("world_wireframe"));
    m_wireAct->setCheckable(true);
    m_selOnlyAct = m_toolMenu->addAction(L("world_selected_only"));
    m_selOnlyAct->setCheckable(true);
    m_selOnlyAct->setChecked(true);
    m_toolMenu->addSeparator();
    QAction *resetAct = m_toolMenu->addAction(L("world_reset"));
    connect(resetAct, &QAction::triggered, this, &MainWindow::onWorldReset);

    // 语言 (语言名以各自母语显示, 不随界面语言变化)
    m_langMenu = menuBar->addMenu(L("language"));
    m_langEnAct = m_langMenu->addAction(QStringLiteral("English"));
    m_langZhAct = m_langMenu->addAction(QString::fromUtf8("\xe4\xb8\xad\xe6\x96\x87"));
    m_langEnAct->setCheckable(true);
    m_langZhAct->setCheckable(true);
    if (Localization::instance().currentLanguage().startsWith(QLatin1String("zh")))
        m_langZhAct->setChecked(true);
    else
        m_langEnAct->setChecked(true);

    // 帮助
    m_helpMenu = menuBar->addMenu(L("menu_help"));
    m_aboutAct = m_helpMenu->addAction(L("about"));
}

void MainWindow::setupConnections()
{
    connect(m_openFileAct, &QAction::triggered, this, &MainWindow::onOpenFile);
    connect(m_openDirAct,  &QAction::triggered, this, &MainWindow::onOpenDirectory);
    connect(m_zoomInAct,   &QAction::triggered, this, &MainWindow::onZoomIn);
    connect(m_zoomOutAct,  &QAction::triggered, this, &MainWindow::onZoomOut);
    connect(m_fitWindowAct, &QAction::triggered, this, &MainWindow::onFitToWindow);
    connect(m_exportPngAct, &QAction::triggered, this, &MainWindow::onExportPng);
    connect(m_exportModelAct, &QAction::triggered, this, &MainWindow::onExportModel);
    connect(m_worldResetBtn, &QPushButton::clicked, this, &MainWindow::onWorldReset);
    connect(m_worldWireBtn, &QPushButton::toggled, this, &MainWindow::onWorldWireToggled);
    connect(m_worldSelBtn, &QPushButton::toggled, this, &MainWindow::onWorldSelToggled);

    connect(m_wireAct, &QAction::toggled, this, &MainWindow::onWorldWireToggled);
    connect(m_selOnlyAct, &QAction::toggled, this, &MainWindow::onWorldSelToggled);

    connect(m_fileList, &QListWidget::itemClicked, this, &MainWindow::onFileItemClicked);
    connect(m_fileList, &QListWidget::itemDoubleClicked, this, &MainWindow::onFileItemDoubleClicked);

    connect(m_playPauseBtn, &QPushButton::clicked, this, &MainWindow::onPlayPause);
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::onStop);
    connect(m_frameSlider, &QSlider::valueChanged, this, &MainWindow::onFrameChanged);
    connect(m_animTimer, &QTimer::timeout, this, &MainWindow::onAnimationTick);

    connect(m_scrollArea, &ZoomScrollArea::zoomChanged, this, [this](double z) {
        const QString txt = QString::number(z * 100.0, 'f', 0) + QStringLiteral("%");
        if (m_zoomBadge) m_zoomBadge->setText(txt);
        if (m_hudZoom) m_hudZoom->setText(txt);
    });

    connect(m_langEnAct, &QAction::triggered, this, &MainWindow::onLanguageEnglish);
    connect(m_langZhAct, &QAction::triggered, this, &MainWindow::onLanguageChinese);
    connect(m_aboutAct, &QAction::triggered, this, &MainWindow::onAbout);
}

// ------------------------------------------------------------
// Windows 98 / 2000 经典配色 + 立体边框样式表
// ------------------------------------------------------------
void MainWindow::applyClassicTheme()
{
    const QString style = R"QSS(
        QWidget { color: #000000; }
        QMainWindow, QWidget#centralRoot, QWidget#menuHost { background: #c0c0c0; }

        /* ---- 菜单栏 ---- */
        QMenuBar#mainMenuBar { background: #c0c0c0; border-bottom: 1px solid #808080; padding: 1px 2px; }
        QMenuBar#mainMenuBar::item { background: transparent; padding: 3px 9px; }
        QMenuBar#mainMenuBar::item:selected { background: #000080; color: #ffffff; }
        QMenu { background: #c0c0c0; border: 1px solid #404040; padding: 2px; }
        QMenu::item { padding: 4px 30px 4px 22px; }
        QMenu::item:selected { background: #000080; color: #ffffff; }
        QMenu::item:disabled { color: #808080; }
        QMenu::separator { height: 2px; background: #808080; margin: 3px 2px; }
        QMenu::indicator { width: 12px; height: 12px; left: 5px; }

        /* ---- 工具栏 ---- */
        QToolBar#mainToolBar {
            background: #c0c0c0; border: none; border-bottom: 1px solid #808080;
            spacing: 2px; padding: 4px 6px;
        }
        QToolBar#mainToolBar::separator { width: 2px; background: #808080; margin: 5px 4px; }
        QToolButton {
            background: #c0c0c0; color: #000000;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 4px 11px; margin: 1px;
        }
        QToolButton:hover { background: #cbcbcb; }
        QToolButton:pressed, QToolButton:checked {
            border-color: #404040 #ffffff #ffffff #404040;
            padding: 5px 10px 3px 12px;
        }
        QToolButton:disabled { color: #808080; }
        QLabel#hudStat {
            color: #202020; padding: 0 9px; font-family: "SimSun", "宋体";
        }
        QLabel#led {
            background: #2fbf62; border: 1px solid #0a5c2c;
        }

        /* ---- 面板 ---- */
        QFrame#panel {
            background: #c0c0c0;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
        }
        QFrame#panelHead {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                        stop:0 #d6d6d6, stop:1 #bcbcbc);
            border-bottom: 1px solid #808080;
        }
        QLabel#panelTitle { font-weight: bold; color: #000080; letter-spacing: 1px; }
        QLabel#panelCount { color: #4d4d4d; }
        QFrame#panelFoot {
            background: #c0c0c0; border-top: 1px solid #ffffff;
        }
        QLabel#footHint { color: #4d4d4d; }
        QLabel#stageHint { color: #5d5d5d; }

        /* ---- 资源列表 ---- */
        QListWidget#assetList {
            background: #ffffff; color: #000000;
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
            outline: 0; padding: 1px;
        }
        QListWidget#assetList::item { padding: 3px 3px; border: 1px solid transparent; }
        QListWidget#assetList::item:hover { background: #e8e8e8; }
        QListWidget#assetList::item:selected { background: #000080; color: #ffffff; }

        /* ---- 视口 ---- */
        QStackedWidget#stage {
            background: #0a1119;
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
        }
        QScrollArea#stageScroll { border: none; background: #0a1119; }
        QLabel#hintLabel { color: #8ea4c4; background: transparent; }

        /* ---- 面板头内小按钮 ---- */
        QPushButton#stageTool {
            background: #c0c0c0; color: #202020;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 1px 8px; min-height: 16px;
        }
        QPushButton#stageTool:hover { background: #cbcbcb; }
        QPushButton#stageTool:checked {
            border-color: #404040 #ffffff #ffffff #404040;
            background: #b4b4b4;
        }
        QPushButton#stageTool:disabled { color: #808080; }

        /* ---- 2D 贴图检视条 ---- */
        QFrame#texStrip { background: #c0c0c0; border-top: 1px solid #ffffff; }
        QFrame#stripHead { background: #c4c4c4; border: 1px solid #808080; border-right-color: #dfdfdf; }
        QLabel#stripTitle { font-weight: bold; color: #000080; letter-spacing: 1px; }
        QLabel#zoomBadge { color: #303030; }
        QPushButton#zoomBtn {
            background: #c0c0c0; color: #000000;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 0; margin: 1px 0;
        }
        QPushButton#zoomBtn:pressed { border-color: #404040 #ffffff #ffffff #404040; }
        QFrame#thumbFrame {
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
            background: #0a1119;
        }
        QFrame#metaRow {
            background: #cbcbcb;
            border: 1px solid; border-color: #808080 #dfdfdf #dfdfdf #808080;
        }
        QLabel#metaKey { color: #4d4d4d; }
        QLabel#metaVal { color: #111111; font-family: "SimSun", "宋体"; }
        QPushButton#animBtn {
            background: #c0c0c0; color: #000000;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 1px 4px; min-height: 15px;
        }
        QPushButton#animBtn:pressed { border-color: #404040 #ffffff #ffffff #404040; }
        QPushButton#animBtn:disabled { color: #808080; text-shadow: 1px 1px 0 #ffffff; }

        /* ---- 滑条 (经典沟槽 + 方块滑块) ---- */
        QSlider::groove:horizontal {
            height: 4px; background: #a8a8a8;
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
        }
        QSlider::sub-page:horizontal { background: #000080; }
        QSlider::handle:horizontal {
            width: 10px; height: 16px; margin: -7px 0;
            background: #c0c0c0;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
        }
        QSlider::handle:horizontal:pressed { border-color: #404040 #ffffff #ffffff #404040; }

        /* ---- 属性检视器 ---- */
        QTextEdit#inspector {
            background: #ffffff; color: #000000;
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
            padding: 2px;
        }
        QPushButton#footBtn {
            background: #c0c0c0; color: #000000;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 4px 8px;
        }
        QPushButton#footBtn:hover { background: #cbcbcb; }
        QPushButton#footBtn:pressed { border-color: #404040 #ffffff #ffffff #404040; }

        /* ---- 操作日志 / 终端 ---- */
        QFrame#logBar {
            background: #05090c;
            border: 1px solid; border-color: #404040 #ffffff #ffffff #404040;
        }
        QFrame#logHead {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                        stop:0 #26313f, stop:1 #161d26);
            border-bottom: 1px solid #000000;
        }
        QLabel#logTitle { color: #a8bccf; letter-spacing: 1px; }
        QLabel#logCount { color: #6f8598; }
        QLabel#logDot { background: #3ad98c; border: none; }
        QPushButton#logClear {
            background: #c0c0c0; color: #000000; font-size: 8pt;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            padding: 0 6px;
        }
        QPushButton#logClear:pressed { border-color: #404040 #ffffff #ffffff #404040; }
        QTextEdit#logView {
            background: #05090c; color: #3ad98c;
            border: none; padding: 3px 6px;
            selection-background-color: #1c4a34; selection-color: #d8ffe8;
        }

        /* ---- 状态栏 ---- */
        QStatusBar {
            background: #c0c0c0;
            border-top: 1px solid #ffffff;
        }
        QStatusBar::item { border: none; }
        QStatusBar QLabel { color: #202020; padding: 1px 6px; }
        QLabel#statusCell {
            border: 1px solid; border-color: #808080 #ffffff #ffffff #808080;
            margin: 1px 0;
        }

        /* ---- 滚动条 (经典方块) ---- */
        QScrollBar:vertical {
            background: #e8e8e8; width: 15px; margin: 15px 0 15px 0;
            border: 1px solid #808080;
        }
        QScrollBar::handle:vertical {
            background: #c0c0c0; min-height: 18px;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 15px; background: #c0c0c0;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            subcontrol-origin: margin;
        }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: #e8e8e8; }
        QScrollBar:horizontal {
            background: #e8e8e8; height: 15px; margin: 0 15px 0 15px;
            border: 1px solid #808080;
        }
        QScrollBar::handle:horizontal {
            background: #c0c0c0; min-width: 18px;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            width: 15px; background: #c0c0c0;
            border: 1px solid; border-color: #ffffff #404040 #404040 #ffffff;
            subcontrol-origin: margin;
        }
        QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: #e8e8e8; }

        /* ---- 其它 ---- */
        QToolTip { background: #ffffe1; color: #000000; border: 1px solid #000000; padding: 2px 4px; }
        QMessageBox { background: #c0c0c0; }
        QMessageBox QLabel { color: #000000; }
    )QSS";

    setStyleSheet(style);

    if (m_scrollArea) {
        m_scrollArea->setBackgroundRole(QPalette::Window);
        QPalette pal = m_scrollArea->viewport()->palette();
        pal.setColor(QPalette::Window, QColor(classic::kDeep));
        m_scrollArea->viewport()->setPalette(pal);
    }

    // 自绘控件 (标题栏) 与菜单栏显式套用宋体, 保证与控件树其余部分一致
    const QFont ui = classic::uiFont();
    setFont(ui);
    if (m_titleBar) m_titleBar->setFont(ui);
    if (m_menuBar)  m_menuBar->setFont(ui);
    if (m_toolBar)  m_toolBar->setFont(ui);

    // 单元格/条目的边框由样式表接管, 关闭原生焦点虚线
    if (m_fileList) m_fileList->setFocusPolicy(Qt::NoFocus);
}


// 预览区三态: 空提示 / 图像 / 3D 世界
void MainWindow::showHint(const QString &text)
{
    m_hintLabel->setText(text);
    m_previewStack->setCurrentIndex(PAGE_HINT);
    if (m_animWidget) m_animWidget->setVisible(true);
}

void MainWindow::showImage()
{
    m_previewStack->setCurrentIndex(PAGE_IMAGE);
    if (m_animWidget) m_animWidget->setVisible(true);
}

void MainWindow::showWorld()
{
    m_previewStack->setCurrentIndex(PAGE_WORLD);
    if (m_animWidget) m_animWidget->setVisible(false);
}


void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty()) return;

    for (const QUrl &url : urls) {
        QString filePath = url.toLocalFile();
        QFileInfo fi(filePath);

        if (fi.isDir()) {
            populateFileList(filePath);
        } else if (fi.isFile()) {
            loadAndDisplayFile(filePath);
        }
    }
}

void MainWindow::onOpenFile()
{
    QString filter = L("filter_3d_models") + ";;" + L("supported_formats")
        + " (*.clut *.rgb *.rmap8 *.tmap8 *.tmap32 *.hmap *.pal *.spr *.3d);;" + L("all_files");
    QString filePath = QFileDialog::getOpenFileName(this, L("open_file"), QString(), filter);
    if (!filePath.isEmpty()) {
        loadAndDisplayFile(filePath);
    }
}

void MainWindow::onOpenDirectory()
{
    QString dirPath = QFileDialog::getExistingDirectory(this, L("open_directory"), QString());
    if (!dirPath.isEmpty()) {
        populateFileList(dirPath);
    }
}

void MainWindow::populateFileList(const QString &directory)
{
    m_currentDir = directory;
    m_modelMode = false;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("panel_assets"));
    m_fileList->clear();

    QDir dir(directory);
    QStringList filters;
    filters << "*.clut" << "*.rgb" << "*.rmap8" << "*.tmap8" << "*.tmap32" << "*.hmap" << "*.pal" << "*.spr"
            << "*.CLUT" << "*.RGB" << "*.RMAP8" << "*.TMAP8" << "*.TMAP32" << "*.HMAP" << "*.PAL" << "*.SPR";

    QFileInfoList fileList = dir.entryInfoList(filters, QDir::Files | QDir::NoSymLinks, QDir::Name);

    int okCount = 0, noPalCount = 0, failCount = 0;
    for (const QFileInfo &fi : fileList) {
        QListWidgetItem *item = new QListWidgetItem(fi.fileName());
        item->setData(Qt::UserRole, fi.absoluteFilePath());

        // Pre-parse so the list immediately shows load status and whether the
        // texture's required palette (CLUT/PAL) dependency was resolved.
        bool ok = m_parser.parseFile(fi.absoluteFilePath());
        const TextureInfo &info = m_parser.getInfo();
        QColor color;
        QString tip = fi.absoluteFilePath() + "\n" +
                      QString::number(fi.size()) + " " + L("unit_bytes") + "\n" + info.formatName;
        if (!ok) {
            color = QColor(235, 90, 90);    // red - failed to load
            tip += "\n" + L("status_failed");
            ++failCount;
        } else {
            bool needsPal = (info.format == TextureFormat::RMAP8 ||
                             info.format == TextureFormat::TMAP8 ||
                             info.format == TextureFormat::SPR);
            bool hasPal = info.usesClut || info.palCount > 0;
            if (needsPal && !hasPal) {
                color = QColor(240, 180, 70); // orange - loaded, no palette
                tip += "\n" + L("status_no_palette");
                ++noPalCount;
            } else {
                color = QColor(110, 210, 130); // green - ok
                tip += "\n" + L("status_loaded");
                ++okCount;
            }
        }
        item->setToolTip(tip);

        // 状态用 9x9 色块图标表示 (Win9x 列表只用黑字, 选中时反白)
        QPixmap dot(9, 9);
        dot.fill(Qt::transparent);
        {
            QPainter dp(&dot);
            dp.fillRect(0, 0, 9, 9, color);
            dp.setPen(QColor("#404040"));
            dp.drawRect(0, 0, 8, 8);
        }
        item->setIcon(QIcon(dot));

        m_fileList->addItem(item);
    }

    statusBar()->showMessage(L("file_list_summary")
        .arg(fileList.size()).arg(okCount).arg(noPalCount).arg(failCount) + "   | " + L("status_legend"));

    if (m_assetsCount) m_assetsCount->setText(QString::number(fileList.size()));
    if (m_inspCaption) m_inspCaption->setText(QFileInfo(directory).fileName());
    updateTitleBarDocument();

    appendLog(QString("%1  ·  %2  ·  %3")
                  .arg(L("log_scanned")).arg(directory)
                  .arg(QString("%1 %2 / %3 %4 / %5 %6")
                           .arg(okCount).arg(L("status_short_ok"))
                           .arg(noPalCount).arg(L("status_short_nopal"))
                           .arg(failCount).arg(L("status_short_fail"))),
              QStringLiteral("info"));

    // Auto-select first file
    if (m_fileList->count() > 0) {
        m_fileList->setCurrentRow(0);
        onFileItemClicked(m_fileList->item(0));
    } else {
        showHint(L("drag_hint"));
    }
}

void MainWindow::onFileItemClicked(QListWidgetItem *item)
{
    if (!item) return;
    if (m_modelMode) {
        onModelItemClicked(item->data(Qt::UserRole).toInt());
        return;
    }
    QString filePath = item->data(Qt::UserRole).toString();
    loadAndDisplayFile(filePath);
}

void MainWindow::populateModelList(const QString &path)
{
    m_modelMode = true;
    m_modelPath = path;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("models_list"));
    m_fileList->clear();

    if (!m_model.parse(path)) {
        const QString msg = L("cannot_parse") + ": " + QFileInfo(path).fileName();
        statusBar()->showMessage(msg);
        showHint(msg);
        return;
    }

    QMap<QString, int> seen;
    for (int i = 0; i < m_model.objects.size(); ++i) {
        const ModelObject &o = m_model.objects[i];
        QString name = o.name.isEmpty() ? (L("unnamed_model") + " " + QString::number(i)) : o.name;
        int n = ++seen[name];
        QString display = name;
        if (n > 1) display = name + " #" + QString::number(n);
        QString sub = QString("  · %1%2  %3%4")
            .arg(o.parts.size()).arg(L("parts_label"))
            .arg(o.totalPolygons).arg(L("polygons_label"));
        QListWidgetItem *item = new QListWidgetItem(display + sub);
        item->setData(Qt::UserRole, i);

        QPixmap dot(9, 9);
        dot.fill(Qt::transparent);
        {
            QPainter dp(&dot);
            dp.fillRect(0, 0, 9, 9, QColor(90, 140, 210));
            dp.setPen(QColor("#404040"));
            dp.drawRect(0, 0, 8, 8);
        }
        item->setIcon(QIcon(dot));

        m_fileList->addItem(item);
    }

    QString loadMsg = QString("%1: %2 %3")
        .arg(QFileInfo(path).fileName()).arg(m_model.objects.size()).arg(L("models_label"));

    // 3D 世界直接嵌入预览区渲染 (不再是独立窗口)
    const QString baseDir = QFileInfo(path).absolutePath();
    if (m_worldView) {
        m_worldLayout->removeWidget(m_worldView);
        delete m_worldView;
        m_worldView = nullptr;
    }
    m_worldView = new WorldView(m_model, baseDir, m_worldPage);
    m_worldLayout->addWidget(m_worldView, 1);
    m_worldView->setWireframe(m_worldWireBtn->isChecked());
    m_worldView->setSelectedOnly(m_worldSelBtn->isChecked());
    // 贴图直接取自 .3D 同目录: 命中数常驻工具栏右侧 (避免被点击消息覆盖)
    m_texLoaded = m_worldView->loadedTextureCount();
    m_texTotal  = m_worldView->textureSlotCount();
    updateTexStatLabel();
    statusBar()->showMessage(loadMsg);
    showWorld();
    updateTitleBarDocument();

    if (m_assetsCount) m_assetsCount->setText(QString::number(m_model.objects.size()));
    if (m_inspCaption) m_inspCaption->setText(QFileInfo(path).fileName());
    if (m_hudZoom) m_hudZoom->clear();

    appendLog(QString("%1  ·  %2 %3  ·  %4 %5/%6")
                  .arg(QFileInfo(path).fileName())
                  .arg(m_model.objects.size()).arg(L("models_label"))
                  .arg(L("model_textures_label")).arg(m_texLoaded).arg(m_texTotal),
              QStringLiteral("info"));

    if (m_fileList->count() > 0) {
        m_fileList->setCurrentRow(0);
        onModelItemClicked(0);
    }
}

void MainWindow::onModelItemClicked(int objectIndex)
{
    if (objectIndex < 0 || objectIndex >= m_model.objects.size()) return;
    m_modelSelectedIndex = objectIndex;
    const ModelObject &obj = m_model.objects[objectIndex];
    const QString baseDir = QFileInfo(m_modelPath).absolutePath();

    // 预览区直接聚焦到选中的模型 (在嵌入的 3D 世界中)
    if (m_worldView) {
        m_worldView->setFocusModel(objectIndex);
        m_worldView->setSelectedOnly(m_worldSelBtn->isChecked());
    }
    showWorld();

    updateModelInfoPanel(obj, baseDir);

    statusBar()->showMessage(QString("%1  ·  %2: %3  %4: %5  %6: %7")
        .arg(obj.name.isEmpty() ? L("unnamed_model") : obj.name)
        .arg(L("parts_label")).arg(obj.parts.size())
        .arg(L("polygons_label")).arg(obj.totalPolygons)
        .arg(L("vertices_label")).arg(obj.totalVertices));
}

void MainWindow::onWorldReset()
{
    if (m_worldView) m_worldView->resetView();
}

void MainWindow::onWorldWireToggled(bool on)
{
    if (m_worldView) m_worldView->setWireframe(on);
}

void MainWindow::onWorldSelToggled(bool on)
{
    if (m_worldView) m_worldView->setSelectedOnly(on);
}

void MainWindow::updateModelInfoPanel(const ModelObject &obj, const QString &baseDir)
{
    // Win9x 属性表风格: 灰底深蓝分组标题 + 右对齐标签列
    const QString cKey = "#4d4d4d";
    const QString cVal = "#000000";
    auto head = [&](const QString &t) {
        return QString("<div style='background:#c0c0c0;border-top:1px solid #ffffff;"
                       "border-bottom:1px solid #808080;color:#000080;font-weight:bold;"
                       "padding:2px 6px;margin:8px 0 3px;'>") + t + "</div>";
    };
    auto row = [&](const QString &k, const QString &v) {
        return QString("<tr><td width='92' align='right' valign='top' "
                       "style='padding:2px 10px 2px 0;color:") + cKey
            + ";white-space:nowrap;'>" + k
            + "</td><td style='padding:2px 0;color:" + cVal + ";'>" + v + "</td></tr>";
    };

    QString html;
    html += head(L("model_info"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("model_name"), obj.name.isEmpty() ? L("unnamed_model") : obj.name);
    if (obj.objectId >= 0) html += row(L("object_id_label"), QString::number(obj.objectId));
    html += row(L("parts_label"), QString::number(obj.parts.size()));
    html += row(L("polygons_label"), QString::number(obj.totalPolygons));
    html += row(L("vertices_label"), QString::number(obj.totalVertices));
    if (obj.geometryInherited && !obj.inheritedFrom.isEmpty())
        html += row(L("inherited_from_label"), obj.inheritedFrom);
    if (obj.hasBounds) {
        html += row(L("bounding_box_label"),
            QString("X[%1..%2]<br>Y[%3..%4]<br>Z[%5..%6]")
                .arg(obj.minX).arg(obj.maxX).arg(obj.minY).arg(obj.maxY).arg(obj.minZ).arg(obj.maxZ));
    }
    html += "</table>";

    // Polygon groups
    html += head(L("poly_type_label"));
    for (const ModelPart &p : obj.parts) {
        QString t = p.polyType;
        if (p.textureIndex >= 0) t += "  [T" + QString::number(p.textureIndex) + "]";
        if (!p.name.isEmpty()) t += "  (" + p.name + ")";
        html += "<div style='font-size:12px;color:" + cVal + ";padding:3px 0;'>" + t + "</div>";
    }

    // Textures (loaded together with the model)
    html += head(L("model_textures_label"));
    QVector<int> texIdx = obj.textureIndices();
    if (texIdx.isEmpty()) {
        html += "<div style='font-size:12px;color:" + cVal + ";padding:3px 0;'>" + L("no_model_textures") + "</div>";
    } else {
        for (int idx : texIdx) {
            auto it = m_model.textures.find(idx);
            if (it == m_model.textures.end()) continue;
            const ModelTextureRef &r = *it;
            // 贴图按 .3D 所在目录解析 (与渲染使用的是同一套路径)
            const QString diffPath = resolveModelTexturePath(baseDir, r.fileName);
            const bool exists = !diffPath.isEmpty();
            QString status = exists ? L("status_present") : L("status_absent");
            QString color = exists ? "#005500" : "#8a5a00";
            QString line = "T" + QString::number(idx) + ": <b>" + r.fileName + "</b>"
                + "  [" + r.format + " " + QString::number(r.width) + "x" + QString::number(r.height) + "]";
            if (!r.clutFile.isEmpty())
                line += "  Clut:" + (r.clutMode.isEmpty() ? QString() : r.clutMode + " ") + r.clutFile;
            if (r.animated) line += "  (" + L("animated_label") + " " + QString::number(r.animFrames) + ")";
            line += "  - <span style='color:" + color + ";'>" + status + "</span>";
            html += "<div style='font-size:12px;color:" + cVal + ";padding:3px 0;'>" + line + "</div>";
            if (!r.reflectanceFile.isEmpty()) {
                const bool reflOk = !resolveModelTexturePath(baseDir, r.reflectanceFile).isEmpty();
                const QString rc = reflOk ? "#003c74" : "#8a5a00";
                html += "<div style='font-size:12px;color:" + cVal + ";padding:0 0 3px 14px;'>"
                    + L("reflectance_label") + ": " + r.reflectanceFile
                    + "  - <span style='color:" + rc + ";'>"
                    + (reflOk ? L("status_present") : L("status_absent")) + "</span></div>";
            }
        }
    }

    m_infoPanel->setHtml(html);

    // 贴图检视条同步 (模型模式下显示模型规模)
    if (m_thumbTarget) m_thumbTarget->setText(obj.name.isEmpty() ? L("unnamed_model") : obj.name);
    if (m_thumbSize) m_thumbSize->setText(QString("%1 \xc3\x97 %2").arg(obj.totalPolygons).arg(L("polygons_label")));
    if (m_thumbFmt)  m_thumbFmt->setText(QString("%1 %2 / %3 %4")
                                            .arg(obj.parts.size()).arg(L("parts_label"))
                                            .arg(obj.totalVertices).arg(L("vertices_label")));
}

void MainWindow::onFileItemDoubleClicked(QListWidgetItem *item)
{
    Q_UNUSED(item);
}

void MainWindow::loadAndDisplayFile(const QString &filePath)
{
    // Stop any playing animation
    if (m_isPlaying) {
        onPlayPause();
    }

    if (m_texTotal > 0) { m_texLoaded = 0; m_texTotal = 0; updateTexStatLabel(); }

    // A .3D model file is handled by the model browser (list of models).
    if (QFileInfo(filePath).suffix().toLower() == "3d") {
        populateModelList(filePath);
        return;
    }

    // Non-model file: leave model mode.
    m_modelMode = false;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("panel_assets"));

    // 单文件打开时若左栏没有该项, 补入列表 (保持列表与当前预览一致)
    bool inList = false;
    for (int i = 0; i < m_fileList->count(); ++i) {
        if (m_fileList->item(i)->data(Qt::UserRole).toString() == filePath) {
            inList = true;
            break;
        }
    }
    if (!inList) {
        QListWidgetItem *item = new QListWidgetItem(QFileInfo(filePath).fileName());
        item->setData(Qt::UserRole, filePath);
        item->setToolTip(filePath);
        QPixmap dot(9, 9);
        dot.fill(Qt::transparent);
        {
            QPainter dp(&dot);
            dp.fillRect(0, 0, 9, 9, QColor(150, 150, 150));
            dp.setPen(QColor("#404040"));
            dp.drawRect(0, 0, 8, 8);
        }
        item->setIcon(QIcon(dot));
        m_fileList->insertItem(0, item);
        m_fileList->setCurrentItem(item);
        if (m_assetsCount) m_assetsCount->setText(QString::number(m_fileList->count()));
    }

    if (!m_parser.parseFile(filePath)) {
        const QString msg = L("cannot_parse") + ": " + QFileInfo(filePath).fileName();
        showHint(msg);
        m_scrollArea->setOriginalImage(QImage());
        m_infoPanel->setHtml(QString("<div style='color:#a00000;padding:6px;'>%1</div>")
                                 .arg(msg.toHtmlEscaped()));
        if (m_thumb) m_thumb->setImage(QImage());
        if (m_thumbTarget) m_thumbTarget->setText(QFileInfo(filePath).fileName());
        if (m_thumbSize)   m_thumbSize->setText(QString::fromUtf8("\xe2\x80\x94"));
        if (m_thumbFmt)    m_thumbFmt->setText(QString::fromUtf8("\xe2\x80\x94"));
        if (m_titleBar)    m_titleBar->setDocument(QFileInfo(filePath).fileName());
        updateAnimationControls();
        appendLog(msg, QStringLiteral("err"));
        return;
    }

    // SPR auto-loads its .PAL inside the parser; only warn (no blocking dialog)
    // if no palette could be located in the same directory.
    if (m_parser.getInfo().format == TextureFormat::SPR && m_parser.getPalPalettes().isEmpty()) {
        statusBar()->showMessage(L("spr_no_pal_warning"));
        appendLog(L("spr_no_pal_warning"), QStringLiteral("warn"));
    }

    m_currentFrame = 0;
    QImage img = m_parser.getImage(0);
    updateImageDisplay(img);
    updateInfoPanel(m_parser.getInfo());
    updateAnimationControls();

    // Auto-fit
    if (img.isNull()) {
        showHint(L("no_image_data"));
    } else {
        showImage();
        m_scrollArea->fitToImage(img);
        m_zoomLevel = m_scrollArea->zoomLevel();
    }

    statusBar()->showMessage(L("msg_loaded")
        .arg(m_parser.getInfo().fileName)
        .arg(m_parser.getInfo().width)
        .arg(m_parser.getInfo().height));

    updateTitleBarDocument();
    appendLog(QString("%1  %2\xc3\x97%3  %4")
                  .arg(m_parser.getInfo().fileName)
                  .arg(m_parser.getInfo().width)
                  .arg(m_parser.getInfo().height)
                  .arg(m_parser.getInfo().formatName),
              QStringLiteral("ok"));
}

void MainWindow::updateImageDisplay(const QImage &image)
{
    if (image.isNull()) {
        m_imageLabel->setPixmap(QPixmap());
        if (m_thumb) m_thumb->setImage(QImage());
        return;
    }

    m_imageLabel->setPixmap(QPixmap::fromImage(image));
    m_imageLabel->adjustSize();
    if (m_thumb) m_thumb->setImage(image);
}

void MainWindow::updateInfoPanel(const TextureInfo &info)
{
    // Win9x 属性表风格
    const QString cKey = "#4d4d4d";
    const QString cVal = "#000000";
    auto head = [&](const QString &t) {
        return QString("<div style='background:#c0c0c0;border-top:1px solid #ffffff;"
                       "border-bottom:1px solid #808080;color:#000080;font-weight:bold;"
                       "padding:2px 6px;margin:8px 0 3px;'>") + t + "</div>";
    };
    // 固定标签列宽并右对齐，保证所有取值从同一竖线起排 -> 文字精确对齐
    auto row = [&](const QString &k, const QString &v) {
        return QString("<tr><td width='92' align='right' valign='top' "
                       "style='padding:2px 10px 2px 0;color:") + cKey
            + ";white-space:nowrap;'>" + k
            + "</td><td style='padding:2px 0;color:" + cVal + ";'>" + v + "</td></tr>";
    };

    QString html;
    html += head(L("basic_info"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("file_name"), info.fileName);
    // 格式名 (技术标识符) + 按当前语言给出的说明
    {
        const QString fmtKey  = "fmt_" + info.formatName;
        const QString fmtDesc = L(fmtKey);
        html += row(L("format"), fmtDesc == fmtKey
            ? info.formatName
            : info.formatName + "  (" + fmtDesc + ")");
    }
    html += row(L("dimensions"), QString("%1 × %2").arg(info.width).arg(info.height));
    html += row(L("color_depth"), QString::number(info.colorDepth) + " " + L("unit_bit"));
    html += row(L("file_size"), QString::number(info.fileSize) + " " + L("unit_bytes"));
    html += row(L("header_size"), QString::number(info.headerSize) + " " + L("unit_bytes"));
    html += row(L("alpha_channel"), info.hasAlpha ? L("yes") : L("no"));
    html += "</table>";

    if (info.isAnimated) {
        html += head(L("animation_info"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        html += row(L("frame_count"), QString::number(info.frameCount));
        html += row(L("frame_height"), QString::number(info.frameHeight));
        html += "</table>";
    }

    if (info.usesClut || info.palCount > 0) {
        html += head(L("palette_info"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        if (info.usesClut)
            html += row(L("palette_file"), QFileInfo(info.clutFile).fileName());
        if (info.palCount > 0)
            html += row(L("pal_count"), QString::number(info.palCount));
        html += "</table>";
    }

    if (info.format == TextureFormat::SPR) {
        html += head(L("spr_label"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        html += row(L("frame_count"), QString::number(info.frameCount));
        html += row(L("pal_status"), m_parser.getPalPalettes().isEmpty() ? L("not_loaded") : L("loaded"));
        if (!m_parser.getPalPalettes().isEmpty())
            html += row(L("palettes"), QString::number(m_parser.getPalPalettes().size()));
        html += "</table>";
    }

    html += head(L("statistics"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("total_pixels"),
                QString::number(static_cast<qulonglong>(info.width) * info.height));
    if (info.fileSize > 0) {
        double bpp = (double)info.fileSize * 8.0 / (info.width * info.height);
        html += row(L("actual_bpp"), QString::number(bpp, 'f', 2) + " bpp");
    }
    html += "</table>";

    m_infoPanel->setHtml(html);

    // 贴图检视条同步
    if (m_thumbTarget) m_thumbTarget->setText(info.fileName);
    if (m_thumbSize) m_thumbSize->setText(QString("%1 \xc3\x97 %2").arg(info.width).arg(info.height));
    if (m_thumbFmt)  m_thumbFmt->setText(info.formatName);
}

void MainWindow::updateAnimationControls()
{
    const TextureInfo &info = m_parser.getInfo();
    bool hasAnimation = info.isAnimated && info.frameCount > 1;

    m_playPauseBtn->setEnabled(hasAnimation);
    m_stopBtn->setEnabled(hasAnimation);
    m_frameSlider->setEnabled(hasAnimation);

    if (hasAnimation) {
        m_frameSlider->setRange(0, info.frameCount - 1);
        m_frameSlider->setValue(0);
        m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(1).arg(info.frameCount));
    } else {
        m_frameSlider->setRange(0, 0);
        m_frameSlider->setValue(0);
        m_frameLabel->setText("0 / 0");
    }
}

void MainWindow::onZoomIn()
{
    m_zoomLevel *= ZOOM_FACTOR;
    m_scrollArea->setZoomLevel(m_zoomLevel);
}

void MainWindow::onZoomOut()
{
    m_zoomLevel /= ZOOM_FACTOR;
    m_scrollArea->setZoomLevel(m_zoomLevel);
}

void MainWindow::onFitToWindow()
{
    m_scrollArea->fitToWindow();
    m_zoomLevel = m_scrollArea->zoomLevel();
}

void MainWindow::onExportPng()
{
    QImage img;
    QString defaultName;
    if (m_modelMode) {
        if (!m_worldView) {
            QMessageBox::warning(this, L("export_failed"), L("no_image_to_export"));
            return;
        }
        // 模型模式: 导出当前 3D 世界的渲染帧
        img = m_worldView->grabFrame();
        defaultName = QFileInfo(m_modelPath).completeBaseName() + ".png";
    } else {
        img = m_parser.getImage(m_currentFrame);
        if (img.isNull()) {
            QMessageBox::warning(this, L("export_failed"), L("no_image_to_export"));
            return;
        }
        defaultName = QFileInfo(m_parser.getInfo().fileName).completeBaseName() + ".png";
    }

    QString filePath = QFileDialog::getSaveFileName(this, L("export_png"), defaultName, L("filter_png"));
    if (!filePath.isEmpty()) {
        if (img.save(filePath, "PNG")) {
            statusBar()->showMessage(L("msg_exported").arg(filePath));
        } else {
            QMessageBox::warning(this, L("export_failed"), L("msg_cannot_save").arg(filePath));
        }
    }
}

void MainWindow::onExportModel()
{
    // 只有加载了 .3D 模型才可导出
    if (!m_modelMode || m_model.objects.isEmpty()) {
        QMessageBox::warning(this, L("export_model_title"), L("no_model_to_export_hint"));
        statusBar()->showMessage(L("no_model_to_export"));
        return;
    }

    // 导出范围: 选中了某个模型就导出它, 否则导出全部
    bool single = (m_modelSelectedIndex >= 0 && m_modelSelectedIndex < m_model.objects.size());
    QString defaultName = QFileInfo(m_modelPath).completeBaseName();
    if (single) {
        const ModelObject &o = m_model.objects[m_modelSelectedIndex];
        defaultName += "_" + sanitizeFileName(
            o.name.isEmpty() ? L("unnamed_model") : o.name,
            QString::number(m_modelSelectedIndex));
    }
    defaultName += ".obj";

    QString filePath = QFileDialog::getSaveFileName(
        this, L("export_model_title"), defaultName, L("filter_obj"));
    if (filePath.isEmpty()) return;

    QFileInfo outInfo(filePath);
    const QString outDir = outInfo.absolutePath();
    const QString mtlName = outInfo.completeBaseName() + ".mtl";
    const QString baseDir = QFileInfo(m_modelPath).absolutePath();

    // ---- 收集本次导出的模型索引 ----
    QVector<int> indices;
    if (single) {
        indices << m_modelSelectedIndex;
    } else {
        for (int i = 0; i < m_model.objects.size(); ++i) indices << i;
    }

    // ---- 1. 写出贴图 (唯一纹理槽位 -> png), 建立 槽位->文件名 映射 ----
    QMap<int, QString> texFileNames;   // texture slot -> relative png file name
    int texCopied = 0, texMissing = 0;
    for (int objIdx : indices) {
        for (int slot : m_model.objects[objIdx].textureIndices()) {
            if (texFileNames.contains(slot)) continue;
            auto it = m_model.textures.find(slot);
            if (it == m_model.textures.end()) continue;
            const ModelTextureRef &ref = *it;
            // 复用纹理解析器把源贴图解码成 QImage
            const QString srcPath = resolveModelTexturePath(baseDir, ref.fileName);
            if (srcPath.isEmpty()) {
                texMissing++;
                continue;
            }
            TexParser tp;
            if (!tp.parseFile(srcPath) || tp.getImage(0).isNull()) {
                texMissing++;
                continue;
            }
            QString pngName = QString("tex_%1_%2.png")
                .arg(slot)
                .arg(QFileInfo(ref.fileName).completeBaseName());
            pngName = sanitizeFileName(pngName, QString("tex_%1").arg(slot));
            const QString pngPath = outDir + "/" + pngName;
            if (tp.getImage(0).save(pngPath, "PNG")) {
                texFileNames[slot] = pngName;
                texCopied++;
            } else {
                texMissing++;
            }
        }
    }

    // ---- 2. 写出 MTL ----
    {
        QFile mtl(outDir + "/" + mtlName);
        if (!mtl.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::warning(this, L("export_failed"), L("msg_cannot_save").arg(mtl.fileName()));
            return;
        }
        QTextStream ts(&mtl);
        ts << "# BeachLattice " << APP_VERSION << " - " << QFileInfo(m_modelPath).fileName() << "\n";
        for (auto it = texFileNames.constBegin(); it != texFileNames.constEnd(); ++it) {
            ts << "\nnewmtl tex" << it.key() << "\n";
            ts << "Ka 1.000 1.000 1.000\n";
            ts << "Kd 1.000 1.000 1.000\n";
            ts << "Ks 0.000 0.000 0.000\n";
            ts << "d 1.0\n";
            ts << "illum 1\n";
            ts << "map_Kd " << it.value() << "\n";
        }
        ts << "\nnewmtl untextured\n";
        ts << "Ka 0.600 0.600 0.600\n";
        ts << "Kd 0.600 0.600 0.600\n";
        ts << "Ks 0.000 0.000 0.000\n";
        ts << "illum 0\n";
        mtl.close();
    }

    // ---- 3. 写出 OBJ ----
    QFile obj(filePath);
    if (!obj.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, L("export_failed"), L("msg_cannot_save").arg(filePath));
        return;
    }
    QTextStream os(&obj);
    os << "# BeachLattice " << APP_VERSION << " - Wavefront OBJ export\n";
    os << "# source: " << QFileInfo(m_modelPath).fileName() << "\n";
    os << "mtllib " << mtlName << "\n";

    ObjCounters c;
    int written = 0;
    for (int objIdx : indices) {
        const ModelObject &o = m_model.objects[objIdx];
        os << "\no " << sanitizeFileName(
            o.name.isEmpty() ? ("model_" + QString::number(objIdx)) : o.name,
            "model_" + QString::number(objIdx)) << "\n";
        int partNo = 0;
        for (const ModelPart &p : o.parts) {
            if (p.polygons.isEmpty()) continue;
            // 材质归属
            if (p.textureIndex >= 0 && texFileNames.contains(p.textureIndex))
                os << "usemtl tex" << p.textureIndex << "\n";
            else
                os << "usemtl untextured\n";
            // 组名
            QString gName = p.name.isEmpty() ? (p.polyType + "_" + QString::number(partNo)) : p.name;
            os << "g " << sanitizeFileName(gName, "part") << "\n";
            writePartGeometry(os, p, c);
            partNo++;
        }
        written++;
    }
    obj.close();

    // ---- 4. 汇报 ----
    QString msg = single
        ? L("export_model_scope_one").arg(QFileInfo(filePath).fileName())
        : L("export_model_scope_all").arg(written);
    if (texCopied > 0) msg += "\n" + L("export_model_textures").arg(texCopied);
    if (texMissing > 0) msg += "\n" + L("export_model_skipped").arg(texMissing);

    statusBar()->showMessage(L("msg_model_exported").arg(QFileInfo(filePath).fileName()));
    QMessageBox::information(this, L("export_model_title"), msg);
}

void MainWindow::onPlayPause()
{
    if (m_isPlaying) {
        m_animTimer->stop();
        m_isPlaying = false;
        m_playPauseBtn->setText(L("play"));
    } else {
        if (m_parser.getFrameCount() <= 1) return;
        m_isPlaying = true;
        m_playPauseBtn->setText(L("pause"));
        m_animTimer->start();
    }
}

void MainWindow::onStop()
{
    m_animTimer->stop();
    m_isPlaying = false;
    m_playPauseBtn->setText(L("play"));
    m_currentFrame = 0;
    m_frameSlider->setValue(0);

    QImage img = m_parser.getImage(0);
    updateImageDisplay(img);
    m_scrollArea->setOriginalImage(img);
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(1).arg(m_parser.getFrameCount()));
}

void MainWindow::onFrameChanged(int value)
{
    m_currentFrame = value;
    QImage img = m_parser.getFrame(value);
    if (!img.isNull()) {
        updateImageDisplay(img);
        m_scrollArea->setOriginalImage(img);
    }
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(value + 1).arg(m_parser.getFrameCount()));
}

void MainWindow::onAnimationTick()
{
    int totalFrames = m_parser.getFrameCount();
    if (totalFrames <= 1) return;

    m_currentFrame = (m_currentFrame + 1) % totalFrames;
    m_frameSlider->blockSignals(true);
    m_frameSlider->setValue(m_currentFrame);
    m_frameSlider->blockSignals(false);

    QImage img = m_parser.getFrame(m_currentFrame);
    if (!img.isNull()) {
        updateImageDisplay(img);
        m_scrollArea->setOriginalImage(img);
    }
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(m_currentFrame + 1).arg(totalFrames));
}

void MainWindow::onLanguageEnglish()
{
    Localization::instance().loadLanguage("en");
    m_langEnAct->setChecked(true);
    m_langZhAct->setChecked(false);
    retranslateUI();
}

void MainWindow::onLanguageChinese()
{
    Localization::instance().loadLanguage("zh");
    m_langEnAct->setChecked(false);
    m_langZhAct->setChecked(true);
    retranslateUI();
}

void MainWindow::onAbout()
{
    QString aboutText = QString(
        "<h2>BeachLattice</h2>"
        "<p><b>%1:</b> %2</p>"
        "<p><b>%3:</b> %4</p>"
        "<p><b>%5:</b> CLUT, RGB, RMAP8, TMAP8, TMAP32, HMAP</p>"
        "<p>%6</p>"
    ).arg(L("version")).arg(APP_VERSION)
     .arg(L("author")).arg(L("author_name"))
     .arg(L("supported_formats"))
     .arg(L("drag_files_to_view"));

    QMessageBox::about(this, L("about"), aboutText);
}

void MainWindow::updateTexStatLabel()
{
    if (!m_hudTex)
        return;
    if (m_texTotal <= 0) {
        m_hudTex->clear();
        return;
    }
    m_hudTex->setText(QString("%1 %2/%3")
                          .arg(L("model_textures_label"))
                          .arg(m_texLoaded).arg(m_texTotal));
}

void MainWindow::retranslateUI()
{
    setWindowTitle(L("app_title"));
    updateTitleBarDocument();

    // 菜单标题
    m_fileMenu->setTitle(L("menu_file"));
    m_viewMenu->setTitle(L("menu_view"));
    m_toolMenu->setTitle(L("menu_tools"));
    m_langMenu->setTitle(L("language"));
    m_helpMenu->setTitle(L("menu_help"));

    m_exitAct->setText(L("exit"));
    m_openFileAct->setText(L("open_file"));
    m_openDirAct->setText(L("open_directory"));
    m_zoomInAct->setText(L("zoom_in"));
    m_zoomOutAct->setText(L("zoom_out"));
    m_fitWindowAct->setText(L("fit_window"));
    m_exportPngAct->setText(L("export_png"));
    m_exportModelAct->setText(L("export_model"));
    m_aboutAct->setText(L("about"));
    if (m_wireAct) m_wireAct->setText(L("world_wireframe"));
    if (m_selOnlyAct) m_selOnlyAct->setText(L("world_selected_only"));

    // 面板标题
    if (m_assetsTitle)
        m_assetsTitle->setText(m_modelMode ? L("models_list") : L("panel_assets"));
    if (m_stageTitle)    m_stageTitle->setText(L("panel_stage"));
    if (m_inspTitle)     m_inspTitle->setText(L("panel_inspector"));
    if (m_texStripTitle) m_texStripTitle->setText(L("tex_inspect"));
    if (m_logTitle)      m_logTitle->setText(L("log_title"));

    // 贴图检视条元数据标签
    const char *metaKeyNames[] = { "meta_target", "meta_size", "meta_format" };
    for (int i = 0; i < m_metaKeys.size() && i < 3; ++i)
        m_metaKeys[i]->setText(L(metaKeyNames[i]));

    // 舞台工具按钮
    m_worldResetBtn->setText(L("world_reset"));
    m_worldWireBtn->setText(L("world_wireframe"));
    m_worldSelBtn->setText(L("world_selected_only"));

    if (!m_isPlaying) {
        m_playPauseBtn->setText(L("play"));
    } else {
        m_playPauseBtn->setText(L("pause"));
    }
    m_stopBtn->setText(L("stop"));

    updateTexStatLabel();

    // 空态提示
    if (m_previewStack && m_previewStack->currentIndex() == PAGE_HINT
        && m_parser.getInfo().fileName.isEmpty() && !m_modelMode) {
        m_hintLabel->setText(L("drag_hint"));
    }

    // Refresh info panel
    if (m_modelMode && m_modelSelectedIndex >= 0 && m_modelSelectedIndex < m_model.objects.size()) {
        updateModelInfoPanel(m_model.objects[m_modelSelectedIndex], QFileInfo(m_modelPath).absolutePath());
    } else if (!m_parser.getInfo().fileName.isEmpty()) {
        updateInfoPanel(m_parser.getInfo());
    }
}

#include "mainwindow.moc"
