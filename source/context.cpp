// Context creation, frame management, GPU work tracking, errors, glEnable / glGet*.
#include <new>
#include "gl_internal.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace gl3ds {

Context G;

static const uint32_t kDefaultCmdBuf = 512 * 1024;
static const uint32_t kDefaultRing = 1024 * 1024;
static const uint32_t kMaxQueueEntries = 24;  // citro3d's gx queue holds 32

#define DISPLAY_TRANSFER_FLAGS(scale)                                                              \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |                \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |   \
     GX_TRANSFER_SCALING(scale))

void setError(GLenum e) {
    if (G.error == GL_NO_ERROR) G.error = e;
}

void logf(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(buf)) n = sizeof(buf) - 1;
    svcOutputDebugString(buf, n);
}

void markDirty(uint32_t bits) {
    if (G.imm.pending) flushImmediate();
    G.dirty |= bits;
}

bool objectInUse(uint32_t useStamp) { return useStamp > G.completed; }

void deferFree(void* p, bool vram) {
    if (!p) return;
    if (G.freeCount == G.freeCap) {
        uint32_t ncap = G.freeCap ? G.freeCap * 2 : 64;
        DeferredFree* n = (DeferredFree*)realloc(G.frees, ncap * sizeof(DeferredFree));
        if (!n) {
            // cannot track it: wait for the GPU and free now
            gpuFlushAndWait();
            if (vram) vramFree(p); else linearFree(p);
            return;
        }
        G.frees = n;
        G.freeCap = ncap;
    }
    G.frees[G.freeCount++] = DeferredFree{p, G.stamp, (uint8_t)(vram ? 1 : 0)};
}

void processFrees() {
    uint32_t w = 0;
    for (uint32_t i = 0; i < G.freeCount; i++) {
        DeferredFree& f = G.frees[i];
        if (f.stamp <= G.completed) {
            if (f.kind) vramFree(f.ptr); else linearFree(f.ptr);
        } else {
            G.frees[w++] = f;
        }
    }
    G.freeCount = w;
}

void* linearAllocTracked(size_t size) {
    void* p = linearAlloc(size);
    if (!p && G.freeCount) {
        // memory may be waiting in the deferred list: let the GPU finish and retry
        gpuFlushAndWait();
        p = linearAlloc(size);
    }
    return p;
}

static C3D_RenderTarget* screenTarget() {
    if (G.screen == GL3DS_SCREEN_BOTTOM) return G.screens[2];
    if (G.eye == GL3DS_EYE_RIGHT && G.screens[1]) return G.screens[1];
    return G.screens[0];
}

extern bool g_fbIncomplete;

void applyFramebuffer() {
    g_fbIncomplete = false;
    if (G.drawFbo && !framebufferBind(G.drawFbo)) g_fbIncomplete = true;  // draws are skipped
    if (G.drawFbo && G.drawFbo->fbValid) {
        C3D_FrameBuf* fb = &G.drawFbo->fb;
        C3D_SetFrameBuf(fb);
        C3D_SetViewport(0, 0, fb->width, fb->height);
        G.curFb = fb;
        G.curRotated = false;
        G.fbW = fb->width;
        G.fbH = fb->height;
        G.winW = fb->width;
        G.winH = fb->height;
        G.fbScale = 1;
    } else {
        C3D_RenderTarget* t = screenTarget();
        if (!t) t = G.screens[0];
        C3D_FrameDrawOn(t);
        G.curFb = &t->frameBuf;
        G.curRotated = true;
        G.fbW = t->frameBuf.width;
        G.fbH = t->frameBuf.height;
        // supersampling applies to the top screen targets only
        G.fbScale = (t == G.screens[2]) ? 1 : G.ssaa;
        G.winW = G.fbH / G.fbScale;
        G.winH = G.fbW / G.fbScale;
    }
    // shadow map pass: a framebuffer whose only attachment is a depth texture
    bool shadow = G.drawFbo && G.drawFbo->fbValid && G.drawFbo->depthTex && !G.drawFbo->color && !G.drawFbo->colorRb;
    if (shadow != G.shadowPass) {
        G.shadowPass = shadow;
        C3D_FragOpMode(shadow ? GPU_FRAGOPMODE_SHADOW : GPU_FRAGOPMODE_GL);
        if (shadow) C3D_FragOpShadow(1.0f, 0.0f);
        G.dirty |= D_TEXENV | D_ALPHATEST | D_DEPTHTEST;
    }
    // viewport / clip fix depend on the target; textures may have been rendered to
    G.dirty = (G.dirty & ~D_FRAMEBUFFER) | D_VIEWPORT | D_MATRICES | D_TEXTURES | D_DEPTHMAP;
}

void ensureFrame() {
    if (!G.inFrame) {
        uint64_t w0 = svcGetSystemTick();
        C3D_FrameBegin((G.flags & GL3DS_INIT_VSYNC_OFF) ? 0 : C3D_FRAME_SYNCDRAW);
        G.frameWaitTicks += svcGetSystemTick() - w0;
        if (g_profOn) profRunFinished();
        G.inFrame = true;
        // FrameBegin waited for the previous frame: everything submitted so far is complete
        G.completed = G.stamp - 1;
        processFrees();
        G.ringUsed = 0;
        G.queueEntries = 0;
        G.dirty |= D_FRAMEBUFFER;
        g_texUnitsPending = true;  // an APT restore before this frame re-dirtied citro3d's texture state
        g_clipOffWritten = false;
    }
    if (G.dirty & D_FRAMEBUFFER) applyFramebuffer();
}

