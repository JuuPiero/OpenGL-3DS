// Accumulation buffer (GL 1.x), emulated: one buffer of 4 x 16-bit fixed-point channels (s3.12,
// so values in -8..8 keep 12 fractional bits) in CPU memory, sized to the current GL window.
// GL_ACCUM / GL_LOAD read the color buffer back (synchronous GX copy, framebuffer.cpp);
// GL_RETURN writes the scaled result into the color buffer the same way. Each glAccum costs a GPU
// synchronization: meant for multi-pass effects (motion blur, depth of field, soft shadows), not
// for every draw.
#include "gl_internal.h"

namespace gl3ds {

bool readFramebuffer(int x, int y, int w, int h, uint8_t* rgba, float* depthOut);   // framebuffer.cpp
bool writeFramebuffer(int x, int y, int w, int h, const uint8_t* rgba);              // framebuffer.cpp

static int16_t* g_acc = nullptr;
static int g_accW = 0, g_accH = 0;
static float g_clearAccum[4] = {0, 0, 0, 0};

static inline int16_t fix(float v) {
    float f = v * 4096.0f;
    if (f > 32767.0f) f = 32767.0f;
    if (f < -32768.0f) f = -32768.0f;
    return (int16_t)(f < 0 ? f - 0.5f : f + 0.5f);
}

static bool ensureAcc() {
    if (g_acc && g_accW == G.winW && g_accH == G.winH) return true;
    free(g_acc);
    g_accW = G.winW;
    g_accH = G.winH;
    g_acc = (int16_t*)malloc((size_t)g_accW * g_accH * 4 * sizeof(int16_t));
    if (!g_acc) { g_accW = g_accH = 0; return false; }
    for (int i = 0; i < g_accW * g_accH; i++)
        for (int c = 0; c < 4; c++) g_acc[i * 4 + c] = fix(g_clearAccum[c]);
    return true;
}

void accumClear() {
    if (!ensureAcc()) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    int16_t v[4] = {fix(g_clearAccum[0]), fix(g_clearAccum[1]), fix(g_clearAccum[2]), fix(g_clearAccum[3])};
    int x0 = 0, y0 = 0, x1 = g_accW, y1 = g_accH;
    if (G.scissorTest) {
        x0 = G.scissor[0] < 0 ? 0 : G.scissor[0];
        y0 = G.scissor[1] < 0 ? 0 : G.scissor[1];
        x1 = G.scissor[0] + G.scissor[2] < g_accW ? G.scissor[0] + G.scissor[2] : g_accW;
        y1 = G.scissor[1] + G.scissor[3] < g_accH ? G.scissor[1] + G.scissor[3] : g_accH;
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) memcpy(&g_acc[((size_t)y * g_accW + x) * 4], v, sizeof(v));
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glClearAccum(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    g_clearAccum[0] = r < -1 ? -1 : r > 1 ? 1 : r;
    g_clearAccum[1] = g < -1 ? -1 : g > 1 ? 1 : g;
    g_clearAccum[2] = b < -1 ? -1 : b > 1 ? 1 : b;
    g_clearAccum[3] = a < -1 ? -1 : a > 1 ? 1 : a;
}

void glAccum(GLenum op, GLfloat value) {
    if (op != GL_ACCUM && op != GL_LOAD && op != GL_RETURN && op != GL_MULT && op != GL_ADD) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    if (!ensureAcc()) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    const int n = g_accW * g_accH;
    if (op == GL_MULT || op == GL_ADD) {
        int32_t k = (int32_t)(value * 4096.0f);
        for (int i = 0; i < n * 4; i++) {
            int32_t v = op == GL_MULT ? ((int32_t)g_acc[i] * k) >> 12 : (int32_t)g_acc[i] + k;
            g_acc[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        return;
    }
    uint8_t* rgba = (uint8_t*)malloc((size_t)n * 4);
    if (!rgba) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (op == GL_RETURN) {
        int32_t k = (int32_t)(value * 4096.0f);
        for (int i = 0; i < n * 4; i++) {
            int32_t v = ((int32_t)g_acc[i] * k) >> 12;      // s3.12
            int32_t c = (v * 255 + 2048) >> 12;
            rgba[i] = (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c);
        }
        if (!writeFramebuffer(0, 0, g_accW, g_accH, rgba)) GL3DS_ERR(GL_INVALID_OPERATION);
        free(rgba);
        return;
    }
    if (!readFramebuffer(0, 0, g_accW, g_accH, rgba, nullptr)) { free(rgba); GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int32_t k = (int32_t)(value * 4096.0f);   // color 0..255 * value -> s3.12
    for (int i = 0; i < n * 4; i++) {
        int32_t add = ((int32_t)rgba[i] * 4096 / 255 * k) >> 12;
        int32_t v = op == GL_LOAD ? add : (int32_t)g_acc[i] + add;
        g_acc[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    free(rgba);
}

}  // extern "C"
