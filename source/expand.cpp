// Fixed-function primitives the PICA200 rasterizer does not have, expanded on the CPU into
// triangles drawn through the immediate-mode path (eye-space vertices, identity modelview):
//   - GL_POINTS (glPointSize, point parameters, GL_POINT_SPRITE coordinate replacement) and
//     GL_LINES / LINE_STRIP / LINE_LOOP (glLineWidth, GL_LINE_STIPPLE) as screen-aligned quads
//     sized in window pixels; lines are clipped to the near plane first;
//   - glPolygonMode(GL_LINE / GL_POINT) (front / back by the window-space facing, culling
//     first, polygon boundary edges only for quads and polygons);
//   - GL_FLAT shading (each triangle takes the provoking vertex's color and normal);
//   - polygon offset with a slope factor (each triangle moved along the view rays by
//     factor * max |dz/dx|, |dz/dy|; the units term stays in the PICA depth offset).
// Why the CPU and not an internal geometry shader: these are low-volume features in GL 1.x
// programs (debug lines, HUD points, wireframe, decals); expansion keeps the single
// fixed-function vertex shader bound (no shader code upload per switch) and gives exact pixel
// sizes, stipple patterns and per-triangle offsets. Cost: one modelview transform per vertex and
// the expanded vertices copied through the ring (see README "Hiệu năng").
#include "gl_internal.h"
#include "core/prims.h"
#include <cmath>

