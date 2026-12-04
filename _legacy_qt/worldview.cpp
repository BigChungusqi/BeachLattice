#include "worldview.h"

#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QtMath>
#include <cmath>

namespace {

inline double edge2(double ax, double ay, double bx, double by, double cx, double cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Projected screen vertex with perspective-correct texture coordinates.
struct SV {
    double sx, sy;     // screen pixel
    double depth;      // camera depth (>0 in front)
    double A;          // 1/depth (larger = nearer)
    double Bu, Bv;     // u/depth, v/depth
};

SV project(const Vertex &v, double ca, double sa, double ce, double se,
           const QVector3D &ctr, double dist, double f, int W, int H)
{
    double x = v.x - ctr.x(), y = v.y - ctr.y(), z = v.z - ctr.z();
    // rotate around Y (azimuth)
    double x1 =  x * ca + z * sa;
    double z1 = -x * sa + z * ca;
    double y1 =  y;
    // rotate around X (elevation)
    double y2 = y1 * ce - z1 * se;
    double z2 = y1 * se + z1 * ce;
    double x2 = x1;
    double depth = dist - z2;
    if (depth < 1.0) depth = 1.0;
    double A = 1.0 / depth;
    SV s;
    s.sx = W * 0.5 + f * x2 / depth;
    s.sy = H * 0.5 - f * y2 / depth;
    s.depth = depth;
    s.A = A;
    s.Bu = v.u * A;
    s.Bv = v.v * A;
    return s;
}

inline void plot(QImage &frame, QVector<float> &zbuf, int W, int H,
                 int x, int y, double A, QRgb col)
{
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    int idx = y * W + x;
    if (A <= zbuf[idx]) return;       // farther (nearer => larger A)
    zbuf[idx] = (float)A;
    *(quint32 *)(frame.scanLine(y) + x * 4) = 0xFF000000u
        | ((quint32)qRed(col) << 16) | ((quint32)qGreen(col) << 8) | (quint32)qBlue(col);
}

void drawTri(const SV &p0, const SV &p1, const SV &p2,
             const QImage *tex, int tw, int th, QRgb flat,
             double fogNear, double fogFar, QRgb bg,
             QImage &frame, QVector<float> &zbuf, int W, int H)
{
    double area = edge2(p0.sx, p0.sy, p1.sx, p1.sy, p2.sx, p2.sy);
    if (std::abs(area) < 1e-9) return;

    double minx = qMin(qMin(p0.sx, p1.sx), p2.sx);
    double maxx = qMax(qMax(p0.sx, p1.sx), p2.sx);
    double miny = qMin(qMin(p0.sy, p1.sy), p2.sy);
    double maxy = qMax(qMax(p0.sy, p1.sy), p2.sy);
    int x0 = clampi((int)floor(minx), 0, W - 1);
    int x1 = clampi((int)ceil (maxx), 0, W - 1);
    int y0 = clampi((int)floor(miny), 0, H - 1);
    int y1 = clampi((int)ceil (maxy), 0, H - 1);

    for (int y = y0; y <= y1; ++y) {
        double py = y + 0.5;
        for (int x = x0; x <= x1; ++x) {
            double px = x + 0.5;
            double w0 = edge2(p1.sx, p1.sy, p2.sx, p2.sy, px, py) / area;
            double w1 = edge2(p2.sx, p2.sy, p0.sx, p0.sy, px, py) / area;
            double w2 = edge2(p0.sx, p0.sy, p1.sx, p1.sy, px, py) / area;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;

            double A = w0 * p0.A + w1 * p1.A + w2 * p2.A;
            if (A <= 0) continue;
            double invA = 1.0 / A;
            double u = (w0 * p0.Bu + w1 * p1.Bu + w2 * p2.Bu) * invA;
            double v = (w0 * p0.Bv + w1 * p1.Bv + w2 * p2.Bv) * invA;

            QRgb col = flat;
            if (tex) {
                int tx = clampi((int)floor(u), 0, tw - 1);
                int ty = clampi((int)floor(v), 0, th - 1);
                quint32 val = *(const quint32 *)(tex->constScanLine(ty) + tx * 4);
                col = qRgb((val >> 16) & 0xFF, (val >> 8) & 0xFF, val & 0xFF);
            }
            // distance fog for depth perception
            double d = 1.0 / A;
            double t = (d - fogNear) / (fogFar - fogNear);
            if (t < 0) t = 0; else if (t > 1) t = 1;
            t *= 0.75;
            int r = (int)(qRed(col)   * (1 - t) + qRed(bg)   * t);
            int g = (int)(qGreen(col) * (1 - t) + qGreen(bg) * t);
            int b = (int)(qBlue(col)  * (1 - t) + qBlue(bg)  * t);
            plot(frame, zbuf, W, H, x, y, A, qRgb(r, g, b));
        }
    }
}

void drawLineW(const SV &a, const SV &b, QRgb col,
               QImage &frame, QVector<float> &zbuf, int W, int H)
{
    int steps = (int)(qMax(qAbs(b.sx - a.sx), qAbs(b.sy - a.sy))) + 1;
    for (int i = 0; i <= steps; ++i) {
        double t = (double)i / steps;
        double sx = a.sx + (b.sx - a.sx) * t;
        double sy = a.sy + (b.sy - a.sy) * t;
        double A  = a.A  + (b.A  - a.A)  * t;
        plot(frame, zbuf, W, H, (int)(sx + 0.5), (int)(sy + 0.5), A, col);
    }
}

} // namespace

WorldView::WorldView(const Model3D &model, const QString &baseDir, QWidget *parent)
    : QWidget(parent), m_model(model), m_baseDir(baseDir)
{
    setMinimumSize(320, 240);
    setMouseTracking(true);
    buildTextures();
    computeBounds();
}

void WorldView::buildTextures()
{
    // 贴图与 .3D 同目录: 逐槽位在该目录下定位并解析。
    for (auto it = m_model.textures.begin(); it != m_model.textures.end(); ++it) {
        const int idx = it.key();
        const ModelTextureRef &r = it.value();

        QString path = resolveModelTexturePath(m_baseDir, r.fileName);
        if (path.isEmpty())
            path = resolveModelTexturePath(m_baseDir, r.reflectanceFile); // 退化: 只有反射贴图
        if (path.isEmpty()) {
            m_textures[idx] = QImage();
            continue;
        }

        // CLUT 同样按 .3D 目录解析; .3D 未记录时留空, 交给解析器自动匹配。
        QString clut;
        if (!r.clutFile.isEmpty())
            clut = resolveModelTexturePath(m_baseDir, r.clutFile);

        TexParser p;
        QImage img;
        if (p.parseFile(path, clut))
            img = p.getImage(0);
        m_textures[idx] = img.isNull() ? QImage()
                                      : img.convertToFormat(QImage::Format_RGB32);
    }
}

int WorldView::loadedTextureCount() const
{
    int n = 0;
    for (auto it = m_textures.begin(); it != m_textures.end(); ++it)
        if (!it->isNull())
            ++n;
    return n;
}

void WorldView::computeBounds()
{
    float mnX = 1e30f, mxX = -1e30f, mnY = 1e30f, mxY = -1e30f, mnZ = 1e30f, mxZ = -1e30f;
    bool any = false;
    for (const ModelObject &obj : m_model.objects)
        for (const ModelPart &part : obj.parts)
            for (const QVector<Vertex> &poly : part.polygons)
                for (const Vertex &vt : poly) {
                    if (vt.x < mnX) mnX = vt.x; if (vt.x > mxX) mxX = vt.x;
                    if (vt.y < mnY) mnY = vt.y; if (vt.y > mxY) mxY = vt.y;
                    if (vt.z < mnZ) mnZ = vt.z; if (vt.z > mxZ) mxZ = vt.z;
                    any = true;
                }
    if (!any) { m_center = QVector3D(0, 0, 0); m_radius = 1000; m_dist = 3000; return; }
    m_center = QVector3D((mnX + mxX) / 2, (mnY + mxY) / 2, (mnZ + mxZ) / 2);
    double dx = mxX - mnX, dy = mxY - mnY, dz = mxZ - mnZ;
    m_radius = 0.5 * std::sqrt(dx * dx + dy * dy + dz * dz);
    if (m_radius < 1) m_radius = 1;
    m_dist = m_radius * 2.2;
}

void WorldView::render()
{
    int W = width(), H = height();
    if (W < 2 || H < 2) return;
    if (m_frame.size() != QSize(W, H))
        m_frame = QImage(W, H, QImage::Format_RGB32);
    m_frame.fill(qRgb(16, 19, 28));   // void background

    QVector<float> zbuf(W * H);
    for (int i = 0; i < zbuf.size(); ++i) zbuf[i] = -1e30f;

    double fov = 60.0 * 3.141592653589793 / 180.0;
    double f = (H * 0.5) / std::tan(fov * 0.5);
    double ca = std::cos(m_azim), sa = std::sin(m_azim);
    double ce = std::cos(m_elev), se = std::sin(m_elev);
    QRgb bg = qRgb(0x10, 0x13, 0x1C);
    double fogNear = m_radius * 0.5;
    double fogFar  = m_radius * 5.0;

    for (int oi = 0; oi < m_model.objects.size(); ++oi) {
        const ModelObject &obj = m_model.objects[oi];
        if (m_selectedOnly && m_focus >= 0 && oi != m_focus) continue;
        for (const ModelPart &part : obj.parts) {
            const QImage *tex = nullptr;
            int tw = 0, th = 0;
            if (part.textureIndex >= 0) {
                auto it = m_textures.find(part.textureIndex);
                if (it != m_textures.end() && !it->isNull()) {
                    tex = &(*it); tw = tex->width(); th = tex->height();
                }
            }
            QRgb flat = qRgb(120 + ((part.textureIndex * 53) % 110),
                             120 + ((part.textureIndex * 97) % 110),
                             130 + ((part.textureIndex * 31) % 110));
            for (const QVector<Vertex> &poly : part.polygons) {
                int n = poly.size();
                if (n < 3) continue;
                if (m_wireframe) {
                    for (int e = 0; e < n; ++e) {
                        SV a = project(poly[e], ca, sa, ce, se, m_center, m_dist, f, W, H);
                        SV b = project(poly[(e + 1) % n], ca, sa, ce, se, m_center, m_dist, f, W, H);
                        drawLineW(a, b, flat, m_frame, zbuf, W, H);
                    }
                    continue;
                }
                for (int t = 1; t < n - 1; ++t) {
                    SV s0 = project(poly[0],    ca, sa, ce, se, m_center, m_dist, f, W, H);
                    SV s1 = project(poly[t],    ca, sa, ce, se, m_center, m_dist, f, W, H);
                    SV s2 = project(poly[t + 1], ca, sa, ce, se, m_center, m_dist, f, W, H);
                    drawTri(s0, s1, s2, tex, tw, th, flat, fogNear, fogFar, bg, m_frame, zbuf, W, H);
                }
            }
        }
    }
}

void WorldView::paintEvent(QPaintEvent *)
{
    render();
    QPainter p(this);
    p.drawImage(0, 0, m_frame);
}

void WorldView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) {
        m_dragging = true;
        m_lastMouse = e->pos();
    }
}