void gpuFlushAndWait() {
    if (!G.inFrame) return;
    // End the frame without presenting anything: hide the screen targets from FrameEnd
    bool used[3];
    for (int i = 0; i < 3; i++) {
        used[i] = G.screens[i] && G.screens[i]->used;
        if (G.screens[i]) G.screens[i]->used = false;
    }
    if (g_profOn) profBeforeFrameEnd();
    C3D_FrameEnd(0);
    if (g_profOn) profAfterFrameEnd(false, 0);
    uint64_t w0 = svcGetSystemTick();
    C3D_FrameBegin(0);  // waits for the queue
    G.frameWaitTicks += svcGetSystemTick() - w0;
    if (g_profOn) profRunFinished();
    for (int i = 0; i < 3; i++)
        if (G.screens[i]) G.screens[i]->used = used[i];
    G.completed = G.stamp;
    G.stamp++;
    processFrees();
    G.ringUsed = 0;
    G.queueEntries = 0;
    G.frameFlushes++;
    G.dirty |= D_FRAMEBUFFER;
}

// Synchronous GX transfers (VRAM read-back): everything recorded is submitted and the frame
// ended; C3D_Sync* then wait for the GPU and run the transfer at once; gpuEndSync() begins a
// new frame (same bookkeeping as gpuFlushAndWait).
static bool g_syncInFrame = false, g_syncUsed[3];
void gpuBeginSync() {
    flushImmediate();
    g_syncInFrame = G.inFrame;
    if (!G.inFrame) return;
    for (int i = 0; i < 3; i++) {
        g_syncUsed[i] = G.screens[i] && G.screens[i]->used;
        if (G.screens[i]) G.screens[i]->used = false;
    }
    if (g_profOn) profBeforeFrameEnd();
    C3D_FrameEnd(0);
    if (g_profOn) profAfterFrameEnd(false, 0);
}
void gpuEndSync() {
    if (!g_syncInFrame) return;
    uint64_t w0 = svcGetSystemTick();
    C3D_FrameBegin(0);
    G.frameWaitTicks += svcGetSystemTick() - w0;
    if (g_profOn) profRunFinished();
    for (int i = 0; i < 3; i++)
        if (G.screens[i]) G.screens[i]->used = g_syncUsed[i];
    G.completed = G.stamp;
    G.stamp++;
    processFrees();
    G.ringUsed = 0;
    G.queueEntries = 0;
    G.frameFlushes++;
    G.dirty |= D_FRAMEBUFFER;
}

uint8_t* ringAlloc(uint32_t bytes, uint32_t align) {
    uint32_t off = (G.ringUsed + align - 1) & ~(align - 1);
    if (off + bytes > G.ringSize) {
        if (bytes > G.ringSize) return nullptr;
        gpuFlushAndWait();
        off = 0;
    }
    G.ringUsed = off + bytes;
    if (G.ringUsed > G.ringPeak) G.ringPeak = G.ringUsed;
    return G.ring + off;
}

