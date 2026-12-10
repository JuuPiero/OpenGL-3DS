// Vertex arrays, buffer objects and draw calls.
//
// Attribute data must be in linear memory for the GPU: buffer objects already are; client-side
// arrays are copied into the per-frame ring (only the vertex range a draw uses). Types the PICA
// cannot load (unsigned short, int, fixed, double) and strides above 255 are converted while
// copying. Every attribute register 0..n-1 gets a slot (a loader or a fixed value), so the
// attribute index equals the shader input register.
#include "gl_internal.h"
#include "core/prims.h"
#include "core/vertex_loader.h"

namespace gl3ds {

uint8_t usedTextureUnits();
bool scissorEmpty();

struct AttrSetup {
    bool fixed;
    float value[4];
    u32 pa;      // physical address of element `bias`
    u8 stride, fmt, comps;
};

struct DrawSetup {
    AttrSetup a[12];
    int n = 0;
    float colorScale = -1.0f;
    GPU_Primitive_t prim = GPU_TRIANGLES;
    int count = 0;
    const void* indices = nullptr;  // linear memory, null = arrays
    int indexType = C3D_UNSIGNED_SHORT;
};

extern bool g_fbIncomplete;

static void submitDrawOnce(const DrawSetup& s);

// Two-pass draws: back faces with their own material (two-sided lighting + glMaterial(GL_BACK))
// or stencil state (glStencil*Separate) are drawn in a second pass culling the front faces.
static bool needTwoPass() {
    if (G.cullFace) return false;   // one side is culled anyway (the application chose)
    bool user = G.program && G.program->linked;
    bool material = !user && G.lighting && G.lightModelTwoSide && G.backMaterialSet &&
                    memcmp(&G.backMaterial, &G.material, sizeof(MaterialState)) != 0;
    bool stencil = G.stencilTest && (G.stencilBackFunc != G.stencilFunc || G.stencilBackRef != G.stencilRef ||
                                     G.stencilBackValueMask != G.stencilValueMask || G.stencilBackWriteMask != G.stencilWriteMask ||
                                     G.stencilBackFail != G.stencilFail || G.stencilBackZFail != G.stencilZFail ||
                                     G.stencilBackZPass != G.stencilZPass);
    return material || stencil;
}

static void submitDraw(const DrawSetup& s) {
    if (!needTwoPass()) { submitDrawOnce(s); return; }
    const uint32_t faceState = D_CULL | D_STENCIL | D_LIGHTING | D_TEXENV;
    G.facePass = 1;
    G.dirty |= faceState;
    submitDrawOnce(s);
    checkCommandSpace(512);   // a flush keeps the vertex data in place (the ring is only reset)
    G.facePass = 2;
    G.dirty |= faceState;
    submitDrawOnce(s);
    G.facePass = 0;
    G.dirty |= faceState;
}

static void submitDrawOnce(const DrawSetup& s) {
    validate();
    if (g_fbIncomplete) { GL3DS_ERR(GL_INVALID_FRAMEBUFFER_OPERATION); return; }
    if (scissorEmpty()) return;
    if (G.drawFbo) {
        if (G.drawFbo->color) G.drawFbo->color->useStamp = G.stamp;
        if (G.drawFbo->depth) G.drawFbo->depth->useStamp = G.stamp;
    }
    C3D_AttrInfo ai;
    AttrInfo_Init(&ai);
    C3D_BufInfo bi;
    BufInfo_Init(&bi);
    for (int k = 0; k < s.n; k++) {
        const AttrSetup& a = s.a[k];
        if (a.fixed) {
            AttrInfo_AddFixed(&ai, k);
        } else {
            int id = AttrInfo_AddLoader(&ai, k, (GPU_FORMATS)a.fmt, a.comps);
            C3D_BufCfg& b = bi.buffers[bi.bufCount++];
            b.offset = a.pa - bi.base_paddr;
            const int elementBytes = a.fmt == GPU_FLOAT ? 4 : a.fmt == GPU_SHORT ? 2 : 1;
            const auto config = vertexLoaderConfig(id, a.comps * elementBytes, a.stride);
            b.flags[0] = config.low;
            b.flags[1] = config.high;
        }
    }
    if (memcmp(&ai, &G.lastAttr, sizeof(ai)) != 0) {
        C3D_SetAttrInfo(&ai);
        G.lastAttr = ai;
        memset(G.lastFixedSig, 0xFF, sizeof(G.lastFixedSig));
    }
    // the entries past bufCount are zero in both (BufInfo_Init): compare the used ones only
    if (!G.lastBufValid || bi.bufCount != G.lastBuf.bufCount || bi.base_paddr != G.lastBuf.base_paddr ||
        memcmp(bi.buffers, G.lastBuf.buffers, sizeof(C3D_BufCfg) * (size_t)bi.bufCount) != 0) {
        C3D_SetBufInfo(&bi);
        G.lastBuf = bi;
        G.lastBufValid = true;
    }
    for (int k = 0; k < s.n; k++) {
        const AttrSetup& a = s.a[k];
        if (!a.fixed) continue;
        if (G.lastFixedSig[k] == 1 && memcmp(G.lastFixed[k], a.value, 16) == 0) continue;
        C3D_FixedAttribSet(k, a.value[0], a.value[1], a.value[2], a.value[3]);
        memcpy(G.lastFixed[k], a.value, 16);
        G.lastFixedSig[k] = 1;
    }
    if (s.colorScale >= 0.0f && G.boundFF >= 0 && s.colorScale != G.lastColorScale) {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, G.ff[G.boundFF].uScale, s.colorScale, 0.0f, 0.0f, 0.0f);
        G.lastColorScale = s.colorScale;
    }
    enableOnlyUsedTextureUnits(g_usedUnits);
    if (s.indices) C3D_DrawElements(s.prim, s.count, s.indexType, s.indices);
    else C3D_DrawArrays(s.prim, 0, s.count);
    G.frameDraws++;
    G.frameVerts += s.count;
    // textures read by this draw
    extern uint8_t g_usedUnits;
    for (int u = 0; u < 3; u++)
        if (g_usedUnits & (1 << u)) { TextureObj* t = unitTexture(u); if (t) t->useStamp = G.stamp; }
}