void WorldView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_dragging) {
        int dx = e->pos().x() - m_lastMouse.x();
        int dy = e->pos().y() - m_lastMouse.y();
        m_azim -= dx * 0.01;
        m_elev += dy * 0.01;
        if (m_elev >  1.5) m_elev =  1.5;
        if (m_elev < -1.5) m_elev = -1.5;
        m_lastMouse = e->pos();
        update();
    }
}

void WorldView::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) m_dragging = false;
}

void WorldView::wheelEvent(QWheelEvent *e)
{
    double factor = std::exp(-e->angleDelta().y() * 0.001);
    m_dist *= factor;
    double lo = m_radius * 0.2, hi = m_radius * 30.0;
    if (m_dist < lo) m_dist = lo;
    if (m_dist > hi) m_dist = hi;
    update();
}

void WorldView::resizeEvent(QResizeEvent *) { update(); }

void WorldView::setFocusModel(int index) { m_focus = index; update(); }
void WorldView::setSelectedOnly(bool on) { m_selectedOnly = on; update(); }
void WorldView::setWireframe(bool on)     { m_wireframe = on; update(); }
void WorldView::resetView()
{
    m_azim = 0.6; m_elev = 0.35; m_dist = m_radius * 2.2; update();
}

QImage WorldView::grabFrame()
{
    render();
    return m_frame.copy();
}