namespace gl3ds {

void drawImmediateBatch(uint8_t* base, uint32_t count, uint16_t stride, uint8_t layout, GLenum mode);
uint8_t usedTextureUnits();

namespace {

struct XV {
    float eye[4];
    float clip[4];
    float win[3];    // window x, y (GL pixels), depth (depth-range units)
    float col[4];
    float nrm[3];
    float tc[3][4];
};

// Vertex source: GL arrays (with indices) or an immediate-mode batch.
struct Source {
    // arrays
    const uint8_t* idx = nullptr;
    GLenum itype = 0;
    int first = 0;
    // immediate batch
    const uint8_t* imm = nullptr;
    uint16_t immStride = 0;
    uint8_t immLayout = 0;
    float colorScale = 1.0f;
};

struct Ctx {
    Source src;
    Mat4 mv, proj;
    float nrm[3][4];
    bool lit;
    uint8_t units;
    float vx, vy, vw, vh;     // viewport
    float dn, df;             // depth range
    ProjInfo pi;
    // output batch
    uint8_t layout;
    uint16_t stride;
    uint8_t* out = nullptr;
    uint32_t outCount = 0, outCap = 0;
    // stipple state (per strip)
    float stippleDist = 0;
};
Ctx C;

float readComp(const uint8_t* p, GLenum type, int c, bool norm) {
    switch (type) {
        case GL_BYTE: { int8_t v = ((const int8_t*)p)[c]; return norm ? (v < 0 ? v / 128.0f : v / 127.0f) : v; }
        case GL_UNSIGNED_BYTE: { uint8_t v = p[c]; return norm ? v / 255.0f : v; }
        case GL_SHORT: { int16_t v; memcpy(&v, p + 2 * c, 2); return norm ? v / 32767.0f : v; }
        case GL_UNSIGNED_SHORT: { uint16_t v; memcpy(&v, p + 2 * c, 2); return norm ? v / 65535.0f : v; }
        case GL_INT: { int32_t v; memcpy(&v, p + 4 * c, 4); return norm ? v / 2147483647.0f : (float)v; }
        case GL_UNSIGNED_INT: { uint32_t v; memcpy(&v, p + 4 * c, 4); return norm ? v / 4294967295.0f : (float)v; }
        case GL_FIXED: { int32_t v; memcpy(&v, p + 4 * c, 4); return v / 65536.0f; }
        case GL_DOUBLE: { double v; memcpy(&v, p + 8 * c, 8); return (float)v; }
        default: { float v; memcpy(&v, p + 4 * c, 4); return v; }
    }
}

bool readArray(const ArrayState& a, uint32_t i, float out[4], bool norm) {
    const uint8_t* base = a.buffer ? (a.buffer->data ? a.buffer->data + (uintptr_t)a.pointer : nullptr) : a.pointer;
    if (!base) return false;
    int ts = glTypeSize(a.type);
    int stride = a.stride ? a.stride : a.size * ts;
    const uint8_t* p = base + (size_t)i * stride;
    for (int c = 0; c < a.size && c < 4; c++) out[c] = readComp(p, a.type, c, norm);
    return true;
}

uint32_t indexAt(int k) {
    if (!C.src.idx) return (uint32_t)(C.src.first + k);
    switch (C.src.itype) {
        case GL_UNSIGNED_BYTE: return C.src.idx[k];
        case GL_UNSIGNED_SHORT: { uint16_t v; memcpy(&v, C.src.idx + 2 * k, 2); return v; }
        default: { uint32_t v; memcpy(&v, C.src.idx + 4 * k, 4); return v; }
    }
}

void finishVertex(XV& v) {
    mat4MulVec4(C.proj, v.eye, v.clip);
    float w = v.clip[3];
    float iw = w != 0.0f ? 1.0f / w : 0.0f;
    v.win[0] = C.vx + (v.clip[0] * iw + 1.0f) * 0.5f * C.vw;
    v.win[1] = C.vy + (v.clip[1] * iw + 1.0f) * 0.5f * C.vh;
    v.win[2] = C.dn + (v.clip[2] * iw + 1.0f) * 0.5f * (C.df - C.dn);
}

void fetch(int k, XV& v) {
    float obj[4] = {0, 0, 0, 1};
    float n[3] = {G.curNormal[0], G.curNormal[1], G.curNormal[2]};
    memcpy(v.col, G.curColor, 16);
    for (int u = 0; u < 3; u++) memcpy(v.tc[u], G.curTexCoord[u], 16);
    if (C.src.imm) {
        const uint8_t* p = C.src.imm + (size_t)k * C.src.immStride;
        memcpy(obj, p, 16);
        p += 16;
        for (int c = 0; c < 4; c++) v.col[c] = p[c] / 255.0f;
        p += 4;
        if (C.src.immLayout & 1) { memcpy(n, p, 12); p += 12; }
        for (int u = 0; u < 3; u++)
            if (C.src.immLayout & (2 << u)) {
                v.tc[u][2] = 0;
                v.tc[u][3] = 1;
                memcpy(v.tc[u], p, u == 0 ? 12 : 8);
                p += u == 0 ? 12 : 8;
            }
    } else {
        uint32_t i = indexAt(k);
        float tmp[4];
        tmp[0] = tmp[1] = tmp[2] = 0;
        tmp[3] = 1;
        readArray(G.arrays[ATTR_POS], i, tmp, false);
        memcpy(obj, tmp, 16);
        if (G.arrays[ATTR_COLOR].enabled) {
            float c[4] = {0, 0, 0, 1};
            readArray(G.arrays[ATTR_COLOR], i, c, true);
            memcpy(v.col, c, 16);
        }
        if (C.lit && G.arrays[ATTR_NORMAL].enabled) {
            float t[4];
            readArray(G.arrays[ATTR_NORMAL], i, t, G.arrays[ATTR_NORMAL].type != GL_FLOAT);
            memcpy(n, t, 12);
        }
        for (int u = 0; u < 3; u++)
            if ((C.units & (1 << u)) && G.arrays[ATTR_TC0 + u].enabled) {
                float t[4] = {0, 0, 0, 1};
                readArray(G.arrays[ATTR_TC0 + u], i, t, false);
                memcpy(v.tc[u], t, 16);
            }
    }
    mat4MulVec4(C.mv, obj, v.eye);
    for (int r = 0; r < 3; r++) v.nrm[r] = C.nrm[r][0] * n[0] + C.nrm[r][1] * n[1] + C.nrm[r][2] * n[2];
    finishVertex(v);
}

void lerpV(const XV& a, const XV& b, float t, XV& r) {
    const float* pa = (const float*)&a;
    const float* pb = (const float*)&b;
    float* pr = (float*)&r;
    for (size_t i = 0; i < sizeof(XV) / sizeof(float); i++) pr[i] = pa[i] + (pb[i] - pa[i]) * t;
}

// ---------------------------------------------------------------------- output batches
void flushBatch() {
    if (C.outCount >= 3) drawImmediateBatch(C.out, C.outCount, C.stride, C.layout, GL_TRIANGLES);
    C.out = nullptr;
    C.outCount = C.outCap = 0;
}

void emit(const XV& v, const float* tcOverride /* 2 floats or null */) {
    if (C.outCount >= C.outCap) {
        flushBatch();
        uint32_t cap = 3 * 512;
        uint8_t* m = ringAlloc(cap * C.stride, 8);
        if (!m) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        C.out = m;
        C.outCap = cap;
    }
    uint8_t* p = C.out + (size_t)C.outCount * C.stride;
    memcpy(p, v.eye, 16);
    p += 16;
    for (int c = 0; c < 4; c++) {
        float f = v.col[c];
        p[c] = (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f + 0.5f));
    }
    p += 4;
    if (C.layout & 1) { memcpy(p, v.nrm, 12); p += 12; }
    for (int u = 0; u < 3; u++)
        if (C.layout & (2 << u)) {
            float tc[3] = {v.tc[u][0], v.tc[u][1], v.tc[u][2]};
            if (tcOverride && G.coordReplace[u]) { tc[0] = tcOverride[0]; tc[1] = tcOverride[1]; tc[2] = 0; }
            memcpy(p, tc, u == 0 ? 12 : 8);
            p += u == 0 ? 12 : 8;
        }
    C.outCount++;
}

// Eye-space offset of (px, py) window pixels at a vertex (standard projections: no x/y shear
// between eye x / y and clip x / y; perspective or orthographic).
void pixelOffset(const XV& v, float px, float py, float out[4]) {
    float w = v.clip[3];
    float p00 = C.proj.at(0, 0), p11 = C.proj.at(1, 1);
    out[0] = p00 != 0 ? px * 2.0f / C.vw * w / p00 : 0;
    out[1] = p11 != 0 ? py * 2.0f / C.vh * w / p11 : 0;
    out[2] = 0;
    out[3] = 0;
}

void quad(const XV& a, const XV& b, const float* offA, const float* offB, bool sprite) {
    // corners a - off, a + off, b + off, b - off
    XV q[4] = {a, a, b, b};
    for (int c = 0; c < 3; c++) {
        q[0].eye[c] -= offA[c];
        q[1].eye[c] += offA[c];
        q[2].eye[c] += offB[c];
        q[3].eye[c] -= offB[c];
    }
    static const float stc[4][2] = {{0, 1}, {0, 0}, {1, 0}, {1, 1}};
    emit(q[0], sprite ? stc[0] : nullptr);
    emit(q[1], sprite ? stc[1] : nullptr);
    emit(q[2], sprite ? stc[2] : nullptr);
    emit(q[0], sprite ? stc[0] : nullptr);
    emit(q[2], sprite ? stc[2] : nullptr);
    emit(q[3], sprite ? stc[3] : nullptr);
}

void point(const XV& v) {
    if (v.clip[3] <= 0 || v.clip[2] < -v.clip[3]) return;   // behind the near plane
    float size = G.pointSize;
    if (G.pointAtten[1] != 0 || G.pointAtten[2] != 0 || G.pointAtten[0] != 1) {
        float d = sqrtf(v.eye[0] * v.eye[0] + v.eye[1] * v.eye[1] + v.eye[2] * v.eye[2]);
        float den = G.pointAtten[0] + G.pointAtten[1] * d + G.pointAtten[2] * d * d;
        if (den > 0) size *= sqrtf(1.0f / den);
    }
    if (size < G.pointSizeMin) size = G.pointSizeMin;
    if (size > G.pointSizeMax) size = G.pointSizeMax;
    if (size < 1) size = 1;
    if (size > 255) size = 255;
    float h = size * 0.5f;
    // square: corners (-h, -h) (-h, +h) (+h, +h) (+h, -h) as a "quad" of a degenerate segment
    float ox[4], oy[4];
    pixelOffset(v, h, 0, ox);
    pixelOffset(v, 0, h, oy);
    XV a = v, b = v;
    for (int c = 0; c < 3; c++) { a.eye[c] -= ox[c]; b.eye[c] += ox[c]; }
    // quad(): a -/+ oy, b +/- oy -> (-h,-h) (-h,+h) (+h,+h) (+h,-h)
    quad(a, b, oy, oy, G.pointSprite);
}

void segment(XV a, XV b) {
    // near-plane clip in clip space: z >= -w
    float da = a.clip[2] + a.clip[3], db = b.clip[2] + b.clip[3];
    if (da < 0 && db < 0) return;
    if (da < 0 || db < 0) {
        float t = da / (da - db);
        XV m;
        lerpV(a, b, t, m);
        mat4MulVec4(C.proj, m.eye, m.clip);
        finishVertex(m);
        if (da < 0) a = m;
        else b = m;
    }
    float dx = b.win[0] - a.win[0], dy = b.win[1] - a.win[1];
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) { dx = 1; dy = 0; len = 1; }
    float nx = -dy / len, ny = dx / len;
    float hw = G.lineWidth * 0.5f;
    if (hw < 0.5f) hw = 0.5f;
    if (hw > 64) hw = 64;
    if (!G.lineStipple) {
        float oa[4], ob[4];
        pixelOffset(a, nx * hw, ny * hw, oa);
        pixelOffset(b, nx * hw, ny * hw, ob);
        quad(a, b, oa, ob, false);
        return;
    }
    // stipple: 16-bit pattern, each bit `factor` pixels, continuing along a strip
    float f = (float)(G.stippleFactor < 1 ? 1 : G.stippleFactor);
    float pos = 0;
    while (pos < len) {
        float d = C.stippleDist + pos;
        int bit = (int)(d / f) & 15;
        float next = (floorf(d / f) + 1) * f - C.stippleDist;
        if (next > len) next = len;
        if (next <= pos) next = pos + 0.01f;
        if (G.stipplePattern & (1u << bit)) {
            XV s, e;
            lerpV(a, b, pos / len, s);
            lerpV(a, b, next / len, e);
            finishVertex(s);
            finishVertex(e);
            float os[4], oe[4];
            pixelOffset(s, nx * hw, ny * hw, os);
            pixelOffset(e, nx * hw, ny * hw, oe);
            quad(s, e, os, oe, false);
        }
        pos = next;
    }
    C.stippleDist += len;
}

