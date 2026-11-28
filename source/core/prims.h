// Primitive / index helpers (pure, host-testable).
#pragma once
#include <cstdint>
#include <GL/gl.h>

namespace gl3ds {

// Index range [min, max] of an index list; returns false for count == 0.
bool indexRange(const void* indices, GLenum type, int count, uint32_t* minOut, uint32_t* maxOut);

// GL_QUADS -> triangle list. Quads (v0 v1 v2 v3) become (v0 v1 v2) (v0 v2 v3), same winding.
// Returns the number of indices written (6 per complete quad). `src` is an index list of
// `srcType` or null for sequential vertices starting at `first`. `bias` is subtracted.
int quadsToTriangles(const void* src, GLenum srcType, int first, int count, uint16_t* dst, uint32_t bias);

// Copies / converts an index list to 16-bit indices minus `bias`.
void convertIndices16(const void* src, GLenum srcType, int count, uint16_t* dst, uint32_t bias);

}  // namespace gl3ds
