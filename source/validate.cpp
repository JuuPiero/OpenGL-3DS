// Uploads dirty GL state to citro3d before a draw.
#include "gl_internal.h"
#include "core/viewport.h"

namespace gl3ds {

static bool g_scissorEmpty = false;
bool scissorEmpty() { return g_scissorEmpty; }

static FbGeom currentGeom() {
    FbGeom g;
    g.rotated = G.curRotated;
    g.fbW = G.fbW;
    g.fbH = G.fbH;
    g.scale = G.fbScale;
    return g;
}

static void applyViewport() {
    FbGeom g = currentGeom();
    GpuRect r = mapWindowRect(g, G.viewport[0], G.viewport[1], G.viewport[2], G.viewport[3]);
    C3D_SetViewport((u32)r.x, (u32)r.y, (u32)(r.w > 0 ? r.w : 1), (u32)(r.h > 0 ? r.h : 1));
    g_scissorEmpty = false;
    if (G.scissorTest) {
        GpuRect s = mapWindowRect(g, G.scissor[0], G.scissor[1], G.scissor[2], G.scissor[3]);
        if (!clampRect(&s, G.fbW, G.fbH)) {
            g_scissorEmpty = true;
        } else {
            C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)s.x, (u32)s.y, (u32)(s.x + s.w), (u32)(s.y + s.h));
        }
    }
}

static void applyDepthTest() {
    u32 mask = 0;
    if (G.colorMask[0]) mask |= GPU_WRITE_RED;
    if (G.colorMask[1]) mask |= GPU_WRITE_GREEN;
    if (G.colorMask[2]) mask |= GPU_WRITE_BLUE;
    if (G.colorMask[3]) mask |= GPU_WRITE_ALPHA;
    if (G.shadowPass) {
        // shadow map: no depth buffer (citro3d disables depth reads / writes for it) — the PICA shadow mode keeps the
        // nearest depth in the texture itself, so the GL depth test would only compare against a disabled buffer
        C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)mask);
        return;
    }
    // GL: the depth buffer is only written while the depth test is enabled
    if (G.depthTest && G.depthMask) mask |= GPU_WRITE_DEPTH;
    C3D_DepthTest(G.depthTest, (GPU_TESTFUNC)mapDepthFunc(G.depthFunc), (GPU_WRITEMASK)mask);
}

static void applyDepthMap() {
    if (G.shadowPass) {
        // shadow maps keep the nearest depth: GL window depth (near = 0), never the W-buffer
        float offset = G.polygonOffsetFill ? (G.polyUnits + 4.0f * G.polyFactor) / 16777215.0f : 0.0f;
        bool user = G.program && G.program->linked;
        ProjInfo pi = analyzeProjection(G.projStack[G.projDepth]);
        if (!user && pi.perspective && pi.zNear > 0.0f && pi.zFar > pi.zNear) {
            // perspective light (GL_TEXTURE_SHADOW_PERSPECTIVE_3DS lookups): linear depth w / zFar.
            // In W-buffer mode the PICA computes depth = z * scale + w * offset (the offset is
            // multiplied by w too, per pixel): scale 0, offset 1 / zFar gives exactly w / zFar
            C3D_DepthMap(false, 0.0f, 1.0f / pi.zFar + offset);
            G.wBufferActive = false;
            return;
        }
        C3D_DepthMap(true, G.depthFar - G.depthNear, G.depthFar + offset);
        G.wBufferActive = false;
        return;
    }
    bool user = G.program && G.program->linked;
    float n = G.depthNear, f = G.depthFar;
    bool w = false;
    ProjInfo pi = analyzeProjection(G.projStack[G.projDepth]);
    if (!user && G.depthMode != GL3DS_DEPTH_Z && pi.perspective) w = true;
    // GL3DS_DEPTH_AUTO: a frame that mixed W-buffer (perspective) and Z-buffer (orthographic, user
    // program) depth-tested draws makes the next frames use the Z-buffer for everything, so
    // depths stay comparable on one depth buffer
    if (G.depthTest) { if (w) G.frameSawW = true; else G.frameSawZ = true; }
    if (w && G.depthMode == GL3DS_DEPTH_AUTO && G.mixedDepth) w = false;
    float offset = 0.0f;
    if (G.polygonOffsetFill) {
        // units of the 24-bit depth buffer; the PICA has no slope term: `factor` is applied as
        // a constant of 4 units per unit of factor (documented approximation)
        offset = (G.polyUnits + (G.cpuSlopeOffset ? 0.0f : 4.0f * G.polyFactor)) / 16777215.0f;
    }
    float scale, bias = 1.0f - f - offset;  // PICA depth = 1 - window depth
    if (w) scale = -(f - n) / pi.zNear;     // depth = scale * z_clip + bias (linear in eye z)
    else scale = -(f - n);                  // depth = scale * z_clip / w + bias
    C3D_DepthMap(!w, scale, bias);
    G.wBufferActive = w;
}

