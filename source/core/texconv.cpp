#include "texconv.h"
#include "glmap.h"
#include <cstring>

namespace gl3ds {
using namespace pica;

int unpackRowBytes(int width, GLenum format, GLenum type, int alignment) {
    int bytes = width * clientPixelSize(format, type);
    if (alignment < 1) alignment = 1;
    return (bytes + alignment - 1) / alignment * alignment;
}

static inline uint8_t expand5(uint32_t v) { return (uint8_t)((v << 3) | (v >> 2)); }
static inline uint8_t expand6(uint32_t v) { return (uint8_t)((v << 2) | (v >> 4)); }
static inline uint8_t expand4(uint32_t v) { return (uint8_t)((v << 4) | v); }
static inline uint32_t to5(uint8_t v) { return (v * 31u + 127u) / 255u; }
static inline uint32_t to6(uint8_t v) { return (v * 63u + 127u) / 255u; }
static inline uint32_t to4(uint8_t v) { return (v * 15u + 127u) / 255u; }

// Client texel -> RGBA8
static inline void decodeClient(GLenum format, GLenum type, const uint8_t* p, uint8_t c[4]) {
    if (type == GL_UNSIGNED_BYTE) {
        switch (format) {
            case GL_RGBA: c[0] = p[0]; c[1] = p[1]; c[2] = p[2]; c[3] = p[3]; return;
            case GL_BGRA: c[0] = p[2]; c[1] = p[1]; c[2] = p[0]; c[3] = p[3]; return;
            case GL_RGB: c[0] = p[0]; c[1] = p[1]; c[2] = p[2]; c[3] = 255; return;
            case GL_BGR: c[0] = p[2]; c[1] = p[1]; c[2] = p[0]; c[3] = 255; return;
            case GL_LUMINANCE_ALPHA: c[0] = c[1] = c[2] = p[0]; c[3] = p[1]; return;
            case GL_LUMINANCE: c[0] = c[1] = c[2] = p[0]; c[3] = 255; return;
            case GL_ALPHA: c[0] = c[1] = c[2] = 0; c[3] = p[0]; return;
            default: break;
        }
    } else {
        uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
        switch (type) {
            case GL_UNSIGNED_SHORT_5_6_5:
                c[0] = expand5(v >> 11); c[1] = expand6((v >> 5) & 63); c[2] = expand5(v & 31); c[3] = 255; return;
            case GL_UNSIGNED_SHORT_4_4_4_4:
                c[0] = expand4(v >> 12); c[1] = expand4((v >> 8) & 15); c[2] = expand4((v >> 4) & 15); c[3] = expand4(v & 15); return;
            case GL_UNSIGNED_SHORT_5_5_5_1:
                c[0] = expand5(v >> 11); c[1] = expand5((v >> 6) & 31); c[2] = expand5((v >> 1) & 31); c[3] = (v & 1) ? 255 : 0; return;
            default: break;
        }
    }
    c[0] = c[1] = c[2] = 0; c[3] = 255;
}

void encodeTexel(TexFmt fmt, const uint8_t c[4], uint8_t* o) {
    uint32_t v;
    switch (fmt) {
        case TF_RGBA8: o[0] = c[3]; o[1] = c[2]; o[2] = c[1]; o[3] = c[0]; return;
        case TF_RGB8: o[0] = c[2]; o[1] = c[1]; o[2] = c[0]; return;
        case TF_RGBA5551: v = (to5(c[0]) << 11) | (to5(c[1]) << 6) | (to5(c[2]) << 1) | (c[3] >= 128 ? 1u : 0u); break;
        case TF_RGB565: v = (to5(c[0]) << 11) | (to6(c[1]) << 5) | to5(c[2]); break;
        case TF_RGBA4: v = (to4(c[0]) << 12) | (to4(c[1]) << 8) | (to4(c[2]) << 4) | to4(c[3]); break;
        case TF_LA8: o[0] = c[3]; o[1] = c[0]; return;
        case TF_HILO8: o[0] = c[1]; o[1] = c[0]; return;
        case TF_L8: o[0] = c[0]; return;
        case TF_A8: o[0] = c[3]; return;
        case TF_LA4: o[0] = (uint8_t)((to4(c[0]) << 4) | to4(c[3])); return;
        case TF_L4: o[0] = (uint8_t)to4(c[0]); return;   // nibble, placed by the caller
        case TF_A4: o[0] = (uint8_t)to4(c[3]); return;
        default: return;
    }
    o[0] = (uint8_t)v;
    o[1] = (uint8_t)(v >> 8);
}

void decodeTexel(TexFmt fmt, const uint8_t* p, uint8_t c[4]) {
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
    switch (fmt) {
        case TF_RGBA8: c[0] = p[3]; c[1] = p[2]; c[2] = p[1]; c[3] = p[0]; return;
        case TF_RGB8: c[0] = p[2]; c[1] = p[1]; c[2] = p[0]; c[3] = 255; return;
        case TF_RGBA5551: c[0] = expand5(v >> 11); c[1] = expand5((v >> 6) & 31); c[2] = expand5((v >> 1) & 31); c[3] = (v & 1) ? 255 : 0; return;
        case TF_RGB565: c[0] = expand5(v >> 11); c[1] = expand6((v >> 5) & 63); c[2] = expand5(v & 31); c[3] = 255; return;
        case TF_RGBA4: c[0] = expand4(v >> 12); c[1] = expand4((v >> 8) & 15); c[2] = expand4((v >> 4) & 15); c[3] = expand4(v & 15); return;
        case TF_LA8: c[0] = c[1] = c[2] = p[1]; c[3] = p[0]; return;
        case TF_HILO8: c[0] = p[1]; c[1] = p[0]; c[2] = 0; c[3] = 255; return;
        case TF_L8: c[0] = c[1] = c[2] = p[0]; c[3] = 255; return;
        case TF_A8: c[0] = c[1] = c[2] = 0; c[3] = p[0]; return;
        case TF_LA4: c[0] = c[1] = c[2] = expand4(p[0] >> 4); c[3] = expand4(p[0] & 15); return;
        case TF_L4: c[0] = c[1] = c[2] = expand4(p[0] & 15); c[3] = 255; return;  // nibble given in low bits
        case TF_A4: c[0] = c[1] = c[2] = 0; c[3] = expand4(p[0] & 15); return;
        default: c[0] = c[1] = c[2] = 0; c[3] = 255; return;
    }
}

// Fast paths: direct texel copies when the client data already has the storage layout.
enum class Path { Generic, RGBA8, RGB8, Copy16, LA8, Copy8 };

static Path pickPath(TexFmt fmt, GLenum format, GLenum type) {
    if (type == GL_UNSIGNED_BYTE) {
        if (fmt == TF_RGBA8 && format == GL_RGBA) return Path::RGBA8;
        if (fmt == TF_RGB8 && format == GL_RGB) return Path::RGB8;
        if (fmt == TF_LA8 && format == GL_LUMINANCE_ALPHA) return Path::LA8;
        if ((fmt == TF_L8 && format == GL_LUMINANCE) || (fmt == TF_A8 && format == GL_ALPHA)) return Path::Copy8;
    }
    if ((fmt == TF_RGB565 && type == GL_UNSIGNED_SHORT_5_6_5) || (fmt == TF_RGBA4 && type == GL_UNSIGNED_SHORT_4_4_4_4) ||
        (fmt == TF_RGBA5551 && type == GL_UNSIGNED_SHORT_5_5_5_1))
        return Path::Copy16;
    return Path::Generic;
}

void uploadTiled(void* dstv, int dstWidth, TexFmt fmt, int x0, int y0, const PixelSource& src, int repX, int repY) {
    uint8_t* dst = (uint8_t*)dstv;
    const int bpp = picaTexBpp(fmt);
    const int srcPix = clientPixelSize(src.format, src.type);
    const Path path = pickPath(fmt, src.format, src.type);
    const bool nibble = bpp == 4;
    const int bytes = bpp / 8;
    for (int sy = 0; sy < src.height; sy++) {
        const uint8_t* row = src.data + (size_t)sy * src.rowBytes;
        for (int ry = 0; ry < repY; ry++) {
            const uint32_t y = (uint32_t)(y0 + sy * repY + ry);
            const uint32_t tileRow = (y >> 3) * (uint32_t)(dstWidth >> 3);
            const uint32_t my = mortonIndex(0, y & 7);
            for (int sx = 0; sx < src.width; sx++) {
                const uint8_t* p = row + sx * srcPix;
                uint8_t texel[4];
                switch (path) {
                    case Path::RGBA8: texel[0] = p[3]; texel[1] = p[2]; texel[2] = p[1]; texel[3] = p[0]; break;
                    case Path::RGB8: texel[0] = p[2]; texel[1] = p[1]; texel[2] = p[0]; break;
                    case Path::Copy16: texel[0] = p[0]; texel[1] = p[1]; break;
                    case Path::LA8: texel[0] = p[1]; texel[1] = p[0]; break;
                    case Path::Copy8: texel[0] = p[0]; break;
                    default: {
                        uint8_t c[4];
                        decodeClient(src.format, src.type, p, c);
                        encodeTexel(fmt, c, texel);
                        break;
                    }
                }
                for (int rx = 0; rx < repX; rx++) {
                    const uint32_t x = (uint32_t)(x0 + sx * repX + rx);
                    const uint32_t idx = ((tileRow + (x >> 3)) << 6) | my | mortonIndex(x & 7, 0);
                    if (nibble) {
                        uint8_t& b = dst[idx >> 1];
                        if (idx & 1) b = (uint8_t)((b & 0x0F) | (texel[0] << 4));
                        else b = (uint8_t)((b & 0xF0) | (texel[0] & 0x0F));
                    } else {
                        uint8_t* o = dst + (size_t)idx * bytes;
                        for (int k = 0; k < bytes; k++) o[k] = texel[k];
                    }
                }
            }
        }
    }
}

void decodeTiledToRGBA8(const void* srcv, int width, int height, TexFmt fmt, uint8_t* out) {
    const uint8_t* src = (const uint8_t*)srcv;
    const int bpp = picaTexBpp(fmt);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint32_t idx = tiledIndex((uint32_t)x, (uint32_t)y, (uint32_t)width);
            uint8_t* c = out + ((size_t)y * width + x) * 4;
            if (bpp == 4) {
                uint8_t b = src[idx >> 1];
                uint8_t n = (idx & 1) ? (uint8_t)(b >> 4) : (uint8_t)(b & 15);
                decodeTexel(fmt, &n, c);
            } else {
                decodeTexel(fmt, src + (size_t)idx * (bpp / 8), c);
            }
        }
    }
}

