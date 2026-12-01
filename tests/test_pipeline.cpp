// glTexEnv -> TEV mapping, GL -> PICA enums, LUTs, primitive helpers.
#include "test.h"
#include "core/tev.h"
#include "core/glmap.h"
#include "core/luts.h"
#include "core/prims.h"
#include "core/pica.h"
#include "core/vertex_loader.h"

using namespace gl3ds;
using namespace gl3ds::pica;

TEST(vertex_loader_accounts_for_interleaved_stride) {
    // TwoDS: 8 bytes of position, 8 UV, 4 color in a 20-byte vertex.
    auto position = vertexLoaderConfig(0, 8, 20);
    CHECK_EQ(position.low, 0xE0u);
    CHECK_EQ(position.high, 0x20140000u);
    auto uv = vertexLoaderConfig(3, 8, 20);
    CHECK_EQ(uv.low, 0xE3u);
    CHECK_EQ(uv.high, position.high);
    auto color = vertexLoaderConfig(1, 4, 20);
    CHECK_EQ(color.low, 0xF1u);
    CHECK_EQ(color.high, position.high);
}

TEST(vertex_loader_handles_packed_and_unrepresentable_strides) {
    auto rgb = vertexLoaderConfig(1, 3, 3);
    CHECK_EQ(rgb.low, 1u);
    CHECK_EQ(rgb.high, 0x10030000u);
    CHECK_EQ(vertexLoaderPadding(3, 8), 4);
    CHECK_EQ(vertexLoaderPadding(3, 4), -1);
    CHECK_EQ(vertexLoaderPadding(8, 6), -1);
    CHECK_EQ(vertexLoaderPadding(4, 184), -1);
    auto padded = vertexLoaderConfig(2, 4, 180);
    CHECK_EQ(padded.low, 0xFFFFFFF2u);
    CHECK_EQ(padded.high, 0xC0B4FFFFu);
}

static int src(uint16_t triple, int i) { return (triple >> (4 * i)) & 0xF; }

static TevProgram build1(GLenum mode, GLenum base, bool lighting = false, ColorMaterialMode cm = CM_NONE) {
    static TexEnvState env;
    env = TexEnvState();
    env.mode = mode;
    env.envColor = 0x80402010;
    TevInput in;
    in.lighting = lighting;
    in.colorMaterial = cm;
    in.diffuseAlpha = 200;
    in.unitCount = 1;
    in.units[0] = {0, base, &env};
    TevProgram p;
    buildTev(in, &p);
    return p;
}

TEST(tev_no_texture_no_lighting_is_vertex_color) {
    TevInput in;
    TevProgram p;
    buildTev(in, &p);
    CHECK_EQ(p.count, 1);
    CHECK_EQ(src(p.stages[0].srcRgb, 0), SRC_PRIMARY_COLOR);
    CHECK_EQ(p.stages[0].funcRgb, FN_REPLACE);
    // unused stages pass the previous color through
    CHECK_EQ(src(p.stages[3].srcRgb, 0), SRC_PREVIOUS);
}

TEST(tev_modulate_rgba) {
    TevProgram p = build1(GL_MODULATE, GL_RGBA);
    const TevStage& s = p.stages[0];
    CHECK_EQ(s.funcRgb, FN_MODULATE); CHECK_EQ(s.funcAlpha, FN_MODULATE);
    CHECK_EQ(src(s.srcRgb, 0), SRC_PRIMARY_COLOR); CHECK_EQ(src(s.srcRgb, 1), SRC_TEXTURE0);
    CHECK_EQ(src(s.srcAlpha, 1), SRC_TEXTURE0);
}

TEST(tev_replace_depends_on_base_format) {
    TevProgram rgb = build1(GL_REPLACE, GL_RGB);  // C = Cs, A = Ap
    CHECK_EQ(src(rgb.stages[0].srcRgb, 0), SRC_TEXTURE0);
    CHECK_EQ(src(rgb.stages[0].srcAlpha, 0), SRC_PRIMARY_COLOR);
    TevProgram a = build1(GL_REPLACE, GL_ALPHA);  // C = Cp, A = As
    CHECK_EQ(src(a.stages[0].srcRgb, 0), SRC_PRIMARY_COLOR);
    CHECK_EQ(src(a.stages[0].srcAlpha, 0), SRC_TEXTURE0);
    TevProgram ma = build1(GL_MODULATE, GL_ALPHA);  // C = Cp, A = Ap As
    CHECK_EQ(ma.stages[0].funcRgb, FN_REPLACE);
    CHECK_EQ(ma.stages[0].funcAlpha, FN_MODULATE);
}