static void applyBlend() {
    if (G.colorLogicOp) {
        C3D_ColorLogicOp((GPU_LOGICOP)mapLogicOp(G.logicOp));
    } else if (G.blend) {
        C3D_AlphaBlend((GPU_BLENDEQUATION)mapBlendEquation(G.blendEqRgb), (GPU_BLENDEQUATION)mapBlendEquation(G.blendEqA),
                       (GPU_BLENDFACTOR)mapBlendFactor(G.blendSrcRgb), (GPU_BLENDFACTOR)mapBlendFactor(G.blendDstRgb),
                       (GPU_BLENDFACTOR)mapBlendFactor(G.blendSrcA), (GPU_BLENDFACTOR)mapBlendFactor(G.blendDstA));
        C3D_BlendingColor(packABGR8(G.blendColor));
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }
}

static void applyStencil() {
    if (G.facePass == 2) {
        C3D_StencilTest(G.stencilTest, (GPU_TESTFUNC)mapCompareFunc(G.stencilBackFunc), G.stencilBackRef, (int)G.stencilBackValueMask,
                        (int)G.stencilBackWriteMask);
        C3D_StencilOp((GPU_STENCILOP)mapStencilOp(G.stencilBackFail), (GPU_STENCILOP)mapStencilOp(G.stencilBackZFail),
                      (GPU_STENCILOP)mapStencilOp(G.stencilBackZPass));
        return;
    }
    C3D_StencilTest(G.stencilTest, (GPU_TESTFUNC)mapCompareFunc(G.stencilFunc), G.stencilRef, (int)G.stencilValueMask,
                    (int)G.stencilWriteMask);
    C3D_StencilOp((GPU_STENCILOP)mapStencilOp(G.stencilFail), (GPU_STENCILOP)mapStencilOp(G.stencilZFail),
                  (GPU_STENCILOP)mapStencilOp(G.stencilZPass));
}

// GL_CLIP_PLANE0..5: the PICA has one user clip plane (clip space): the first enabled one.
static uint32_t f24(float f) {
    uint32_t i;
    memcpy(&i, &f, 4);
    uint32_t sign = i >> 31, mant = i & 0x7FFFFF;
    int exp = (int)((i >> 23) & 0xFF);
    if (exp == 0) return sign << 23;
    exp = exp - 127 + 63;
    if (exp <= 0) return sign << 23;
    if (exp >= 0x7F) return (sign << 23) | (0x7Fu << 16);
    return (sign << 23) | ((uint32_t)exp << 16) | (mant >> 7);
}
// FRAGOP_CLIP last written off (the common case: every draw dirties the matrices); cleared at each
// frame start, since an APT restore before it may leave the GPU registers in any state
bool g_clipOffWritten = false;
static void applyClipPlane() {
    int k = -1;
    bool user = G.program && G.program->linked;
    if (!user)
        for (int i = 0; i < 6 && k < 0; i++) if (G.clipPlaneEnabled[i]) k = i;
    if (k < 0) {
        if (!g_clipOffWritten) GPUCMD_AddWrite(GPUREG_FRAGOP_CLIP, 0);
        g_clipOffWritten = true;
        return;
    }
    g_clipOffWritten = false;
    // eye-space plane -> PICA clip space: p_clip = p_eye * inverse(fix * projection)
    Mat4 proj, inv;
    mat4Mul(proj, picaClipFix(G.curRotated), G.projStack[G.projDepth]);
    if (!mat4Invert(proj, inv)) { GPUCMD_AddWrite(GPUREG_FRAGOP_CLIP, 0); return; }
    float c[4];
    for (int j = 0; j < 4; j++) {
        float s = 0;
        for (int r = 0; r < 4; r++) s += G.clipPlane[k][r] * inv.at(r, j);
        c[j] = s;
    }
    u32 data[4] = {f24(c[0]), f24(c[1]), f24(c[2]), f24(c[3])};
    GPUCMD_AddWrite(GPUREG_FRAGOP_CLIP, 1);
    GPUCMD_AddIncrementalWrites(GPUREG_FRAGOP_CLIP_DATA0, data, 4);
}

static void applyCull() {
    GPU_CULLMODE m = GPU_CULL_NONE;
    GLenum mode = G.cullMode;
    bool on = G.cullFace && mode != GL_FRONT_AND_BACK;
    if (G.facePass) { on = true; mode = G.facePass == 1 ? GL_BACK : GL_FRONT; }   // two-pass draws
    if (on) {
        bool cullCW = (mode == GL_BACK) == (G.frontFace == GL_CCW);
        m = cullCW ? GPU_CULL_BACK_CCW : GPU_CULL_FRONT_CCW;
    }
    C3D_CullFace(m);
}