// Element conversion while copying into the ring.
static void convertElement(const uint8_t* src, GLenum type, int comps, bool normalize, uint8_t* dst) {
    float* f = (float*)dst;
    for (int c = 0; c < comps; c++) {
        float v;
        switch (type) {
            case GL_UNSIGNED_BYTE: { uint8_t x = src[c]; v = normalize ? x / 255.0f : x; break; }
            case GL_BYTE: { int8_t x = (int8_t)src[c]; v = normalize ? (x < -127 ? -1.0f : x / 127.0f) : x; break; }
            case GL_SHORT: { int16_t x; memcpy(&x, src + 2 * c, 2); v = normalize ? (x < -32767 ? -1.0f : x / 32767.0f) : x; break; }
            case GL_UNSIGNED_SHORT: { uint16_t x; memcpy(&x, src + 2 * c, 2); v = normalize ? x / 65535.0f : x; break; }
            case GL_INT: { int32_t x; memcpy(&x, src + 4 * c, 4); v = normalize ? x / 2147483647.0f : (float)x; break; }
            case GL_UNSIGNED_INT: { uint32_t x; memcpy(&x, src + 4 * c, 4); v = normalize ? x / 4294967295.0f : (float)x; break; }
            case GL_FIXED: { int32_t x; memcpy(&x, src + 4 * c, 4); v = x / 65536.0f; break; }
            case GL_DOUBLE: { double x; memcpy(&x, src + 8 * c, 8); v = (float)x; break; }
            default: { float x; memcpy(&x, src + 4 * c, 4); v = x; break; }  // GL_FLOAT
        }
        f[c] = v;
    }
}

// No default member initializers: drawInternal fills only the registers a draw uses (resolveArray
// for arrays, active = false + fixed for constant values) and reads the other fields only behind them.
struct SrcArray {
    bool active;               // a loader (array) rather than a fixed value
    const uint8_t* base;       // CPU address of element 0
    int stride, comps, typeSize;
    GLenum type;
    int fmt;
    bool copy;
    bool normalize;
    BufferObj* buffer;
    float fixed[4];
    // copy destination
    uint8_t* dst;
    int dstStride;
    int dstFmt;
};