// window-space signed area (counter-clockwise > 0)
float area(const XV& a, const XV& b, const XV& c) {
    return (b.win[0] - a.win[0]) * (c.win[1] - a.win[1]) - (c.win[0] - a.win[0]) * (b.win[1] - a.win[1]);
}

bool culled(bool front) {
    if (!G.cullFace) return false;
    if (G.cullMode == GL_FRONT_AND_BACK) return true;
    return (G.cullMode == GL_FRONT) == front;
}

// Moves the triangle along the view rays by the slope term of the polygon offset.
void slopeOffset(XV* t) {
    float x1 = t[1].win[0] - t[0].win[0], y1 = t[1].win[1] - t[0].win[1], z1 = t[1].win[2] - t[0].win[2];
    float x2 = t[2].win[0] - t[0].win[0], y2 = t[2].win[1] - t[0].win[1], z2 = t[2].win[2] - t[0].win[2];
    float det = x1 * y2 - x2 * y1;
    if (fabsf(det) < 1e-12f) return;
    float dzdx = (z1 * y2 - z2 * y1) / det, dzdy = (x1 * z2 - x2 * z1) / det;
    float m = fabsf(dzdx) > fabsf(dzdy) ? fabsf(dzdx) : fabsf(dzdy);
    float o = G.polyFactor * m;
    if (o == 0) return;
    float range = C.df - C.dn;
    if (range == 0) return;
    for (int i = 0; i < 3; i++) {
        float* e = t[i].eye;
        if (C.pi.perspective) {
            float B = C.pi.B;
            float den = 1.0f - 2.0f * o * e[2] / (range * B);
            if (den <= 0.05f) den = 0.05f;
            float k = 1.0f / den;
            e[0] *= k; e[1] *= k; e[2] *= k;
        } else if (C.pi.A != 0) {
            e[2] += 2.0f * o / (range * C.pi.A);
        }
    }
}