static void writeMatRows(int reg, const Mat4& m, int rows) {
    C3D_FVec* v = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, reg, rows);
    for (int r = 0; r < rows; r++) {
        v[r].x = m.at(r, 0);
        v[r].y = m.at(r, 1);
        v[r].z = m.at(r, 2);
        v[r].w = m.at(r, 3);
    }
}

void uploadFFMatrices() {
    if (G.boundFF < 0) return;
    const FFProgram& p = G.ff[G.boundFF];
    Context::FFUploaded& c = G.ffUp;
    // only what changed since the last upload to this program: between two draws usually just the
    // modelview (mvp / mv / normal matrix); the projection, texture matrices and texgen planes stay
    const bool all = !G.ffUniformsValid;
    G.ffUniformsValid = true;
    const Mat4& mv = G.mvStack[G.mvDepth];
    const Mat4& projIn = G.projStack[G.projDepth];
    const bool projChanged = all || c.rotated != G.curRotated || c.projVer != G.matrixVersion[1];
    if (projChanged) {
        c.projVer = G.matrixVersion[1];
        c.rotated = G.curRotated;
        if (p.glsl) c.proj = projIn;   // the GLSL-built variant applies the clip fix itself
        else mat4Mul(c.proj, picaClipFix(G.curRotated), projIn);
    }
    const bool mvChanged = all || c.mvVer != G.matrixVersion[0];
    c.mvVer = G.matrixVersion[0];
    if (p.uViewSel >= 0 && (all || c.localViewer != G.lightModelLocalViewer)) {
        c.localViewer = G.lightModelLocalViewer;
        if (G.lightModelLocalViewer) C3D_FVUnifSet(GPU_VERTEX_SHADER, p.uViewSel, -1.0f, 0.0f, 0.0f, 0.0f);
        else C3D_FVUnifSet(GPU_VERTEX_SHADER, p.uViewSel, 0.0f, 0.0f, 0.0f, 1.0f);
    }
    if (p.uClip >= 0 && projChanged) {
        C3D_FVec* cl = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, p.uClip, 1);
        if (G.curRotated) { cl->x = 0; cl->y = 0; cl->z = 1; cl->w = -1; }
        else { cl->x = 1; cl->y = 1; cl->z = 0; cl->w = 0; }
    }
    if (p.uTgPlane >= 0 && p.uTgWeight >= 0) {
        bool same = !all;
        for (int u = 0; u < 3 && same; u++) {
            const Context::TexGen& tg = G.texGen[u];
            same = memcmp(c.tgEnabled[u], tg.enabled, sizeof(tg.enabled)) == 0 && memcmp(c.tgMode[u], tg.mode, sizeof(tg.mode)) == 0 &&
                   memcmp(c.tgPlane[u][0], tg.objPlane, sizeof(tg.objPlane)) == 0 && memcmp(c.tgPlane[u][1], tg.eyePlane, sizeof(tg.eyePlane)) == 0;
        }
        if (!same) {
            C3D_FVec* pl = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, p.uTgPlane, 24);
            C3D_FVec* wt = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, p.uTgWeight, 18);
            for (int u = 0; u < 3; u++) {
                const Context::TexGen& tg = G.texGen[u];
                memcpy(c.tgEnabled[u], tg.enabled, sizeof(tg.enabled));
                memcpy(c.tgMode[u], tg.mode, sizeof(tg.mode));
                memcpy(c.tgPlane[u][0], tg.objPlane, sizeof(tg.objPlane));
                memcpy(c.tgPlane[u][1], tg.eyePlane, sizeof(tg.eyePlane));
                for (int k = 0; k < 4; k++) {
                    C3D_FVec& o = pl[8 * u + k];
                    C3D_FVec& e = pl[8 * u + 4 + k];
                    o.x = tg.objPlane[k][0]; o.y = tg.objPlane[k][1]; o.z = tg.objPlane[k][2]; o.w = tg.objPlane[k][3];
                    e.x = tg.eyePlane[k][0]; e.y = tg.eyePlane[k][1]; e.z = tg.eyePlane[k][2]; e.w = tg.eyePlane[k][3];
                }
                // weights: lane k of source s is 1 when coordinate k comes from source s
                float w[6][4];
                memset(w, 0, sizeof(w));
                for (int k = 0; k < 4; k++) {
                    int src = 0;
                    if (tg.enabled[k]) {
                        switch (tg.mode[k]) {
                            case GL_OBJECT_LINEAR: src = 1; break;
                            case GL_EYE_LINEAR: src = 2; break;
                            case GL_SPHERE_MAP: src = 3; break;
                            case GL_REFLECTION_MAP: src = 4; break;
                            case GL_NORMAL_MAP: src = 5; break;
                        }
                    }
                    w[src][k] = 1.0f;
                }
                for (int s = 0; s < 6; s++) {
                    C3D_FVec& d = wt[6 * u + s];
                    d.x = w[s][0]; d.y = w[s][1]; d.z = w[s][2]; d.w = w[s][3];
                }
            }
        }
    }
    if (p.uMvp >= 0 && (projChanged || mvChanged)) {
        Mat4 mvp;
        mat4Mul(mvp, c.proj, mv);
        writeMatRows(p.uMvp, mvp, 4);
    }
    if (p.uProj >= 0 && projChanged) writeMatRows(p.uProj, c.proj, 4);
    if (p.uMv >= 0 && mvChanged) writeMatRows(p.uMv, mv, 4);
    if (p.uNrm >= 0 && mvChanged) {
        float rows[3][4];
        mat4NormalMatrix(mv, rows);
        C3D_FVec* nv = C3D_FVUnifWritePtr(GPU_VERTEX_SHADER, p.uNrm, 3);
        for (int r = 0; r < 3; r++) {
            nv[r].x = rows[r][0]; nv[r].y = rows[r][1]; nv[r].z = rows[r][2]; nv[r].w = 0.0f;
        }
    }
    for (int u = 0; u < 3; u++) {
        if (p.uTex[u] < 0) continue;
        const Mat4& t = G.texStack[u][G.texDepth[u]];
        if (!all && c.texVer[u] == G.matrixVersion[2 + u]) continue;
        c.texVer[u] = G.matrixVersion[2 + u];
        writeMatRows(p.uTex[u], t, p.glsl ? 4 : u == 0 ? 3 : 2);  // unit 0: s, t, r (cube maps)
    }
}