static bool resolveArray(const ArrayState& a, SrcArray& s, bool normalizeConverted) {
    s.active = true;
    s.type = a.type;
    s.comps = a.size;
    s.typeSize = glTypeSize(a.type);
    if (!s.typeSize) return false;
    s.stride = a.stride ? a.stride : s.comps * s.typeSize;
    s.buffer = a.buffer;
    if (a.buffer) {
        if (!a.buffer->data) return false;
        s.base = a.buffer->data + (uintptr_t)a.pointer;
    } else {
        s.base = a.pointer;
        if (!s.base) return false;
    }
    s.fmt = mapAttribType(a.type);
    s.normalize = normalizeConverted;
    const unsigned alignMask = (s.typeSize > 4 ? 4u : (unsigned)s.typeSize) - 1u;  // 1, 2, 4: no division (no hardware divide)
    s.copy = !a.buffer || s.fmt == pica::ATTR_NONE || s.stride > 255 || ((uintptr_t)s.base & alignMask) != 0 ||
             ((unsigned)s.stride & alignMask) != 0 || vertexLoaderPadding(s.comps * s.typeSize, s.stride) < 0;
    if (s.copy) {
        if (s.fmt == pica::ATTR_NONE) {
            s.dstFmt = pica::ATTR_FLOAT;
            s.dstStride = s.comps * 4;
        } else {
            s.dstFmt = s.fmt;
            s.dstStride = s.comps * s.typeSize;
        }
    }
    return true;
}

static float colorScaleFor(const SrcArray& s) {
    if (!s.active) return 1.0f;
    int fmt = s.copy ? s.dstFmt : s.fmt;
    if (s.copy && s.fmt == pica::ATTR_NONE) return 1.0f;  // converted (and normalized) to float
    switch (fmt) {
        case pica::ATTR_UNSIGNED_BYTE: return 1.0f / 255.0f;
        case pica::ATTR_BYTE: return 1.0f / 127.0f;
        case pica::ATTR_SHORT: return 1.0f / 32767.0f;
        default: return 1.0f;
    }
}

static void warnOnce(const char* what) {
    static uint32_t warned = 0;
    uint32_t h = 0;
    for (const char* p = what; *p; p++) h = h * 31 + (uint8_t)*p;
    uint32_t bit = 1u << (h & 31);
    if (warned & bit) return;
    warned |= bit;
    logf("gl3ds: %s\n", what);
}

