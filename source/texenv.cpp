// glTexEnv (GL_TEXTURE_ENV of the active unit) and GL_3DS_texture_combiners.
#include "gl_internal.h"

using namespace gl3ds;

static bool validEnvMode(GLenum m) {
    return m == GL_MODULATE || m == GL_REPLACE || m == GL_DECAL || m == GL_BLEND || m == GL_ADD || m == GL_COMBINE;
}

static bool validCombineSource(GLenum s) {
    return s == GL_TEXTURE || s == GL_CONSTANT || s == GL_PRIMARY_COLOR || s == GL_PREVIOUS ||
           (s >= GL_TEXTURE0 && s <= GL_TEXTURE2);
}

static void texEnv(GLenum target, GLenum pname, const GLfloat* fv, GLint iv) {
    flushPending();
    if (target != GL_TEXTURE_ENV) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    TexEnvState& e = G.texEnv[G.activeTexture];
    GLenum v = (GLenum)iv;
    switch (pname) {
        case GL_TEXTURE_ENV_MODE:
            if (!validEnvMode(v)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.mode = v;
            break;
        case GL_TEXTURE_ENV_COLOR:
            if (!fv) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.envColor = packABGR8(fv);
            break;
        case GL_COMBINE_RGB:
            if (mapTevFunc(v, false) < 0 || v == GL_MULTIPLY_ADD_3DS || v == GL_ADD_MULTIPLY_3DS) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.combineRgb = v;
            break;
        case GL_COMBINE_ALPHA:
            if (mapTevFunc(v, true) < 0 || v == GL_DOT3_RGBA || v == GL_MULTIPLY_ADD_3DS || v == GL_ADD_MULTIPLY_3DS) {
                GL3DS_ERR(GL_INVALID_ENUM);
                return;
            }
            e.combineAlpha = v;
            break;
        case GL_SRC0_RGB: case GL_SRC1_RGB: case GL_SRC2_RGB:
            if (!validCombineSource(v)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.srcRgb[pname - GL_SRC0_RGB] = v;
            break;
        case GL_SRC0_ALPHA: case GL_SRC1_ALPHA: case GL_SRC2_ALPHA:
            if (!validCombineSource(v)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.srcAlpha[pname - GL_SRC0_ALPHA] = v;
            break;
        case GL_OPERAND0_RGB: case GL_OPERAND1_RGB: case GL_OPERAND2_RGB:
            if (v != GL_SRC_COLOR && v != GL_ONE_MINUS_SRC_COLOR && v != GL_SRC_ALPHA && v != GL_ONE_MINUS_SRC_ALPHA) {
                GL3DS_ERR(GL_INVALID_ENUM);
                return;
            }
            e.opRgb[pname - GL_OPERAND0_RGB] = v;
            break;
        case GL_OPERAND0_ALPHA: case GL_OPERAND1_ALPHA: case GL_OPERAND2_ALPHA:
            if (v != GL_SRC_ALPHA && v != GL_ONE_MINUS_SRC_ALPHA) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            e.opAlpha[pname - GL_OPERAND0_ALPHA] = v;
            break;
        case GL_RGB_SCALE: {
            float s = fv ? fv[0] : (float)iv;
            if (mapTevScale(s) < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            e.rgbScale = s;
            break;
        }
        case GL_ALPHA_SCALE: {
            float s = fv ? fv[0] : (float)iv;
            if (mapTevScale(s) < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            e.alphaScale = s;
            break;
        }
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    markDirty(D_TEXENV);
}

static bool channelMask(GLenum channel, bool* rgb, bool* alpha) {
    *rgb = channel == GL_RGB || channel == GL_RGBA;
    *alpha = channel == GL_ALPHA || channel == GL_RGBA;
    return *rgb || *alpha;
}

extern "C" {

void glTexEnvi(GLenum target, GLenum pname, GLint param) {
    DL_RECORD(DL_TEXENVF, (float)target, (float)pname, (float)param);
    if (target == GL_POINT_SPRITE && pname == GL_COORD_REPLACE) { flushPending(); G.coordReplace[G.activeTexture] = param != 0; return; }
    if (pname == GL_TEXTURE_ENV_COLOR) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texEnv(target, pname, nullptr, param);
}

void glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    if (pname == GL_RGB_SCALE || pname == GL_ALPHA_SCALE) {
        DL_RECORD(DL_TEXENVF, (float)target, (float)pname, param);
        texEnv(target, pname, &param, (GLint)param);
    }
    else glTexEnvi(target, pname, (GLint)param);
}

void glTexEnviv(GLenum target, GLenum pname, const GLint* params) {
    if (pname == GL_TEXTURE_ENV_COLOR) {
        float f[4];
        for (int i = 0; i < 4; i++) f[i] = params[i] / 2147483647.0f;
        DL_RECORD(DL_TEXENVFV, (float)target, (float)pname, f[0], f[1], f[2], f[3]);
        texEnv(target, pname, f, 0);
    } else {
        glTexEnvi(target, pname, params[0]);
    }
}

void glTexEnvfv(GLenum target, GLenum pname, const GLfloat* params) {
    if (pname == GL_TEXTURE_ENV_COLOR || pname == GL_RGB_SCALE || pname == GL_ALPHA_SCALE)
    {
        if (pname == GL_TEXTURE_ENV_COLOR) DL_RECORD(DL_TEXENVFV, (float)target, (float)pname, params[0], params[1], params[2], params[3]);
        else DL_RECORD(DL_TEXENVF, (float)target, (float)pname, params[0]);
        texEnv(target, pname, params, (GLint)params[0]);
    }
    else
        glTexEnvi(target, pname, (GLint)params[0]);
}

void glGetTexEnviv(GLenum target, GLenum pname, GLint* params) {
    if (target != GL_TEXTURE_ENV) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    const TexEnvState& e = G.texEnv[G.activeTexture];
    switch (pname) {
        case GL_TEXTURE_ENV_MODE: *params = (GLint)e.mode; break;
        case GL_COMBINE_RGB: *params = (GLint)e.combineRgb; break;
        case GL_COMBINE_ALPHA: *params = (GLint)e.combineAlpha; break;
        case GL_RGB_SCALE: *params = (GLint)e.rgbScale; break;
        case GL_ALPHA_SCALE: *params = (GLint)e.alphaScale; break;
        default:
            if (pname >= GL_SRC0_RGB && pname <= GL_SRC2_RGB) *params = (GLint)e.srcRgb[pname - GL_SRC0_RGB];
            else if (pname >= GL_SRC0_ALPHA && pname <= GL_SRC2_ALPHA) *params = (GLint)e.srcAlpha[pname - GL_SRC0_ALPHA];
            else if (pname >= GL_OPERAND0_RGB && pname <= GL_OPERAND2_RGB) *params = (GLint)e.opRgb[pname - GL_OPERAND0_RGB];
            else if (pname >= GL_OPERAND0_ALPHA && pname <= GL_OPERAND2_ALPHA) *params = (GLint)e.opAlpha[pname - GL_OPERAND0_ALPHA];
            else GL3DS_ERR(GL_INVALID_ENUM);
    }
}

// ---------------------------------------------------------------- GL_3DS_texture_combiners

void glCombinerStages3DS(GLint count) {
    flushPending();
    if (count < 1 || count > 6) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.combiners.stages = count;
    markDirty(D_TEXENV | D_TEXTURES);
}

void glCombinerSrc3DS(GLuint stage, GLenum channel, GLenum s0, GLenum s1, GLenum s2) {
    flushPending();
    bool rgb, alpha;
    if (stage > 5) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!channelMask(channel, &rgb, &alpha)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    int a = mapTevSource(s0), b = mapTevSource(s1), c = mapTevSource(s2);
    if (a < 0 || b < 0 || c < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    uint16_t v = tevTriple(a, b, c);
    if (rgb) G.combiners.st[stage].srcRgb = v;
    if (alpha) G.combiners.st[stage].srcAlpha = v;
    markDirty(D_TEXENV | D_TEXTURES);
}

void glCombinerOp3DS(GLuint stage, GLenum channel, GLenum o0, GLenum o1, GLenum o2) {
    flushPending();
    bool rgb, alpha;
    if (stage > 5) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!channelMask(channel, &rgb, &alpha)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (rgb) {
        int a = mapTevOperandRgb(o0), b = mapTevOperandRgb(o1), c = mapTevOperandRgb(o2);
        if (a < 0 || b < 0 || c < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        G.combiners.st[stage].opRgb = tevTriple(a, b, c);
    }
    if (alpha) {
        int a = mapTevOperandAlpha(o0), b = mapTevOperandAlpha(o1), c = mapTevOperandAlpha(o2);
        if (a < 0 || b < 0 || c < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        G.combiners.st[stage].opAlpha = tevTriple(a, b, c);
    }
    markDirty(D_TEXENV);
}

void glCombinerFunc3DS(GLuint stage, GLenum channel, GLenum func) {
    flushPending();
    bool rgb, alpha;
    if (stage > 5) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!channelMask(channel, &rgb, &alpha)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (rgb) {
        int f = mapTevFunc(func, false);
        if (f < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        G.combiners.st[stage].funcRgb = (uint16_t)f;
    }
    if (alpha) {
        int f = mapTevFunc(func, true);
        if (f < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        G.combiners.st[stage].funcAlpha = (uint16_t)f;
    }
    markDirty(D_TEXENV);
}

void glCombinerScale3DS(GLuint stage, GLenum channel, GLfloat scale) {
    flushPending();
    bool rgb, alpha;
    if (stage > 5) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!channelMask(channel, &rgb, &alpha)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    int s = mapTevScale(scale);
    if (s < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (rgb) G.combiners.st[stage].scaleRgb = (uint16_t)s;
    if (alpha) G.combiners.st[stage].scaleAlpha = (uint16_t)s;
    markDirty(D_TEXENV);
}

void glCombinerColor3DS(GLuint stage, GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    flushPending();
    if (stage > 5) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    float c[4] = {r, g, b, a};
    G.combiners.st[stage].color = packABGR8(c);
    markDirty(D_TEXENV);
}

void glCombinerBufferWrite3DS(GLuint stage, GLenum channel, GLboolean write) {
    flushPending();
    bool rgb, alpha;
    if (stage > 3) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!channelMask(channel, &rgb, &alpha)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    uint8_t bit = (uint8_t)(1u << stage);
    if (rgb) G.combiners.bufWriteRgb = write ? (G.combiners.bufWriteRgb | bit) : (G.combiners.bufWriteRgb & ~bit);
    if (alpha) G.combiners.bufWriteAlpha = write ? (G.combiners.bufWriteAlpha | bit) : (G.combiners.bufWriteAlpha & ~bit);
    markDirty(D_TEXENV);
}

void glCombinerBufferColor3DS(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    flushPending();
    float c[4] = {r, g, b, a};
    G.combiners.bufColor = packABGR8(c);
    markDirty(D_TEXENV);
}

}  // extern "C"