void triangle(XV* t, int provoking, GLenum polyMode, bool slope) {
    if (G.shadeModel == GL_FLAT) {
        for (int i = 0; i < 3; i++)
            if (i != provoking) { memcpy(t[i].col, t[provoking].col, 16); memcpy(t[i].nrm, t[provoking].nrm, 12); }
    }
    if (polyMode == GL_POINT) { for (int i = 0; i < 3; i++) point(t[i]); return; }
    if (polyMode == GL_LINE) {
        for (int i = 0; i < 3; i++) { C.stippleDist = 0; segment(t[i], t[(i + 1) % 3]); }
        return;
    }
    if (slope) slopeOffset(t);
    emit(t[0], nullptr);
    emit(t[1], nullptr);
    emit(t[2], nullptr);
}

GLenum modeFor(bool front) { return front ? G.polygonModeFront : G.polygonModeBack; }
bool frontFacing(float a) { return (a > 0) == (G.frontFace == GL_CCW); }

void run(GLenum mode, int count) {
    bool slope = G.polygonOffsetFill && G.polyFactor != 0;
    XV v[4];
    switch (mode) {
        case GL_POINTS:
            for (int i = 0; i < count; i++) { fetch(i, v[0]); point(v[0]); }
            break;
        case GL_LINES:
            for (int i = 0; i + 1 < count; i += 2) {
                fetch(i, v[0]); fetch(i + 1, v[1]);
                if (G.shadeModel == GL_FLAT) memcpy(v[0].col, v[1].col, 16);
                C.stippleDist = 0;
                segment(v[0], v[1]);
            }
            break;
        case GL_LINE_STRIP: case GL_LINE_LOOP: {
            if (count < 2) break;
            C.stippleDist = 0;
            XV firstV;
            fetch(0, firstV);
            v[0] = firstV;
            for (int i = 1; i < count; i++) {
                fetch(i, v[1]);
                XV a = v[0];
                if (G.shadeModel == GL_FLAT) memcpy(a.col, v[1].col, 16);
                segment(a, v[1]);
                v[0] = v[1];
            }
            if (mode == GL_LINE_LOOP && count > 2) {
                XV a = v[0], b = firstV;
                if (G.shadeModel == GL_FLAT) memcpy(a.col, firstV.col, 16);
                segment(a, b);
            }
            break;
        }
        case GL_TRIANGLES: case GL_TRIANGLE_STRIP: case GL_TRIANGLE_FAN: {
            int n = mode == GL_TRIANGLES ? count / 3 : count - 2;
            for (int i = 0; i < n; i++) {
                int a, b, c;
                if (mode == GL_TRIANGLES) { a = 3 * i; b = a + 1; c = a + 2; }
                else if (mode == GL_TRIANGLE_FAN) { a = 0; b = i + 1; c = i + 2; }
                else if (i & 1) { a = i + 1; b = i; c = i + 2; }
                else { a = i; b = i + 1; c = i + 2; }
                fetch(a, v[0]); fetch(b, v[1]); fetch(c, v[2]);
                bool front = frontFacing(area(v[0], v[1], v[2]));
                if (culled(front)) continue;
                triangle(v, 2, modeFor(front), slope);
            }
            break;
        }
        case GL_QUADS: case GL_QUAD_STRIP: case GL_POLYGON: {
            // polygons: lines along the boundary only; fills as fans
            int nq = mode == GL_QUADS ? count / 4 : mode == GL_QUAD_STRIP ? (count - 2) / 2 : (count >= 3 ? 1 : 0);
            for (int q = 0; q < nq; q++) {
                int ids[64] = {0}, n = 0;
                if (mode == GL_QUADS) { for (int k = 0; k < 4; k++) ids[n++] = 4 * q + k; }
                else if (mode == GL_QUAD_STRIP) { ids[0] = 2 * q; ids[1] = 2 * q + 1; ids[2] = 2 * q + 3; ids[3] = 2 * q + 2; n = 4; }
                else { n = count < 64 ? count : 64; for (int k = 0; k < n; k++) ids[k] = k; }
                XV p0, pa, pb;
                fetch(ids[0], p0); fetch(ids[1], pa); fetch(ids[2], pb);
                bool front = frontFacing(area(p0, pa, pb));
                if (culled(front)) continue;
                GLenum pm = modeFor(front);
                // GL: the provoking vertex of a quad is its last vertex, of a polygon its first
                int prov = mode == GL_POLYGON ? 0 : n - 1;
                XV pv;
                fetch(ids[prov], pv);
                if (pm == GL_LINE || pm == GL_POINT) {
                    C.stippleDist = 0;
                    XV prev;
                    fetch(ids[0], prev);
                    XV first = prev;
                    for (int k = 0; k < n; k++) {
                        XV cur;
                        if (k + 1 < n) fetch(ids[k + 1], cur);
                        else cur = first;
                        if (G.shadeModel == GL_FLAT) { memcpy(prev.col, pv.col, 16); memcpy(cur.col, pv.col, 16); }
                        if (pm == GL_POINT) point(prev);
                        else segment(prev, cur);
                        prev = cur;
                    }
                    continue;
                }
                for (int k = 1; k + 1 < n; k++) {
                    fetch(ids[0], v[0]); fetch(ids[k], v[1]); fetch(ids[k + 1], v[2]);
                    if (G.shadeModel == GL_FLAT)
                        for (int i = 0; i < 3; i++) { memcpy(v[i].col, pv.col, 16); memcpy(v[i].nrm, pv.nrm, 12); }
                    if (slope) slopeOffset(v);
                    emit(v[0], nullptr); emit(v[1], nullptr); emit(v[2], nullptr);
                }
            }
            break;
        }
    }
}