bool checkCommandSpace(uint32_t words) {
    u32 size = 0, offset = 0;
    GPUCMD_GetBuffer(nullptr, &size, &offset);
    if (offset + words + 256 > size || G.queueEntries >= kMaxQueueEntries) {
        gpuFlushAndWait();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------

static void initDefaults() {
    for (int i = 0; i < 32; i++) G.mvStack[i] = Mat4::identity();
    for (int i = 0; i < 4; i++) G.projStack[i] = Mat4::identity();
    for (int u = 0; u < 3; u++)
        for (int i = 0; i < 4; i++) G.texStack[u][i] = Mat4::identity();
    for (int u = 0; u < 3; u++) {
        textureInitDefaults(&G.defaultTex[u], 0);
        G.bound2D[u] = &G.defaultTex[u];
        textureInitDefaults(&G.defaultCube[u], 0);
        G.defaultCube[u].target = GL_TEXTURE_CUBE_MAP;
        G.defaultCube[u].isCube = true;
        G.boundCube[u] = &G.defaultCube[u];
        textureInitDefaults(&G.default1D[u], 0);
        G.default1D[u].target = GL_TEXTURE_1D;
        G.bound1D[u] = &G.default1D[u];
    }
    // light 0 is white by default
    for (int c = 0; c < 4; c++) {
        G.lights[0].diffuse[c] = 1.0f;
        G.lights[0].specular[c] = 1.0f;
    }
    for (int i = 0; i < 16; i++) {
        G.attribValue[i][0] = G.attribValue[i][1] = G.attribValue[i][2] = 0.0f;
        G.attribValue[i][3] = 1.0f;
    }
    G.arrays[ATTR_POS].size = 4;
    G.arrays[ATTR_COLOR].size = 4;
    G.arrays[ATTR_NORMAL].size = 3;
    for (int i = 0; i < 6; i++) tevStageInit(&G.combiners.st[i]);
    G.combiners.st[0].srcRgb = G.combiners.st[0].srcAlpha = tevTriple(pica::SRC_PRIMARY_COLOR, 0, 0);
    memset(&G.stats, 0, sizeof(G.stats));
    memset(G.lastFixedSig, 0xFF, sizeof(G.lastFixedSig));
    memset(&G.lastAttr, 0, sizeof(G.lastAttr));
    G.lastBufValid = false;
}

static bool initLighting() {
    PicaLights& pl = G.pl;
    C3D_LightEnvInit(&pl.env);
    pl.specCustomKey = 0;
    pl.clampHighlights = -1;
    for (int i = 0; i < 8; i++) {
        if (C3D_LightInit(&pl.lights[i], &pl.env) < 0) return false;
        C3D_LightEnable(&pl.lights[i], false);
        pl.spotKey[i][0] = pl.spotKey[i][1] = -1.0f;
        pl.daKey[i][0] = pl.daKey[i][1] = pl.daKey[i][2] = -1.0f;
        pl.spotCustomKey[i] = 0;
        pl.daCustomKey[i] = 0;
    }
    return true;
}

static bool initDummyTexture() {
    if (!C3D_TexInit(&G.dummyTex, 8, 8, GPU_RGBA8)) return false;
    memset(G.dummyTex.data, 0xFF, 8 * 8 * 4);
    C3D_TexSetFilter(&G.dummyTex, GPU_NEAREST, GPU_NEAREST);
    return true;
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

int gl3dsInit(void) { return gl3dsInitEx(nullptr); }

static bool s_everInitialized = false;

int gl3dsInitEx(const gl3dsConfig* cfg) {
    if (G.initialized) return 0;
    // a second context in the same process (gl3dsExit then gl3dsInitEx: an app switching between
    // libraries, e.g. TwoDS and ThreeDS): start from a fresh Context, or the caches of the previous one
    // (light LUT versions, TEV / attribute / uniform caches) skip uploads the new GPU state needs.
    // Objects of the previous context are dropped (gl3dsExit never freed them: delete them first).
    if (s_everInitialized) {
        G.~Context();
        new (&G) Context();
    }
    s_everInitialized = true;
    gl3dsConfig c = {0, kDefaultCmdBuf, kDefaultRing};
    if (cfg) {
        c.flags = cfg->flags;
        if (cfg->commandBufferSize) c.commandBufferSize = cfg->commandBufferSize;
        if (cfg->vertexRingSize) c.vertexRingSize = cfg->vertexRingSize;
    }
    G.flags = c.flags;
    G.cmdBufBytes = c.commandBufferSize;
    if (!(c.flags & GL3DS_INIT_NO_GFX)) gfxInitDefault();
    G.stereo = (c.flags & GL3DS_INIT_STEREO) != 0;
    if (G.stereo) gfxSet3D(true);
    if (!C3D_Init(c.commandBufferSize)) {
        logf("gl3ds: C3D_Init failed\n");
        return 0;
    }
    G.ssaa = (c.flags & GL3DS_INIT_ANTIALIAS) ? 2 : 1;
    const u32 topFlags = DISPLAY_TRANSFER_FLAGS(G.ssaa == 2 ? GX_TRANSFER_SCALE_XY : GX_TRANSFER_SCALE_NO);
    G.screens[0] = C3D_RenderTargetCreate(240 * G.ssaa, 400 * G.ssaa, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!G.screens[0]) return 0;
    C3D_RenderTargetSetOutput(G.screens[0], GFX_TOP, GFX_LEFT, topFlags);
    if (G.stereo) {
        G.screens[1] = C3D_RenderTargetCreate(240 * G.ssaa, 400 * G.ssaa, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
        if (G.screens[1]) C3D_RenderTargetSetOutput(G.screens[1], GFX_TOP, GFX_RIGHT, topFlags);
    }
    if (!(c.flags & GL3DS_INIT_NO_BOTTOM)) {
        G.screens[2] = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
        if (G.screens[2]) C3D_RenderTargetSetOutput(G.screens[2], GFX_BOTTOM, GFX_LEFT, DISPLAY_TRANSFER_FLAGS(GX_TRANSFER_SCALE_NO));
    }
    G.ringSize = c.vertexRingSize;
    G.ring = (uint8_t*)linearAlloc(G.ringSize);
    if (!G.ring) return 0;
    initDefaults();
    if (!initLighting() || !initDummyTexture()) return 0;
    initFFPrograms();
    G.dirty = D_ALL;
    G.initialized = true;
    return 1;
}

void gl3dsExit(void) {
    if (!G.initialized) return;
    gl3dsGpuProfile(0);
    if (G.inFrame) {
        C3D_FrameEnd(0);
        G.inFrame = false;
    }
    C3D_Fini();  // waits for the GPU, frees the render targets
    G.completed = 0xFFFFFFFFu;
    processFrees();
    if (G.ring) linearFree(G.ring);
    G.ring = nullptr;
    if (!(G.flags & GL3DS_INIT_NO_GFX)) gfxExit();
    G.initialized = false;
}

void gl3dsSwapBuffers(void) {
    if (!G.initialized) return;
    flushImmediate();
    if (G.frameSawW && G.frameSawZ) G.mixedDepth = true;
    else if (G.frameSawW || G.frameSawZ) G.mixedDepth = false;
    G.frameSawW = G.frameSawZ = false;
    G.dirty |= D_DEPTHMAP;
    if (!G.inFrame) {
        // nothing drawn this frame: keep the pace
        if (!(G.flags & GL3DS_INIT_VSYNC_OFF)) gspWaitForVBlank();
        return;
    }
    if (g_profOn) profBeforeFrameEnd();
    C3D_FrameEnd(0);
    if (g_profOn) {
        profAfterFrameEnd(true, G.stats.frame + 1);
        profFrameStart();
    }
    G.inFrame = false;
    G.stamp++;
    G.stats.frame++;
    G.stats.drawCalls = G.frameDraws;
    G.stats.vertices = G.frameVerts;
    G.stats.midFrameFlushes = G.frameFlushes;
    G.stats.ringBytes = G.ringPeak;
    G.stats.commandBytes = (unsigned)(C3D_GetCmdBufUsage() * (float)G.cmdBufBytes);
    G.stats.cpuMs = C3D_GetProcessingTime();
    G.stats.gpuMs = C3D_GetDrawingTime();
    G.stats.waitMs = (float)((double)G.frameWaitTicks / (SYSCLOCK_ARM11 / 1000.0));
    G.frameWaitTicks = 0;
    G.frameDraws = G.frameVerts = G.frameFlushes = 0;
    G.ringPeak = 0;
}

void gl3dsSelectScreen(int screen) {
    flushPending();
    if (screen != GL3DS_SCREEN_TOP && screen != GL3DS_SCREEN_BOTTOM) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    if (screen == GL3DS_SCREEN_BOTTOM && !G.screens[2]) {
        GL3DS_ERR(GL_INVALID_OPERATION);
        return;
    }
    if (G.screen == screen) return;
    G.screen = screen;
    if (!G.drawFbo) markDirty(D_FRAMEBUFFER);
}

void gl3dsSelectEye(int eye) {
    flushPending();
    if (eye != GL3DS_EYE_LEFT && eye != GL3DS_EYE_RIGHT) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    if (G.eye == eye) return;
    G.eye = eye;
    if (!G.drawFbo && G.screen == GL3DS_SCREEN_TOP) markDirty(D_FRAMEBUFFER);
}

int gl3dsGetScreenSize(int screen, int* width, int* height) {
    int w = screen == GL3DS_SCREEN_BOTTOM ? 320 : 400;
    if (width) *width = w;
    if (height) *height = 240;
    return 1;
}

float gl3dsGet3DSlider(void) { return G.stereo ? osGet3DSliderState() : 0.0f; }

void gl3dsDepthMode(int mode) {
    flushPending();
    if (mode < GL3DS_DEPTH_AUTO || mode > GL3DS_DEPTH_W) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    G.depthMode = mode;
    markDirty(D_DEPTHMAP | D_FOG);
}

void gl3dsGetStats(gl3dsStats* s) {
    if (s) *s = G.stats;
}

// ---------------------------------------------------------------------------------------------

GLenum glGetError(void) {
    GLenum e = G.error;
    G.error = GL_NO_ERROR;
    return e;
}

const GLubyte* glGetString(GLenum name) {
    switch (name) {
        case GL_VENDOR: return (const GLubyte*)"Opengl3DS";
        case GL_RENDERER: return (const GLubyte*)"PICA200 (citro3d)";
        case GL_VERSION: return (const GLubyte*)"1.5 Opengl3DS 0.1";
        case GL_EXTENSIONS:
            return (const GLubyte*)"GL_ARB_multitexture GL_ARB_vertex_buffer_object GL_ARB_texture_env_combine "
                                   "GL_ARB_texture_env_add GL_ARB_texture_env_dot3 GL_ARB_texture_env_crossbar "
                                   "GL_ARB_texture_mirrored_repeat GL_ARB_texture_border_clamp GL_EXT_blend_color "
                                   "GL_EXT_blend_minmax GL_EXT_blend_subtract GL_EXT_blend_func_separate "
                                   "GL_EXT_stencil_wrap GL_SGIS_generate_mipmap GL_OES_compressed_ETC1_RGB8_texture "
                                   "GL_OES_element_index_uint GL_OES_mapbuffer GL_ARB_framebuffer_object "
                                   "GL_3DS_shader_binary GL_3DS_texture_combiners GL_3DS_compressed_texture_native";
        default:
            GL3DS_ERR(GL_INVALID_ENUM);
            return nullptr;
    }
}

void glFlush(void) { flushImmediate(); }

void glFinish(void) {
    flushImmediate();
    if (G.inFrame) gpuFlushAndWait();
}

void glHint(GLenum target, GLenum mode) {
    (void)target;
    if (mode != GL_FASTEST && mode != GL_NICEST && mode != GL_DONT_CARE) GL3DS_ERR(GL_INVALID_ENUM);
}

void glPixelStorei(GLenum pname, GLint param) {
    if (param != 1 && param != 2 && param != 4 && param != 8) {
        GL3DS_ERR(GL_INVALID_VALUE);
        return;
    }
    if (pname == GL_UNPACK_ALIGNMENT) G.unpackAlignment = param;
    else if (pname == GL_PACK_ALIGNMENT) G.packAlignment = param;
    else GL3DS_ERR(GL_INVALID_ENUM);
}

// ---------------------------------------------------------------------------------------------
// glEnable / glDisable

static void setCap(GLenum cap, bool on) {
    flushPending();
    switch (cap) {
        case GL_DEPTH_TEST: if (G.depthTest != on) { G.depthTest = on; markDirty(D_DEPTHTEST); } return;
        case GL_BLEND: if (G.blend != on) { G.blend = on; markDirty(D_BLEND); } return;
        case GL_COLOR_LOGIC_OP: if (G.colorLogicOp != on) { G.colorLogicOp = on; markDirty(D_BLEND); } return;
        case GL_ALPHA_TEST: if (G.alphaTest != on) { G.alphaTest = on; markDirty(D_ALPHATEST); } return;
        case GL_STENCIL_TEST:
            if (G.stencilTest != on) { G.stencilTest = on; markDirty(D_STENCIL); }
            if (on) G.everStencil = true;
            return;
        case GL_CULL_FACE: if (G.cullFace != on) { G.cullFace = on; markDirty(D_CULL); } return;
        case GL_SCISSOR_TEST: if (G.scissorTest != on) { G.scissorTest = on; markDirty(D_VIEWPORT); } return;
        case GL_LIGHTING:
            if (G.lighting != on) { G.lighting = on; markDirty(D_LIGHTING | D_PROGRAM | D_TEXENV | D_MATRICES); }
            return;
        case GL_COLOR_MATERIAL:
            if (G.colorMaterial != on) { G.colorMaterial = on; markDirty(D_LIGHTING | D_TEXENV); }
            return;
        case GL_FOG: if (G.fog != on) { G.fog = on; markDirty(D_FOG); } return;
        case GL_POLYGON_OFFSET_FILL: if (G.polygonOffsetFill != on) { G.polygonOffsetFill = on; markDirty(D_DEPTHMAP); } return;
        case GL_TEXTURE_2D:
            if (G.texture2D[G.activeTexture] != on) {
                G.texture2D[G.activeTexture] = on;
                markDirty(D_TEXTURES | D_TEXENV);
            }
            return;
        case GL_TEXTURE_CUBE_MAP:
            if (G.textureCube[G.activeTexture] != on) { G.textureCube[G.activeTexture] = on; markDirty(D_TEXTURES | D_TEXENV | D_PROGRAM | D_MATRICES); }
            return;
        case GL_CLIP_PLANE0: case GL_CLIP_PLANE1: case GL_CLIP_PLANE2: case GL_CLIP_PLANE3: case GL_CLIP_PLANE4: case GL_CLIP_PLANE5: {
            int i = (int)(cap - GL_CLIP_PLANE0);
            if (G.clipPlaneEnabled[i] != on) { G.clipPlaneEnabled[i] = on; markDirty(D_CULL); }
            return;
        }
        case GL_PROCEDURAL_TEXTURE_3DS:
            if (G.procTex.enabled != on) { G.procTex.enabled = on; markDirty(D_TEXENV | D_TEXTURES); }
            return;
        case GL_TEXTURE_1D:
            if (G.texture1D[G.activeTexture] != on) { G.texture1D[G.activeTexture] = on; markDirty(D_TEXTURES | D_TEXENV); }
            return;
        case GL_TEXTURE_GEN_S: case GL_TEXTURE_GEN_T: case GL_TEXTURE_GEN_R: case GL_TEXTURE_GEN_Q:
            G.texGen[G.activeTexture].enabled[cap - GL_TEXTURE_GEN_S] = on;
            markDirty(D_PROGRAM | D_MATRICES);
            return;
        case GL_TEXTURE_GEN_STR_OES:
            for (int c = 0; c < 3; c++) G.texGen[G.activeTexture].enabled[c] = on;
            markDirty(D_PROGRAM | D_MATRICES);
            return;
        case GL_TEXTURE_COMBINERS_3DS:
            if (G.texCombiners != on) { G.texCombiners = on; markDirty(D_TEXENV | D_TEXTURES); }
            return;
        case GL_LINE_STIPPLE: G.lineStipple = on; return;
        case GL_POINT_SPRITE: G.pointSprite = on; return;
        case GL_POLYGON_OFFSET_LINE: G.polygonOffsetLine = on; return;
        case GL_POLYGON_OFFSET_POINT: G.polygonOffsetPoint = on; return;
        case GL_NORMALIZE: G.normalize = on; return;          // normals are always normalized
        case GL_RESCALE_NORMAL: G.rescaleNormal = on; return;
        case GL_DITHER: G.dither = on; return;                // PICA output is not dithered
        case GL_MULTISAMPLE: case GL_POINT_SMOOTH: case GL_LINE_SMOOTH:
        case GL_SAMPLE_ALPHA_TO_COVERAGE: case GL_SAMPLE_COVERAGE:
            return;  // accepted, no effect
        default:
            if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) {
                int i = cap - GL_LIGHT0;
                if (G.lightEnabled[i] != on) { G.lightEnabled[i] = on; markDirty(D_LIGHTING); }
                return;
            }
            GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glEnable(GLenum cap) {
    DL_RECORD(DL_ENABLE, (float)cap);
    setCap(cap, true);
}
void glDisable(GLenum cap) {
    DL_RECORD(DL_DISABLE, (float)cap);
    setCap(cap, false);
}

GLboolean glIsEnabled(GLenum cap) {
    switch (cap) {
        case GL_DEPTH_TEST: return G.depthTest;
        case GL_BLEND: return G.blend;
        case GL_COLOR_LOGIC_OP: return G.colorLogicOp;
        case GL_ALPHA_TEST: return G.alphaTest;
        case GL_STENCIL_TEST: return G.stencilTest;
        case GL_CULL_FACE: return G.cullFace;
        case GL_SCISSOR_TEST: return G.scissorTest;
        case GL_LIGHTING: return G.lighting;
        case GL_COLOR_MATERIAL: return G.colorMaterial;
        case GL_FOG: return G.fog;
        case GL_POLYGON_OFFSET_FILL: return G.polygonOffsetFill;
        case GL_TEXTURE_2D: return G.texture2D[G.activeTexture];
        case GL_TEXTURE_COMBINERS_3DS: return G.texCombiners;
        case GL_TEXTURE_CUBE_MAP: return G.textureCube[G.activeTexture];
        case GL_TEXTURE_1D: return G.texture1D[G.activeTexture];
        case GL_PROCEDURAL_TEXTURE_3DS: return G.procTex.enabled;
        case GL_CLIP_PLANE0: case GL_CLIP_PLANE1: case GL_CLIP_PLANE2: case GL_CLIP_PLANE3: case GL_CLIP_PLANE4: case GL_CLIP_PLANE5:
            return G.clipPlaneEnabled[cap - GL_CLIP_PLANE0];
        case GL_TEXTURE_GEN_S: case GL_TEXTURE_GEN_T: case GL_TEXTURE_GEN_R: case GL_TEXTURE_GEN_Q:
            return G.texGen[G.activeTexture].enabled[cap - GL_TEXTURE_GEN_S];
        case GL_TEXTURE_GEN_STR_OES: return G.texGen[G.activeTexture].enabled[0];
        case GL_LINE_STIPPLE: return G.lineStipple;
        case GL_POINT_SPRITE: return G.pointSprite;
        case GL_POLYGON_OFFSET_LINE: return G.polygonOffsetLine;
        case GL_POLYGON_OFFSET_POINT: return G.polygonOffsetPoint;
        case GL_NORMALIZE: return G.normalize;
        case GL_RESCALE_NORMAL: return G.rescaleNormal;
        case GL_DITHER: return G.dither;
        case GL_VERTEX_ARRAY: return G.arrays[ATTR_POS].enabled;
        case GL_COLOR_ARRAY: return G.arrays[ATTR_COLOR].enabled;
        case GL_NORMAL_ARRAY: return G.arrays[ATTR_NORMAL].enabled;
        case GL_TEXTURE_COORD_ARRAY: return G.arrays[ATTR_TC0 + G.clientActiveTexture].enabled;
        case GL_MULTISAMPLE: return G.ssaa > 1;
        default:
            if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) return G.lightEnabled[cap - GL_LIGHT0];
            GL3DS_ERR(GL_INVALID_ENUM);
            return GL_FALSE;
    }
}

// ---------------------------------------------------------------------------------------------
// glGet*

// Writes up to 16 values; returns the count, 0 for an unknown pname.
static int getValues(GLenum pname, float* f, bool* isInt) {
    *isInt = true;
    auto one = [&](float v) { f[0] = v; return 1; };
    switch (pname) {
        case GL_MAX_TEXTURE_SIZE: return one(1024);
        case GL_MAX_TEXTURE_UNITS: return one(3);
        case GL_MAX_LIGHTS: return one(8);
        case GL_MAX_CLIP_PLANES: return one(1);   // one PICA user clip plane
        case GL_MAX_MODELVIEW_STACK_DEPTH: return one(32);
        case GL_MAX_PROJECTION_STACK_DEPTH: return one(4);
        case GL_MAX_TEXTURE_STACK_DEPTH: return one(4);
        case GL_MAX_VIEWPORT_DIMS: f[0] = 1024; f[1] = 1024; return 2;
        case GL_MAX_ELEMENTS_VERTICES: return one(65536);
        case GL_MAX_ELEMENTS_INDICES: return one(65536);
        case GL_MAX_VERTEX_ATTRIBS: return one(12);
        case GL_MAX_VERTEX_UNIFORM_VECTORS: return one(96);
        case GL_MAX_RENDERBUFFER_SIZE: return one(1024);
        case GL_MAX_COMBINER_STAGES_3DS: return one(6);
        case GL_SUBPIXEL_BITS: return one(4);
        case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: return one(8);
        case GL_DEPTH_BITS: return one(24);
        case GL_STENCIL_BITS: return one(8);
        case GL_ALIASED_POINT_SIZE_RANGE: f[0] = 1; f[1] = 255; return 2;
        case GL_ALIASED_LINE_WIDTH_RANGE: f[0] = 1; f[1] = 128; return 2;
        case GL_POLYGON_MODE: f[0] = (float)G.polygonModeFront; f[1] = (float)G.polygonModeBack; return 2;
        case GL_NUM_COMPRESSED_TEXTURE_FORMATS: return one(3);
        case GL_COMPRESSED_TEXTURE_FORMATS:
            f[0] = GL_ETC1_RGB8_OES; f[1] = GL_ETC1_RGB8_NATIVE_3DS; f[2] = GL_ETC1_ALPHA4_NATIVE_3DS; return 3;
        case GL_NUM_SHADER_BINARY_FORMATS: return one(1);
        case GL_SHADER_BINARY_FORMATS: return one(GL_SHADER_BINARY_PICA_3DS);
        case GL_SHADER_COMPILER: return one(0);
        case GL_VIEWPORT: for (int i = 0; i < 4; i++) f[i] = (float)G.viewport[i]; return 4;
        case GL_SCISSOR_BOX: for (int i = 0; i < 4; i++) f[i] = (float)G.scissor[i]; return 4;
        case GL_DEPTH_FUNC: return one((float)G.depthFunc);
        case GL_DEPTH_WRITEMASK: return one(G.depthMask);
        case GL_COLOR_WRITEMASK: for (int i = 0; i < 4; i++) f[i] = G.colorMask[i]; return 4;
        case GL_STENCIL_FUNC: return one((float)G.stencilFunc);
        case GL_STENCIL_REF: return one((float)G.stencilRef);
        case GL_STENCIL_VALUE_MASK: return one((float)G.stencilValueMask);
        case GL_STENCIL_WRITEMASK: return one((float)G.stencilWriteMask);
        case GL_STENCIL_FAIL: return one((float)G.stencilFail);
        case GL_STENCIL_PASS_DEPTH_FAIL: return one((float)G.stencilZFail);
        case GL_STENCIL_PASS_DEPTH_PASS: return one((float)G.stencilZPass);
        case GL_STENCIL_CLEAR_VALUE: return one((float)G.clearStencil);
        case GL_BLEND_SRC: case GL_BLEND_SRC_RGB: return one((float)G.blendSrcRgb);
        case GL_BLEND_DST: case GL_BLEND_DST_RGB: return one((float)G.blendDstRgb);
        case GL_BLEND_SRC_ALPHA: return one((float)G.blendSrcA);
        case GL_BLEND_DST_ALPHA: return one((float)G.blendDstA);
        case GL_BLEND_EQUATION: return one((float)G.blendEqRgb);
        case GL_BLEND_EQUATION_ALPHA: return one((float)G.blendEqA);
        case GL_LOGIC_OP_MODE: return one((float)G.logicOp);
        case GL_ALPHA_TEST_FUNC: return one((float)G.alphaFunc);
        case GL_CULL_FACE_MODE: return one((float)G.cullMode);
        case GL_FRONT_FACE: return one((float)G.frontFace);
        case GL_SHADE_MODEL: return one((float)G.shadeModel);
        case GL_MATRIX_MODE: return one((float)G.matrixMode);
        case GL_MODELVIEW_STACK_DEPTH: return one((float)(G.mvDepth + 1));
        case GL_PROJECTION_STACK_DEPTH: return one((float)(G.projDepth + 1));
        case GL_TEXTURE_STACK_DEPTH: return one((float)(G.texDepth[G.activeTexture] + 1));
        case GL_ACTIVE_TEXTURE: return one((float)(GL_TEXTURE0 + G.activeTexture));
        case GL_CLIENT_ACTIVE_TEXTURE: return one((float)(GL_TEXTURE0 + G.clientActiveTexture));
        case GL_TEXTURE_BINDING_2D: return one((float)G.bound2D[G.activeTexture]->name);
        case GL_TEXTURE_BINDING_CUBE_MAP: return one((float)G.boundCube[G.activeTexture]->name);
        case GL_TEXTURE_BINDING_1D: return one((float)G.bound1D[G.activeTexture]->name);
        case GL_MAX_CUBE_MAP_TEXTURE_SIZE: return one(1024);
        case GL_ARRAY_BUFFER_BINDING: return one(G.arrayBuffer ? (float)G.arrayBuffer->name : 0.0f);
        case GL_ELEMENT_ARRAY_BUFFER_BINDING: return one(G.elementBuffer ? (float)G.elementBuffer->name : 0.0f);
        case GL_CURRENT_PROGRAM: return one(G.program ? (float)G.program->name : 0.0f);
        case GL_FRAMEBUFFER_BINDING: return one(G.drawFbo ? (float)G.drawFbo->name : 0.0f);
        case GL_RENDERBUFFER_BINDING: return one(G.boundRenderbuffer ? (float)G.boundRenderbuffer->name : 0.0f);
        case GL_FOG_MODE: return one((float)G.fogMode);
        case GL_UNPACK_ALIGNMENT: return one((float)G.unpackAlignment);
        case GL_PACK_ALIGNMENT: return one((float)G.packAlignment);
        case GL_VERTEX_ARRAY_SIZE: return one((float)G.arrays[ATTR_POS].size);
        case GL_VERTEX_ARRAY_TYPE: return one((float)G.arrays[ATTR_POS].type);
        case GL_VERTEX_ARRAY_STRIDE: return one((float)G.arrays[ATTR_POS].stride);
        case GL_COLOR_ARRAY_SIZE: return one((float)G.arrays[ATTR_COLOR].size);
        case GL_COLOR_ARRAY_TYPE: return one((float)G.arrays[ATTR_COLOR].type);
        case GL_COLOR_ARRAY_STRIDE: return one((float)G.arrays[ATTR_COLOR].stride);
        case GL_NORMAL_ARRAY_TYPE: return one((float)G.arrays[ATTR_NORMAL].type);
        case GL_NORMAL_ARRAY_STRIDE: return one((float)G.arrays[ATTR_NORMAL].stride);
        case GL_TEXTURE_COORD_ARRAY_SIZE: return one((float)G.arrays[ATTR_TC0 + G.clientActiveTexture].size);
        case GL_TEXTURE_COORD_ARRAY_TYPE: return one((float)G.arrays[ATTR_TC0 + G.clientActiveTexture].type);
        case GL_TEXTURE_COORD_ARRAY_STRIDE: return one((float)G.arrays[ATTR_TC0 + G.clientActiveTexture].stride);
        default: break;
    }
    *isInt = false;
    switch (pname) {
        case GL_DEPTH_RANGE: f[0] = G.depthNear; f[1] = G.depthFar; return 2;
        case GL_DEPTH_CLEAR_VALUE: return one(G.clearDepth);
        case GL_COLOR_CLEAR_VALUE: memcpy(f, G.clearColor, 16); return 4;
        case GL_BLEND_COLOR: memcpy(f, G.blendColor, 16); return 4;
        case GL_ALPHA_TEST_REF: return one(G.alphaRef);
        case GL_POLYGON_OFFSET_FACTOR: return one(G.polyFactor);
        case GL_POLYGON_OFFSET_UNITS: return one(G.polyUnits);
        case GL_LINE_WIDTH: return one(G.lineWidth);
        case GL_POINT_SIZE: return one(G.pointSize);
        case GL_LINE_STIPPLE_REPEAT: return one((float)G.stippleFactor);
        case GL_LINE_STIPPLE_PATTERN: return one((float)G.stipplePattern);
        case GL_POINT_SIZE_MIN: return one(G.pointSizeMin);
        case GL_POINT_SIZE_MAX: return one(G.pointSizeMax);
        case GL_CURRENT_COLOR: memcpy(f, G.curColor, 16); return 4;
        case GL_CURRENT_NORMAL: memcpy(f, G.curNormal, 12); return 3;
        case GL_CURRENT_TEXTURE_COORDS: memcpy(f, G.curTexCoord[G.activeTexture], 16); return 4;
        case GL_LIGHT_MODEL_AMBIENT: memcpy(f, G.lightModelAmbient, 16); return 4;
        case GL_FOG_COLOR: memcpy(f, G.fogColor, 16); return 4;
        case GL_FOG_DENSITY: return one(G.fogDensity);
        case GL_FOG_START: return one(G.fogStart);
        case GL_FOG_END: return one(G.fogEnd);
        case GL_MODELVIEW_MATRIX: memcpy(f, G.mvStack[G.mvDepth].m, 64); return 16;
        case GL_PROJECTION_MATRIX: memcpy(f, G.projStack[G.projDepth].m, 64); return 16;
        case GL_TEXTURE_MATRIX: memcpy(f, G.texStack[G.activeTexture][G.texDepth[G.activeTexture]].m, 64); return 16;
        default: return 0;
    }
}

static bool getBoolCap(GLenum pname, GLboolean* out) {
    switch (pname) {
        case GL_DEPTH_TEST: case GL_BLEND: case GL_COLOR_LOGIC_OP: case GL_ALPHA_TEST: case GL_STENCIL_TEST:
        case GL_CULL_FACE: case GL_SCISSOR_TEST: case GL_LIGHTING: case GL_COLOR_MATERIAL: case GL_FOG:
        case GL_POLYGON_OFFSET_FILL: case GL_TEXTURE_2D: case GL_NORMALIZE: case GL_RESCALE_NORMAL: case GL_DITHER:
        case GL_VERTEX_ARRAY: case GL_COLOR_ARRAY: case GL_NORMAL_ARRAY: case GL_TEXTURE_COORD_ARRAY:
        case GL_TEXTURE_COMBINERS_3DS:
            *out = glIsEnabled(pname);
            return true;
        default:
            if (pname >= GL_LIGHT0 && pname <= GL_LIGHT7) {
                *out = glIsEnabled(pname);
                return true;
            }
            return false;
    }
}

void glGetFloatv(GLenum pname, GLfloat* params) {
    GLboolean b;
    if (getBoolCap(pname, &b)) { params[0] = b; return; }
    float v[16];
    bool isInt;
    int n = getValues(pname, v, &isInt);
    if (!n) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    for (int i = 0; i < n; i++) params[i] = v[i];
}

void glGetIntegerv(GLenum pname, GLint* params) {
    GLboolean b;
    if (getBoolCap(pname, &b)) { params[0] = b; return; }
    float v[16];
    bool isInt;
    int n = getValues(pname, v, &isInt);
    if (!n) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    bool colorLike = pname == GL_COLOR_CLEAR_VALUE || pname == GL_BLEND_COLOR || pname == GL_CURRENT_COLOR ||
                     pname == GL_LIGHT_MODEL_AMBIENT || pname == GL_FOG_COLOR || pname == GL_DEPTH_RANGE ||
                     pname == GL_DEPTH_CLEAR_VALUE || pname == GL_ALPHA_TEST_REF;
    for (int i = 0; i < n; i++) {
        if (!isInt && colorLike) params[i] = (GLint)(v[i] * 2147483647.0f);
        else params[i] = (GLint)(v[i] + (v[i] >= 0 ? 0.5f : -0.5f));
    }
}

void glGetBooleanv(GLenum pname, GLboolean* params) {
    if (getBoolCap(pname, params)) return;
    float v[16];
    bool isInt;
    int n = getValues(pname, v, &isInt);
    if (!n) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    for (int i = 0; i < n; i++) params[i] = v[i] != 0.0f;
}

void glGetPointerv(GLenum pname, GLvoid** params) {
    switch (pname) {
        case GL_VERTEX_ARRAY_POINTER: *params = (GLvoid*)G.arrays[ATTR_POS].pointer; return;
        case GL_COLOR_ARRAY_POINTER: *params = (GLvoid*)G.arrays[ATTR_COLOR].pointer; return;
        case GL_NORMAL_ARRAY_POINTER: *params = (GLvoid*)G.arrays[ATTR_NORMAL].pointer; return;
        case GL_TEXTURE_COORD_ARRAY_POINTER: *params = (GLvoid*)G.arrays[ATTR_TC0 + G.clientActiveTexture].pointer; return;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

}  // extern "C"