static void bindProgram() {
    bool user = G.program && G.program->linked;
    if (user) {
        if (G.boundUser != G.program) {
            C3D_BindProgram(&G.program->prog);
            G.boundUser = G.program;
            G.boundFF = -1;
            G.ffUniformsValid = false;
            for (int s = 0; s < 2; s++) {
                memset(G.program->fvDirty[s], 0xFF, sizeof(G.program->fvDirty[s]));
                G.program->ivDirty[s] = 0xF;
                G.program->boolDirty[s] = true;
            }
            G.dirty |= D_UNIFORMS | D_DEPTHMAP;
        }
    } else {
        int v = texGenActive() ? FF_TEXGEN : G.lighting ? FF_LIT : FF_UNLIT;
        if (G.boundFF != v) {
            C3D_BindProgram(&G.ff[v].prog);
            G.boundFF = v;
            G.boundUser = nullptr;
            G.ffUniformsValid = false;
            G.lastColorScale = -1.0f;
            G.dirty |= D_MATRICES | D_DEPTHMAP;
        }
    }
}

// GLSL program with a fragment plan (program container)?
static const glsl::CtrFs* glslFs() {
    ProgramObj* p = G.program;
    if (p && p->linked && p->glsl && (p->hdr->fs.flags & glsl::FS_PRESENT)) return &p->hdr->fs;
    return nullptr;
}

// Texture object sampled by PICA unit u (GLSL programs map units to sampler uniforms).
TextureObj* unitTexture(int u) {
    if (const glsl::CtrFs* fs = glslFs()) {
        const glsl::CtrUnit& cu = fs->units[u];
        if (!cu.kind || cu.uniform < 0) return nullptr;
        int gl = G.program->samplerUnit[cu.uniform];
        if (gl < 0 || gl > 2) gl = 0;
        return cu.kind == glsl::UNIT_CUBE ? G.boundCube[gl] : G.bound2D[gl];
    }
    bool custom = (G.program && G.program->linked) || G.texCombiners;
    if (!custom) return ffUnitTexture(u);
    // unit 0 samples the cube map while GL_TEXTURE_CUBE_MAP is enabled (or when no 2D texture is bound)
    if (u == 0 && G.textureCube[0] && textureComplete(G.boundCube[0])) return G.boundCube[0];
    if (u == 0 && !textureComplete(G.bound2D[0]) && textureComplete(G.boundCube[0])) return G.boundCube[0];
    return G.bound2D[u];
}