void setup() {
    C.mv = G.mvStack[G.mvDepth];
    C.proj = G.projStack[G.projDepth];
    mat4NormalMatrix(C.mv, C.nrm);
    C.lit = G.lighting || texGenActive();   // normals needed (lighting, sphere / reflection / normal maps)
    C.units = texcoordUnits();
    C.vx = (float)G.viewport[0];
    C.vy = (float)G.viewport[1];
    C.vw = (float)(G.viewport[2] > 0 ? G.viewport[2] : 1);
    C.vh = (float)(G.viewport[3] > 0 ? G.viewport[3] : 1);
    C.dn = G.depthNear;
    C.df = G.depthFar;
    C.pi = analyzeProjection(C.proj);
    C.layout = (uint8_t)((C.lit ? 1 : 0) | (C.units << 1));
    C.stride = (uint16_t)(16 + 4 + (C.lit ? 12 : 0));
    for (int u = 0; u < 3; u++)
        if (C.layout & (2 << u)) C.stride += u == 0 ? 12 : 8;
    C.out = nullptr;
    C.outCount = C.outCap = 0;
}

// identity modelview while the eye-space vertices are drawn
void drawWithEyeSpace(GLenum mode, int count) {
    G.expanding = true;
    Mat4 saved = G.mvStack[G.mvDepth];
    G.mvStack[G.mvDepth] = Mat4::identity();
    G.matrixVersion[0]++;
    G.dirty |= D_MATRICES;
    bool slope = G.polygonOffsetFill && G.polyFactor != 0;
    if (slope) { G.cpuSlopeOffset = true; G.dirty |= D_DEPTHMAP; }
    run(mode, count);
    flushBatch();
    G.mvStack[G.mvDepth] = saved;
    G.matrixVersion[0]++;
    G.dirty |= D_MATRICES;
    if (slope) { G.cpuSlopeOffset = false; G.dirty |= D_DEPTHMAP; }
    G.expanding = false;
}

}  // namespace