TEST(tev_decal_and_blend) {
    TevProgram d = build1(GL_DECAL, GL_RGBA);
    const TevStage& s = d.stages[0];
    CHECK_EQ(s.funcRgb, FN_INTERPOLATE);
    CHECK_EQ(src(s.srcRgb, 0), SRC_TEXTURE0); CHECK_EQ(src(s.srcRgb, 1), SRC_PRIMARY_COLOR); CHECK_EQ(src(s.srcRgb, 2), SRC_TEXTURE0);
    CHECK_EQ((s.opRgb >> 8) & 0xF, OPC_SRC_ALPHA);
    CHECK_EQ(src(s.srcAlpha, 0), SRC_PRIMARY_COLOR);
    TevProgram b = build1(GL_BLEND, GL_LUMINANCE);
    CHECK_EQ(b.stages[0].funcRgb, FN_INTERPOLATE);
    CHECK_EQ(src(b.stages[0].srcRgb, 0), SRC_CONSTANT);
    CHECK_EQ(b.stages[0].color, 0x80402010u);
    CHECK_EQ(b.stages[0].funcAlpha, FN_REPLACE);  // luminance: A = Ap
}

TEST(tev_lighting_stages) {
    TevProgram p = build1(GL_MODULATE, GL_RGB, true, CM_NONE);
    CHECK_EQ(p.count, 2);
    const TevStage& l = p.stages[0];
    CHECK_EQ(l.funcRgb, FN_ADD);
    CHECK_EQ(src(l.srcRgb, 0), SRC_FRAGMENT_PRIMARY); CHECK_EQ(src(l.srcRgb, 1), SRC_FRAGMENT_SECONDARY);
    CHECK_EQ(src(l.srcAlpha, 0), SRC_CONSTANT);
    CHECK_EQ(l.color >> 24, 200u);
    CHECK_EQ(src(p.stages[1].srcRgb, 0), SRC_PREVIOUS);  // texture modulates the lit color
    TevProgram cm = build1(GL_MODULATE, GL_RGB, true, CM_AMBIENT_AND_DIFFUSE);
    CHECK_EQ(cm.stages[0].funcRgb, FN_MULTIPLY_ADD);
    CHECK_EQ(src(cm.stages[0].srcRgb, 1), SRC_PRIMARY_COLOR);
    CHECK_EQ(src(cm.stages[0].srcAlpha, 0), SRC_PRIMARY_COLOR);
    TevInput in;
    in.lighting = true;
    in.colorMaterial = CM_DIFFUSE;
    in.emissionNonZero = true;
    CHECK_EQ(tevLightingStages(in), 2);
}

TEST(tev_lit_primary_reachable_from_later_units) {
    TexEnvState a, b;
    b.mode = GL_COMBINE;
    b.combineRgb = GL_MODULATE;
    b.srcRgb[0] = GL_PRIMARY_COLOR;
    b.srcRgb[1] = GL_TEXTURE;
    TevInput in;
    in.lighting = true;
    in.unitCount = 2;
    in.units[0] = {0, GL_RGBA, &a};
    in.units[1] = {1, GL_RGBA, &b};
    TevProgram p;
    buildTev(in, &p);
    CHECK_EQ(p.count, 3);
    CHECK_EQ(p.bufferWriteRgb, 1);  // lighting stage 0 -> combiner buffer
    CHECK_EQ(src(p.stages[2].srcRgb, 0), SRC_PREVIOUS_BUFFER);
    CHECK_EQ(src(p.stages[2].srcRgb, 1), SRC_TEXTURE1);
}

TEST(tev_combine_mapping) {
    TexEnvState e;
    e.mode = GL_COMBINE;
    e.combineRgb = GL_INTERPOLATE;
    e.combineAlpha = GL_ADD_SIGNED;
    e.srcRgb[0] = GL_TEXTURE; e.srcRgb[1] = GL_CONSTANT; e.srcRgb[2] = GL_PREVIOUS;
    e.opRgb[2] = GL_ONE_MINUS_SRC_ALPHA;
    e.rgbScale = 2.0f;
    e.alphaScale = 4.0f;
    TevInput in;
    in.unitCount = 1;
    in.units[0] = {2, GL_RGBA, &e};
    TevProgram p;
    buildTev(in, &p);
    const TevStage& s = p.stages[0];
    CHECK_EQ(s.funcRgb, FN_INTERPOLATE); CHECK_EQ(s.funcAlpha, FN_ADD_SIGNED);
    CHECK_EQ(src(s.srcRgb, 0), SRC_TEXTURE2); CHECK_EQ(src(s.srcRgb, 1), SRC_CONSTANT);
    CHECK_EQ(src(s.srcRgb, 2), SRC_PRIMARY_COLOR);  // GL_PREVIOUS at the first stage = fragment color
    CHECK_EQ((s.opRgb >> 8) & 0xF, OPC_ONE_MINUS_SRC_ALPHA);
    CHECK_EQ(s.scaleRgb, SCALE_2); CHECK_EQ(s.scaleAlpha, SCALE_4);
    CHECK_EQ(mapTevScale(3.0f), -1);
    CHECK_EQ(mapTevFunc(GL_DOT3_RGB, true), -1);
}