// Hidden clip-fix uniform of GLSL vertex shaders: x' = sx x + rx y, y' = sy y + ry x.
static void glslClipFix(ProgramObj* p) {
    int reg = p->hdr->clipFixReg;
    int rot = G.curRotated ? 1 : 0;
    if (reg < 0 || reg >= 96 || p->clipState == rot) return;
    C3D_FVec& v = p->fv[0][reg];
    if (rot) { v.x = 0; v.y = 0; v.z = 1; v.w = -1; }
    else { v.x = 1; v.y = 1; v.z = 0; v.w = 0; }
    p->fvDirty[0][reg >> 5] |= 1u << (reg & 31);
    p->clipState = rot;
    G.dirty |= D_UNIFORMS;
}

static uint8_t unorm8(float f) { return (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f + 0.5f)); }

// Combiner stages of a GLSL fragment plan (uniform expressions evaluated here).
static void glslTev(const glsl::CtrFs* fs, TevProgram* prog) {
    ProgramObj* p = G.program;
    const glsl::CtrNode* nodes = (const glsl::CtrNode*)((const uint8_t*)p->hdr + p->hdr->nodesOff);
    prog->count = (int)fs->nstages;
    for (int i = 0; i < 6; i++) {
        TevStage& s = prog->stages[i];
        if (i >= (int)fs->nstages) { tevStageInit(&s); continue; }
        const glsl::CtrStage& c = fs->st[i];
        s.srcRgb = c.srcRgb; s.srcAlpha = c.srcAlpha;
        s.opRgb = c.opRgb; s.opAlpha = c.opAlpha;
        s.funcRgb = c.funcRgb; s.funcAlpha = c.funcAlpha;
        s.scaleRgb = c.scaleRgb; s.scaleAlpha = c.scaleAlpha;
        uint32_t color = c.color;
        for (int l = 0; l < 4; l++) {
            if (c.constNode[l] < 0) continue;
            float v = glsl::ctrEvalNode(nodes, c.constNode[l], p->fsSlots);
            color = (color & ~(0xFFu << (8 * l))) | ((uint32_t)unorm8(v) << (8 * l));
        }
        s.color = color;
    }
    prog->bufferWriteRgb = fs->bufRgb;
    prog->bufferWriteAlpha = fs->bufAlpha;
    p->fsDirty = false;
}

static void applyAlphaTest() {
    if (const glsl::CtrFs* fs = glslFs()) {
        if (fs->alphaTest) {
            float ref = fs->alphaRef;
            if (fs->alphaRefNode >= 0)
                ref = glsl::ctrEvalNode((const glsl::CtrNode*)((const uint8_t*)G.program->hdr + G.program->hdr->nodesOff), fs->alphaRefNode, G.program->fsSlots);
            C3D_AlphaTest(true, (GPU_TESTFUNC)fs->alphaFunc, unorm8(ref));
            return;
        }
    }
    C3D_AlphaTest(G.alphaTest, (GPU_TESTFUNC)mapCompareFunc(G.alphaFunc), clampUnorm8(G.alphaRef));
}

// Fragment lighting is on for the fixed pipeline / picasso programs with GL_LIGHTING, and for
// GLSL programs whose fragment shader reads gl3ds_FragmentPrimary/SecondaryColor.
bool lightingActive() {
    ProgramObj* p = G.program;
    if (p && p->linked && p->glsl && (p->hdr->fs.flags & glsl::FS_PRESENT)) return (p->hdr->fs.flags & glsl::FS_LIGHTING) != 0;
    return G.lighting;
}

// Texture units sampled by the fixed-function path (enabled + complete) or named by the
// custom combiners.
uint8_t usedTextureUnits() {
    uint8_t mask = 0;
    if (const glsl::CtrFs* fs = glslFs()) {
        for (int u = 0; u < 3; u++)
            if (fs->units[u].kind && textureComplete(unitTexture(u))) mask |= 1 << u;
        return mask;
    }
    bool custom = (G.program && G.program->linked) || G.texCombiners;
    if (custom) {
        for (int i = 0; i < G.combiners.stages; i++) {
            const TevStage& s = G.combiners.st[i];
            for (int k = 0; k < 3; k++) {
                int a = (s.srcRgb >> (4 * k)) & 0xF, b = (s.srcAlpha >> (4 * k)) & 0xF;
                if (a >= pica::SRC_TEXTURE0 && a <= pica::SRC_TEXTURE2) mask |= 1 << (a - pica::SRC_TEXTURE0);
                if (b >= pica::SRC_TEXTURE0 && b <= pica::SRC_TEXTURE2) mask |= 1 << (b - pica::SRC_TEXTURE0);
            }
        }
        for (int u = 0; u < 3; u++)
            if ((mask & (1 << u)) && !textureComplete(unitTexture(u))) mask &= ~(1 << u);
    } else {
        for (int u = 0; u < 3; u++)
            if (ffUnitTexture(u)) mask |= 1 << u;
    }
    // GL_3DS_lighting_maps: the bump / shadow units feed the lighting unit directly
    if (custom && lightingActive()) {
        uint8_t extra = 0;
        if (G.bumpMode != GL_NONE) extra |= (uint8_t)(1u << G.bumpUnit);
        if (G.shadowFlags) extra |= (uint8_t)(1u << G.shadowUnit);
        for (int u = 0; u < 3; u++) {
            if (!(extra & (1 << u)) || (mask & (1 << u))) continue;
            if (textureComplete(unitTexture(u))) mask |= 1 << u;
        }
    }
    return mask;
}