void drawInternal(GLenum mode, GLint first, GLsizei count, GLenum itype, const void* indices, bool rangeKnown,
                  uint32_t rmin, uint32_t rmax) {
    if (!G.initialized) return;
    if (count < 0 || first < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    if (mode > GL_POLYGON) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    const bool user = G.program && G.program->linked;
    if (G.program && !G.program->linked) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    // with a geometry shader every GL mode is a plain vertex stream the shader consumes
    if (!user && needsExpansion(mode)) {
        if (G.cullFace && G.cullMode == GL_FRONT_AND_BACK && mode > GL_LINE_STRIP) return;
        expandArrays(mode, first, count, itype, indices);
        return;
    }
    const bool geometry = user && G.program->gs;
    const bool quads = mode == GL_QUADS && !geometry;
    int prim = geometry ? (int)pica::PRIM_GEOMETRY : quads ? (int)pica::PRIM_TRIANGLES : mapPrimitive(mode);
    if (prim < 0) {
        warnOnce("GL_POINTS / GL_LINES* need a geometry shader on the PICA200 (ignored)");
        return;
    }
    const bool elements = itype != 0;
    if (elements && itype != GL_UNSIGNED_BYTE && itype != GL_UNSIGNED_SHORT && itype != GL_UNSIGNED_INT) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    if (!geometry) {
        if (quads) count &= ~3;
        else if (mode == GL_TRIANGLES) count -= count % 3;
        if (count < 3) return;
    } else if (count < 1) {
        return;
    }
    if (G.cullFace && G.cullMode == GL_FRONT_AND_BACK) return;

    // ---------------------------------------------------------------- attribute sources
    SrcArray src[12];
    int nregs;
    if (!user) {
        if (!G.arrays[ATTR_POS].enabled) return;
        nregs = 6;
        uint8_t units = texcoordUnits();
        for (int r = 0; r < 6; r++) {
            bool use = r == ATTR_POS || r == ATTR_COLOR || (r == ATTR_NORMAL && (G.lighting || texGenActive())) ||
                       (r >= ATTR_TC0 && (units & (1 << (r - ATTR_TC0))));
            SrcArray& s = src[r];
            if (use && G.arrays[r].enabled) {
                bool norm = r == ATTR_COLOR;  // GL normalizes integer color arrays
                if (!resolveArray(G.arrays[r], s, norm)) return;
            } else {
                s.active = false;
                s.copy = false;
                if (r == ATTR_COLOR) memcpy(s.fixed, G.curColor, 16);
                else if (r == ATTR_NORMAL) { memcpy(s.fixed, G.curNormal, 12); s.fixed[3] = 0.0f; }
                else if (r >= ATTR_TC0) memcpy(s.fixed, G.curTexCoord[r - ATTR_TC0], 16);
            }
        }
    } else {
        uint32_t mask = G.attribSetMask | G.program->inputMask;
        for (int r = 0; r < 16; r++)
            if (G.attribs[r].enabled) mask |= 1u << r;
        nregs = 0;
        for (int r = 0; r < 16; r++)
            if (mask & (1u << r)) nregs = r + 1;
        if (nregs > 12) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        if (nregs == 0) return;
        for (int r = 0; r < nregs; r++) {
            SrcArray& s = src[r];
            if (G.attribs[r].enabled) {
                if (!resolveArray(G.attribs[r], s, G.attribs[r].normalized)) return;
                // normalized integer attributes (glVertexAttribPointer normalized = GL_TRUE): the PICA
                // loads integers as is, so they are converted to normalized floats while copying
                if (G.attribs[r].normalized && s.fmt != pica::ATTR_NONE && s.fmt != pica::ATTR_FLOAT) {
                    s.fmt = pica::ATTR_NONE;
                    s.copy = true;
                    s.dstFmt = pica::ATTR_FLOAT;
                    s.dstStride = s.comps * 4;
                }
            } else {
                s.active = false;
                s.copy = false;
                memcpy(s.fixed, G.attribValue[r], 16);
            }
        }
    }
    bool anyCopy = false;
    for (int r = 0; r < nregs; r++) anyCopy |= src[r].active && src[r].copy;

    // ---------------------------------------------------------------- indices / vertex range
    const uint8_t* idxSrc = nullptr;
    bool idxCopy = false;
    uint32_t vmin = 0, vmax = 0, bias = 0;
    if (!elements) {
        vmin = (uint32_t)first;
        vmax = (uint32_t)(first + count - 1);
        bias = (uint32_t)first;
        if (quads && count > 65536) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    } else {
        idxSrc = G.elementBuffer ? G.elementBuffer->data + (uintptr_t)indices : (const uint8_t*)indices;
        if (!idxSrc) return;
        idxCopy = !G.elementBuffer || itype == GL_UNSIGNED_INT || quads;
        if (anyCopy || idxCopy) {
            if (rangeKnown) { vmin = rmin; vmax = rmax; }
            else indexRange(idxSrc, itype, count, &vmin, &vmax);
        }
        bias = idxCopy ? vmin : 0;
        if (idxCopy && vmax - bias > 65535) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    }
    const int outCount = quads ? count / 4 * 6 : count;
    const bool genIdx = (quads && !elements) || idxCopy;

    // ---------------------------------------------------------------- ring allocation + copies
    const uint32_t nverts = vmax - vmin + 1;
    uint32_t total = 0;
    for (int r = 0; r < nregs; r++)
        if (src[r].active && src[r].copy) total += ((uint32_t)src[r].dstStride * nverts + 7) & ~7u;
    if (genIdx) total += ((uint32_t)outCount * 2 + 7) & ~7u;
    ensureFrame();  // the ring can only be written once the previous frame is finished
    checkCommandSpace(512);
    uint8_t* mem = nullptr;
    if (total) {
        mem = ringAlloc(total);
        if (!mem) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    }
    uint8_t* cursor = mem;
    for (int r = 0; r < nregs; r++) {
        SrcArray& s = src[r];
        if (!s.active || !s.copy) continue;
        s.dst = cursor;
        cursor += ((uint32_t)s.dstStride * nverts + 7) & ~7u;
        const uint8_t* in = s.base + (size_t)vmin * s.stride;
        uint8_t* out = s.dst;
        if (s.fmt != pica::ATTR_NONE) {
            const int bytes = s.comps * s.typeSize;
            for (uint32_t v = 0; v < nverts; v++, in += s.stride, out += s.dstStride) memcpy(out, in, bytes);
        } else {
            for (uint32_t v = 0; v < nverts; v++, in += s.stride, out += s.dstStride)
                convertElement(in, s.type, s.comps, s.normalize, out);
        }
    }
    uint16_t* idx16 = nullptr;
    if (genIdx) {
        idx16 = (uint16_t*)cursor;
        if (quads) quadsToTriangles(elements ? idxSrc : nullptr, itype, 0, count, idx16, elements ? bias : 0);
        else convertIndices16(idxSrc, itype, count, idx16, bias);
    }

    // ---------------------------------------------------------------- draw setup
    DrawSetup ds;
    ds.n = nregs;
    for (int r = 0; r < nregs; r++) {
        const SrcArray& s = src[r];
        AttrSetup& a = ds.a[r];
        a.fixed = !s.active;
        if (a.fixed) {
            memcpy(a.value, s.fixed, 16);
            continue;
        }
        if (s.copy) {
            a.pa = osConvertVirtToPhys(s.dst) + (u32)((int32_t)(bias - vmin) * s.dstStride);
            a.stride = (u8)s.dstStride;
            a.fmt = (u8)s.dstFmt;
        } else {
            a.pa = osConvertVirtToPhys(s.base) + bias * (u32)s.stride;
            a.stride = (u8)s.stride;
            a.fmt = (u8)s.fmt;
            s.buffer->useStamp = G.stamp;
        }
        a.comps = (u8)s.comps;
    }
    if (!user) ds.colorScale = colorScaleFor(src[ATTR_COLOR]);
    ds.prim = (GPU_Primitive_t)prim;
    ds.count = outCount;
    if (genIdx) {
        ds.indices = idx16;
        ds.indexType = C3D_UNSIGNED_SHORT;
    } else if (elements) {
        ds.indices = idxSrc;
        ds.indexType = itype == GL_UNSIGNED_BYTE ? C3D_UNSIGNED_BYTE : C3D_UNSIGNED_SHORT;
        G.elementBuffer->useStamp = G.stamp;
    }
    submitDraw(ds);
}

// Immediate-mode batches: vertices already in the ring with the fixed layout of immediate.cpp.
void drawImmediateBatch(uint8_t* base, uint32_t count, uint16_t stride, uint8_t layout, GLenum mode) {
    if (needsExpansion(mode)) { expandImmediate(base, count, stride, layout, mode); return; }
    if (count < 3) return;
    if (G.cullFace && G.cullMode == GL_FRONT_AND_BACK) return;
    const bool quads = mode == GL_QUADS;
    int prim = quads ? (int)pica::PRIM_TRIANGLES : mapPrimitive(mode);
    if (prim < 0) return;
    uint32_t outCount = quads ? count / 4 * 6 : (mode == GL_TRIANGLES ? count - count % 3 : count);
    uint16_t* idx = nullptr;
    if (checkCommandSpace(512)) {
        // the GPU was flushed and the ring reset: keep this batch at the start of the ring
        uint32_t bytes = count * stride;
        memmove(G.ring, base, bytes);
        base = G.ring;
        G.ringUsed = (bytes + 7) & ~7u;
    }
    if (quads) {
        // index list (the vertex data is already in the ring: never flush here)
        uint32_t bytes = (outCount * 2 + 7) & ~7u;
        uint32_t off = (G.ringUsed + 7) & ~7u;
        if (off + bytes > G.ringSize) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        idx = (uint16_t*)(G.ring + off);
        G.ringUsed = off + bytes;
        quadsToTriangles(nullptr, 0, 0, (int)count, idx, 0);
    }
    DrawSetup ds;
    ds.n = 6;
    u32 pa = osConvertVirtToPhys(base);
    uint32_t offset = 0;
    for (int r = 0; r < 6; r++) {
        AttrSetup& a = ds.a[r];
        a.fixed = true;
        a.value[0] = a.value[1] = a.value[2] = 0.0f;
        a.value[3] = 1.0f;
        a.stride = (u8)stride;
        if (r == ATTR_POS) { a.fixed = false; a.fmt = GPU_FLOAT; a.comps = 4; a.pa = pa + offset; offset += 16; }
        else if (r == ATTR_COLOR) { a.fixed = false; a.fmt = GPU_UNSIGNED_BYTE; a.comps = 4; a.pa = pa + offset; offset += 4; }
        else if (r == ATTR_NORMAL) {
            if (layout & 1) { a.fixed = false; a.fmt = GPU_FLOAT; a.comps = 3; a.pa = pa + offset; offset += 12; }
        } else if (layout & (2 << (r - ATTR_TC0))) {
            int n = r == ATTR_TC0 ? 3 : 2;
            a.fixed = false; a.fmt = GPU_FLOAT; a.comps = (u8)n; a.pa = pa + offset; offset += 4 * n;
        }
    }
    ds.colorScale = 1.0f / 255.0f;
    ds.prim = (GPU_Primitive_t)prim;
    ds.count = (int)outCount;
    if (idx) { ds.indices = idx; ds.indexType = C3D_UNSIGNED_SHORT; }
    submitDraw(ds);
}

static void setArray(ArrayState& a, GLint size, GLenum type, GLsizei stride, const void* pointer) {
    a.size = size;
    a.type = type;
    a.stride = stride;
    a.pointer = (const uint8_t*)pointer;
    a.buffer = G.arrayBuffer;
}

static bool validType(GLenum type) {
    switch (type) {
        case GL_BYTE: case GL_UNSIGNED_BYTE: case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_INT:
        case GL_UNSIGNED_INT: case GL_FLOAT: case GL_FIXED: case GL_DOUBLE: return true;
        default: return false;
    }
}

static BufferObj** bufferTarget(GLenum target) {
    if (target == GL_ARRAY_BUFFER) return &G.arrayBuffer;
    if (target == GL_ELEMENT_ARRAY_BUFFER) return &G.elementBuffer;
    return nullptr;
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    if (size < 2 || size > 4 || stride < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!validType(type) || type == GL_UNSIGNED_BYTE) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    setArray(G.arrays[ATTR_POS], size, type, stride, pointer);
}

void glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    if (size < 3 || size > 4 || stride < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!validType(type)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    setArray(G.arrays[ATTR_COLOR], size, type, stride, pointer);
}

void glNormalPointer(GLenum type, GLsizei stride, const GLvoid* pointer) {
    if (stride < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!validType(type) || type == GL_UNSIGNED_BYTE) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    setArray(G.arrays[ATTR_NORMAL], 3, type, stride, pointer);
}

void glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid* pointer) {
    if (size < 1 || size > 4 || stride < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!validType(type)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    setArray(G.arrays[ATTR_TC0 + G.clientActiveTexture], size, type, stride, pointer);
}

void glClientActiveTexture(GLenum texture) {
    int u = (int)texture - GL_TEXTURE0;
    if (u < 0 || u > 2) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.clientActiveTexture = u;
}

static ArrayState* clientArray(GLenum array) {
    switch (array) {
        case GL_VERTEX_ARRAY: return &G.arrays[ATTR_POS];
        case GL_COLOR_ARRAY: return &G.arrays[ATTR_COLOR];
        case GL_NORMAL_ARRAY: return &G.arrays[ATTR_NORMAL];
        case GL_TEXTURE_COORD_ARRAY: return &G.arrays[ATTR_TC0 + G.clientActiveTexture];
        default: return nullptr;
    }
}

void glEnableClientState(GLenum array) {
    ArrayState* a = clientArray(array);
    if (!a) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    a->enabled = true;
}

void glDisableClientState(GLenum array) {
    ArrayState* a = clientArray(array);
    if (!a) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    a->enabled = false;
}

void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (G.listCompiling) { dlRecordArrays(mode, first, count, 0, nullptr); if (!G.listExecute) return; }
    drawInternal(mode, first, count, 0, nullptr, false, 0, 0);
}

void glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    if (G.listCompiling) { dlRecordArrays(mode, 0, count, type, indices); if (!G.listExecute) return; }
    drawInternal(mode, 0, count, type, indices, false, 0, 0);
}

void glDrawRangeElements(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const GLvoid* indices) {
    if (end < start) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    drawInternal(mode, 0, count, type, indices, true, start, end);
}

// ---------------------------------------------------------------------------------------------
// Buffer objects

void glGenBuffers(GLsizei n, GLuint* out) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLuint name = 1;
    for (GLsizei i = 0; i < n; i++) {
        name = G.buffers.freeName(name);
        BufferObj* b = allocObj<BufferObj>();
        b->name = name;
        if (!G.buffers.set(name, b)) { freeObj(b); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        out[i] = name;
    }
}

void glDeleteBuffers(GLsizei n, const GLuint* names) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    for (GLsizei i = 0; i < n; i++) {
        BufferObj* b = G.buffers.get(names[i]);
        if (!b) continue;
        if (G.arrayBuffer == b) G.arrayBuffer = nullptr;
        if (G.elementBuffer == b) G.elementBuffer = nullptr;
        for (auto& a : G.arrays) if (a.buffer == b) a.buffer = nullptr;
        for (auto& a : G.attribs) if (a.buffer == b) a.buffer = nullptr;
        if (b->data) {
            if (objectInUse(b->useStamp)) deferFree(b->data, false);
            else linearFree(b->data);
        }
        G.buffers.set(names[i], nullptr);
        freeObj(b);
    }
}

