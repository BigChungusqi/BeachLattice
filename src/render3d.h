#pragma once
// Render3D - renders BeachLattice .3D model objects with the ortiz
// software rasterizer. No Qt, no SDL2 (only the ortiz_compat/SDL.h shim).

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include "bl_types.h"
#include "modelparser.h"
#include "buffer.h"

namespace bl_detail {
struct BlShader; // defined in render3d.cpp
}

// Owns the pixel/z buffers and drives Rasterizer::drawTriangles for every
// triangle of every model part. The final image is exposed as a bl::Image.
class Render3D {
public:
    explicit Render3D(int width, int height);
    ~Render3D();

    void resize(int w, int h);

    // Angles are in degrees. distance / center / radius are in model units.
    void setCamera(float azimuthDeg, float elevationDeg, double distance,
                   float cx, float cy, float cz, float radius);

    void setWireframe(bool on) { m_wireframe = on; }
    void clear(uint32_t bg = 0xFF101820u);

    // objects: the model objects to draw.
    // textures: slot -> decoded RGBA image (nullptr / null image = flat color).
    void draw(const std::vector<ModelObject *> &objects,
              const std::map<int, bl::Image *> &textures);

    const bl::Image &framebuffer() const { return m_frame; }

private:
    void initBuffers();

    int m_w, m_h;
    bl::Image m_frame;
    std::unique_ptr<Buffer<uint32_t>> m_pixels;
    std::unique_ptr<Buffer<float>> m_zbuf;
    std::unique_ptr<bl_detail::BlShader> m_shader;

    float m_azimDeg, m_elevDeg;
    double m_distance;
    float m_cx, m_cy, m_cz, m_radius;
    bool m_wireframe;
    uint32_t m_bg;
};
