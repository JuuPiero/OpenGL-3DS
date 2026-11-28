// Texture format conversion, Morton tiling, mip downsampling, ETC1 layout, format choice.
#include "test.h"
#include "core/texconv.h"
#include "core/glmap.h"
#include <cstring>
#include <vector>

using namespace gl3ds;
using namespace gl3ds::pica;

TEST(morton_order_in_tiles) {
    CHECK_EQ(mortonIndex(0, 0), 0);
    CHECK_EQ(mortonIndex(1, 0), 1);
    CHECK_EQ(mortonIndex(0, 1), 2);
    CHECK_EQ(mortonIndex(1, 1), 3);
    CHECK_EQ(mortonIndex(2, 0), 4);
    CHECK_EQ(mortonIndex(7, 7), 63);
    // tiles in rows: (8, 0) starts the second tile, (0, 8) the second tile row
    CHECK_EQ(tiledIndex(8, 0, 16), 64);
    CHECK_EQ(tiledIndex(0, 8, 16), 128);
    CHECK_EQ(tiledIndex(9, 9, 16), 192 + 3);
}

TEST(rgba8_tiles_abgr_gl_rows_stored_upside_down) {
    // 8x8 image, pixel (x, y) = [x, y, 0, 255], row 0 = t 0 (GL order): stored at row 7
    std::vector<uint8_t> img(8 * 8 * 4), out(8 * 8 * 4);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            uint8_t* p = &img[(y * 8 + x) * 4];
            p[0] = (uint8_t)x; p[1] = (uint8_t)y; p[2] = 0; p[3] = 255;
        }
    PixelSource src = {img.data(), 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, 32};
    uploadTiled(out.data(), 8, 8, TF_RGBA8, 0, 0, src);
    // stored index 1 = stored (1, 0) = GL (1, 7); index 2 = stored (0, 1) = GL (0, 6); bytes A B G R
    const uint8_t t1[4] = {255, 0, 7, 1};
    const uint8_t t2[4] = {255, 0, 6, 0};
    CHECK(memcmp(&out[4], t1, 4) == 0);
    CHECK(memcmp(&out[8], t2, 4) == 0);
    std::vector<uint8_t> back(8 * 8 * 4);
    decodeTiledToRGBA8(out.data(), 8, 8, TF_RGBA8, back.data());
    CHECK(back == img);
}

TEST(sixteen_bit_and_luminance_formats) {
    const uint8_t red[4] = {255, 0, 0, 255};
    uint8_t o[4];
    encodeTexel(TF_RGB565, red, o);
    CHECK_EQ(o[0] | (o[1] << 8), 0xF800);
    encodeTexel(TF_RGBA4, red, o);
    CHECK_EQ(o[0] | (o[1] << 8), 0xF00F);
    encodeTexel(TF_RGBA5551, red, o);
    CHECK_EQ(o[0] | (o[1] << 8), 0xF801);
    const uint8_t la[4] = {200, 200, 200, 100};
    encodeTexel(TF_LA8, la, o);  // bytes A, L
    CHECK_EQ(o[0], 100); CHECK_EQ(o[1], 200);
    encodeTexel(TF_LA4, la, o);
    CHECK_EQ(o[0], (12 << 4) | 6);
    uint8_t c[4];
    const uint8_t p565[2] = {0x00, 0xF8};
    decodeTexel(TF_RGB565, p565, c);
    CHECK_EQ(c[0], 255); CHECK_EQ(c[1], 0); CHECK_EQ(c[3], 255);
}

TEST(direct_copy_paths_match_generic) {
    // GL_UNSIGNED_SHORT_5_6_5 data is stored as is
    uint16_t px[64];
    for (int i = 0; i < 64; i++) px[i] = (uint16_t)(i * 1021);
    uint16_t out[64];
    PixelSource src = {(const uint8_t*)px, 8, 8, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, 16};
    uploadTiled(out, 8, 8, TF_RGB565, 0, 0, src);
    CHECK_EQ(out[tiledIndex(3, 7 - 5, 8)], px[5 * 8 + 3]);
    // RGB / UNSIGNED_BYTE -> BGR bytes
    uint8_t rgb[8 * 8 * 3];
    for (int i = 0; i < 64 * 3; i++) rgb[i] = (uint8_t)i;
    uint8_t o3[64 * 3];
    PixelSource s3 = {rgb, 8, 8, GL_RGB, GL_UNSIGNED_BYTE, 24};
    uploadTiled(o3, 8, 8, TF_RGB8, 0, 0, s3);
    uint32_t idx = tiledIndex(2, 7 - 1, 8);
    const uint8_t* srcp = &rgb[(1 * 8 + 2) * 3];
    CHECK_EQ(o3[idx * 3 + 0], srcp[2]);
    CHECK_EQ(o3[idx * 3 + 2], srcp[0]);
}