bool readArrayAttr(const ArrayState& a, uint32_t i, float out[4], bool norm) { return readArray(a, i, out, norm); }

bool needsExpansion(GLenum mode) {
    if (G.expanding || (G.program && G.program->linked)) return false;
    if (mode == GL_POINTS || mode == GL_LINES || mode == GL_LINE_STRIP || mode == GL_LINE_LOOP) return true;
    if (G.shadeModel == GL_FLAT) return true;
    if (G.polygonModeFront != GL_FILL || G.polygonModeBack != GL_FILL) return true;
    if (G.polygonOffsetFill && G.polyFactor != 0) return true;
    return false;
}

void expandArrays(GLenum mode, GLint first, GLsizei count, GLenum itype, const void* indices) {
    if (!G.arrays[ATTR_POS].enabled) return;
    setup();
    C.src = Source();
    C.src.first = first;
    if (itype) {
        C.src.idx = G.elementBuffer ? G.elementBuffer->data + (uintptr_t)indices : (const uint8_t*)indices;
        C.src.itype = itype;
        if (!C.src.idx) return;
    }
    ensureFrame();
    drawWithEyeSpace(mode, count);
}

void expandImmediate(uint8_t* base, uint32_t count, uint16_t stride, uint8_t layout, GLenum mode) {
    // the batch lives in the ring: copy it out of the way of the expanded output
    uint32_t bytes = count * stride;
    uint8_t* copy = (uint8_t*)malloc(bytes ? bytes : 1);
    if (!copy) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    memcpy(copy, base, bytes);
    setup();
    C.src = Source();
    C.src.imm = copy;
    C.src.immStride = stride;
    C.src.immLayout = layout;
    // the units in the batch layout are what glBegin saw
    drawWithEyeSpace(mode, (int)count);
    free(copy);
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glPolygonMode(GLenum face, GLenum mode) {
    flushPending();
    if (mode != GL_POINT && mode != GL_LINE && mode != GL_FILL) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (face == GL_FRONT || face == GL_FRONT_AND_BACK) G.polygonModeFront = mode;
    if (face == GL_BACK || face == GL_FRONT_AND_BACK) G.polygonModeBack = mode;
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) GL3DS_ERR(GL_INVALID_ENUM);
}

void glLineStipple(GLint factor, GLushort pattern) {
    flushPending();
    G.stippleFactor = factor < 1 ? 1 : factor > 256 ? 256 : factor;
    G.stipplePattern = pattern;
}

void glPointParameterf(GLenum pname, GLfloat param) {
    flushPending();
    switch (pname) {
        case GL_POINT_SIZE_MIN: G.pointSizeMin = param; break;
        case GL_POINT_SIZE_MAX: G.pointSizeMax = param; break;
        case GL_POINT_FADE_THRESHOLD_SIZE: break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glPointParameterfv(GLenum pname, const GLfloat* params) {
    flushPending();
    if (pname == GL_POINT_DISTANCE_ATTENUATION) {
        G.pointAtten[0] = params[0];
        G.pointAtten[1] = params[1];
        G.pointAtten[2] = params[2];
        return;
    }
    glPointParameterf(pname, params[0]);
}

}  // extern "C"
