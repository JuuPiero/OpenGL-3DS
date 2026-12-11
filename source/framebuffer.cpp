// Framebuffer objects (render to texture) and glClear.
//
// An FBO is a citro3d C3D_FrameBuf over the color texture's level (moved to VRAM when attached)
// and an optional depth renderbuffer (VRAM). glClear uses the GX memory fill when it covers the
// whole buffer with full masks (after splitting the command list so it runs in order), else a
// full-screen quad that honours the scissor box and the write masks.
#include "gl_internal.h"
#include "core/viewport.h"
#include "core/texconv.h"

namespace gl3ds {

void invalidateTevCache();
bool g_fbIncomplete = false;

static bool renderableColor(pica::TexFmt f) { return f <= pica::TF_RGBA4; }

// Depth-texture-only framebuffers (shadow maps): see fboShadowUpdate.
static GLenum fboShadowStatus(FramebufferObj* f);
static bool fboShadowUpdate(FramebufferObj* f);
static GLenum fboShadowStatus(FramebufferObj* f) {
    if (!f->depthTex) return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
    if (f->depth) return GL_FRAMEBUFFER_UNSUPPORTED;
    TextureObj* t = f->depthTex;
    if (!t->tex.data || !(t->definedLevels & 1)) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    return GL_FRAMEBUFFER_COMPLETE;
}
// Shadow map: the depth texture's RGBA8 storage is the color buffer of the PICA shadow mode
// (24-bit depth + 8-bit intensity per texel, nearest depth kept); no depth buffer.
static bool fboShadowUpdate(FramebufferObj* f) {
    TextureObj* t = f->depthTex;
    if (!t->vram && !textureMakeVram(t)) return false;
    C3D_FrameBufTex(&f->fb, &t->tex, GPU_TEXFACE_2D, 0);
    C3D_FrameBufDepth(&f->fb, nullptr, GPU_RB_DEPTH24);
    f->fbValid = true;
    return true;
}

static GLenum fboStatus(FramebufferObj* f) {
    if (f->depthTex && (f->color || f->colorRb)) return GL_FRAMEBUFFER_UNSUPPORTED;   // shadow maps render alone
    if (!f->color && !f->colorRb && !f->depth && !f->depthTex) return GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
    if (f->colorRb) {
        RenderbufferObj* r = f->colorRb;
        if (!r->buf) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
        if (f->depth && (f->depth->width != r->width || f->depth->height != r->height)) return GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS;
        if (f->depth && !f->depth->buf) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
        return GL_FRAMEBUFFER_COMPLETE;
    }
    if (!f->color) return fboShadowStatus(f);
    TextureObj* t = f->color;
    if (!t->tex.data || !(t->definedLevels & (1u << f->colorLevel))) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    if (!renderableColor(t->fmt) || f->colorLevel > t->levels) return GL_FRAMEBUFFER_UNSUPPORTED;
    if (f->depth) {
        if (!f->depth->buf) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
        if (f->depth->width != (t->tex.width >> f->colorLevel) || f->depth->height != (t->tex.height >> f->colorLevel))
            return GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS;
    }
    return GL_FRAMEBUFFER_COMPLETE;
}

// Rebuilds the C3D framebuffer of an FBO (storage may have moved since the last bind).
static bool fboUpdate(FramebufferObj* f) {
    f->fbValid = false;
    if (fboStatus(f) != GL_FRAMEBUFFER_COMPLETE) return false;
    memset(&f->fb, 0, sizeof(f->fb));
    if (f->colorRb) {
        C3D_FrameBufAttrib(&f->fb, (u16)f->colorRb->width, (u16)f->colorRb->height, false);
        C3D_FrameBufColor(&f->fb, f->colorRb->buf, f->colorRb->colorFmt);
        if (f->depth) C3D_FrameBufDepth(&f->fb, f->depth->buf, f->depth->depthFmt);
        f->fbValid = true;
        return true;
    }
    if (!f->color) return fboShadowUpdate(f);
    TextureObj* t = f->color;
    if (!t->vram) {
        if (!textureMakeVram(t)) return false;
        t->definedLevels |= 1;
    }
    C3D_FrameBufTex(&f->fb, &t->tex, GPU_TEXFACE_2D, f->colorLevel);
    if (f->depth) C3D_FrameBufDepth(&f->fb, f->depth->buf, f->depth->depthFmt);
    else C3D_FrameBufDepth(&f->fb, nullptr, GPU_RB_DEPTH24);
    f->fbValid = true;
    return true;
}

bool framebufferBind(FramebufferObj* f) {
    if (!f) return true;
    return fboUpdate(f);
}

static FramebufferObj* fboOf(GLuint name) { return G.framebuffers.get(name); }

// GX memory fill values in the framebuffer's formats.
static u32 colorFillValue(GPU_COLORBUF fmt) {
    const float* c = G.clearColor;
    uint32_t r = clampUnorm8(c[0]), g = clampUnorm8(c[1]), b = clampUnorm8(c[2]), a = clampUnorm8(c[3]);
    switch (fmt) {
        case GPU_RB_RGBA8: return (r << 24) | (g << 16) | (b << 8) | a;
        case GPU_RB_RGB8: return (r << 16) | (g << 8) | b;
        case GPU_RB_RGB565: return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
        case GPU_RB_RGBA5551: return ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | (a >> 7);
        case GPU_RB_RGBA4: return ((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4);
        default: return 0;
    }
}

// d in [0, 1] -> an n-bit unsigned depth. In double: in float, 1.0f * 16777215.0f + 0.5f rounds to 16777216 (24-bit
// mantissa) = 0x1000000 — a clear depth of 1 became depth 0 (+ a stray stencil / intensity bit).
static u32 depthBits(float d, u32 maxValue) {
    if (!(d > 0.0f)) return 0;
    if (d >= 1.0f) return maxValue;
    const u32 v = (u32)((double)d * (double)maxValue + 0.5);
    return v > maxValue ? maxValue : v;
}

static u32 depthFillValue(GPU_DEPTHBUF fmt) {
    float d = 1.0f - G.clearDepth;  // the PICA depth is reversed (1 = near)
    switch (fmt) {
        case GPU_RB_DEPTH16: return depthBits(d, 0xFFFF);
        case GPU_RB_DEPTH24: return depthBits(d, 0xFFFFFF);
        default: return ((u32)(G.clearStencil & 0xFF) << 24) | depthBits(d, 0xFFFFFF);
    }
}

static void clearWithQuad(bool color, bool depth, bool stencil) {
    // vertices first: a ring allocation may flush the GPU
    float* v = (float*)ringAlloc(4 * 16);
    if (!v) return;
    static const float quad[16] = {-1, -1, -0.5f, 1, 1, -1, -0.5f, 1, 1, 1, -0.5f, 1, -1, 1, -0.5f, 1};
    memcpy(v, quad, sizeof(quad));
    ensureFrame();
    // an empty scissor box clears nothing: check it before any state is touched
    GpuRect sc = {0, 0, G.fbW, G.fbH};
    if (G.scissorTest) {
        FbGeom g = {G.curRotated, G.fbW, G.fbH, G.fbScale};
        sc = mapWindowRect(g, G.scissor[0], G.scissor[1], G.scissor[2], G.scissor[3]);
        if (!clampRect(&sc, G.fbW, G.fbH)) return;
    }
    // the quad is given in PICA clip space through the unlit program with identity matrices
    if (G.boundFF != FF_UNLIT) {
        C3D_BindProgram(&G.ff[FF_UNLIT].prog);
        G.boundFF = FF_UNLIT;
        G.boundUser = nullptr;
    }
    const FFProgram& p = G.ff[FF_UNLIT];
    G.ffUniformsValid = false;  // the identity mvp below replaces what uploadFFMatrices wrote
    C3D_FVec* m = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, p.uMvp, 4);
    for (int r = 0; r < 4; r++) {
        m[r].x = r == 0 ? 1.0f : 0.0f;
        m[r].y = r == 1 ? 1.0f : 0.0f;
        m[r].z = r == 2 ? 1.0f : 0.0f;
        m[r].w = r == 3 ? 1.0f : 0.0f;
    }
    C3D_FVUnifSet(GPU_VERTEX_SHADER, p.uScale, 1.0f, 0.0f, 0.0f, 0.0f);
    G.lastColorScale = 1.0f;
    C3D_SetViewport(0, 0, (u32)G.fbW, (u32)G.fbH);
    if (G.scissorTest)
        C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)sc.x, (u32)sc.y, (u32)(sc.x + sc.w), (u32)(sc.y + sc.h));
    u32 mask = 0;
    if (color) {
        if (G.colorMask[0]) mask |= GPU_WRITE_RED;
        if (G.colorMask[1]) mask |= GPU_WRITE_GREEN;
        if (G.colorMask[2]) mask |= GPU_WRITE_BLUE;
        if (G.colorMask[3]) mask |= GPU_WRITE_ALPHA;
    }
    if (depth && G.depthMask) mask |= GPU_WRITE_DEPTH;
    C3D_DepthTest(true, GPU_ALWAYS, (GPU_WRITEMASK)mask);
    C3D_DepthMap(true, 0.0f, 1.0f - G.clearDepth);  // every fragment gets the clear depth
    if (stencil) {
        C3D_StencilTest(true, GPU_ALWAYS, G.clearStencil & 0xFF, 0xFF, (int)G.stencilWriteMask);
        C3D_StencilOp(GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE, GPU_STENCIL_REPLACE);
    } else {
        C3D_StencilTest(false, GPU_ALWAYS, 0, 0xFF, 0);
    }
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_LightEnvBind(nullptr);
    for (int i = 0; i < 6; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
            C3D_TexEnvColor(env, packABGR8(G.clearColor));
        }
    }
    invalidateTevCache();
    C3D_AttrInfo ai;
    AttrInfo_Init(&ai);
    AttrInfo_AddLoader(&ai, 0, GPU_FLOAT, 4);
    for (int r = 1; r < 6; r++) AttrInfo_AddFixed(&ai, r);
    C3D_SetAttrInfo(&ai);
    G.lastAttr = ai;
    memset(G.lastFixedSig, 0xFF, sizeof(G.lastFixedSig));
    C3D_BufInfo bi;
    BufInfo_Init(&bi);
    BufInfo_Add(&bi, v, 16, 1, 0x0);
    C3D_SetBufInfo(&bi);
    G.lastBufValid = false;
    texcoord0WOff(&G.ff[FF_UNLIT].prog, true);
    enableOnlyUsedTextureUnits(0);  // the clear quad samples nothing
    C3D_DrawArrays(GPU_TRIANGLE_FAN, 0, 4);
    G.lastColorScale = 1.0f;
    // everything touched above comes back from the GL state on the next draw
    G.dirty |= D_VIEWPORT | D_DEPTHTEST | D_DEPTHMAP | D_BLEND | D_ALPHATEST | D_STENCIL | D_CULL | D_PROGRAM |
               D_MATRICES | D_TEXENV | D_TEXTURES | D_LIGHTING | D_FOG | D_UNIFORMS;
}