TEST(four_bit_formats_even_texel_low_nibble) {
    uint8_t lum[64];
    for (int i = 0; i < 64; i++) lum[i] = (uint8_t)(i * 4);
    uint8_t out[32];
    memset(out, 0, sizeof(out));
    PixelSource src = {lum, 8, 8, GL_LUMINANCE, GL_UNSIGNED_BYTE, 8};
    uploadTiled(out, 8, 8, TF_L4, 0, 0, src);
    // stored texel 0 = GL (0, 7) -> low nibble of byte 0, stored texel 1 = GL (1, 7) -> high nibble
    CHECK_EQ(out[0] & 15, (lum[56] * 15 + 127) / 255);
    CHECK_EQ(out[0] >> 4, (lum[57] * 15 + 127) / 255);
    std::vector<uint8_t> back(64 * 4);
    decodeTiledToRGBA8(out, 8, 8, TF_L4, back.data());
    CHECK_NEAR(back[(7 * 8 + 7) * 4], 252, 17);
}

TEST(small_images_replicated_to_8x8) {
    const uint8_t white[4] = {255, 255, 255, 255};
    std::vector<uint8_t> out(8 * 8 * 4, 0);
    PixelSource src = {white, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, 4};
    uploadTiled(out.data(), 8, 8, TF_RGBA8, 0, 0, src, 8, 8);
    for (uint8_t b : out) CHECK_EQ(b, 255);
    // 4x2 image -> 8x8: each texel covers 2x4
    uint8_t img[4 * 2];
    for (int i = 0; i < 8; i++) img[i] = (uint8_t)(i * 30);
    uint8_t l8[64];
    PixelSource s2 = {img, 4, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, 4};
    uploadTiled(l8, 8, 8, TF_L8, 0, 0, s2, 2, 4);
    // GL texel (7, 7) comes from source (3, 1) and is stored at row 0; (2, 3) from (1, 0), row 4
    CHECK_EQ(l8[tiledIndex(7, 0, 8)], img[1 * 4 + 3]);
    CHECK_EQ(l8[tiledIndex(2, 4, 8)], img[0 * 4 + 1]);
}

TEST(unpack_alignment_rows) {
    CHECK_EQ(unpackRowBytes(3, GL_RGB, GL_UNSIGNED_BYTE, 4), 12);
    CHECK_EQ(unpackRowBytes(3, GL_RGB, GL_UNSIGNED_BYTE, 1), 9);
    CHECK_EQ(unpackRowBytes(5, GL_LUMINANCE, GL_UNSIGNED_BYTE, 8), 8);
}

TEST(mip_downsample_box) {
    uint8_t src[4 * 2 * 4];
    for (int i = 0; i < 32; i++) src[i] = (uint8_t)((i % 8 < 4) ? 0 : 200);
    uint8_t dst[2 * 1 * 4];
    downsampleRGBA8(src, 4, 2, dst);
    CHECK_EQ(dst[0], 100);
}

TEST(etc1_blocks_to_pica_layout) {
    // 16x8 image = 4x2 blocks; block b: high word bytes (b, 0x10 + b, 0x20 + b, 0) (flip and
    // diff bits 0) and no pixel bits, so the per-block vertical flip leaves it unchanged
    uint8_t src[8 * 8];
    memset(src, 0, sizeof(src));
    for (int b = 0; b < 8; b++) {
        src[b * 8 + 0] = (uint8_t)b;
        src[b * 8 + 1] = (uint8_t)(0x10 + b);
        src[b * 8 + 2] = (uint8_t)(0x20 + b);
    }
    uint8_t dst[64];
    etc1ToPica(src, 16, 8, dst);
    // first tile, Z order: stored block rows are GL rows flipped -> raster blocks 4, 5, 0, 1;
    // each block little-endian (its first byte last)
    CHECK_EQ(dst[7], 4); CHECK_EQ(dst[6], 0x14); CHECK_EQ(dst[5], 0x24); CHECK_EQ(dst[0], 0);
    CHECK_EQ(dst[8 + 7], 5);
    CHECK_EQ(dst[16 + 7], 0);
    CHECK_EQ(dst[24 + 7], 1);
    CHECK_EQ(dst[32 + 7], 6);  // second tile starts with raster block 6 (bx 2, GL row 1)
}