static TevStage g_lastTev[6];
static bool g_lastTevValid = false;
static uint8_t g_lastBufRgb = 0xFF, g_lastBufA = 0xFF;
static uint32_t g_lastBufColor = 0;
uint8_t g_usedUnits = 0;

void invalidateTevCache() { g_lastTevValid = false; }

extern "C" void C3Di_UpdateContext(void);
static DVLE_s* g_outmapDirty = nullptr;  // output map to write before the next draw (applyTexcoord0W)
// citro3d writes TEXUNIT_CONFIG (every bound unit enabled) in C3Di_UpdateContext only after a texture /
// shadow / procedural texture bind (C3DiF_TexAll / TexStatus) or an APT restore (followed by a new frame):
// set by applyTextures, applyProcTex and each frame start. Otherwise the draw's own update writes nothing
// there and the separate update before the override (a full pass over citro3d's state) is skipped.
bool g_texUnitsPending = true;
void enableOnlyUsedTextureUnits(uint8_t used) {
    if (g_texUnitsPending || g_outmapDirty) {
        C3Di_UpdateContext();  // the texture unit config citro3d writes comes first...
        g_texUnitsPending = false;
    }
    if (DVLE_s* d = g_outmapDirty) {  // texcoord0.w mapped / unmapped (applyTexcoord0W)
        GPUCMD_AddIncrementalWrites(GPUREG_SH_OUTMAP_TOTAL, d->outmapData, 8);
        GPUCMD_AddWrite(GPUREG_SH_OUTATTR_MODE, d->outmapMode);
        GPUCMD_AddWrite(GPUREG_SH_OUTATTR_CLOCK, d->outmapClock);
        g_outmapDirty = nullptr;
    }
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x1, used & 7u);  // ...then byte 0 (unit enables) is overridden
}

static ColorMaterialMode colorMaterialMode() {
    if (!G.colorMaterial) return CM_NONE;
    switch (G.colorMaterialMode) {
        case GL_AMBIENT_AND_DIFFUSE: return CM_AMBIENT_AND_DIFFUSE;
        case GL_DIFFUSE: return CM_DIFFUSE;
        case GL_AMBIENT: return CM_AMBIENT;
        case GL_EMISSION: return CM_EMISSION;
        case GL_SPECULAR: return CM_SPECULAR;
        default: return CM_NONE;
    }
}

