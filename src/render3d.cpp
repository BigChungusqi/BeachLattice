#include "render3d.h"

#include "rasterizer.h"
#include "vector3D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace bl_detail {

// ortiz' Rasterizer::gammaAdjust() does clamp(n*255,0,255) followed by a
// gamma-2.2 lookup, i.e. it expects *linear* fragment values in 0..1.
// bl::Image stores sRGB bytes, so decode them back to linear here; the
// engine's gamma pass restores the original sRGB value. No extra gamma work
// is done in the shader itself.
static float srgbToLinear(uint8_t v) {
    static const std::array<float, 256> lut = [] {
        std::array<float, 256> a{};
        for (int i = 0; i < 256; ++i) a[i] = std::pow(i / 255.0f, 2.2f);
        return a;
    }();
    return lut[v];
}

// Custom IShader: samples the current bl::Image texture using UVs
// interpolated from the three triangle vertices.
struct BlShader : IShader {
    const bl::Image *texture = nullptr;
    bool hasTexture = false;
    Vector3f flat{0.6f, 0.6f, 0.6f}; // linear 0..1
    Vector3f uv[3];

    // drawTriangles() does NOT call vertex(); the renderer sets per-triangle
    // vertex data explicitly before invoking it.
    void setTriangle(const Vector3f &u0, const Vector3f &u1, const Vector3f &u2) {
        uv[0] = u0;
        uv[1] = u1;
        uv[2] = u2;
    }

    Vector3f vertex(const Vector3f &v, const Vector3f &, const Vector3f &tv,
                    const Vector3f &, int index, const Vector3f &) override {
        uv[index] = tv;
        return v;
    }

    // u = lambda1, v = lambda2, lambda0 = 1-u-v (perspective-correct
    // barycentric coordinates supplied by ortiz).
    Vector3f fragment(float u, float v) override {
        if (hasTexture && texture && !texture->isNull()) {
            const float l0 = 1.0f - u - v;
            const float fu = l0 * uv[0].x + u * uv[1].x + v * uv[2].x;
            const float fv = l0 * uv[0].y + u * uv[1].y + v * uv[2].y;
            int tx = int(fu);
            int ty = int(fv);
            tx = std::max(0, std::min(texture->w - 1, tx));
            ty = std::max(0, std::min(texture->h - 1, ty));
            const uint32_t c = texture->at(tx, ty);
            return Vector3f(srgbToLinear(uint8_t(bl::red(c))),
                            srgbToLinear(uint8_t(bl::green(c))),
                            srgbToLinear(uint8_t(bl::blue(c))));
        }
        return flat;
    }
};

} // namespace bl_detail

Render3D::Render3D(int width, int height)
    : m_w(std::max(1, width)), m_h(std::max(1, height)),
      m_frame(m_w, m_h, 0xFF101820u),
      m_azimDeg(30.0f), m_elevDeg(20.0f), m_distance(200.0),
      m_cx(0.0f), m_cy(0.0f), m_cz(0.0f), m_radius(50.0f),
      m_wireframe(false), m_bg(0xFF101820u) {
    initBuffers();
    clear(m_bg);
}

Render3D::~Render3D() = default;

void Render3D::initBuffers() {
    m_pixels.reset(new Buffer<uint32_t>(m_w, m_h, new uint32_t[size_t(m_w) * m_h]));
    m_zbuf.reset(new Buffer<float>(m_w, m_h, new float[size_t(m_w) * m_h]));
    m_shader.reset(new bl_detail::BlShader());
}

void Render3D::resize(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    if (w == m_w && h == m_h) return;
    m_w = w;
    m_h = h;
    m_frame = bl::Image(m_w, m_h, m_bg);
    initBuffers();
    clear(m_bg);
}

void Render3D::setCamera(float azimuthDeg, float elevationDeg, double distance,
                         float cx, float cy, float cz, float radius) {
    m_azimDeg = azimuthDeg;
    m_elevDeg = elevationDeg;
    m_distance = distance > 0.0 ? distance : 1.0;
    m_cx = cx; m_cy = cy; m_cz = cz;
    m_radius = radius > 0.0f ? radius : 1.0f;
}