void glBindBuffer(GLenum target, GLuint name) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!name) { *slot = nullptr; return; }
    BufferObj* b = G.buffers.get(name);
    if (!b) {
        b = allocObj<BufferObj>();
        b->name = name;
        if (!G.buffers.set(name, b)) { freeObj(b); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    }
    *slot = b;
}

GLboolean glIsBuffer(GLuint name) { return G.buffers.get(name) != nullptr; }

void glBufferData(GLenum target, GLsizeiptr size, const GLvoid* data, GLenum usage) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (size < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    BufferObj* b = *slot;
    if (!b) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    // always new storage (orphaning): draws already recorded keep the old data
    if (b->data) {
        if (objectInUse(b->useStamp)) deferFree(b->data, false);
        else linearFree(b->data);
        b->data = nullptr;
    }
    b->size = 0;
    b->usage = usage;
    b->mapped = false;
    if (size == 0) return;
    b->data = (uint8_t*)linearAllocTracked((size_t)size);
    if (!b->data) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    b->size = (uint32_t)size;
    if (data) memcpy(b->data, data, (size_t)size);
}

// Copy-on-write when the GPU may still read the buffer.
static bool bufferPrepareWrite(BufferObj* b) {
    if (!objectInUse(b->useStamp)) return true;
    uint8_t* n = (uint8_t*)linearAllocTracked(b->size);
    if (!n) return false;
    memcpy(n, b->data, b->size);
    deferFree(b->data, false);
    b->data = n;
    b->useStamp = 0;
    return true;
}