static void applyTexEnv() {
    if (G.shadowPass) {
        // shadow pass: green = 0 -> only the depth is written (the intensity byte keeps the clear 255)
        for (int i = 0; i < 6; i++) {
            C3D_TexEnv* env = C3D_GetTexEnv(i);
            C3D_TexEnvInit(env);
            if (i == 0) { C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT); C3D_TexEnvColor(env, 0); }
        }
        invalidateTevCache();
        g_usedUnits = 0;
        return;
    }
    TevProgram prog;
    uint8_t units = usedTextureUnits();
    bool custom = (G.program && G.program->linked) || G.texCombiners;
    const glsl::CtrFs* gfs = glslFs();
    if (gfs) {
        glslTev(gfs, &prog);
    } else if (custom) {
        prog.count = G.combiners.stages;
        for (int i = 0; i < 6; i++) {
            if (i < G.combiners.stages) prog.stages[i] = G.combiners.st[i];
            else tevStageInit(&prog.stages[i]);
        }
        prog.bufferWriteRgb = G.combiners.bufWriteRgb;
        prog.bufferWriteAlpha = G.combiners.bufWriteAlpha;
    } else {
        TevInput in;
        in.lighting = G.lighting;
        in.colorMaterial = G.lighting ? colorMaterialMode() : CM_NONE;
        LightingParams lp;
        lightingParams(&lp);
        in.emission = lp.emission;
        in.emissionNonZero = (in.emission & 0xFFFFFF) != 0;
        in.ambient = lp.ambient;
        in.lightScale = (uint8_t)lp.s;
        in.separateSpecular = G.separateSpecular;
        in.diffuseAlpha = clampUnorm8((G.facePass == 2 ? G.backMaterial : G.material).diffuse[3]);
        in.unitCount = 0;
        for (int u = 0; u < 3; u++) {
            if (!(units & (1 << u))) continue;
            TevUnitInput& ui = in.units[in.unitCount++];
            ui.unit = u;
            ui.baseFormat = ffUnitTexture(u)->baseFormat;
            ui.env = &G.texEnv[u];
        }
        buildTev(in, &prog);
        // GL_3DS_procedural_texture: modulate by texture unit 3 after the units
        if (G.procTex.enabled && prog.count < 6) {
            TevStage& s = prog.stages[prog.count++];
            tevStageInit(&s);
            s.srcRgb = s.srcAlpha = tevTriple(pica::SRC_TEXTURE3, pica::SRC_PREVIOUS, pica::SRC_PREVIOUS);
            s.funcRgb = s.funcAlpha = pica::FN_MODULATE;
        }
    }
    for (int i = 0; i < 6; i++) {
        const TevStage& s = prog.stages[i];
        if (g_lastTevValid && memcmp(&s, &g_lastTev[i], sizeof(TevStage)) == 0) continue;
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        env->srcRgb = s.srcRgb;
        env->srcAlpha = s.srcAlpha;
        env->opRgb = s.opRgb;
        env->opAlpha = s.opAlpha;
        env->funcRgb = s.funcRgb;
        env->funcAlpha = s.funcAlpha;
        env->color = s.color;
        env->scaleRgb = s.scaleRgb;
        env->scaleAlpha = s.scaleAlpha;
        g_lastTev[i] = s;
    }
    g_lastTevValid = true;
    if (prog.bufferWriteRgb != g_lastBufRgb || prog.bufferWriteAlpha != g_lastBufA) {
        C3D_TexEnvBufUpdate(C3D_RGB, prog.bufferWriteRgb);
        C3D_TexEnvBufUpdate(C3D_Alpha, prog.bufferWriteAlpha);
        g_lastBufRgb = prog.bufferWriteRgb;
        g_lastBufA = prog.bufferWriteAlpha;
    }
    uint32_t bufColor = gfs ? gfs->bufColor : custom ? G.combiners.bufColor : 0xFFFFFFFFu;
    if (gfs) {
        const glsl::CtrNode* nodes = (const glsl::CtrNode*)((const uint8_t*)G.program->hdr + G.program->hdr->nodesOff);
        for (int l = 0; l < 4; l++)
            if (gfs->bufNode[l] >= 0)
                bufColor = (bufColor & ~(0xFFu << (8 * l))) | ((uint32_t)unorm8(glsl::ctrEvalNode(nodes, gfs->bufNode[l], G.program->fsSlots)) << (8 * l));
    }
    if (bufColor != g_lastBufColor) {
        C3D_TexEnvBufColor(bufColor);
        g_lastBufColor = bufColor;
    }
    g_usedUnits = units;
    // procedural texture unit: fixed pipeline when enabled, custom combiners naming GL_TEXTURE3
    applyProcTex(procTexActive());
}

// Unit 0 samples a depth texture with comparison (GL_TEXTURE_COMPARE_MODE, GLSL shadow2D).
static bool shadowSampling(const TextureObj* t) {
    if (const glsl::CtrFs* fs = glslFs()) return fs->units[0].kind == glsl::UNIT_SHADOW;
    return t->depthTex && t->compareMode != GL_NONE;
}

static void applyTextures() {
    g_texUnitsPending = true;
    for (int u = 0; u < 3; u++) {
        if (g_usedUnits & (1 << u)) {
            TextureObj* t = unitTexture(u);
            textureApplyParams(t);
            if (u == 0 && shadowSampling(t)) {
                // shadow lookup: texcoord0 (s, t) without division, reference depth = texcoord0w
                t->tex.param &= ~GPU_TEXTURE_MODE(7);
                t->tex.param |= GPU_TEXTURE_MODE(GPU_TEX_SHADOW_2D) | GPU_TEXTURE_SHADOW_PARAM;
                C3D_TexShadowParams(t->shadowPerspective && !glslFs(), t->shadowBias);
            }
            C3D_TexBind(u, &t->tex);
        } else {
            C3D_TexBind(u, &G.dummyTex);
        }
    }
}

