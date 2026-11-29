// Texture data conversion: client pixels (GL format/type) -> PICA formats in the PICA's tiled
// layout. Pure code, host-testable.
//
// PICA textures are stored in 8x8 tiles, tiles in row order, texels inside a tile in Morton (Z)
// order with x in the low bit. The PICA samples v = 0 from the LAST stored row (verified in
// Citra), while GL's first image row is t = 0: GL images are therefore stored upside down
// (GL row y -> stored row height - 1 - y), which also matches what the GPU renders into an FBO
// (window y = 0 is sampled at t = 0). RGBA8 texels are stored as bytes A, B, G, R; RGB8 as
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

// Writes `src` (GL row order) into the tiled destination at GL texel (x0, y0). Each source texel
// covers repX x repY destination texels (used to pad textures smaller than 8x8 by replication).
void uploadTiled(void* dst, int dstWidth, int dstHeight, pica::TexFmt fmt, int x0, int y0, const PixelSource& src,
                 int repX = 1, int repY = 1);

// Decodes a tiled level into linear RGBA8 in GL row order (row 0 = t = 0). Not for ETC formats.
void decodeTiledToRGBA8(const void* src, int width, int height, pica::TexFmt fmt, uint8_t* out);
// Client pixels -> linear RGBA8 (GL row order), any supported format / type.
void clientToRGBA8(const PixelSource& src, uint8_t* out);
// Bilinear resize of a linear RGBA8 image (non-power-of-two textures are stored resampled).
void resampleRGBA8(const uint8_t* src, int w, int h, uint8_t* dst, int dw, int dh);
// Box filter: w x h RGBA8 -> (w/2) x (h/2).
void downsampleRGBA8(const uint8_t* src, int width, int height, uint8_t* dst);

// One texel <-> RGBA8 (exposed for tests).
void encodeTexel(pica::TexFmt fmt, const uint8_t rgba[4], uint8_t* out /* bytes for >= 8bpp */);
void decodeTexel(pica::TexFmt fmt, const uint8_t* in, uint8_t rgba[4]);

// Standard ETC1 data (8-byte big-endian blocks in raster order, GL row order) -> PICA ETC1
// layout (block rows and the pixels inside each block flipped vertically).
void etc1ToPica(const uint8_t* src, int width, int height, uint8_t* dst);
// Vertical flip of one ETC1 block (big-endian 64-bit value as in files).
uint64_t etc1FlipBlock(uint64_t block);

}  // namespace gl3ds