void downsampleRGBA8(const uint8_t* src, int width, int height, uint8_t* dst) {
    const int w2 = width / 2, h2 = height / 2;
    for (int y = 0; y < h2; y++) {
        const uint8_t* r0 = src + (size_t)(2 * y) * width * 4;
        const uint8_t* r1 = r0 + (size_t)width * 4;
        for (int x = 0; x < w2; x++) {
            for (int k = 0; k < 4; k++) {
                unsigned s = r0[8 * x + k] + r0[8 * x + 4 + k] + r1[8 * x + k] + r1[8 * x + 4 + k];
                dst[((size_t)y * w2 + x) * 4 + k] = (uint8_t)((s + 2) >> 2);
            }
        }
    }
}

void etc1ToPica(const uint8_t* src, int width, int height, uint8_t* dst) {
    const int bw = width / 4;
    uint8_t* o = dst;
    for (int ty = 0; ty < height / 8; ty++) {
        for (int tx = 0; tx < width / 8; tx++) {
            static const int order[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
            for (int k = 0; k < 4; k++) {
                int bx = tx * 2 + order[k][0], by = ty * 2 + order[k][1];
                const uint8_t* b = src + ((size_t)by * bw + bx) * 8;
                for (int i = 0; i < 8; i++) o[i] = b[7 - i];  // big-endian block -> little-endian
                o += 8;
            }
        }
    }
}

}  // namespace gl3ds
