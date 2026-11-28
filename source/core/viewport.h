// GL window rectangles -> PICA framebuffer rectangles (pure, host-testable).
//
// The 3DS screens are portrait framebuffers (top: 240 x 400) shown sideways. With the clip-space
// quarter turn of picaClipFix (x' = y, y' = -x), GPU x runs along the screen's vertical axis
// from its bottom and GPU y along the horizontal axis from its right edge:
//     gpu.x = y * s,  gpu.y = (winW - (x + w)) * s,  gpu.w = h * s,  gpu.h = w * s
// (s = 2 with SSAA). Framebuffer objects (textures) are not rotated: GPU = GL coordinates.
#pragma once

namespace gl3ds {

struct FbGeom {
    bool rotated;
    int fbW, fbH;  // GPU framebuffer size
    int scale;     // supersampling factor (rotated screens only)
};

struct GpuRect { int x, y, w, h; };

inline GpuRect mapWindowRect(const FbGeom& g, int x, int y, int w, int h) {
    GpuRect r;
    if (g.rotated) {
        int winW = g.fbH / g.scale;
        r.x = y * g.scale;
        r.y = (winW - (x + w)) * g.scale;
        r.w = h * g.scale;
        r.h = w * g.scale;
    } else {
        r.x = x; r.y = y; r.w = w; r.h = h;
    }
    return r;
}

// Clamps to [0, fbW] x [0, fbH]; false when empty.
inline bool clampRect(GpuRect* r, int fbW, int fbH) {
    int x0 = r->x < 0 ? 0 : r->x, y0 = r->y < 0 ? 0 : r->y;
    int x1 = r->x + r->w, y1 = r->y + r->h;
    if (x1 > fbW) x1 = fbW;
    if (y1 > fbH) y1 = fbH;
    if (x1 <= x0 || y1 <= y0) return false;
    r->x = x0; r->y = y0; r->w = x1 - x0; r->h = y1 - y0;
    return true;
}

}  // namespace gl3ds
