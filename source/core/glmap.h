// GL enum -> PICA value mapping (pure functions, host-testable).
// Each returns -1 for an enum GL does not allow there (the caller raises GL_INVALID_ENUM).
#pragma once
#include <GL/gl.h>
#include "pica.h"

namespace gl3ds {

int mapCompareFunc(GLenum func);
// Depth functions with the PICA's reversed depth (1 = near): LESS <-> GREATER, ...
int mapDepthFunc(GLenum func);
int mapBlendFactor(GLenum f);
int mapBlendEquation(GLenum e);
int mapStencilOp(GLenum op);
int mapLogicOp(GLenum op);
int mapWrap(GLenum wrap);
bool isValidMinFilter(GLenum f);
// Primitive: returns the PICA primitive for GL modes it draws directly, -1 otherwise.
int mapPrimitive(GLenum mode);
// Vertex attribute component type -> PICA format, or ATTR_NONE when it must be converted.
int mapAttribType(GLenum type);
int glTypeSize(GLenum type);  // bytes per component, 0 when invalid

// Texture formats.
struct TexFormatInfo {
    pica::TexFmt fmt;   // storage format
    GLenum baseFormat;  // GL_ALPHA / GL_LUMINANCE / GL_LUMINANCE_ALPHA / GL_RGB / GL_RGBA
};
// Picks the storage format for glTexImage2D(internalformat, format, type). Returns false
// (GL_INVALID_ENUM / GL_INVALID_OPERATION) for combinations that are not supported.
bool chooseTexFormat(GLint internalformat, GLenum format, GLenum type, TexFormatInfo* out);
// Bits per pixel of a PICA texture format.
int picaTexBpp(pica::TexFmt fmt);
// Bytes per pixel of client data (format/type), 0 if invalid.
int clientPixelSize(GLenum format, GLenum type);

// Colors as packed 32-bit values.
uint32_t packRGBA8(const float c[4]);  // 0xRRGGBBAA (clear color, blend color)
uint32_t packABGR8(const float c[4]);  // 0xAABBGGRR (texenv constants)
uint32_t packBGR8(const float c[4]);   // 0x00BBGGRR (fog color)
uint8_t clampUnorm8(float v);

}  // namespace gl3ds