// texcoord0.w (the 3rd coordinate of cube maps, the reference depth of shadow maps) is mapped to a
// shader output only while texture unit 0 samples such a texture: a vertex shader that outputs
// texcoord0.w for a 2D or no texture hangs the PICA on hardware (Citra draws it). The output map
// libctru computed for the DVLE (outmapData = SH_OUTMAP_TOTAL + O0..O6, outmapClock) is edited in
// place and the program re-bound so citro3d writes it again. Returns true when it changed.
static bool setTexcoord0W(DVLE_s* d, bool on) {
    if (!d) return false;
    for (u32 i = 0; i < d->outTableSize; i++) {
        const DVLE_outEntry_s& e = d->outTableData[i];
        if (e.type != RESULT_TEXCOORD0W) continue;
        int comp = e.mask & 1 ? 0 : e.mask & 2 ? 1 : e.mask & 4 ? 2 : 3;
        int slot = __builtin_popcount(d->outmapMask & ((1u << e.regID) - 1));  // output registers are packed
        if (slot > 6) return false;
        u32& word = d->outmapData[1 + slot];
        u32 want = on ? 0x10u : 0x1Fu;
        if (((word >> (8 * comp)) & 0xFF) == want) return false;
        word = (word & ~(0xFFu << (8 * comp))) | (want << (8 * comp));
        if (on) d->outmapClock |= 1u << 16;
        else d->outmapClock &= ~(1u << 16);
        return true;
    }
    return false;
}

// a program drawn with texcoord0.w unmapped (the fixed-function programs by default, the clear quad)
void texcoord0WOff(shaderProgram_s* sp, bool bound) {
    if (!sp || !sp->vertexShader) return;
    bool changed = setTexcoord0W(sp->vertexShader->dvle, false);
    if (sp->geometryShader) changed |= setTexcoord0W(sp->geometryShader->dvle, false);
    // a program bound later gets the edited map from citro3d; the bound one is written before the next draw
    if (changed && bound) g_outmapDirty = sp->geometryShader ? sp->geometryShader->dvle : sp->vertexShader->dvle;
}

static void applyTexcoord0W(bool user) {
    shaderProgram_s* sp = user ? &G.program->prog : G.boundFF >= 0 ? &G.ff[G.boundFF].prog : nullptr;
    if (!sp || !sp->vertexShader) return;
    TextureObj* t = (g_usedUnits & 1) ? unitTexture(0) : nullptr;
    bool need = t && (t->isCube || shadowSampling(t));
    bool changed = setTexcoord0W(sp->vertexShader->dvle, need);
    if (sp->geometryShader) changed |= setTexcoord0W(sp->geometryShader->dvle, need);
    // re-binding the same program does not make citro3d write the output map again: the next draw writes it
    if (changed) g_outmapDirty = sp->geometryShader ? sp->geometryShader->dvle : sp->vertexShader->dvle;
}

void validate() {
    ensureFrame();
    if (G.dirty & D_PROGRAM) bindProgram();
    bool user = G.program && G.program->linked;
    if (user && G.program->glsl) glslClipFix(G.program);
    uint32_t d = G.dirty;
    if (d & D_VIEWPORT) applyViewport();
    if (d & D_DEPTHTEST) applyDepthTest();
    if (d & D_DEPTHMAP) applyDepthMap();
    if (d & D_BLEND) applyBlend();
    if (d & (D_ALPHATEST | D_PROGRAM)) applyAlphaTest();
    if (d & D_STENCIL) applyStencil();
    if (d & D_CULL) applyCull();
    if (d & (D_MATRICES | D_PROGRAM | D_FRAMEBUFFER | D_VIEWPORT | D_CULL)) applyClipPlane();
    if (!user && (d & D_MATRICES)) uploadFFMatrices();
    if (user && (d & D_UNIFORMS)) uploadUserUniforms();
    if (d & (D_TEXENV | D_TEXTURES | D_LIGHTING | D_PROGRAM)) applyTexEnv();
    if (d & (D_TEXTURES | D_TEXENV | D_PROGRAM)) applyTextures();
    if (d & (D_TEXTURES | D_TEXENV | D_LIGHTING | D_PROGRAM)) applyTexcoord0W(user);
    if (d & (D_LIGHTING | D_PROGRAM)) uploadLighting();
    if (d & (D_FOG | D_DEPTHMAP)) uploadFog();
    G.dirty = 0;
}

}  // namespace gl3ds

namespace gl3ds {
bool procTexActive() {
    if (glslFs()) return false;
    bool custom = (G.program && G.program->linked) || G.texCombiners;
    if (!custom) return G.procTex.enabled;
    for (int i = 0; i < G.combiners.stages; i++)
        for (int k = 0; k < 3; k++)
            if (((G.combiners.st[i].srcRgb >> (4 * k)) & 0xF) == pica::SRC_TEXTURE3 || ((G.combiners.st[i].srcAlpha >> (4 * k)) & 0xF) == pica::SRC_TEXTURE3)
                return true;
    return false;
}
uint8_t texcoordUnits() {
    uint8_t m = usedTextureUnits();
    if (procTexActive()) m |= (uint8_t)(1u << G.procTex.coord);
    return m;
}
}  // namespace gl3ds