void clearInternal(GLbitfield mask) {
    if (!G.initialized) return;
    flushImmediate();
    ensureFrame();
    if (g_fbIncomplete) { GL3DS_ERR(GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    if (G.shadowPass) {
        // shadow map: "depth" lives in the texture: fill 24-bit depth (big-endian) + intensity 255
        if (!(mask & GL_DEPTH_BUFFER_BIT)) return;
        u32 d = depthBits(G.clearDepth, 0xFFFFFF);
        u32 v = (d >> 16) | (((d >> 8) & 0xFF) << 8) | ((d & 0xFF) << 16) | 0xFF000000u;
        checkCommandSpace(64);
        frameSplit();
        C3D_FrameBufClear(G.curFb, C3D_CLEAR_COLOR, v, 0);
        if (g_profOn) profNoteFill();
        G.queueEntries += 2;
        C3D_SetFrameBuf(G.curFb);
        return;
    }
    C3D_FrameBuf* fb = G.curFb;
    bool color = (mask & GL_COLOR_BUFFER_BIT) != 0 && fb->colorBuf;
    bool depth = (mask & GL_DEPTH_BUFFER_BIT) != 0 && fb->depthBuf;
    bool stencil = (mask & GL_STENCIL_BUFFER_BIT) != 0 && fb->depthBuf && fb->depthFmt == GPU_RB_DEPTH24_STENCIL8;
    if (!color && !depth && !stencil) return;
    if (color && !G.colorMask[0] && !G.colorMask[1] && !G.colorMask[2] && !G.colorMask[3]) color = false;
    if (depth && !G.depthMask) depth = false;
    if (stencil && (G.stencilWriteMask & 0xFF) == 0) stencil = false;
    if (!color && !depth && !stencil) return;
    bool full = true;
    if (G.scissorTest) {
        full = G.scissor[0] <= 0 && G.scissor[1] <= 0 && G.scissor[0] + G.scissor[2] >= G.winW &&
               G.scissor[1] + G.scissor[3] >= G.winH;
    }
    bool colorAll = !color || (G.colorMask[0] && G.colorMask[1] && G.colorMask[2] && G.colorMask[3]);
    bool d24s8 = fb->depthFmt == GPU_RB_DEPTH24_STENCIL8;
    // a fill writes depth and stencil together
    bool dsOk = (!depth && !stencil) || (depth && stencil && (G.stencilWriteMask & 0xFF) == 0xFF) ||
                (depth && !stencil && (!d24s8 || !G.everStencil));
    if (full && colorAll && dsOk) {
        checkCommandSpace(64);
        frameSplit();  // queue the draws recorded so far before the fill
        // one buffer per memory fill: a fill of color + depth runs on both PSC units, but libctru's GX queue
        // completes the command on PSC0 alone — on hardware the next command list then never finished
        // (black screen; Citra completes both units at once). Single fills always use unit 0 / PSC0.
        bool depthFill = depth || stencil;
        if (color) C3D_FrameBufClear(fb, C3D_CLEAR_COLOR, colorFillValue(fb->colorFmt), 0);
        if (color && g_profOn) profNoteFill();
        if (depthFill) C3D_FrameBufClear(fb, C3D_CLEAR_DEPTH, 0, depthFillValue(fb->depthFmt));
        if (depthFill && g_profOn) profNoteFill();
        G.queueEntries += 1 + (color ? 1 : 0) + (depthFill ? 1 : 0);
        // the framebuffer is bound again (cache invalidated) before the next draw
        C3D_SetFrameBuf(fb);
        return;
    }
    checkCommandSpace(512);
    clearWithQuad(color, depth, stencil);
}

static RenderbufferObj* rbOf(GLuint name) { return G.renderbuffers.get(name); }

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glClear(GLbitfield mask) {
    if (mask & ~(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (mask & GL_ACCUM_BUFFER_BIT) {
        accumClear();
        mask &= ~(GLbitfield)GL_ACCUM_BUFFER_BIT;
    }
    clearInternal(mask);
}

void glGenFramebuffers(GLsizei n, GLuint* out) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLuint name = 1;
    for (GLsizei i = 0; i < n; i++) {
        name = G.framebuffers.freeName(name);
        FramebufferObj* f = allocObj<FramebufferObj>();
        f->name = name;
        if (!G.framebuffers.set(name, f)) { freeObj(f); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        out[i] = name;
    }
}

void glDeleteFramebuffers(GLsizei n, const GLuint* names) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    for (GLsizei i = 0; i < n; i++) {
        FramebufferObj* f = fboOf(names[i]);
        if (!f) continue;
        if (G.drawFbo == f) {
            G.drawFbo = nullptr;
            markDirty(D_FRAMEBUFFER);
        }
        if (f->color) f->color->fboRefs--;
        G.framebuffers.set(names[i], nullptr);
        freeObj(f);
    }
}

void glBindFramebuffer(GLenum target, GLuint name) {
    flushPending();
    if (target != GL_FRAMEBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    FramebufferObj* f = nullptr;
    if (name) {
        f = fboOf(name);
        if (!f) {
            f = allocObj<FramebufferObj>();
            f->name = name;
            if (!G.framebuffers.set(name, f)) { freeObj(f); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        }
    }
    if (G.drawFbo == f) return;
    G.drawFbo = f;
    markDirty(D_FRAMEBUFFER);
}

GLboolean glIsFramebuffer(GLuint name) { return fboOf(name) != nullptr; }

GLenum glCheckFramebufferStatus(GLenum target) {
    if (target != GL_FRAMEBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return 0; }
    if (!G.drawFbo) return GL_FRAMEBUFFER_COMPLETE;
    return fboStatus(G.drawFbo);
}

void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    if (target != GL_FRAMEBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    FramebufferObj* f = G.drawFbo;
    if (!f) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (attachment == GL_DEPTH_ATTACHMENT) {
        TextureObj* d = texture ? G.textures.get(texture) : nullptr;
        if (texture && (!d || textarget != GL_TEXTURE_2D || !d->depthTex)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        flushImmediate();
        f->depthTex = d;
        f->depth = nullptr;
        f->fbValid = false;
        if (d && d->tex.data && !f->color && !f->colorRb) fboUpdate(f);
        markDirty(D_FRAMEBUFFER);
        return;
    }
    if (attachment != GL_COLOR_ATTACHMENT0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    TextureObj* t = nullptr;
    if (texture) {
        if (textarget != GL_TEXTURE_2D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        t = G.textures.get(texture);
        if (!t) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        if (level < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    }
    flushImmediate();
    if (f->color) f->color->fboRefs--;
    f->color = t;
    f->colorLevel = level;
    if (t) t->fboRefs++;
    f->fbValid = false;
    if (t && t->tex.data) fboUpdate(f);  // moves the storage to VRAM now
    markDirty(D_FRAMEBUFFER);
}

void glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum rbtarget, GLuint renderbuffer) {
    if (target != GL_FRAMEBUFFER || (renderbuffer && rbtarget != GL_RENDERBUFFER)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    FramebufferObj* f = G.drawFbo;
    if (!f) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (attachment != GL_DEPTH_ATTACHMENT && attachment != GL_STENCIL_ATTACHMENT && attachment != GL_DEPTH_STENCIL_ATTACHMENT &&
        attachment != GL_COLOR_ATTACHMENT0) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    RenderbufferObj* rb = renderbuffer ? rbOf(renderbuffer) : nullptr;
    if (renderbuffer && !rb) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    if (attachment == GL_COLOR_ATTACHMENT0) {
        if (rb && !rb->color && rb->buf) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        if (f->color) { f->color->fboRefs--; f->color = nullptr; }
        f->colorRb = rb;
        f->fbValid = false;
        markDirty(D_FRAMEBUFFER);
        return;
    }
    if (rb && rb->color) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    f->depthTex = nullptr;
    f->depth = rb;
    f->fbValid = false;
    markDirty(D_FRAMEBUFFER);
}

void glGenRenderbuffers(GLsizei n, GLuint* out) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLuint name = 1;
    for (GLsizei i = 0; i < n; i++) {
        name = G.renderbuffers.freeName(name);
        RenderbufferObj* r = allocObj<RenderbufferObj>();
        r->name = name;
        if (!G.renderbuffers.set(name, r)) { freeObj(r); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        out[i] = name;
    }
}

void glDeleteRenderbuffers(GLsizei n, const GLuint* names) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    for (GLsizei i = 0; i < n; i++) {
        RenderbufferObj* r = rbOf(names[i]);
        if (!r) continue;
        for (uint32_t k = 0; k < G.framebuffers.cap; k++) {
            FramebufferObj* f = G.framebuffers.items[k];
            if (f && f->colorRb == r) {
                f->colorRb = nullptr;
                f->fbValid = false;
                if (G.drawFbo == f) markDirty(D_FRAMEBUFFER);
            }
            if (f && f->depth == r) {
                f->depth = nullptr;
                f->fbValid = false;
                if (G.drawFbo == f) markDirty(D_FRAMEBUFFER);
            }
        }
        if (G.boundRenderbuffer == r) G.boundRenderbuffer = nullptr;
        if (r->buf) deferFree(r->buf, true);
        G.renderbuffers.set(names[i], nullptr);
        freeObj(r);
    }
}

void glBindRenderbuffer(GLenum target, GLuint name) {
    if (target != GL_RENDERBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    RenderbufferObj* r = nullptr;
    if (name) {
        r = rbOf(name);
        if (!r) {
            r = allocObj<RenderbufferObj>();
            r->name = name;
            if (!G.renderbuffers.set(name, r)) { freeObj(r); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        }
    }
    G.boundRenderbuffer = r;
}

GLboolean glIsRenderbuffer(GLuint name) { return rbOf(name) != nullptr; }

void glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height) {
    if (target != GL_RENDERBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    RenderbufferObj* r = G.boundRenderbuffer;
    if (!r) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    GPU_DEPTHBUF fmt = GPU_RB_DEPTH24;
    GPU_COLORBUF cfmt = GPU_RB_RGBA8;
    bool color = false;
    switch (internalformat) {
        case GL_DEPTH_COMPONENT16: fmt = GPU_RB_DEPTH16; break;
        case GL_DEPTH_COMPONENT24: case GL_DEPTH_COMPONENT: fmt = GPU_RB_DEPTH24; break;
        case GL_DEPTH24_STENCIL8: case GL_DEPTH_STENCIL: case GL_STENCIL_INDEX8: fmt = GPU_RB_DEPTH24_STENCIL8; break;
        case GL_RGBA8: case GL_RGBA: color = true; cfmt = GPU_RB_RGBA8; break;
        case GL_RGB8: case GL_RGB: color = true; cfmt = GPU_RB_RGB8; break;
        case GL_RGB565: color = true; cfmt = GPU_RB_RGB565; break;
        case GL_RGB5_A1: color = true; cfmt = GPU_RB_RGBA5551; break;
        case GL_RGBA4: color = true; cfmt = GPU_RB_RGBA4; break;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    if (width < 1 || height < 1 || width > 1024 || height > 1024) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    if (r->buf) deferFree(r->buf, true);
    // the PICA renders in 8x8 tiles: sizes are rounded up to multiples of 8
    u32 aw = ((u32)width + 7) & ~7u, ah = ((u32)height + 7) & ~7u;
    r->buf = vramAlloc(color ? C3D_CalcColorBufSize(aw, ah, cfmt) : C3D_CalcDepthBufSize(aw, ah, fmt));
    r->color = color;
    r->colorFmt = cfmt;
    if (!r->buf) { GL3DS_ERR(GL_OUT_OF_MEMORY); r->width = r->height = 0; return; }
    r->width = (int)aw;
    r->height = (int)ah;
    r->format = internalformat;
    r->depthFmt = fmt;
    for (uint32_t k = 0; k < G.framebuffers.cap; k++) {
        FramebufferObj* f = G.framebuffers.items[k];
        if (f && f->depth == r) {
            f->fbValid = false;
            if (G.drawFbo == f) markDirty(D_FRAMEBUFFER);
        }
    }
}

void glGetRenderbufferParameteriv(GLenum target, GLenum pname, GLint* params) {
    if (target != GL_RENDERBUFFER) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    RenderbufferObj* r = G.boundRenderbuffer;
    if (!r) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    switch (pname) {
        case GL_RENDERBUFFER_WIDTH: *params = r->width; break;
        case GL_RENDERBUFFER_HEIGHT: *params = r->height; break;
        case GL_RENDERBUFFER_INTERNAL_FORMAT: *params = (GLint)r->format; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

}  // extern "C"

// ---------------------------------------------------------------------------------------------
// Read-back: glReadPixels, glCopyTexImage2D, glCopyTexSubImage2D

namespace gl3ds {

static int colorBufBytes(GPU_COLORBUF f) {
    switch (f) {
        case GPU_RB_RGBA8: return 4;
        case GPU_RB_RGB8: return 3;
        default: return 2;
    }
}

static void decodeColor(GPU_COLORBUF f, const uint8_t* p, uint8_t c[4]) {
    switch (f) {
        case GPU_RB_RGBA8: c[0] = p[3]; c[1] = p[2]; c[2] = p[1]; c[3] = p[0]; return;
        case GPU_RB_RGB8: c[0] = p[2]; c[1] = p[1]; c[2] = p[0]; c[3] = 255; return;
        default: {
            pica::TexFmt tf = f == GPU_RB_RGB565 ? pica::TF_RGB565 : f == GPU_RB_RGBA5551 ? pica::TF_RGBA5551 : pica::TF_RGBA4;
            decodeTexel(tf, p, c);
            return;
        }
    }
}

// Reads the GL window rectangle (x, y, w, h) of the current framebuffer as RGBA8 rows from the
// bottom (GL order), or depth (0..1 floats) when depthOut is given. Waits for the GPU.
bool readFramebuffer(int x, int y, int w, int h, uint8_t* rgba, float* depthOut) {
    ensureFrame();
    if (g_fbIncomplete || !G.curFb) return false;
    C3D_FrameBuf* fb = G.curFb;
    void* src = depthOut ? fb->depthBuf : fb->colorBuf;
    if (!src) return false;
    int bpp = depthOut ? (fb->depthFmt == GPU_RB_DEPTH16 ? 2 : fb->depthFmt == GPU_RB_DEPTH24 ? 3 : 4) : colorBufBytes(fb->colorFmt);
    u32 bytes = (u32)fb->width * fb->height * (u32)bpp;
    uint8_t* staging = (uint8_t*)linearAllocTracked(bytes);
    if (!staging) return false;
    gpuBeginSync();
    GSPGPU_FlushDataCache(staging, bytes);
    C3D_SyncTextureCopy((u32*)src, 0, (u32*)staging, 0, bytes, 8);
    GSPGPU_InvalidateDataCache(staging, bytes);
    gpuEndSync();
    const int s = G.fbScale;
    const int fw = fb->width, fh = fb->height;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int px = x + i, py = y + j;
            uint8_t c[4] = {0, 0, 0, 0};
            float d = 0;
            if (px >= 0 && py >= 0 && px < G.winW && py < G.winH) {
                // GL window pixel -> GPU framebuffer pixel (gx, gy), stored at row fh - 1 - gy
                int gx, gy;
                if (G.curRotated) { gx = py * s; gy = (G.winW - 1 - px) * s; }
                else { gx = px; gy = py; }
                int row = fh - 1 - gy;
                if (gx >= 0 && gx < fw && row >= 0 && row < fh) {
                    const uint8_t* p = staging + (size_t)tiledIndex((uint32_t)gx, (uint32_t)row, (uint32_t)fw) * bpp;
                    if (depthOut) {
                        uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | (bpp > 2 ? (uint32_t)p[2] << 16 : 0);
                        float pd = bpp == 2 ? v / 65535.0f : v / 16777215.0f;
                        d = 1.0f - pd;   // the PICA depth is reversed
                    } else {
                        decodeColor(fb->colorFmt, p, c);
                    }
                }
            }
            if (depthOut) depthOut[(size_t)j * w + i] = d;
            else memcpy(rgba + ((size_t)j * w + i) * 4, c, 4);
        }
    }
    deferFree(staging, false);
    return true;
}

}  // namespace gl3ds

extern "C" {

void glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid* pixels) {
    if (width < 0 || height < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!width || !height || !pixels) return;
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    int align = G.packAlignment;
    if (format == GL_DEPTH_COMPONENT) {
        int bpe = type == GL_FLOAT ? 4 : type == GL_UNSIGNED_INT ? 4 : type == GL_UNSIGNED_SHORT ? 2 : 0;
        if (!bpe) { GL3DS_ERR(GL_INVALID_ENUM); return; }
        float* d = (float*)malloc((size_t)width * height * sizeof(float));
        if (!d) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        if (!readFramebuffer(x, y, width, height, nullptr, d)) { free(d); GL3DS_ERR(GL_INVALID_OPERATION); return; }
        int rowBytes = (width * bpe + align - 1) / align * align;
        for (int j = 0; j < height; j++)
            for (int i = 0; i < width; i++) {
                uint8_t* o = (uint8_t*)pixels + (size_t)j * rowBytes + (size_t)i * bpe;
                float v = d[(size_t)j * width + i];
                if (type == GL_FLOAT) memcpy(o, &v, 4);
                else if (type == GL_UNSIGNED_INT) { uint32_t u = (uint32_t)(v * 4294967295.0); memcpy(o, &u, 4); }
                else { uint16_t u = (uint16_t)(v * 65535.0f + 0.5f); memcpy(o, &u, 2); }
            }
        free(d);
        return;
    }
    int bpe;
    if (format == GL_RGBA && type == GL_UNSIGNED_BYTE) bpe = 4;
    else if (format == GL_RGB && type == GL_UNSIGNED_BYTE) bpe = 3;
    else if (format == GL_RGB && type == GL_UNSIGNED_SHORT_5_6_5) bpe = 2;
    else if (format == GL_RGBA && (type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1)) bpe = 2;
    else if ((format == GL_LUMINANCE || format == GL_ALPHA) && type == GL_UNSIGNED_BYTE) bpe = 1;
    else { GL3DS_ERR(GL_INVALID_ENUM); return; }
    uint8_t* rgba = (uint8_t*)malloc((size_t)width * height * 4);
    if (!rgba) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (!readFramebuffer(x, y, width, height, rgba, nullptr)) { free(rgba); GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int rowBytes = (width * bpe + align - 1) / align * align;
    for (int j = 0; j < height; j++)
        for (int i = 0; i < width; i++) {
            const uint8_t* c = rgba + ((size_t)j * width + i) * 4;
            uint8_t* o = (uint8_t*)pixels + (size_t)j * rowBytes + (size_t)i * bpe;
            if (bpe == 4) memcpy(o, c, 4);
            else if (bpe == 3) memcpy(o, c, 3);
            else if (bpe == 1) o[0] = format == GL_ALPHA ? c[3] : c[0];
            else {
                uint16_t v;
                if (type == GL_UNSIGNED_SHORT_5_6_5) v = (uint16_t)(((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3));
                else if (type == GL_UNSIGNED_SHORT_4_4_4_4) v = (uint16_t)(((c[0] >> 4) << 12) | ((c[1] >> 4) << 8) | ((c[2] >> 4) << 4) | (c[3] >> 4));
                else v = (uint16_t)(((c[0] >> 3) << 11) | ((c[1] >> 3) << 6) | ((c[2] >> 3) << 1) | (c[3] >> 7));
                memcpy(o, &v, 2);
            }
        }
    free(rgba);
}

void glCopyTexImage2D(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border) {
    if (width < 0 || height < 0 || border) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    uint8_t* rgba = (uint8_t*)malloc((size_t)(width ? width : 1) * (height ? height : 1) * 4);
    if (!rgba) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (width && height && !readFramebuffer(x, y, width, height, rgba, nullptr)) { free(rgba); GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int saved = G.unpackAlignment;
    G.unpackAlignment = 4;
    glTexImage2D(target, level, (GLint)internalformat, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    G.unpackAlignment = saved;
    free(rgba);
}

void glCopyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    if (width < 0 || height < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!width || !height) return;
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    uint8_t* rgba = (uint8_t*)malloc((size_t)width * height * 4);
    if (!rgba) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (!readFramebuffer(x, y, width, height, rgba, nullptr)) { free(rgba); GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int saved = G.unpackAlignment;
    G.unpackAlignment = 4;
    glTexSubImage2D(target, level, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    G.unpackAlignment = saved;
    free(rgba);
}

}  // extern "C"

namespace gl3ds {

// Writes RGBA8 (GL rows from the bottom) into the window rectangle of the current color buffer
// (color write mask honoured). Read-modify-write of the whole buffer through synchronous copies.
bool writeFramebuffer(int x, int y, int w, int h, const uint8_t* rgba) {
    ensureFrame();
    if (g_fbIncomplete || !G.curFb || !G.curFb->colorBuf) return false;
    C3D_FrameBuf* fb = G.curFb;
    int bpp = colorBufBytes(fb->colorFmt);
    u32 bytes = (u32)fb->width * fb->height * (u32)bpp;
    uint8_t* staging = (uint8_t*)linearAllocTracked(bytes);
    if (!staging) return false;
    gpuBeginSync();
    GSPGPU_FlushDataCache(staging, bytes);
    C3D_SyncTextureCopy((u32*)fb->colorBuf, 0, (u32*)staging, 0, bytes, 8);
    GSPGPU_InvalidateDataCache(staging, bytes);
    const int s = G.fbScale;
    const int fw = fb->width, fh = fb->height;
    pica::TexFmt tf = fb->colorFmt == GPU_RB_RGBA8 ? pica::TF_RGBA8 : fb->colorFmt == GPU_RB_RGB8 ? pica::TF_RGB8 :
                      fb->colorFmt == GPU_RB_RGB565 ? pica::TF_RGB565 : fb->colorFmt == GPU_RB_RGBA5551 ? pica::TF_RGBA5551 : pica::TF_RGBA4;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int px = x + i, py = y + j;
            if (px < 0 || py < 0 || px >= G.winW || py >= G.winH) continue;
            const uint8_t* c = rgba + ((size_t)j * w + i) * 4;
            for (int sy = 0; sy < (G.curRotated ? s : 1); sy++)
                for (int sx = 0; sx < (G.curRotated ? s : 1); sx++) {
                    int gx, gy;
                    if (G.curRotated) { gx = py * s + sx; gy = (G.winW - 1 - px) * s + sy; }
                    else { gx = px; gy = py; }
                    int row = fh - 1 - gy;
                    if (gx < 0 || gx >= fw || row < 0 || row >= fh) continue;
                    uint8_t* p = staging + (size_t)tiledIndex((uint32_t)gx, (uint32_t)row, (uint32_t)fw) * bpp;
                    uint8_t old[4], out[4];
                    decodeColor(fb->colorFmt, p, old);
                    for (int k = 0; k < 4; k++) out[k] = G.colorMask[k] ? c[k] : old[k];
                    encodeTexel(tf, out, p);
                }
        }
    GSPGPU_FlushDataCache(staging, bytes);
    C3D_SyncTextureCopy((u32*)staging, 0, (u32*)fb->colorBuf, 0, bytes, 8);
    gpuEndSync();
    deferFree(staging, false);
    return true;
}

}  // namespace gl3ds
