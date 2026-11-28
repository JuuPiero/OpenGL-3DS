#include "glmap.h"

namespace gl3ds {
using namespace pica;

int mapCompareFunc(GLenum func) {
    switch (func) {
        case GL_NEVER: return NEVER;
        case GL_LESS: return LESS;
        case GL_EQUAL: return EQUAL;
        case GL_LEQUAL: return LEQUAL;
        case GL_GREATER: return GREATER;
        case GL_NOTEQUAL: return NOTEQUAL;
        case GL_GEQUAL: return GEQUAL;
        case GL_ALWAYS: return ALWAYS;
        default: return -1;
    }
}

int mapDepthFunc(GLenum func) {
    switch (func) {
        case GL_LESS: return GREATER;
        case GL_LEQUAL: return GEQUAL;
        case GL_GREATER: return LESS;
        case GL_GEQUAL: return LEQUAL;
        default: return mapCompareFunc(func);
    }
}

int mapBlendFactor(GLenum f) {
    switch (f) {
        case GL_ZERO: return BF_ZERO;
        case GL_ONE: return BF_ONE;
        case GL_SRC_COLOR: return BF_SRC_COLOR;
        case GL_ONE_MINUS_SRC_COLOR: return BF_ONE_MINUS_SRC_COLOR;
        case GL_DST_COLOR: return BF_DST_COLOR;
        case GL_ONE_MINUS_DST_COLOR: return BF_ONE_MINUS_DST_COLOR;
        case GL_SRC_ALPHA: return BF_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return BF_ONE_MINUS_SRC_ALPHA;
        case GL_DST_ALPHA: return BF_DST_ALPHA;
        case GL_ONE_MINUS_DST_ALPHA: return BF_ONE_MINUS_DST_ALPHA;
        case GL_CONSTANT_COLOR: return BF_CONSTANT_COLOR;
        case GL_ONE_MINUS_CONSTANT_COLOR: return BF_ONE_MINUS_CONSTANT_COLOR;
        case GL_CONSTANT_ALPHA: return BF_CONSTANT_ALPHA;
        case GL_ONE_MINUS_CONSTANT_ALPHA: return BF_ONE_MINUS_CONSTANT_ALPHA;
        case GL_SRC_ALPHA_SATURATE: return BF_SRC_ALPHA_SATURATE;
        default: return -1;
    }
}

int mapBlendEquation(GLenum e) {
    switch (e) {
        case GL_FUNC_ADD: return BLEND_ADD;
        case GL_FUNC_SUBTRACT: return BLEND_SUBTRACT;
        case GL_FUNC_REVERSE_SUBTRACT: return BLEND_REVERSE_SUBTRACT;
        case GL_MIN: return BLEND_MIN;
        case GL_MAX: return BLEND_MAX;
        default: return -1;
    }
}

int mapStencilOp(GLenum op) {
    switch (op) {
        case GL_KEEP: return ST_KEEP;
        case GL_ZERO: return ST_ZERO;
        case GL_REPLACE: return ST_REPLACE;
        case GL_INCR: return ST_INCR;
        case GL_DECR: return ST_DECR;
        case GL_INVERT: return ST_INVERT;
        case GL_INCR_WRAP: return ST_INCR_WRAP;
        case GL_DECR_WRAP: return ST_DECR_WRAP;
        default: return -1;
    }
}

int mapLogicOp(GLenum op) {
    switch (op) {
        case GL_CLEAR: return LO_CLEAR;
        case GL_AND: return LO_AND;
        case GL_AND_REVERSE: return LO_AND_REVERSE;
        case GL_COPY: return LO_COPY;
        case GL_AND_INVERTED: return LO_AND_INVERTED;
        case GL_NOOP: return LO_NOOP;
        case GL_XOR: return LO_XOR;
        case GL_OR: return LO_OR;
        case GL_NOR: return LO_NOR;
        case GL_EQUIV: return LO_EQUIV;
        case GL_INVERT: return LO_INVERT;
        case GL_OR_REVERSE: return LO_OR_REVERSE;
        case GL_COPY_INVERTED: return LO_COPY_INVERTED;
        case GL_OR_INVERTED: return LO_OR_INVERTED;
        case GL_NAND: return LO_NAND;
        case GL_SET: return LO_SET;
        default: return -1;
    }
}

int mapWrap(GLenum wrap) {
    switch (wrap) {
        case GL_REPEAT: return WRAP_REPEAT;
        case GL_CLAMP:  // GL 1.0 clamp (blends with the border at the edge): edge clamp is the closest
        case GL_CLAMP_TO_EDGE: return WRAP_CLAMP_TO_EDGE;
        case GL_CLAMP_TO_BORDER: return WRAP_CLAMP_TO_BORDER;
        case GL_MIRRORED_REPEAT: return WRAP_MIRRORED_REPEAT;
        default: return -1;
    }
}

bool isValidMinFilter(GLenum f) {
    switch (f) {
        case GL_NEAREST: case GL_LINEAR:
        case GL_NEAREST_MIPMAP_NEAREST: case GL_LINEAR_MIPMAP_NEAREST:
        case GL_NEAREST_MIPMAP_LINEAR: case GL_LINEAR_MIPMAP_LINEAR:
            return true;
        default: return false;
    }
}

int mapPrimitive(GLenum mode) {
    switch (mode) {
        case GL_TRIANGLES: return PRIM_TRIANGLES;
        case GL_TRIANGLE_STRIP: return PRIM_TRIANGLE_STRIP;
        case GL_TRIANGLE_FAN: return PRIM_TRIANGLE_FAN;
        case GL_QUAD_STRIP: return PRIM_TRIANGLE_STRIP;  // same triangles, same winding
        case GL_POLYGON: return PRIM_TRIANGLE_FAN;       // convex polygons
        default: return -1;
    }
}

int mapAttribType(GLenum type) {
    switch (type) {
        case GL_BYTE: return ATTR_BYTE;
        case GL_UNSIGNED_BYTE: return ATTR_UNSIGNED_BYTE;
        case GL_SHORT: return ATTR_SHORT;
        case GL_FLOAT: return ATTR_FLOAT;
        default: return ATTR_NONE;
    }
}

int glTypeSize(GLenum type) {
    switch (type) {
        case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
        case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
        case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: case GL_FIXED: return 4;
        case GL_DOUBLE: return 8;
        default: return 0;
    }
}

static bool isFormatEnum(GLenum f) {
    return f == GL_RGBA || f == GL_RGB || f == GL_LUMINANCE_ALPHA || f == GL_LUMINANCE || f == GL_ALPHA ||
           f == GL_BGRA || f == GL_BGR;
}

static bool typeMatchesFormat(GLenum format, GLenum type) {
    switch (type) {
        case GL_UNSIGNED_BYTE: return isFormatEnum(format);
        case GL_UNSIGNED_SHORT_5_6_5: return format == GL_RGB;
        case GL_UNSIGNED_SHORT_4_4_4_4:
        case GL_UNSIGNED_SHORT_5_5_5_1: return format == GL_RGBA;
        default: return false;
    }
}

bool chooseTexFormat(GLint internalformat, GLenum format, GLenum type, TexFormatInfo* out) {
    if (!typeMatchesFormat(format, type)) return false;
    GLenum base = format == GL_BGRA ? GL_RGBA : format == GL_BGR ? GL_RGB : format;
    TexFmt fmt = TF_NONE;
    switch (internalformat) {
        // unsized (GL ES style / legacy component counts): follow format + type
        case GL_RGBA: case 4: case GL_BGRA:
            base = GL_RGBA;
            fmt = type == GL_UNSIGNED_SHORT_4_4_4_4 ? TF_RGBA4 : type == GL_UNSIGNED_SHORT_5_5_5_1 ? TF_RGBA5551 : TF_RGBA8;
            break;
        case GL_RGB: case 3: case GL_BGR:
            base = GL_RGB;
            fmt = type == GL_UNSIGNED_SHORT_5_6_5 ? TF_RGB565 : TF_RGB8;
            break;
        case GL_LUMINANCE_ALPHA: case 2: base = GL_LUMINANCE_ALPHA; fmt = TF_LA8; break;
        case GL_LUMINANCE: case 1: base = GL_LUMINANCE; fmt = TF_L8; break;
        case GL_ALPHA: base = GL_ALPHA; fmt = TF_A8; break;
        // sized: the storage is chosen by the internal format, the data is converted
        case GL_RGBA8: base = GL_RGBA; fmt = TF_RGBA8; break;
        case GL_RGBA4: base = GL_RGBA; fmt = TF_RGBA4; break;
        case GL_RGB5_A1: base = GL_RGBA; fmt = TF_RGBA5551; break;
        case GL_RGB8: base = GL_RGB; fmt = TF_RGB8; break;
        case GL_RGB565: case GL_RGB5: case GL_RGB4: base = GL_RGB; fmt = TF_RGB565; break;
        case GL_LUMINANCE8_ALPHA8: base = GL_LUMINANCE_ALPHA; fmt = TF_LA8; break;
        case GL_LUMINANCE4_ALPHA4: base = GL_LUMINANCE_ALPHA; fmt = TF_LA4; break;
        case GL_LUMINANCE8: base = GL_LUMINANCE; fmt = TF_L8; break;
        case GL_LUMINANCE4: base = GL_LUMINANCE; fmt = TF_L4; break;
        case GL_ALPHA8: base = GL_ALPHA; fmt = TF_A8; break;
        case GL_ALPHA4: base = GL_ALPHA; fmt = TF_A4; break;
        default: return false;
    }
    out->fmt = fmt;
    out->baseFormat = base;
    return true;
}

int picaTexBpp(TexFmt fmt) {
    switch (fmt) {
        case TF_RGBA8: return 32;
        case TF_RGB8: return 24;
        case TF_RGBA5551: case TF_RGB565: case TF_RGBA4: case TF_LA8: case TF_HILO8: return 16;
        case TF_L8: case TF_A8: case TF_LA4: case TF_ETC1A4: return 8;
        case TF_L4: case TF_A4: case TF_ETC1: return 4;
        default: return 0;
    }
}

int clientPixelSize(GLenum format, GLenum type) {
    if (type == GL_UNSIGNED_SHORT_5_6_5 || type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1)
        return 2;
    if (type != GL_UNSIGNED_BYTE) return 0;
    switch (format) {
        case GL_RGBA: case GL_BGRA: return 4;
        case GL_RGB: case GL_BGR: return 3;
        case GL_LUMINANCE_ALPHA: return 2;
        case GL_LUMINANCE: case GL_ALPHA: return 1;
        default: return 0;
    }
}

uint8_t clampUnorm8(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

uint32_t packRGBA8(const float c[4]) {
    return ((uint32_t)clampUnorm8(c[0]) << 24) | ((uint32_t)clampUnorm8(c[1]) << 16) |
           ((uint32_t)clampUnorm8(c[2]) << 8) | clampUnorm8(c[3]);
}

uint32_t packABGR8(const float c[4]) {
    return ((uint32_t)clampUnorm8(c[3]) << 24) | ((uint32_t)clampUnorm8(c[2]) << 16) |
           ((uint32_t)clampUnorm8(c[1]) << 8) | clampUnorm8(c[0]);
}

uint32_t packBGR8(const float c[4]) {
    return ((uint32_t)clampUnorm8(c[2]) << 16) | ((uint32_t)clampUnorm8(c[1]) << 8) | clampUnorm8(c[0]);
}

}  // namespace gl3ds