void Render3D::clear(uint32_t bg) {
    m_bg = bg;
    m_frame.fill(bg);
    for (int y = 0; y < m_h; ++y)
        for (int x = 0; x < m_w; ++x)
            (*m_pixels)(x, y) = bg;
    m_zbuf->clear(); // float branch -> 0.0f
}

void Render3D::draw(const std::vector<ModelObject *> &objects,
                    const std::map<int, bl::Image *> &textures) {
    if (m_w < 2 || m_h < 2) return;
    clear(m_bg);

    const double az = double(m_azimDeg) * (M_PI / 180.0);
    const double el = double(m_elevDeg) * (M_PI / 180.0);
    const float ca = float(std::cos(az)), sa = float(std::sin(az));
    const float ce = float(std::cos(el)), se = float(std::sin(el));
    const float dist = float(m_distance);

    // Never clamp depth: clip against the near plane instead (see below).
    const float nearD = std::max(1e-3f, std::min(m_radius * 0.01f, dist * 0.1f));
    const float invTan = 1.0f / std::tan(float(60.0 * M_PI / 180.0) * 0.5f);
    const float sx = invTan * (float(m_h) / float(m_w));
    const float sy = invTan;

    // Camera-space vertex: x,y after both rotations, depth = distance - z2.
    struct CVert { float x, y, z, depth, u, v; };

    auto toCamera = [&](const Vertex &vt) {
        const float x = vt.x - m_cx, y = vt.y - m_cy, z = vt.z - m_cz;
        const float x1 = x * ca + z * sa;
        const float z1 = -x * sa + z * ca;
        const float y2 = y * ce - z1 * se;
        const float z2 = y * se + z1 * ce;
        CVert c;
        c.x = x1; c.y = y2; c.z = z2;
        c.depth = dist - z2;
        c.u = vt.u; c.v = vt.v;
        return c;
    };

    // Sutherland-Hodgman clip at depth >= nearD (linear in camera space).
    auto clipNear = [&](const std::vector<CVert> &in) {
        std::vector<CVert> out;
        const size_t n = in.size();
        out.reserve(n + 3);
        for (size_t i = 0; i < n; ++i) {
            const CVert &a = in[i];
            const CVert &b = in[(i + 1) % n];
            const bool ain = a.depth >= nearD;
            const bool bin = b.depth >= nearD;
            if (ain) out.push_back(a);
            if (ain != bin) {
                const float t = (nearD - a.depth) / (b.depth - a.depth);
                CVert c;
                c.x = a.x + (b.x - a.x) * t;
                c.y = a.y + (b.y - a.y) * t;
                c.z = a.z + (b.z - a.z) * t;
                c.depth = nearD;
                c.u = a.u + (b.u - a.u) * t;
                c.v = a.v + (b.v - a.v) * t;
                out.push_back(c);
            }
        }
        return out;
    };

    // Project to NDC: x,y in [-1,1], z in (0,1] (larger = nearer), w = depth.
    auto project = [&](const CVert &c, Vector3f &o) {
        o.x = sx * c.x / c.depth;
        o.y = sy * c.y / c.depth;
        o.z = nearD / c.depth;
        o.w = c.depth;
    };

    auto edge2 = [](const Vector3f &a, const Vector3f &b, const Vector3f &c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };

    // Wireframe line with depth test. ortiz' drawWireFrame/drawLine uses a
    // different y convention than drawTriangles, so lines are drawn directly
    // in the Buffer's lower-left-origin coordinate system.
    auto writeLine = [&](const Vector3f &a, const Vector3f &b, uint32_t col) {
        const int x0 = int(std::lround((a.x + 1.0f) * m_w * 0.5f));
        const int y0 = int(std::lround((a.y + 1.0f) * m_h * 0.5f));
        const int x1 = int(std::lround((b.x + 1.0f) * m_w * 0.5f));
        const int y1 = int(std::lround((b.y + 1.0f) * m_h * 0.5f));
        const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
        if (steps == 0) return;
        for (int i = 0; i <= steps; ++i) {
            const float t = float(i) / float(steps);
            const int x = int(std::lround(x0 + (x1 - x0) * t));
            const int y = int(std::lround(y0 + (y1 - y0) * t));
            if (x < 0 || y < 0 || x >= m_w || y >= m_h) continue;
            const float z = a.z + (b.z - a.z) * t;
            if (z > (*m_zbuf)(x, y)) {
                (*m_zbuf)(x, y) = z;
                (*m_pixels)(x, y) = col;
            }
        }
    };

    for (const ModelObject *obj : objects) {
        if (!obj) continue;
        for (const ModelPart &part : obj->parts) {
            const bl::Image *tex = nullptr;
            if (part.textureIndex >= 0) {
                auto it = textures.find(part.textureIndex);
                if (it != textures.end() && it->second && !it->second->isNull())
                    tex = it->second;
            }

            uint8_t cr = 150, cg = 150, cb = 150;
            if (part.textureIndex >= 0) {
                cr = uint8_t(120 + ((part.textureIndex * 53) % 110));
                cg = uint8_t(120 + ((part.textureIndex * 97) % 110));
                cb = uint8_t(130 + ((part.textureIndex * 31) % 110));
            } else {
                const std::string pt = bl::lower(part.polyType);
                if (pt.find("bound") != std::string::npos) {
                    cr = 90; cg = 90; cb = 100;
                } else if (pt.find("coll") != std::string::npos) {
                    cr = 110; cg = 100; cb = 90;
                }
            }

            m_shader->texture = tex;
            m_shader->hasTexture = (tex != nullptr);
            m_shader->flat = Vector3f(bl_detail::srgbToLinear(cr),
                                      bl_detail::srgbToLinear(cg),
                                      bl_detail::srgbToLinear(cb));
            const uint32_t lineCol = bl::rgb(cr, cg, cb);

            for (const std::vector<Vertex> &poly : part.polygons) {
                if (poly.size() < 3) continue;
                std::vector<CVert> cam;
                cam.reserve(poly.size());
                for (const Vertex &vt : poly) cam.push_back(toCamera(vt));

                const std::vector<CVert> clipped = clipNear(cam);
                if (clipped.size() < 3) continue;

                // Fan triangulation of the (possibly clipped) polygon.
                for (size_t t = 1; t + 1 < clipped.size(); ++t) {
                    Vector3f v[3], uv[3];
                    project(clipped[0], v[0]);
                    project(clipped[t], v[1]);
                    project(clipped[t + 1], v[2]);
                    uv[0] = Vector3f(clipped[0].u, clipped[0].v, 0.0f);
                    uv[1] = Vector3f(clipped[t].u, clipped[t].v, 0.0f);
                    uv[2] = Vector3f(clipped[t + 1].u, clipped[t + 1].v, 0.0f);

                    float area = edge2(v[0], v[1], v[2]);
                    if (std::abs(area) < 1e-9f) continue;
                    // drawTriangles() culls area <= 0; draw both faces so
                    // inconsistently wound .3D polygons do not disappear.
                    if (area < 0.0f) {
                        std::swap(v[1], v[2]);
                        std::swap(uv[1], uv[2]);
                    }

                    if (m_wireframe) {
                        writeLine(v[0], v[1], lineCol);
                        writeLine(v[1], v[2], lineCol);
                        writeLine(v[0], v[2], lineCol);
                    } else {
                        m_shader->setTriangle(uv[0], uv[1], uv[2]);
                        Rasterizer::drawTriangles(v, *m_shader,
                                                  m_pixels.get(), m_zbuf.get());
                    }
                }
            }
        }
    }

    // Buffer origin is lower-left with y up; bl::Image is top-down.
    // Copy through Buffer::operator() so the y axis is flipped exactly once.
    for (int by = 0; by < m_h; ++by) {
        const int iy = m_h - 1 - by;
        for (int bx = 0; bx < m_w; ++bx)
            m_frame.at(bx, iy) = (*m_pixels)(bx, by);
    }
}