void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const GLvoid* data) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    BufferObj* b = *slot;
    if (!b) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (offset < 0 || size < 0 || (uint32_t)(offset + size) > b->size) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!size) return;
    flushImmediate();
    if (!bufferPrepareWrite(b)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    memcpy(b->data + offset, data, (size_t)size);
}

void glGetBufferParameteriv(GLenum target, GLenum pname, GLint* params) {
    BufferObj** slot = bufferTarget(target);
    if (!slot || !*slot) { GL3DS_ERR(slot ? GL_INVALID_OPERATION : GL_INVALID_ENUM); return; }
    switch (pname) {
        case GL_BUFFER_SIZE: *params = (GLint)(*slot)->size; break;
        case GL_BUFFER_USAGE: *params = (GLint)(*slot)->usage; break;
        case GL_BUFFER_ACCESS: *params = GL_WRITE_ONLY; break;
        case GL_BUFFER_MAPPED: *params = (*slot)->mapped; break;
        case GL_BUFFER_ACCESS_FLAGS: *params = (GLint)(*slot)->mapAccess; break;
        case GL_BUFFER_MAP_OFFSET: *params = (GLint)(*slot)->mapOffset; break;
        case GL_BUFFER_MAP_LENGTH: *params = (GLint)(*slot)->mapLength; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void* glMapBuffer(GLenum target, GLenum access) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return nullptr; }
    BufferObj* b = *slot;
    if (!b || !b->data || b->mapped) { GL3DS_ERR(GL_INVALID_OPERATION); return nullptr; }
    (void)access;
    flushImmediate();
    if (!bufferPrepareWrite(b)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return nullptr; }
    b->mapped = true;
    return b->data;
}

