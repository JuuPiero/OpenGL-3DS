// Fixed-function fragment pipeline -> PICA texture combiner (TEV) stages. Pure, host-testable.
//
// Stage layout: [lighting stages (0..2)] [one stage per enabled texture unit]. GL's "primary
// color" is the lit color when lighting is on (kept in the combiner buffer so that GL_COMBINE
// can still name GL_PRIMARY_COLOR after other stages), else the vertex color.
#pragma once
#include <cstdint>
#include <GL/gl.h>

namespace gl3ds {

struct TevStage {
    uint16_t srcRgb, srcAlpha;  // GPU_TEVSOURCES(a, b, c)
    uint16_t opRgb, opAlpha;    // GPU_TEVOPERANDS(a, b, c)
    uint16_t funcRgb, funcAlpha;
    uint32_t color;             // constant, 0xAABBGGRR
    uint16_t scaleRgb, scaleAlpha;
};

struct TexEnvState {
    GLenum mode = GL_MODULATE;
    GLenum combineRgb = GL_MODULATE, combineAlpha = GL_MODULATE;
    GLenum srcRgb[3] = {GL_TEXTURE, GL_PREVIOUS, GL_CONSTANT};
    GLenum srcAlpha[3] = {GL_TEXTURE, GL_PREVIOUS, GL_CONSTANT};
    GLenum opRgb[3] = {GL_SRC_COLOR, GL_SRC_COLOR, GL_SRC_ALPHA};
    GLenum opAlpha[3] = {GL_SRC_ALPHA, GL_SRC_ALPHA, GL_SRC_ALPHA};
    float rgbScale = 1.0f, alphaScale = 1.0f;
    uint32_t envColor = 0;  // 0xAABBGGRR
};

struct TevUnitInput {
    int unit;               // 0..2
    GLenum baseFormat;      // GL_ALPHA / GL_LUMINANCE / GL_LUMINANCE_ALPHA / GL_RGB / GL_RGBA
    const TexEnvState* env;
};

enum ColorMaterialMode { CM_NONE, CM_AMBIENT_AND_DIFFUSE, CM_DIFFUSE, CM_AMBIENT, CM_EMISSION, CM_SPECULAR };

struct TevInput {
    bool lighting = false;
    ColorMaterialMode colorMaterial = CM_NONE;
    uint32_t emission = 0;   // 0xAABBGGRR, used when the light env cannot hold it (color material)
    uint8_t diffuseAlpha = 255;
    bool emissionNonZero = false;
    bool separateSpecular = false;   // GL_SEPARATE_SPECULAR_COLOR: specular added after the texture units
    uint32_t ambient = 0;            // 0x00BBGGRR: ambient (+ emission) constant for CM_DIFFUSE / CM_AMBIENT
    uint8_t lightScale = 1;          // 1, 2, 4: light env colors divided by it (colors above 1)
    int unitCount = 0;
    TevUnitInput units[3];
};

struct TevProgram {
    int count;               // stages written (the rest pass through)
    TevStage stages[6];
    uint8_t bufferWriteRgb;  // bit n: stage n writes the combiner buffer (stages 0..3)
    uint8_t bufferWriteAlpha;
};

// Lighting stage count for the input (0, 1 or 2).
int tevLightingStages(const TevInput& in);
void buildTev(const TevInput& in, TevProgram* out);
void tevStageInit(TevStage* s);  // REPLACE(previous)

// Shared enum mapping used by the extension (GL_3DS_texture_combiners) too; -1 if invalid.
int mapTevSource(GLenum src);
int mapTevOperandRgb(GLenum op);
int mapTevOperandAlpha(GLenum op);
int mapTevFunc(GLenum func, bool alpha);
int mapTevScale(float s);

inline uint16_t tevTriple(int a, int b, int c) { return (uint16_t)(a | (b << 4) | (c << 8)); }

}  // namespace gl3ds
