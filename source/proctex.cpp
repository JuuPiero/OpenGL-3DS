// GL_3DS_procedural_texture: the PICA procedural texture unit (texture unit 3) through
// citro3d's C3D_ProcTex. State lives in G (citro3d keeps pointers to the tables).
#include "gl_internal.h"

namespace gl3ds {

static void procInitDefaults() {
    ProcTexState& p = G.procTex;
    if (p.initialized) return;
    p.initialized = true;
    C3D_ProcTexInit(&p.pt, 0, 256);
    C3D_ProcTexClamp(&p.pt, GPU_PT_REPEAT, GPU_PT_REPEAT);
    C3D_ProcTexCombiner(&p.pt, false, GPU_PT_U, GPU_PT_U);
    C3D_ProcTexShift(&p.pt, GPU_PT_NONE, GPU_PT_NONE);
    p.pt.minFilter = GPU_PT_LINEAR;
    float lin[129];
    for (int i = 0; i <= 128; i++) lin[i] = i / 128.0f;
    for (int k = 0; k < 3; k++) ProcTexLut_FromArray(&p.lut[k], lin);
    u32 colors[256];
    for (int i = 0; i < 256; i++) colors[i] = 0xFF000000u | (u32)i << 16 | (u32)i << 8 | (u32)i;
    ProcTexColorLut_Write(&p.colorLut, colors, 0, 256);
    p.width = 256;
}

// Fixed-function / custom-combiner binding (validate.cpp).
void applyProcTex(bool active) {
    ProcTexState& p = G.procTex;
    if (!active) {
        if (p.bound) { C3D_ProcTexBind(0, nullptr); p.bound = false; g_texUnitsPending = true; }
        return;
    }
    procInitDefaults();
    if (!p.bound || p.dirty) {
        g_texUnitsPending = true;
        C3D_ProcTexBind(p.coord, &p.pt);
        C3D_ProcTexLutBind(GPU_LUT_NOISE, &p.lut[0]);
        C3D_ProcTexLutBind(GPU_LUT_RGBMAP, &p.lut[1]);
        C3D_ProcTexLutBind(GPU_LUT_ALPHAMAP, &p.lut[2]);
        C3D_ProcTexColorLutBind(&p.colorLut);
        p.bound = true;
        p.dirty = false;
    }
}

static int mapClamp(GLenum e) {
    switch (e) {
        case GL_CLAMP_TO_EDGE: return GPU_PT_CLAMP_TO_EDGE;
        case GL_REPEAT: return GPU_PT_REPEAT;
        case GL_MIRRORED_REPEAT: return GPU_PT_MIRRORED_REPEAT;
        case GL_CLAMP_TO_ZERO_3DS: return GPU_PT_CLAMP_TO_ZERO;
        case GL_PULSE_3DS: return GPU_PT_PULSE;
    }
    return -1;
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glProcTexParameteri3DS(GLenum pname, GLint param) {
    flushPending();
    procInitDefaults();
    ProcTexState& p = G.procTex;
    GLenum e = (GLenum)param;
    switch (pname) {
        case GL_PROCTEX_COORD_3DS:
            if (param < 0 || param > 2) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            p.coord = param;
            break;
        case GL_PROCTEX_CLAMP_U_3DS: case GL_PROCTEX_CLAMP_V_3DS: {
            int c = mapClamp(e);
            if (c < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            if (pname == GL_PROCTEX_CLAMP_U_3DS) p.pt.uClamp = (u32)c;
            else p.pt.vClamp = (u32)c;
            break;
        }
        case GL_PROCTEX_RGB_FUNC_3DS: case GL_PROCTEX_ALPHA_FUNC_3DS: {
            if (e < GL_PROCTEX_U_3DS || e > GL_PROCTEX_RMAX_3DS) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            u32 f = e - GL_PROCTEX_U_3DS;
            if (pname == GL_PROCTEX_RGB_FUNC_3DS) p.pt.rgbFunc = f;
            else p.pt.alphaFunc = f;
            break;
        }
        case GL_PROCTEX_ALPHA_SEPARATE_3DS: p.pt.alphaSeparate = param != 0; break;
        case GL_PROCTEX_SHIFT_U_3DS: case GL_PROCTEX_SHIFT_V_3DS: {
            u32 s = e == GL_PROCTEX_ODD_3DS ? GPU_PT_ODD : e == GL_PROCTEX_EVEN_3DS ? GPU_PT_EVEN : GPU_PT_NONE;
            if (pname == GL_PROCTEX_SHIFT_U_3DS) p.pt.uShift = s;
            else p.pt.vShift = s;
            break;
        }
        case GL_PROCTEX_FILTER_3DS: p.pt.minFilter = e == GL_NEAREST ? GPU_PT_NEAREST : GPU_PT_LINEAR; break;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    p.dirty = true;
    markDirty(D_TEXENV);
}

void glProcTexNoise3DS(GLenum coord, GLfloat amplitude, GLfloat frequency, GLfloat phase) {
    flushPending();
    procInitDefaults();
    ProcTexState& p = G.procTex;
    int mode = coord == GL_S ? C3D_ProcTex_U : coord == GL_T ? C3D_ProcTex_V : coord == GL_PROCTEX_COORD_3DS ? C3D_ProcTex_UV : 0;
    if (!mode) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    C3D_ProcTexNoiseCoefs(&p.pt, mode, amplitude, frequency, phase);
    p.pt.enableNoise = p.pt.uNoiseAmpl != 0 || p.pt.vNoiseAmpl != 0;
    p.dirty = true;
    markDirty(D_TEXENV);
}

void glProcTexLut3DS(GLenum lut, const GLfloat* values) {
    flushPending();
    procInitDefaults();
    int k = lut == GL_PROCTEX_NOISE_LUT_3DS ? 0 : lut == GL_PROCTEX_RGB_MAP_LUT_3DS ? 1 : lut == GL_PROCTEX_ALPHA_MAP_LUT_3DS ? 2 : -1;
    if (k < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!values) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    ProcTexLut_FromArray(&G.procTex.lut[k], values);
    G.procTex.dirty = true;
    markDirty(D_TEXENV);
}

void glProcTexColorTable3DS(GLsizei n, const GLfloat* rgba) {
    flushPending();
    procInitDefaults();
    if (n < 1 || n > 256 || !rgba) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    u32 colors[256];
    for (GLsizei i = 0; i < n; i++) colors[i] = packABGR8(rgba + 4 * i);
    ProcTexColorLut_Write(&G.procTex.colorLut, colors, 0, n);
    G.procTex.pt.offset = 0;
    G.procTex.pt.width = (u32)n;
    G.procTex.width = n;
    G.procTex.dirty = true;
    markDirty(D_TEXENV);
}

}  // extern "C"
