#pragma once
// Minimal SDL.h substitute for the SDL calls used by ortiz-software-renderer's
// core pipeline. No SDL2 dependency. Colors are packed ARGB8888.
#include <cstdint>
#include <cstddef>
#include <chrono>
#include <cmath>
#include <cstring>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using Uint8 = uint8_t;
using Uint16 = uint16_t;
using Uint32 = uint32_t;
using Sint32 = int32_t;

static const Uint32 SDL_PIXELFORMAT_RGB888 = 0;

struct SDL_PixelFormat {};
struct SDL_Surface {};
struct SDL_Window {};

inline const SDL_PixelFormat *SDL_AllocFormat(Uint32) {
    static const SDL_PixelFormat fmt;
    return &fmt;
}
inline void SDL_FreeFormat(SDL_PixelFormat *) {}

inline Uint32 SDL_MapRGBA(const SDL_PixelFormat *, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    return (Uint32(a) << 24) | (Uint32(r) << 16) | (Uint32(g) << 8) | Uint32(b);
}
inline Uint32 SDL_MapRGB(const SDL_PixelFormat *f, Uint8 r, Uint8 g, Uint8 b) {
    return SDL_MapRGBA(f, r, g, b, 255);
}
inline Uint32 SDL_GetTicks() {
    using namespace std::chrono;
    return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
inline void SDL_Delay(Uint32 ms) {
    // Caller-side only; kept for source compatibility, never used by core renderer.
    (void)ms;
}