TEST(enum_mapping) {
    CHECK_EQ(mapDepthFunc(GL_LESS), GREATER);
    CHECK_EQ(mapDepthFunc(GL_LEQUAL), GEQUAL);
    CHECK_EQ(mapDepthFunc(GL_GREATER), LESS);
    CHECK_EQ(mapDepthFunc(GL_EQUAL), EQUAL);
    CHECK_EQ(mapDepthFunc(GL_ALWAYS), ALWAYS);
    CHECK_EQ(mapCompareFunc(GL_LESS), LESS);  // alpha / stencil are not reversed
    CHECK_EQ(mapBlendFactor(GL_ONE_MINUS_SRC_ALPHA), BF_ONE_MINUS_SRC_ALPHA);
    CHECK_EQ(mapBlendFactor(GL_SRC_ALPHA_SATURATE), BF_SRC_ALPHA_SATURATE);
    CHECK_EQ(mapBlendFactor(GL_CONSTANT_ALPHA), BF_CONSTANT_ALPHA);
    CHECK_EQ(mapBlendFactor(0x1234), -1);
    CHECK_EQ(mapBlendEquation(GL_FUNC_REVERSE_SUBTRACT), BLEND_REVERSE_SUBTRACT);
    CHECK_EQ(mapBlendEquation(GL_MAX), BLEND_MAX);
    CHECK_EQ(mapStencilOp(GL_INCR_WRAP), ST_INCR_WRAP);
    CHECK_EQ(mapStencilOp(GL_INVERT), ST_INVERT);
    CHECK_EQ(mapLogicOp(GL_XOR), LO_XOR);
    CHECK_EQ(mapLogicOp(GL_AND_INVERTED), LO_AND_INVERTED);
    CHECK_EQ(mapWrap(GL_MIRRORED_REPEAT), WRAP_MIRRORED_REPEAT);
    CHECK_EQ(mapWrap(GL_CLAMP), WRAP_CLAMP_TO_EDGE);
    CHECK_EQ(mapPrimitive(GL_TRIANGLE_FAN), PRIM_TRIANGLE_FAN);
    CHECK_EQ(mapPrimitive(GL_QUAD_STRIP), PRIM_TRIANGLE_STRIP);
    CHECK_EQ(mapPrimitive(GL_LINES), -1);
    CHECK_EQ(mapAttribType(GL_UNSIGNED_SHORT), ATTR_NONE);
    CHECK_EQ(mapAttribType(GL_SHORT), ATTR_SHORT);
    const float c[4] = {1.0f, 0.5f, 0.0f, 0.25f};
    CHECK_EQ(packRGBA8(c), 0xFF800040u);
    CHECK_EQ(packABGR8(c), 0x400080FFu);
    CHECK_EQ(packBGR8(c), 0x000080FFu);
}

TEST(light_luts) {
    float d[512];
    specularTable(d, 10.0f);
    CHECK_NEAR(d[0], 0.0, 1e-6);           // N.H = 0
    CHECK_NEAR(d[127] + d[127 + 256], 1.0, 1e-5);  // value at x = 1
    CHECK_NEAR(d[64], std::pow(0.5, 10.0), 1e-6);
    CHECK_NEAR(d[200], 0.0, 1e-6);         // negative input -> 0
    spotTable(d, 0.0f, 45.0f);
    CHECK_NEAR(d[127], 1.0, 1e-6);         // cos ~ 1: inside
    CHECK_NEAR(d[64], 0.0, 1e-6);          // cos 0.5 < cos 45: outside
    float scale, bias;
    distanceAttenuationTable(d, 1.0f, 0.0f, 1.0f, &scale, &bias);
    CHECK_NEAR(d[0], 1.0, 1e-6);
    float range = 1.0f / scale;
    CHECK_NEAR(range, std::sqrt(255.0), 1e-3);  // 1 + d^2 = 256
    CHECK_NEAR(d[128], 1.0 / (1.0 + (range / 2) * (range / 2)), 1e-4);
}

