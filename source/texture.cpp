// Texture objects: storage in linear memory (VRAM for render targets), PICA tiled layout,
// mipmaps, ETC1, parameters, cube maps (PICA unit 0), 1D textures (N x 8), non-power-of-two
// images (resampled to a power of two), LOD clamps, texture coordinate generation state.
#include "gl_internal.h"
#include "core/texconv.h"
#include <cstdlib>
#include <cmath>

namespace gl3ds {

static bool isPow2(int v) { return v > 0 && (v & (v - 1)) == 0; }
static bool minFilterMipmapped(GLenum f) { return f != GL_NEAREST && f != GL_LINEAR; }
// power of two used to store a GL size (non-power-of-two images are resampled; 1024 max)
static int storeSize(int v) {
    int p = 1;
    while (p < v && p < 1024) p <<= 1;
    return p;
}

void textureInitDefaults(TextureObj* t, GLuint name) {
    memset(&t->tex, 0, sizeof(t->tex));
    t->name = name;
    t->target = GL_TEXTURE_2D;
}

// Full mip chain level count for a storage size (PICA levels stop at 8x8).
static int fullChain(int w, int h) {
    int m = w < h ? w : h;
    int levels = 0;
    while (m > 8) { m >>= 1; levels++; }
    return levels;
}

static uint32_t storageBytes(const TextureObj* t) { return C3D_TexCalcTotalSize(t->tex.size, t->levels); }

static bool textureBound(const TextureObj* t) {
    for (int u = 0; u < 3; u++)
        if (G.bound2D[u] == t || G.boundCube[u] == t || G.bound1D[u] == t) return true;
    return false;
}

static void releaseStorage(TextureObj* t) {
    if (!t->tex.data) return;
    if (t->isCube) {
        for (int f = 0; f < 6; f++) {
            void* d = t->cubeData.data[f];
            if (!d) continue;
            if (objectInUse(t->useStamp) || t->vram) deferFree(d, t->vram);
            else linearFree(d);
            t->cubeData.data[f] = nullptr;
        }
    } else {
        if (objectInUse(t->useStamp) || t->vram) deferFree(t->tex.data, t->vram);
        else linearFree(t->tex.data);
    }
    t->tex.data = nullptr;
}

// (Re)allocates the storage; keeps the old levels' data when the size and format match (used
// when a mip chain is added).
static bool allocStorage(TextureObj* t, int w, int h, pica::TexFmt fmt, int levels, bool vram, bool keepData) {
    C3D_Tex nt;
    C3D_TexCube ncube;
    C3D_TexInitParams p;
    p.width = (u16)w;
    p.height = (u16)h;
    p.maxLevel = (u8)levels;
    p.format = (GPU_TEXCOLOR)fmt;
    p.type = t->isCube ? GPU_TEX_CUBE_MAP : GPU_TEX_2D;
    p.onVram = vram;
    if (!C3D_TexInitWithParams(&nt, &ncube, p)) {
        if (G.freeCount && !vram) {
            gpuFlushAndWait();
            if (!C3D_TexInitWithParams(&nt, &ncube, p)) return false;
        } else {
            return false;
        }
    }
    bool keep = keepData && t->tex.data && !t->vram && !vram && t->tex.width == w && t->tex.height == h && t->fmt == fmt;
    uint32_t keepBytes = keep ? C3D_TexCalcTotalSize(t->tex.size, t->levels < levels ? t->levels : levels) : 0;
    if (t->isCube) {
        if (keep)
            for (int f = 0; f < 6; f++) memcpy(ncube.data[f], t->cubeData.data[f], keepBytes);
        releaseStorage(t);
        t->cubeData = ncube;
        nt.cube = &t->cubeData;
    } else {
        if (keep) memcpy(nt.data, t->tex.data, keepBytes);
        releaseStorage(t);
    }
    t->tex = nt;
    t->fmt = fmt;
    t->levels = levels;
    t->vram = vram;
    t->useStamp = 0;
    if (textureBound(t)) markDirty(D_TEXTURES);
    return true;
}

// Copy-on-write before the CPU modifies storage the GPU may still read.
static bool texturePrepareWrite(TextureObj* t) {
    if (!objectInUse(t->useStamp)) return true;
    if (t->isCube) {
        // six faces: wait for the GPU instead of copying
        flushImmediate();
        gpuFlushAndWait();
        return true;
    }
    uint32_t bytes = storageBytes(t);
    void* n = linearAllocTracked(bytes);
    if (!n) return false;
    memcpy(n, t->tex.data, bytes);
    deferFree(t->tex.data, false);
    t->tex.data = n;
    t->useStamp = 0;
    if (textureBound(t)) markDirty(D_TEXTURES);
    return true;
}

static int cubeFace(GLenum target) {
    if (target >= GL_TEXTURE_CUBE_MAP_POSITIVE_X && target <= GL_TEXTURE_CUBE_MAP_NEGATIVE_Z) return (int)(target - GL_TEXTURE_CUBE_MAP_POSITIVE_X);
    return -1;
}

// Image pointer of (face, level).
static void* levelPtr(TextureObj* t, int face, int level) {
    if (t->isCube) return C3D_TexCubeGetImagePtr(&t->tex, (GPU_TEXFACE)(face < 0 ? 0 : face), level, nullptr);
    return C3D_Tex2DGetImagePtr(&t->tex, level, nullptr);
}

TextureObj* currentTexture(GLenum target) {
    int u = G.activeTexture;
    if (target == GL_TEXTURE_2D) return G.bound2D[u];
    if (target == GL_TEXTURE_CUBE_MAP || cubeFace(target) >= 0) return G.boundCube[u];
    if (target == GL_TEXTURE_1D) return G.bound1D[u];
    return nullptr;
}

bool textureComplete(const TextureObj* t) {
    if (!t || !t->tex.data || !(t->definedLevels & 1)) return false;
    if (t->isCube && t->facesDefined != 0x3F) return false;
    return true;
}

// Texture sampled by fixed-function unit u: cube map (unit 0) > 2D > 1D, GL's target priority.
TextureObj* ffUnitTexture(int u) {
    if (G.textureCube[u] && u == 0 && textureComplete(G.boundCube[u])) return G.boundCube[u];
    if (G.texture2D[u] && textureComplete(G.bound2D[u])) return G.bound2D[u];
    if (G.texture1D[u] && textureComplete(G.bound1D[u])) return G.bound1D[u];
    return nullptr;
}

static bool chainDefined(const TextureObj* t) {
    for (int l = 1; l <= t->levels; l++)
        if (!(t->definedLevels & (1u << l))) return false;
    return true;
}

void textureApplyParams(TextureObj* t) {
    const bool mip = minFilterMipmapped(t->minFilter);
    GPU_TEXTURE_FILTER_PARAM mag = t->magFilter == GL_LINEAR ? GPU_LINEAR : GPU_NEAREST;
    GPU_TEXTURE_FILTER_PARAM min =
        (t->minFilter == GL_LINEAR || t->minFilter == GL_LINEAR_MIPMAP_NEAREST || t->minFilter == GL_LINEAR_MIPMAP_LINEAR)
            ? GPU_LINEAR : GPU_NEAREST;
    GPU_TEXTURE_FILTER_PARAM mipf =
        (t->minFilter == GL_NEAREST_MIPMAP_LINEAR || t->minFilter == GL_LINEAR_MIPMAP_LINEAR) ? GPU_LINEAR : GPU_NEAREST;
    C3D_TexSetFilter(&t->tex, mag, min);
    C3D_TexSetFilterMipmap(&t->tex, mipf);
    C3D_TexSetWrap(&t->tex, (GPU_TEXTURE_WRAP_PARAM)mapWrap(t->wrapS), (GPU_TEXTURE_WRAP_PARAM)mapWrap(t->wrapT));
    int maxLevel = 0, minLevel = 0;
    if (mip && t->levels > 0 && chainDefined(t)) {
        maxLevel = t->levels < t->maxLevelParam ? t->levels : t->maxLevelParam;
        // GL_TEXTURE_MIN_LOD / MAX_LOD: the PICA clamps to integer levels
        if (t->maxLod < 1000.0f) {
            int m = (int)floorf(t->maxLod);
            if (m < maxLevel) maxLevel = m < 0 ? 0 : m;
        }
        if (t->minLod > 0.0f) {
            minLevel = (int)ceilf(t->minLod);
            if (minLevel > maxLevel) minLevel = maxLevel;
        }
    }
    t->tex.maxLevel = (u8)maxLevel;
    t->tex.minLevel = (u8)minLevel;
    C3D_TexSetLodBias(&t->tex, t->lodBias);
    t->tex.border = packABGR8(t->border);
    // depth textures compared on PICA unit 0: shadow texture mode (see shadowSampling)
    t->tex.param &= ~(GPU_TEXTURE_MODE(7) | GPU_TEXTURE_SHADOW_PARAM);
    t->tex.param |= GPU_TEXTURE_MODE(t->isCube ? GPU_TEX_CUBE_MAP : GPU_TEX_2D);
}

static void generateMipmaps(TextureObj* t) {
    if (t->vram || t->fmt == pica::TF_ETC1 || t->fmt == pica::TF_ETC1A4) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int want = fullChain(t->tex.width, t->tex.height);
    if (want == 0) { t->definedLevels |= 1; return; }
    if (t->levels < want) {
        if (!allocStorage(t, t->tex.width, t->tex.height, t->fmt, want, false, true)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    } else if (!texturePrepareWrite(t)) {
        GL3DS_ERR(GL_OUT_OF_MEMORY);
        return;
    }
    int W = t->tex.width, H = t->tex.height;
    uint8_t* a = (uint8_t*)malloc((size_t)W * H * 4);
    uint8_t* b = (uint8_t*)malloc((size_t)(W / 2) * (H / 2) * 4);
    if (!a || !b) { free(a); free(b); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    int faces = t->isCube ? 6 : 1;
    for (int f = 0; f < faces; f++) {
        int w = W, h = H;
        decodeTiledToRGBA8(levelPtr(t, f, 0), w, h, t->fmt, a);  // GL row order
        uint8_t *x = a, *y = b;
        for (int l = 1; l <= t->levels; l++) {
            downsampleRGBA8(x, w, h, y);
            w /= 2;
            h /= 2;
            PixelSource src = {y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, w * 4};
            uploadTiled(levelPtr(t, f, l), w, h, t->fmt, 0, 0, src);
            uint8_t* tmp = x; x = y; y = tmp;
        }
        if (x != a) { uint8_t* tmp = a; a = b; b = tmp; }
    }
    for (int l = 1; l <= t->levels; l++) t->definedLevels |= 1u << l;
    free(a);
    free(b);
    if (textureBound(t)) markDirty(D_TEXTURES);
}

bool textureMakeVram(TextureObj* t) {
    if (t->vram) return true;
    // render targets must live in VRAM: the storage moves there, level 0 copied by the GPU
    bool keep = t->tex.data && (t->definedLevels & 1) && !t->isCube;
    if (!keep) return allocStorage(t, t->tex.width, t->tex.height, t->fmt, 0, true, false);
    C3D_Tex nt;
    C3D_TexInitParams p;
    p.width = t->tex.width;
    p.height = t->tex.height;
    p.maxLevel = 0;
    p.format = (GPU_TEXCOLOR)t->fmt;
    p.type = GPU_TEX_2D;
    p.onVram = true;
    if (!C3D_TexInitWithParams(&nt, nullptr, p)) return false;
    void* old = t->tex.data;
    u32 bytes = t->tex.size;
    // switch first: binding the framebuffer below may come back here (ensureFrame)
    t->tex = nt;
    t->levels = 0;
    t->vram = true;
    t->useStamp = G.stamp;
    t->definedLevels &= 1;
    GSPGPU_FlushDataCache(old, bytes);
    if (G.inFrame) {
        checkCommandSpace(64);
        frameSplit();
        GX_TextureCopy((u32*)old, 0, (u32*)nt.data, 0, bytes, 8);
        if (g_profOn) profNoteCopy();
        G.queueEntries += 2;
    } else {
        C3D_SyncTextureCopy((u32*)old, 0, (u32*)nt.data, 0, bytes, 8);
    }
    deferFree(old, false);   // read by the copy: freed once the GPU is past it
    if (textureBound(t)) markDirty(D_TEXTURES);
    return true;
}

// glGenerateMipmap of a render-target texture (VRAM): level 0 read back, the chain built on the
// CPU, the storage re-allocated with the chain and copied back by the GPU.
void textureMipmapVram(TextureObj* t) {
    if (t->isCube || t->fmt == pica::TF_ETC1 || t->fmt == pica::TF_ETC1A4) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int W = t->tex.width, H = t->tex.height;
    int levels = fullChain(W, H);
    if (levels == 0) return;
    u32 total = C3D_TexCalcTotalSize(t->tex.size, levels);
    uint8_t* chain = (uint8_t*)linearAllocTracked(total);
    uint8_t* a = (uint8_t*)malloc((size_t)W * H * 4);
    uint8_t* b = (uint8_t*)malloc((size_t)W * H);
    if (!chain || !a || !b) { if (chain) linearFree(chain); free(a); free(b); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    gpuBeginSync();
    C3D_SyncTextureCopy((u32*)t->tex.data, 0, (u32*)chain, 0, t->tex.size, 8);
    GSPGPU_InvalidateDataCache(chain, t->tex.size);
    gpuEndSync();
    decodeTiledToRGBA8(chain, W, H, t->fmt, a);
    uint8_t* lvl = chain + t->tex.size;
    int w = W, h = H;
    for (int l = 1; l <= levels; l++) {
        downsampleRGBA8(a, w, h, b);
        w /= 2;
        h /= 2;
        PixelSource src = {b, w, h, GL_RGBA, GL_UNSIGNED_BYTE, w * 4};
        uploadTiled(lvl, w, h, t->fmt, 0, 0, src);
        lvl += (size_t)w * h * picaTexBpp(t->fmt) / 8;
        memcpy(a, b, (size_t)w * h * 4);
    }
    free(a);
    free(b);
    if (!allocStorage(t, W, H, t->fmt, levels, true, false)) { linearFree(chain); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    GSPGPU_FlushDataCache(chain, total);
    ensureFrame();
    checkCommandSpace(64);
    frameSplit();
    GX_TextureCopy((u32*)chain, 0, (u32*)t->tex.data, 0, total, 8);
    if (g_profOn) profNoteCopy();
    G.queueEntries += 2;
    deferFree(chain, false);
    t->useStamp = G.stamp;
    for (int l = 0; l <= levels; l++) t->definedLevels |= 1u << l;
    // framebuffers over this texture point at the old storage
    for (uint32_t f = 0; f < G.framebuffers.cap; f++) {
        FramebufferObj* fb = G.framebuffers.items[f];
        if (fb && fb->color == t) { fb->fbValid = false; if (G.drawFbo == fb) markDirty(D_FRAMEBUFFER); }
    }
}

static TextureObj* texForName(GLuint name, bool create) {
    TextureObj* t = G.textures.get(name);
    if (!t && create) {
        t = allocObj<TextureObj>();
        textureInitDefaults(t, name);
        t->target = 0;
        if (!G.textures.set(name, t)) { freeObj(t); return nullptr; }
    }
    return t;
}

static bool validLevelSize(int level, int w, int h) {
    return level >= 0 && level <= 10 && w >= 0 && h >= 0 && w <= (4096 >> level) && h <= (4096 >> level);
}

// Non-power-of-two (or larger than 1024) client image -> RGBA8 resampled to dw x dh.
// Returns a malloc'd buffer (caller frees) and rewrites `src`.
static uint8_t* resampleSource(PixelSource& src, int dw, int dh) {
    uint8_t* lin = (uint8_t*)malloc((size_t)src.width * src.height * 4);
    uint8_t* out = (uint8_t*)malloc((size_t)dw * dh * 4);
    if (!lin || !out) { free(lin); free(out); return nullptr; }
    clientToRGBA8(src, lin);
    resampleRGBA8(lin, src.width, src.height, out, dw, dh);
    free(lin);
    src.data = out;
    src.width = dw;
    src.height = dh;
    src.format = GL_RGBA;
    src.type = GL_UNSIGNED_BYTE;
    src.rowBytes = dw * 4;
    return out;
}

static void uploadLevel(TextureObj* t, int face, int level, int lw, int lh, int x0, int y0, PixelSource src, int rx, int ry) {
    void* dst = levelPtr(t, face, level);
    if (!t->vram) {
        uploadTiled(dst, lw, lh, t->fmt, x0, y0, src, rx, ry);
        return;
    }
    // render-target storage (VRAM): read back, update, copy back through a linear staging copy
    uint32_t bytes = (uint32_t)lw * lh * picaTexBpp(t->fmt) / 8;
    void* staging = linearAllocTracked(bytes);
    if (!staging) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    bool full = x0 == 0 && y0 == 0 && src.width * rx == lw && src.height * ry == lh;
    if (!full) {
        // the current content is needed: finish the GPU work, copy VRAM -> staging
        gpuBeginSync();
        GSPGPU_FlushDataCache(staging, bytes);
        C3D_SyncTextureCopy((u32*)dst, 0, (u32*)staging, 0, bytes, 8);
        GSPGPU_InvalidateDataCache(staging, bytes);
        gpuEndSync();
    }
    ensureFrame();
    uploadTiled(staging, lw, lh, t->fmt, x0, y0, src, rx, ry);
    GSPGPU_FlushDataCache(staging, bytes);
    frameSplit();
    GX_TextureCopy((u32*)staging, 0, (u32*)dst, 0, bytes, 8);
    if (g_profOn) profNoteCopy();
    G.queueEntries += 2;
    deferFree(staging, false);
}

static void texImage(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border,
                     GLenum format, GLenum type, const GLvoid* pixels) {
    TextureObj* t = currentTexture(target);
    if (!t || target == GL_TEXTURE_CUBE_MAP) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    int face = cubeFace(target);
    if (border != 0 || !validLevelSize(level, width, height)) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (face >= 0 && width != height) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    TexFormatInfo fi;
    bool depthFmt = format == GL_DEPTH_COMPONENT;
    if (depthFmt) {
        // depth texture (shadow map): PICA shadow storage = RGBA8 (24-bit depth + 8-bit intensity);
        // initial content: far depth, fully lit (data given by the application is not used)
        if (face >= 0 || target == GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        fi.fmt = pica::TF_RGBA8;
        fi.baseFormat = GL_LUMINANCE;
        pixels = nullptr;
    } else if (!chooseTexFormat(internalformat, format, type, &fi)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    flushImmediate();
    PixelSource src = {(const uint8_t*)pixels, width, height, format, type, unpackRowBytes(width, format, type, G.unpackAlignment)};
    uint8_t* resampled = nullptr;
    if (level == 0) {
        if (width == 0 || height == 0) {
            releaseStorage(t);
            t->definedLevels = 0;
            t->facesDefined = 0;
            if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
            return;
        }
        // storage: power of two (resampled when needed), at least 8x8 (small images replicated)
        bool npot = !isPow2(width) || !isPow2(height) || width > 1024 || height > 1024;
        int pw = npot ? storeSize(width) : width, ph = npot ? storeSize(height) : height;
        int sw = pw < 8 ? 8 : pw, sh = ph < 8 ? 8 : ph;
        bool wantMips = (minFilterMipmapped(t->minFilter) || t->generateMipmap) && !t->vram;
        int levels = wantMips ? fullChain(sw, sh) : 0;
        bool sameStorage = t->tex.data && t->tex.width == sw && t->tex.height == sh && t->fmt == fi.fmt;
        if (!sameStorage) {
            if (face >= 0 && t->facesDefined && t->tex.data) {
                // another face with a different size / format: start over
                t->facesDefined = 0;
            }
            if (!allocStorage(t, sw, sh, fi.fmt, levels, t->vram, false)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
            t->definedLevels = 0;
            t->facesDefined = 0;
        } else if (!t->vram && !texturePrepareWrite(t)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
        t->glWidth = width;
        t->glHeight = height;
        t->npot = npot;
        t->repX = sw / pw;
        t->repY = sh / ph;
        t->baseFormat = fi.baseFormat;
        t->internalFormat = internalformat;
        t->depthTex = depthFmt;
        if (depthFmt && !t->vram && t->tex.data) memset(t->tex.data, 0xFF, t->tex.size);   // far, lit
        if (face >= 0) t->facesDefined |= (uint8_t)(1u << face);
        if (face < 0 || t->facesDefined == 0x3F) t->definedLevels |= 1;
        if (pixels) {
            if (npot && !(resampled = resampleSource(src, pw, ph))) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
            uploadLevel(t, face, 0, sw, sh, 0, 0, src, t->repX, t->repY);
        }
        free(resampled);
        if (t->generateMipmap && !t->vram && textureComplete(t)) generateMipmaps(t);
        if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
        return;
    }
    // mip level > 0
    if (!(t->definedLevels & 1) && !(face >= 0 && t->facesDefined)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (!t->tex.data) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int ew = t->glWidth >> level, eh = t->glHeight >> level;
    if (ew < 1) ew = 1;
    if (eh < 1) eh = 1;
    if (width != ew || height != eh) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    t->definedLevels |= 1u << level;
    int lw = t->tex.width >> level, lh = t->tex.height >> level;
    if (lw < 8 || lh < 8 || t->repX > 1 || t->repY > 1 || t->vram) return;  // below the PICA's 8x8 minimum: unused
    if (t->levels < level) {
        if (!allocStorage(t, t->tex.width, t->tex.height, t->fmt, fullChain(t->tex.width, t->tex.height), false, true)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
    } else if (!texturePrepareWrite(t)) {
        GL3DS_ERR(GL_OUT_OF_MEMORY);
        return;
    }
    if (pixels) {
        if ((width != lw || height != lh) && !(resampled = resampleSource(src, lw, lh))) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        uploadLevel(t, face, level, lw, lh, 0, 0, src, 1, 1);
        free(resampled);
    }
    if (textureBound(t)) markDirty(D_TEXTURES);
}

static void texSubImage(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format,
                        GLenum type, const GLvoid* pixels) {
    TextureObj* t = currentTexture(target);
    if (!t || target == GL_TEXTURE_CUBE_MAP) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    int face = cubeFace(target);
    if (!t->tex.data || !(t->definedLevels & (1u << level) || (face >= 0 && (t->facesDefined >> face) & 1))) {
        GL3DS_ERR(GL_INVALID_OPERATION);
        return;
    }
    if (!clientPixelSize(format, type)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (t->fmt == pica::TF_ETC1 || t->fmt == pica::TF_ETC1A4) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int lw = t->glWidth >> level, lh = t->glHeight >> level;
    if (lw < 1) lw = 1;
    if (lh < 1) lh = 1;
    if (xoffset < 0 || yoffset < 0 || width < 0 || height < 0 || xoffset + width > lw || yoffset + height > lh) {
        GL3DS_ERR(GL_INVALID_VALUE);
        return;
    }
    if (!width || !height || !pixels) return;
    int sl = t->tex.width >> level, sh = t->tex.height >> level;
    if (level > 0 && (sl < 8 || level > t->levels)) return;     // level not stored
    flushImmediate();
    if (!t->vram && !texturePrepareWrite(t)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    PixelSource src = {(const uint8_t*)pixels, width, height, format, type, unpackRowBytes(width, format, type, G.unpackAlignment)};
    int rx = level == 0 ? t->repX : 1, ry = level == 0 ? t->repY : 1;
    uint8_t* resampled = nullptr;
    int x0 = xoffset * rx, y0 = yoffset * ry;
    if (t->npot) {
        // the stored image is resampled: map the rectangle onto the storage grid
        int sx0 = xoffset * (sl / rx) / lw, sy0 = yoffset * (sh / ry) / lh;
        int sx1 = (xoffset + width) * (sl / rx) / lw, sy1 = (yoffset + height) * (sh / ry) / lh;
        if (sx1 <= sx0) sx1 = sx0 + 1;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (!(resampled = resampleSource(src, sx1 - sx0, sy1 - sy0))) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        x0 = sx0 * rx;
        y0 = sy0 * ry;
    }
    uploadLevel(t, face, level, sl, sh, x0, y0, src, rx, ry);
    free(resampled);
    if (level == 0 && t->generateMipmap && !t->vram) generateMipmaps(t);
    if (textureBound(t)) markDirty(D_TEXTURES);
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glGenTextures(GLsizei n, GLuint* out) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLuint name = 1;
    for (GLsizei i = 0; i < n; i++) {
        name = G.textures.freeName(name);
        if (!texForName(name, true)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        out[i] = name;
    }
}

void glDeleteTextures(GLsizei n, const GLuint* names) {
    if (n < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    for (GLsizei i = 0; i < n; i++) {
        if (!names[i]) continue;
        TextureObj* t = G.textures.get(names[i]);
        if (!t) continue;
        for (int u = 0; u < 3; u++) {
            if (G.bound2D[u] == t) { G.bound2D[u] = &G.defaultTex[u]; markDirty(D_TEXTURES | D_TEXENV); }
            if (G.boundCube[u] == t) { G.boundCube[u] = &G.defaultCube[u]; markDirty(D_TEXTURES | D_TEXENV); }
            if (G.bound1D[u] == t) { G.bound1D[u] = &G.default1D[u]; markDirty(D_TEXTURES | D_TEXENV); }
        }
        // detach from framebuffers
        for (uint32_t f = 0; f < G.framebuffers.cap; f++) {
            FramebufferObj* fb = G.framebuffers.items[f];
            if (fb && fb->color == t) {
                fb->color = nullptr;
                fb->fbValid = false;
                if (G.drawFbo == fb) markDirty(D_FRAMEBUFFER);
            }
            if (fb && fb->depthTex == t) {
                fb->depthTex = nullptr;
                fb->fbValid = false;
                if (G.drawFbo == fb) markDirty(D_FRAMEBUFFER);
            }
        }
        releaseStorage(t);
        G.textures.set(names[i], nullptr);
        freeObj(t);
    }
}

void glBindTexture(GLenum target, GLuint name) {
    DL_RECORD(DL_BINDTEXTURE, (float)target, (float)name);
    flushPending();
    int u = G.activeTexture;
    TextureObj** slot;
    TextureObj* dflt;
    if (target == GL_TEXTURE_2D) { slot = &G.bound2D[u]; dflt = &G.defaultTex[u]; }
    else if (target == GL_TEXTURE_CUBE_MAP) { slot = &G.boundCube[u]; dflt = &G.defaultCube[u]; }
    else if (target == GL_TEXTURE_1D) { slot = &G.bound1D[u]; dflt = &G.default1D[u]; }
    else { GL3DS_ERR(GL_INVALID_ENUM); return; }
    TextureObj* t = name ? texForName(name, true) : dflt;
    if (!t) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (t->target && t->target != target) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (!t->target) {
        t->target = target;
        t->isCube = target == GL_TEXTURE_CUBE_MAP;
    }
    if (*slot == t) return;
    *slot = t;
    markDirty(D_TEXTURES | D_TEXENV);
}

GLboolean glIsTexture(GLuint name) {
    TextureObj* t = G.textures.get(name);
    return t && t->target != 0;
}

void glActiveTexture(GLenum texture) {
    int u = (int)texture - GL_TEXTURE0;
    if (u < 0 || u > 2) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.activeTexture = u;
}

void glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border,
                  GLenum format, GLenum type, const GLvoid* pixels) {
    if (target == GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texImage(target, level, internalformat, width, height, border, format, type, pixels);
}

void glTexImage1D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type,
                  const GLvoid* pixels) {
    if (target != GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texImage(target, level, internalformat, width, 1, border, format, type, pixels);
}

void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
                     GLenum format, GLenum type, const GLvoid* pixels) {
    if (target == GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texSubImage(target, level, xoffset, yoffset, width, height, format, type, pixels);
}

void glTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const GLvoid* pixels) {
    if (target != GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texSubImage(target, level, xoffset, 0, width, 1, format, type, pixels);
}

static GLenum nativeBaseFormat(pica::TexFmt f) {
    switch (f) {
        case pica::TF_RGB8: case pica::TF_RGB565: case pica::TF_ETC1: return GL_RGB;
        case pica::TF_LA8: case pica::TF_LA4: return GL_LUMINANCE_ALPHA;
        case pica::TF_L8: case pica::TF_L4: return GL_LUMINANCE;
        case pica::TF_A8: case pica::TF_A4: return GL_ALPHA;
        default: return GL_RGBA;
    }
}

void glCompressedTexImage2D(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height,
                            GLint border, GLsizei imageSize, const GLvoid* data) {
    TextureObj* t = currentTexture(target);
    if (!t || target == GL_TEXTURE_CUBE_MAP || target == GL_TEXTURE_1D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    int face = cubeFace(target);
    pica::TexFmt fmt;
    int bytesPerTexel2;  // bytes per 2 texels
    switch (internalformat) {
        case GL_ETC1_RGB8_OES: case GL_ETC1_RGB8_NATIVE_3DS: fmt = pica::TF_ETC1; bytesPerTexel2 = 1; break;
        case GL_ETC1_ALPHA4_NATIVE_3DS: fmt = pica::TF_ETC1A4; bytesPerTexel2 = 2; break;
        case GL_RGBA8_NATIVE_3DS: fmt = pica::TF_RGBA8; bytesPerTexel2 = 8; break;
        case GL_RGB8_NATIVE_3DS: fmt = pica::TF_RGB8; bytesPerTexel2 = 6; break;
        case GL_RGB5_A1_NATIVE_3DS: fmt = pica::TF_RGBA5551; bytesPerTexel2 = 4; break;
        case GL_RGB565_NATIVE_3DS: fmt = pica::TF_RGB565; bytesPerTexel2 = 4; break;
        case GL_RGBA4_NATIVE_3DS: fmt = pica::TF_RGBA4; bytesPerTexel2 = 4; break;
        case GL_LUMINANCE8_ALPHA8_NATIVE_3DS: fmt = pica::TF_LA8; bytesPerTexel2 = 4; break;
        case GL_LUMINANCE8_NATIVE_3DS: fmt = pica::TF_L8; bytesPerTexel2 = 2; break;
        case GL_ALPHA8_NATIVE_3DS: fmt = pica::TF_A8; bytesPerTexel2 = 2; break;
        case GL_LUMINANCE4_ALPHA4_NATIVE_3DS: fmt = pica::TF_LA4; bytesPerTexel2 = 2; break;
        case GL_LUMINANCE4_NATIVE_3DS: fmt = pica::TF_L4; bytesPerTexel2 = 1; break;
        case GL_ALPHA4_NATIVE_3DS: fmt = pica::TF_A4; bytesPerTexel2 = 1; break;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    if (border != 0 || !validLevelSize(level, width, height) || width > 1024 || height > 1024 || !isPow2(width) || !isPow2(height) ||
        width < 8 || height < 8 || imageSize != width * height / 2 * bytesPerTexel2) {
        GL3DS_ERR(GL_INVALID_VALUE);
        return;
    }
    flushImmediate();
    if (level == 0) {
        bool wantMips = minFilterMipmapped(t->minFilter);
        int levels = wantMips ? fullChain(width, height) : 0;
        bool same = t->tex.data && t->tex.width == width && t->tex.height == height && t->fmt == fmt && !t->vram;
        if (!same) {
            if (!allocStorage(t, width, height, fmt, levels, false, false)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
            t->definedLevels = 0;
            t->facesDefined = 0;
        } else if (!texturePrepareWrite(t)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
        t->glWidth = width;
        t->glHeight = height;
        t->repX = t->repY = 1;
        t->npot = false;
        t->baseFormat = nativeBaseFormat(fmt);
        t->internalFormat = (GLint)internalformat;
        if (face >= 0) t->facesDefined |= (uint8_t)(1u << face);
        if (face < 0 || t->facesDefined == 0x3F) t->definedLevels |= 1;
    } else {
        if (!(t->definedLevels & 1) || t->fmt != fmt) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        if (width != (t->glWidth >> level) || height != (t->glHeight >> level)) { GL3DS_ERR(GL_INVALID_VALUE); return; }
        if (t->levels < level) {
            if (!allocStorage(t, t->tex.width, t->tex.height, fmt, fullChain(t->tex.width, t->tex.height), false, true)) {
                GL3DS_ERR(GL_OUT_OF_MEMORY);
                return;
            }
        } else if (!texturePrepareWrite(t)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
        t->definedLevels |= 1u << level;
    }
    uint8_t* dst = (uint8_t*)levelPtr(t, face, level);
    if (internalformat == GL_ETC1_RGB8_OES) etc1ToPica((const uint8_t*)data, width, height, dst);
    else memcpy(dst, data, (size_t)imageSize);
    if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
}

void glGenerateMipmap(GLenum target) {
    TextureObj* t = currentTexture(target);
    if (!t || cubeFace(target) >= 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!textureComplete(t)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    if (t->vram) {
        textureMipmapVram(t);
        return;
    }
    generateMipmaps(t);
}

static void texParam(GLenum target, GLenum pname, const GLfloat* fv, GLint iv) {
    flushPending();
    TextureObj* t = currentTexture(target);
    if (!t || cubeFace(target) >= 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    GLenum e = (GLenum)iv;
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER:
            if (!isValidMinFilter(e)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            t->minFilter = e;
            break;
        case GL_TEXTURE_MAG_FILTER:
            if (e != GL_NEAREST && e != GL_LINEAR) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            t->magFilter = e;
            break;
        case GL_TEXTURE_WRAP_S:
            if (mapWrap(e) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            t->wrapS = e;
            break;
        case GL_TEXTURE_WRAP_T:
            if (mapWrap(e) < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            t->wrapT = e;
            break;
        case GL_TEXTURE_WRAP_R: return;  // cube maps: the PICA has no third wrap mode
        case GL_TEXTURE_BORDER_COLOR:
            if (!fv) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            memcpy(t->border, fv, 16);
            break;
        case GL_TEXTURE_LOD_BIAS: t->lodBias = fv ? fv[0] : (float)iv; break;
        case GL_TEXTURE_MAX_LEVEL: t->maxLevelParam = iv < 0 ? 0 : iv; break;
        case GL_TEXTURE_BASE_LEVEL: if (iv != 0) GL3DS_ERR(GL_INVALID_VALUE); return;
        case GL_TEXTURE_MIN_LOD: t->minLod = fv ? fv[0] : (float)iv; break;
        case GL_TEXTURE_MAX_LOD: t->maxLod = fv ? fv[0] : (float)iv; break;
        case GL_GENERATE_MIPMAP: t->generateMipmap = iv != 0; return;
        case GL_TEXTURE_COMPARE_MODE: t->compareMode = e; break;
        case GL_TEXTURE_COMPARE_FUNC: t->compareFunc = e; break;
        case GL_TEXTURE_SHADOW_PERSPECTIVE_3DS: t->shadowPerspective = iv != 0; break;
        case GL_TEXTURE_SHADOW_BIAS_3DS: t->shadowBias = fv ? fv[0] : (float)iv; break;
        case GL_DEPTH_TEXTURE_MODE: return;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
}

void glTexParameteri(GLenum target, GLenum pname, GLint param) {
    if (pname == GL_TEXTURE_BORDER_COLOR) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texParam(target, pname, nullptr, param);
}

void glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    if (pname == GL_TEXTURE_LOD_BIAS || pname == GL_TEXTURE_MIN_LOD || pname == GL_TEXTURE_MAX_LOD || pname == GL_TEXTURE_SHADOW_BIAS_3DS) texParam(target, pname, &param, (GLint)param);
    else glTexParameteri(target, pname, (GLint)param);
}

void glTexParameteriv(GLenum target, GLenum pname, const GLint* params) {
    if (pname == GL_TEXTURE_BORDER_COLOR) {
        float f[4];
        for (int i = 0; i < 4; i++) f[i] = params[i] / 2147483647.0f;
        texParam(target, pname, f, 0);
    } else {
        glTexParameteri(target, pname, params[0]);
    }
}

void glTexParameterfv(GLenum target, GLenum pname, const GLfloat* params) {
    if (pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_LOD_BIAS || pname == GL_TEXTURE_MIN_LOD || pname == GL_TEXTURE_MAX_LOD || pname == GL_TEXTURE_SHADOW_BIAS_3DS)
        texParam(target, pname, params, (GLint)params[0]);
    else glTexParameteri(target, pname, (GLint)params[0]);
}

void glGetTexParameteriv(GLenum target, GLenum pname, GLint* params) {
    TextureObj* t = currentTexture(target);
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER: *params = (GLint)t->minFilter; break;
        case GL_TEXTURE_MAG_FILTER: *params = (GLint)t->magFilter; break;
        case GL_TEXTURE_WRAP_S: *params = (GLint)t->wrapS; break;
        case GL_TEXTURE_WRAP_T: *params = (GLint)t->wrapT; break;
        case GL_TEXTURE_MAX_LEVEL: *params = t->maxLevelParam; break;
        case GL_GENERATE_MIPMAP: *params = t->generateMipmap; break;
        case GL_TEXTURE_WIDTH: *params = t->glWidth; break;
        case GL_TEXTURE_HEIGHT: *params = t->glHeight; break;
        case GL_TEXTURE_INTERNAL_FORMAT: *params = t->internalFormat; break;
        case GL_TEXTURE_COMPARE_MODE: *params = (GLint)t->compareMode; break;
        case GL_TEXTURE_COMPARE_FUNC: *params = (GLint)t->compareFunc; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

// ---------------------------------------------------------------------- texture coordinate generation

static int texGenCoord(GLenum coord) {
    switch (coord) { case GL_S: return 0; case GL_T: return 1; case GL_R: return 2; case GL_Q: return 3; }
    return -1;
}

void glTexGenfv(GLenum coord, GLenum pname, const GLfloat* params) {
    flushPending();
    Context::TexGen& tg = G.texGen[G.activeTexture];
    if (coord == GL_TEXTURE_GEN_STR_OES) {
        for (GLenum c = GL_S; c <= GL_R; c++) glTexGenfv(c, pname, params);
        return;
    }
    int c = texGenCoord(coord);
    if (c < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    switch (pname) {
        case GL_TEXTURE_GEN_MODE: {
            GLenum m = (GLenum)params[0];
            if (m != GL_OBJECT_LINEAR && m != GL_EYE_LINEAR && m != GL_SPHERE_MAP && m != GL_REFLECTION_MAP && m != GL_NORMAL_MAP) {
                GL3DS_ERR(GL_INVALID_ENUM);
                return;
            }
            if (m == GL_SPHERE_MAP && c > 1) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            tg.mode[c] = m;
            break;
        }
        case GL_OBJECT_PLANE: memcpy(tg.objPlane[c], params, 16); break;
        case GL_EYE_PLANE: {
            // GL stores eye planes multiplied by the inverse of the modelview at this call
            Mat4 inv;
            const Mat4& mv = G.mvStack[G.mvDepth];
            if (!mat4Invert(mv, inv)) inv = Mat4::identity();
            for (int k = 0; k < 4; k++) {
                float s = 0;
                for (int j = 0; j < 4; j++) s += params[j] * inv.at(j, k);
                tg.eyePlane[c][k] = s;
            }
            break;
        }
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    G.dirty |= D_MATRICES | D_PROGRAM;
}

void glTexGeni(GLenum coord, GLenum pname, GLint param) {
    if (pname != GL_TEXTURE_GEN_MODE) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    float f = (float)param;
    glTexGenfv(coord, pname, &f);
}
void glTexGenf(GLenum coord, GLenum pname, GLfloat param) { glTexGeni(coord, pname, (GLint)param); }
void glTexGeniv(GLenum coord, GLenum pname, const GLint* params) {
    if (pname == GL_TEXTURE_GEN_MODE) { glTexGeni(coord, pname, params[0]); return; }
    float f[4] = {(float)params[0], (float)params[1], (float)params[2], (float)params[3]};
    glTexGenfv(coord, pname, f);
}
void glTexGeniOES(GLenum coord, GLenum pname, GLint param) { glTexGeni(coord, pname, param); }
void glTexGenfvOES(GLenum coord, GLenum pname, const GLfloat* params) { glTexGenfv(coord, pname, params); }

}  // extern "C"

namespace gl3ds {
bool texGenActive() {
    for (int u = 0; u < 3; u++)
        for (int c = 0; c < 4; c++)
            if (G.texGen[u].enabled[c]) return true;
    return false;
}
}  // namespace gl3ds