GLboolean glUnmapBuffer(GLenum target) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return GL_FALSE; }
    BufferObj* b = *slot;
    if (!b || !b->mapped) { GL3DS_ERR(GL_INVALID_OPERATION); return GL_FALSE; }
    b->mapped = false;
    b->mapAccess = 0;
    b->mapOffset = b->mapLength = 0;
    return GL_TRUE;
}

// GL_EXT_map_buffer_range: see glext.h. Orphaning (INVALIDATE_BUFFER) swaps the storage without a
// copy; UNSYNCHRONIZED skips copy-on-write (streaming: the caller never rewrites data in use).
void* glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return nullptr; }
    BufferObj* b = *slot;
    if (!b || !b->data || b->mapped) { GL3DS_ERR(GL_INVALID_OPERATION); return nullptr; }
    const GLbitfield known = GL_MAP_READ_BIT | GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT |
                             GL_MAP_INVALIDATE_BUFFER_BIT | GL_MAP_FLUSH_EXPLICIT_BIT | GL_MAP_UNSYNCHRONIZED_BIT |
                             GL_MAP_PERSISTENT_BIT_EXT | GL_MAP_COHERENT_BIT_EXT;
    if (offset < 0 || length <= 0 || (uint64_t)offset + (uint64_t)length > b->size || (access & ~known) ||
        !(access & (GL_MAP_READ_BIT | GL_MAP_WRITE_BIT))) {
        GL3DS_ERR(GL_INVALID_VALUE);
        return nullptr;
    }
    // GL ES 3.0: invalidate / unsynchronized are write-only options
    if ((access & GL_MAP_READ_BIT) &&
        (access & (GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT | GL_MAP_UNSYNCHRONIZED_BIT))) {
        GL3DS_ERR(GL_INVALID_OPERATION);
        return nullptr;
    }
    if ((access & GL_MAP_FLUSH_EXPLICIT_BIT) && !(access & GL_MAP_WRITE_BIT)) {
        GL3DS_ERR(GL_INVALID_OPERATION);
        return nullptr;
    }
    flushImmediate();
    if (access & GL_MAP_INVALIDATE_BUFFER_BIT) {
        if (objectInUse(b->useStamp)) {
            uint8_t* n = (uint8_t*)linearAllocTracked(b->size);
            if (!n) { GL3DS_ERR(GL_OUT_OF_MEMORY); return nullptr; }
            deferFree(b->data, false);
            b->data = n;
            b->useStamp = 0;
        }
    } else if (!(access & GL_MAP_UNSYNCHRONIZED_BIT) && (access & GL_MAP_WRITE_BIT)) {
        if (!bufferPrepareWrite(b)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return nullptr; }
    }
    b->mapped = true;
    b->mapAccess = access;
    b->mapOffset = (uint32_t)offset;
    b->mapLength = (uint32_t)length;
    return b->data + offset;
}

void glFlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length) {
    BufferObj** slot = bufferTarget(target);
    if (!slot) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    BufferObj* b = *slot;
    if (!b || !b->mapped || !(b->mapAccess & GL_MAP_FLUSH_EXPLICIT_BIT)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (offset < 0 || length < 0 || (uint64_t)offset + (uint64_t)length > b->mapLength) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    // nothing to do: linear memory is flushed from the data cache when the frame is submitted
}

}  // extern "C"
