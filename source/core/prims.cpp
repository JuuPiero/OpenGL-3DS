#include "prims.h"

namespace gl3ds {

static inline uint32_t fetchIndex(const void* p, GLenum type, int i) {
    switch (type) {
        case GL_UNSIGNED_BYTE: return ((const uint8_t*)p)[i];
        case GL_UNSIGNED_SHORT: return ((const uint16_t*)p)[i];
        default: return ((const uint32_t*)p)[i];
    }
}

bool indexRange(const void* indices, GLenum type, int count, uint32_t* minOut, uint32_t* maxOut) {
    if (count <= 0) return false;
    uint32_t mn = 0xFFFFFFFFu, mx = 0;
    if (type == GL_UNSIGNED_SHORT) {
        const uint16_t* p = (const uint16_t*)indices;
        for (int i = 0; i < count; i++) {
            uint32_t v = p[i];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    } else if (type == GL_UNSIGNED_BYTE) {
        const uint8_t* p = (const uint8_t*)indices;
        for (int i = 0; i < count; i++) {
            uint32_t v = p[i];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    } else {
        const uint32_t* p = (const uint32_t*)indices;
        for (int i = 0; i < count; i++) {
            uint32_t v = p[i];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
    }
    *minOut = mn;
    *maxOut = mx;
    return true;
}

int quadsToTriangles(const void* src, GLenum srcType, int first, int count, uint16_t* dst, uint32_t bias) {
    int quads = count / 4, n = 0;
    for (int q = 0; q < quads; q++) {
        uint32_t v[4];
        for (int k = 0; k < 4; k++)
            v[k] = (src ? fetchIndex(src, srcType, q * 4 + k) : (uint32_t)(first + q * 4 + k)) - bias;
        dst[n++] = (uint16_t)v[0]; dst[n++] = (uint16_t)v[1]; dst[n++] = (uint16_t)v[2];
        dst[n++] = (uint16_t)v[0]; dst[n++] = (uint16_t)v[2]; dst[n++] = (uint16_t)v[3];
    }
    return n;
}

void convertIndices16(const void* src, GLenum srcType, int count, uint16_t* dst, uint32_t bias) {
    for (int i = 0; i < count; i++) dst[i] = (uint16_t)(fetchIndex(src, srcType, i) - bias);
}

}  // namespace gl3ds