TEST(sampled_light_luts) {
    // user tables (GL_3DS_lighting_luts): 256 samples over [-1, 1] or [0, 1]
    float values[256], d[512];
    for (int i = 0; i < 256; i++) values[i] = i / 255.0f;  // ramp
    sampledTable(d, values, true);
    CHECK_NEAR(d[0], 0.5, 0.01);           // x = 0 is the middle of a signed table
    CHECK_NEAR(d[64], 0.75, 0.01);         // x = 0.5
    CHECK_NEAR(d[128], 0.0, 0.01);         // x = -1
    CHECK_NEAR(d[192], 0.25, 0.01);        // x = -0.5
    sampledTable(d, values, false);
    CHECK_NEAR(d[0], 0.0, 1e-6);
    CHECK_NEAR(d[128], 0.5, 0.01);
    for (int i = 0; i < 256; i++) values[i] = 2.0f;  // clamped
    sampledTable(d, values, false);
    CHECK_NEAR(d[10], 1.0, 1e-6);
}

TEST(fog_table_follows_gl_equations) {
    DepthMapping m;
    m.wBuffer = true;
    m.proj = analyzeProjection(mat4Frustum(-1, 1, -1, 1, 1, 101));
    m.rangeNear = 0.0f;
    m.rangeFar = 1.0f;
    CHECK_NEAR(eyeDistanceAtWindowDepth(m, 0.0f), 1.0, 1e-3);
    CHECK_NEAR(eyeDistanceAtWindowDepth(m, 0.5f), 51.0, 1e-2);
    float d[256];
    fogTable(d, GL_LINEAR, 0, 1, 101, m);
    CHECK_NEAR(d[0], 1.0, 1e-5);       // no fog at the near plane
    CHECK_NEAR(d[64], 0.5, 1e-3);      // halfway in a linear (W) depth
    CHECK_NEAR(d[127] + d[127 + 128], 0.0, 1e-3);
    // Z-buffer: window 0.5 is much closer than halfway for a perspective projection
    m.wBuffer = false;
    float z = eyeDistanceAtWindowDepth(m, 0.5f);
    CHECK(z > 1.0f && z < 3.0f);
    CHECK_NEAR(eyeDistanceAtWindowDepth(m, 1.0f), 101.0, 0.5);
    // orthographic
    m.proj = analyzeProjection(mat4Ortho(-1, 1, -1, 1, 0, 10));
    CHECK_NEAR(eyeDistanceAtWindowDepth(m, 0.25f), 2.5, 1e-4);
    CHECK_NEAR(fogFactor(GL_EXP, 0.1f, 0, 0, 10.0f), std::exp(-1.0), 1e-6);
    CHECK_NEAR(fogFactor(GL_EXP2, 0.1f, 0, 0, 10.0f), std::exp(-1.0), 1e-6);
}

TEST(primitive_helpers) {
    uint16_t idx[64];
    int n = quadsToTriangles(nullptr, 0, 0, 8, idx, 0);
    CHECK_EQ(n, 12);
    CHECK_EQ(idx[0], 0); CHECK_EQ(idx[2], 2); CHECK_EQ(idx[3], 0); CHECK_EQ(idx[5], 3);
    CHECK_EQ(idx[6], 4); CHECK_EQ(idx[11], 7);
    const uint32_t src32[4] = {70000, 70001, 70003, 70002};
    n = quadsToTriangles(src32, GL_UNSIGNED_INT, 0, 4, idx, 70000);
    CHECK_EQ(n, 6);
    CHECK_EQ(idx[2], 3); CHECK_EQ(idx[5], 2);
    uint32_t mn, mx;
    const uint8_t u8[5] = {9, 3, 7, 12, 4};
    CHECK(indexRange(u8, GL_UNSIGNED_BYTE, 5, &mn, &mx));
    CHECK_EQ(mn, 3); CHECK_EQ(mx, 12);
    CHECK(!indexRange(u8, GL_UNSIGNED_BYTE, 0, &mn, &mx));
    const uint16_t u16[3] = {100, 105, 101};
    convertIndices16(u16, GL_UNSIGNED_SHORT, 3, idx, 100);
    CHECK_EQ(idx[0], 0); CHECK_EQ(idx[1], 5); CHECK_EQ(idx[2], 1);
}
