// Per-fragment / rasterizer state entry points (recorded, uploaded by validate()).
#include "gl_internal.h"

using namespace gl3ds;

static inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

extern "C" {

void glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    flushPending();
    if (width < 0 || height < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (G.viewport[0] == x && G.viewport[1] == y && G.viewport[2] == width && G.viewport[3] == height) return;
    G.viewport[0] = x; G.viewport[1] = y; G.viewport[2] = width; G.viewport[3] = height;
    markDirty(D_VIEWPORT);
}

void glDepthRangef(GLclampf n, GLclampf f) {
    flushPending();
    G.depthNear = clamp01(n);
    G.depthFar = clamp01(f);
    markDirty(D_DEPTHMAP | D_FOG);
}

void glDepthRange(GLclampd n, GLclampd f) { glDepthRangef((float)n, (float)f); }

void glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    flushPending();
    if (width < 0 || height < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.scissor[0] = x; G.scissor[1] = y; G.scissor[2] = width; G.scissor[3] = height;
    if (G.scissorTest) markDirty(D_VIEWPORT);
}

void glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    flushPending();
    G.clearColor[0] = clamp01(r); G.clearColor[1] = clamp01(g);
    G.clearColor[2] = clamp01(b); G.clearColor[3] = clamp01(a);
}

void glClearDepthf(GLclampf d) { G.clearDepth = clamp01(d); }
void glClearDepth(GLclampd d) { G.clearDepth = clamp01((float)d); }
void glClearStencil(GLint s) { G.clearStencil = s; }

void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    flushPending();
    G.colorMask[0] = r; G.colorMask[1] = g; G.colorMask[2] = b; G.colorMask[3] = a;
    markDirty(D_DEPTHTEST);
}

void glDepthMask(GLboolean flag) {
    flushPending();
    if (G.depthMask == (flag != 0)) return;
    G.depthMask = flag != 0;
    markDirty(D_DEPTHTEST);
}

void glDepthFunc(GLenum func) {
    flushPending();
    if (mapDepthFunc(func) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (G.depthFunc == func) return;
    G.depthFunc = func;
    markDirty(D_DEPTHTEST);
}

void glStencilFunc(GLenum func, GLint ref, GLuint mask) {
    flushPending();
    if (mapCompareFunc(func) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.stencilFunc = func;
    G.stencilRef = ref < 0 ? 0 : (ref > 255 ? 255 : ref);
    G.stencilValueMask = mask & 0xFF;
    markDirty(D_STENCIL);
}

void glStencilMask(GLuint mask) {
    flushPending();
    G.stencilWriteMask = mask & 0xFF;
    markDirty(D_STENCIL);
}

void glStencilOp(GLenum fail, GLenum zfail, GLenum zpass) {
    flushPending();
    if (mapStencilOp(fail) < 0 || mapStencilOp(zfail) < 0 || mapStencilOp(zpass) < 0) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    G.stencilFail = fail; G.stencilZFail = zfail; G.stencilZPass = zpass;
    markDirty(D_STENCIL);
}

void glBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) {
    flushPending();
    if (mapBlendFactor(srcRGB) < 0 || mapBlendFactor(dstRGB) < 0 || mapBlendFactor(srcAlpha) < 0 ||
        mapBlendFactor(dstAlpha) < 0) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    G.blendSrcRgb = srcRGB; G.blendDstRgb = dstRGB; G.blendSrcA = srcAlpha; G.blendDstA = dstAlpha;
    markDirty(D_BLEND);
}

void glBlendFunc(GLenum s, GLenum d) { glBlendFuncSeparate(s, d, s, d); }

void glBlendEquationSeparate(GLenum modeRGB, GLenum modeAlpha) {
    flushPending();
    if (mapBlendEquation(modeRGB) < 0 || mapBlendEquation(modeAlpha) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.blendEqRgb = modeRGB; G.blendEqA = modeAlpha;
    markDirty(D_BLEND);
}

void glBlendEquation(GLenum mode) { glBlendEquationSeparate(mode, mode); }

void glBlendColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) {
    flushPending();
    G.blendColor[0] = clamp01(r); G.blendColor[1] = clamp01(g);
    G.blendColor[2] = clamp01(b); G.blendColor[3] = clamp01(a);
    markDirty(D_BLEND);
}

void glAlphaFunc(GLenum func, GLclampf ref) {
    flushPending();
    if (mapCompareFunc(func) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.alphaFunc = func;
    G.alphaRef = clamp01(ref);
    markDirty(D_ALPHATEST);
}

void glLogicOp(GLenum opcode) {
    flushPending();
    if (mapLogicOp(opcode) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.logicOp = opcode;
    markDirty(D_BLEND);
}

void glCullFace(GLenum mode) {
    flushPending();
    if (mode != GL_FRONT && mode != GL_BACK && mode != GL_FRONT_AND_BACK) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.cullMode = mode;
    markDirty(D_CULL);
}

void glFrontFace(GLenum mode) {
    flushPending();
    if (mode != GL_CW && mode != GL_CCW) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.frontFace = mode;
    markDirty(D_CULL);
}

void glPolygonOffset(GLfloat factor, GLfloat units) {
    flushPending();
    G.polyFactor = factor;
    G.polyUnits = units;
    if (G.polygonOffsetFill) markDirty(D_DEPTHMAP);
}

void glShadeModel(GLenum mode) {
    flushPending();
    // The PICA always interpolates (Gouraud); GL_FLAT is accepted but renders smooth.
    if (mode != GL_FLAT && mode != GL_SMOOTH) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.shadeModel = mode;
}

void glLineWidth(GLfloat width) {
    flushPending();
    if (width <= 0.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.lineWidth = width;
}

void glPointSize(GLfloat size) {
    flushPending();
    if (size <= 0.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.pointSize = size;
}

}  // extern "C"