TEST(etc1_block_vertical_flip) {
    // pixel (x, y) index bits at x * 4 + y: (0, 0) -> (0, 3), (2, 1) -> (2, 2)
    uint64_t px = (1ull << (16 + 0)) | (1ull << (2 * 4 + 1));
    uint64_t f = etc1FlipBlock(px);
    CHECK_EQ((f >> 16) & 0xFFFF, 1u << 3);
    CHECK_EQ(f & 0xFFFF, 1u << (2 * 4 + 2));
    CHECK(etc1FlipBlock(f) == px);
    // flip bit 0 (side-by-side sub-blocks): colors and tables unchanged
    uint64_t side = 0xA5C3E1F0ull << 32 | (0x24ull << 32);
    side &= ~(1ull << 32);
    CHECK_EQ(etc1FlipBlock(side) >> 32, side >> 32);
    // individual mode, flip bit 1: R1/R2, G1/G2, B1/B2 and the tables swap
    uint32_t hi = (0xAu << 28) | (0x5u << 24) | (0x3u << 20) | (0xCu << 16) | (0x1u << 12) | (0xEu << 8) | (1u << 5) | (6u << 2) | 1u;
    uint32_t r = (uint32_t)(etc1FlipBlock((uint64_t)hi << 32) >> 32);
    CHECK_EQ(r, (0x5u << 28) | (0xAu << 24) | (0xCu << 20) | (0x3u << 16) | (0xEu << 12) | (0x1u << 8) | (6u << 5) | (1u << 2) | 1u);
    // differential mode: base 10, delta +1 -> base 11, delta -1 (0b111)
    hi = (10u << 27) | (1u << 24) | (20u << 19) | (0u << 16) | (5u << 11) | (3u << 8) | (2u << 5) | (4u << 2) | 3u;
    r = (uint32_t)(etc1FlipBlock((uint64_t)hi << 32) >> 32);
    CHECK_EQ(r >> 27, 11u); CHECK_EQ((r >> 24) & 7, 7u);
    CHECK_EQ((r >> 19) & 31, 20u); CHECK_EQ((r >> 16) & 7, 0u);
    CHECK_EQ((r >> 11) & 31, 8u); CHECK_EQ((r >> 8) & 7, 5u);  // 5 + 3 = 8, delta -3
    CHECK_EQ(r & 3, 3u);
    // delta -4 cannot be negated: falls back to individual mode (diff bit cleared)
    hi = (10u << 27) | (4u << 24) | 3u;
    r = (uint32_t)(etc1FlipBlock((uint64_t)hi << 32) >> 32);
    CHECK_EQ(r & 2, 0u);
    CHECK_EQ(r & 1, 1u);
}

TEST(texture_format_choice) {
    TexFormatInfo fi;
    CHECK(chooseTexFormat(GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, &fi) && fi.fmt == TF_RGBA8 && fi.baseFormat == GL_RGBA);
    CHECK(chooseTexFormat(GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, &fi) && fi.fmt == TF_RGB565);
    CHECK(chooseTexFormat(GL_RGBA, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, &fi) && fi.fmt == TF_RGBA4);
    CHECK(chooseTexFormat(GL_RGBA, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, &fi) && fi.fmt == TF_RGBA5551);
    CHECK(chooseTexFormat(GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, &fi) && fi.fmt == TF_LA8);
    CHECK(chooseTexFormat(GL_ALPHA, GL_ALPHA, GL_UNSIGNED_BYTE, &fi) && fi.fmt == TF_A8 && fi.baseFormat == GL_ALPHA);
    CHECK(chooseTexFormat(GL_RGBA4, GL_RGBA, GL_UNSIGNED_BYTE, &fi) && fi.fmt == TF_RGBA4);  // converted
    CHECK(chooseTexFormat(GL_LUMINANCE4, GL_LUMINANCE, GL_UNSIGNED_BYTE, &fi) && fi.fmt == TF_L4);
    CHECK(!chooseTexFormat(GL_RGB, GL_RGBA, GL_UNSIGNED_SHORT_5_6_5, &fi));  // 565 needs GL_RGB
    CHECK(!chooseTexFormat(GL_RGBA, GL_RGBA, GL_FLOAT, &fi));
    CHECK_EQ(picaTexBpp(TF_ETC1), 4);
    CHECK_EQ(picaTexBpp(TF_RGB8), 24);
}
