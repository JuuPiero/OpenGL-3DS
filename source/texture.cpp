// Texture objects: storage in linear memory (VRAM for render targets), PICA tiled layout,
// mipmaps, ETC1, parameters.
#include "gl_internal.h"
#include "core/texconv.h"
#include <cstdlib>

namespace gl3ds {

static bool isPow2(int v) { return v > 0 && (v & (v - 1)) == 0; }
static bool minFilterMipmapped(GLenum f) { return f != GL_NEAREST && f != GL_LINEAR; }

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
        if (G.bound2D[u] == t) return true;
    return false;
}

static void releaseStorage(TextureObj* t) {
    if (!t->tex.data) return;
    if (objectInUse(t->useStamp) || t->vram) deferFree(t->tex.data, t->vram);
    else linearFree(t->tex.data);
    t->tex.data = nullptr;
}

// (Re)allocates the storage; keeps `keepLevels` levels of the old data when the size and format
// match (used when a mip chain is added).
static bool allocStorage(TextureObj* t, int w, int h, pica::TexFmt fmt, int levels, bool vram, bool keepData) {
    C3D_Tex nt;
    C3D_TexInitParams p;
    p.width = (u16)w;
    p.height = (u16)h;
    p.maxLevel = (u8)levels;
    p.format = (GPU_TEXCOLOR)fmt;
    p.type = GPU_TEX_2D;
    p.onVram = vram;
    if (!C3D_TexInitWithParams(&nt, nullptr, p)) {
        if (G.freeCount && !vram) {
            gpuFlushAndWait();
            if (!C3D_TexInitWithParams(&nt, nullptr, p)) return false;
        } else {
            return false;
        }
    }
    if (keepData && t->tex.data && !t->vram && !vram && t->tex.width == w && t->tex.height == h && t->fmt == fmt) {
        uint32_t keep = C3D_TexCalcTotalSize(t->tex.size, t->levels < levels ? t->levels : levels);
        memcpy(nt.data, t->tex.data, keep);
    }
    releaseStorage(t);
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

TextureObj* currentTexture(GLenum target) {
    if (target != GL_TEXTURE_2D) return nullptr;
    return G.bound2D[G.activeTexture];
}

bool textureComplete(const TextureObj* t) { return t && t->tex.data && (t->definedLevels & 1); }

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
    int maxLevel = 0;
    if (mip && t->levels > 0 && chainDefined(t)) maxLevel = t->levels < t->maxLevelParam ? t->levels : t->maxLevelParam;
    t->tex.maxLevel = (u8)maxLevel;
    t->tex.minLevel = 0;
    C3D_TexSetLodBias(&t->tex, t->lodBias);
    t->tex.border = packABGR8(t->border);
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
    int w = t->tex.width, h = t->tex.height;
    uint8_t* a = (uint8_t*)malloc((size_t)w * h * 4);
    uint8_t* b = (uint8_t*)malloc((size_t)(w / 2) * (h / 2) * 4);
    if (!a || !b) { free(a); free(b); GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    decodeTiledToRGBA8(t->tex.data, w, h, t->fmt, a);  // GL row order
    for (int l = 1; l <= t->levels; l++) {
        downsampleRGBA8(a, w, h, b);
        w /= 2;
        h /= 2;
        PixelSource src = {b, w, h, GL_RGBA, GL_UNSIGNED_BYTE, w * 4};
        uploadTiled(C3D_Tex2DGetImagePtr(&t->tex, l, nullptr), w, h, t->fmt, 0, 0, src);
        t->definedLevels |= 1u << l;
        uint8_t* tmp = a; a = b; b = tmp;
    }
    free(a);
    free(b);
    if (textureBound(t)) markDirty(D_TEXTURES);
}

bool textureMakeVram(TextureObj* t) {
    if (t->vram) return true;
    // render targets must live in VRAM: the storage moves there (its previous content is not kept)
    return allocStorage(t, t->tex.width, t->tex.height, t->fmt, 0, true, false);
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
    return level >= 0 && level <= 10 && w >= 0 && h >= 0 && w <= (1024 >> level) && h <= (1024 >> level);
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
        for (int u = 0; u < 3; u++)
            if (G.bound2D[u] == t) { G.bound2D[u] = &G.defaultTex[u]; markDirty(D_TEXTURES | D_TEXENV); }
        // detach from framebuffers
        for (uint32_t f = 0; f < G.framebuffers.cap; f++) {
            FramebufferObj* fb = G.framebuffers.items[f];
            if (fb && fb->color == t) {
                fb->color = nullptr;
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
    flushPending();
    if (target != GL_TEXTURE_2D) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    TextureObj* t = name ? texForName(name, true) : &G.defaultTex[G.activeTexture];
    if (!t) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    if (t->target && t->target != target) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    t->target = target;
    if (G.bound2D[G.activeTexture] == t) return;
    G.bound2D[G.activeTexture] = t;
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
    TextureObj* t = currentTexture(target);
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (border != 0 || !validLevelSize(level, width, height)) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    TexFormatInfo fi;
    if (!chooseTexFormat(internalformat, format, type, &fi)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    // The PICA samples power-of-two textures only (8..1024): other sizes are rejected.
    if ((width && !isPow2(width)) || (height && !isPow2(height))) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    if (level == 0) {
        if (width == 0 || height == 0) {
            releaseStorage(t);
            t->definedLevels = 0;
            if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
            return;
        }
        int sw = width < 8 ? 8 : width, sh = height < 8 ? 8 : height;
        bool wantMips = (minFilterMipmapped(t->minFilter) || t->generateMipmap) && !t->vram;
        int levels = wantMips ? fullChain(sw, sh) : 0;
        bool sameStorage = t->tex.data && t->tex.width == sw && t->tex.height == sh && t->fmt == fi.fmt;
        if (!sameStorage) {
            if (!allocStorage(t, sw, sh, fi.fmt, levels, t->vram, false)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
            t->definedLevels = 0;
        } else if (!t->vram && !texturePrepareWrite(t)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
        t->glWidth = width;
        t->glHeight = height;
        t->repX = sw / width;
        t->repY = sh / height;
        t->baseFormat = fi.baseFormat;
        t->internalFormat = internalformat;
        t->definedLevels |= 1;
        if (pixels) {
            if (t->vram) {
                // render-target storage: upload through a linear staging copy
                uint32_t bytes = t->tex.size;
                void* staging = linearAllocTracked(bytes);
                if (!staging) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
                PixelSource src = {(const uint8_t*)pixels, width, height, format, type,
                                   unpackRowBytes(width, format, type, G.unpackAlignment)};
                uploadTiled(staging, sw, sh, fi.fmt, 0, 0, src, t->repX, t->repY);
                GSPGPU_FlushDataCache(staging, bytes);
                ensureFrame();
                C3D_FrameSplit(0);
                GX_TextureCopy((u32*)staging, 0, (u32*)t->tex.data, 0, bytes, 8);
                G.queueEntries += 2;
                deferFree(staging, false);
            } else {
                PixelSource src = {(const uint8_t*)pixels, width, height, format, type,
                                   unpackRowBytes(width, format, type, G.unpackAlignment)};
                uploadTiled(t->tex.data, sw, sh, fi.fmt, 0, 0, src, t->repX, t->repY);
            }
        }
        if (t->generateMipmap && !t->vram) generateMipmaps(t);
        if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
        return;
    }
    // mip level > 0
    if (!(t->definedLevels & 1) || !t->tex.data) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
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
        PixelSource src = {(const uint8_t*)pixels, width, height, format, type,
                           unpackRowBytes(width, format, type, G.unpackAlignment)};
        uploadTiled(C3D_Tex2DGetImagePtr(&t->tex, level, nullptr), lw, lh, t->fmt, 0, 0, src);
    }
    if (textureBound(t)) markDirty(D_TEXTURES);
}

void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height,
                     GLenum format, GLenum type, const GLvoid* pixels) {
    TextureObj* t = currentTexture(target);
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!t->tex.data || !(t->definedLevels & (1u << level))) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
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
    if (t->vram) { GL3DS_ERR(GL_INVALID_OPERATION); return; }  // render-target storage is not CPU-writable
    int sl = t->tex.width >> level;
    if (level > 0 && (sl < 8 || level > t->levels)) return;     // level not stored
    flushImmediate();
    if (!texturePrepareWrite(t)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    PixelSource src = {(const uint8_t*)pixels, width, height, format, type,
                       unpackRowBytes(width, format, type, G.unpackAlignment)};
    int rx = level == 0 ? t->repX : 1, ry = level == 0 ? t->repY : 1;
    uploadTiled(C3D_Tex2DGetImagePtr(&t->tex, level, nullptr), sl, t->tex.height >> level, t->fmt, xoffset * rx, yoffset * ry,
                src, rx, ry);
    if (level == 0 && t->generateMipmap) generateMipmaps(t);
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
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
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
    if (border != 0 || !validLevelSize(level, width, height) || !isPow2(width) || !isPow2(height) || width < 8 ||
        height < 8 || imageSize != width * height / 2 * bytesPerTexel2) {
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
        } else if (!texturePrepareWrite(t)) {
            GL3DS_ERR(GL_OUT_OF_MEMORY);
            return;
        }
        t->glWidth = width;
        t->glHeight = height;
        t->repX = t->repY = 1;
        t->baseFormat = nativeBaseFormat(fmt);
        t->internalFormat = (GLint)internalformat;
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
    }
    t->definedLevels |= 1u << level;
    uint8_t* dst = (uint8_t*)C3D_Tex2DGetImagePtr(&t->tex, level, nullptr);
    if (internalformat == GL_ETC1_RGB8_OES) etc1ToPica((const uint8_t*)data, width, height, dst);
    else memcpy(dst, data, (size_t)imageSize);
    if (textureBound(t)) markDirty(D_TEXTURES | D_TEXENV);
}

void glGenerateMipmap(GLenum target) {
    TextureObj* t = currentTexture(target);
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!textureComplete(t)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushImmediate();
    generateMipmaps(t);
}

static void texParam(GLenum target, GLenum pname, const GLfloat* fv, GLint iv) {
    flushPending();
    TextureObj* t = currentTexture(target);
    if (!t) { GL3DS_ERR(GL_INVALID_ENUM); return; }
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
        case GL_TEXTURE_BORDER_COLOR:
            if (!fv) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            memcpy(t->border, fv, 16);
            break;
        case GL_TEXTURE_LOD_BIAS: t->lodBias = fv ? fv[0] : (float)iv; break;
        case GL_TEXTURE_MAX_LEVEL: t->maxLevelParam = iv < 0 ? 0 : iv; break;
        case GL_TEXTURE_BASE_LEVEL: if (iv != 0) GL3DS_ERR(GL_INVALID_VALUE); return;
        case GL_TEXTURE_MIN_LOD: case GL_TEXTURE_MAX_LOD: return;  // accepted, not supported
        case GL_GENERATE_MIPMAP: t->generateMipmap = iv != 0; return;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    if (textureBound(t)) markDirty(D_TEXTURES);
}

void glTexParameteri(GLenum target, GLenum pname, GLint param) {
    if (pname == GL_TEXTURE_BORDER_COLOR) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    texParam(target, pname, nullptr, param);
}

void glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    if (pname == GL_TEXTURE_LOD_BIAS) texParam(target, pname, &param, (GLint)param);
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
    if (pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_LOD_BIAS) texParam(target, pname, params, (GLint)params[0]);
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
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

}  // extern "C"
