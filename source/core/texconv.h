// Texture data conversion: client pixels (GL format/type) -> PICA formats in the PICA's tiled
// layout. Pure code, host-testable.
//
// PICA textures are stored in 8x8 tiles, tiles in row order starting at the first image row
// (t = 0, which is also GL's first row: no flip is needed for GL data), texels inside a tile in
// Morton (Z) order with x in the low bit. RGBA8 texels are stored as bytes A, B, G, R; RGB8 as
// B, G, R; 16-bit formats as little-endian words with R in the high bits; LA8 as A, L; 4-bit
// formats put the even texel in the low nibble.
#pragma once
#include <cstdint>
#include <GL/gl.h>
#include "pica.h"

namespace gl3ds {

inline uint32_t mortonIndex(uint32_t x, uint32_t y) {
    // x0 y0 x1 y1 x2 y2
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

// Texel index of (x, y) in a tiled image `width` texels wide.
inline uint32_t tiledIndex(uint32_t x, uint32_t y, uint32_t width) {
    return (((y >> 3) * (width >> 3) + (x >> 3)) << 6) | mortonIndex(x & 7, y & 7);
}

struct PixelSource {
    const uint8_t* data;
    int width, height;  // client image size
    GLenum format, type;
    int rowBytes;       // row pitch after GL_UNPACK_ALIGNMENT
};

int unpackRowBytes(int width, GLenum format, GLenum type, int alignment);

// Writes `src` into the tiled destination at (x0, y0) (destination texels). Each source texel
// covers repX x repY destination texels (used to pad textures smaller than 8x8 by replication).
void uploadTiled(void* dst, int dstWidth, pica::TexFmt fmt, int x0, int y0, const PixelSource& src,
                 int repX = 1, int repY = 1);

// Decodes a tiled level into linear RGBA8 (rows from t = 0). Not for ETC formats.
void decodeTiledToRGBA8(const void* src, int width, int height, pica::TexFmt fmt, uint8_t* out);
// Box filter: w x h RGBA8 -> (w/2) x (h/2).
void downsampleRGBA8(const uint8_t* src, int width, int height, uint8_t* dst);

// One texel <-> RGBA8 (exposed for tests).
void encodeTexel(pica::TexFmt fmt, const uint8_t rgba[4], uint8_t* out /* bytes for >= 8bpp */);
void decodeTexel(pica::TexFmt fmt, const uint8_t* in, uint8_t rgba[4]);

// Standard ETC1 data (8-byte big-endian blocks in raster order) -> PICA ETC1 layout.
void etc1ToPica(const uint8_t* src, int width, int height, uint8_t* dst);

}  // namespace gl3ds
