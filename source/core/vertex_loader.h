#pragma once

#include <cstdint>

namespace gl3ds {

// Each PICA loader describes one vertex record. Its components, including any
// explicit padding, must account for the entire stride on real hardware.
inline int vertexLoaderPadding(int attributeBytes, int stride) {
    if (stride == attributeBytes) return 0;
    const int padding = stride - ((attributeBytes + 3) & ~3);
    if (padding <= 0 || (padding % 4) || padding > 11 * 16) return -1;
    return padding;
}

struct VertexLoaderConfig {
    uint32_t low;
    uint32_t high;
};

inline VertexLoaderConfig vertexLoaderConfig(int attribute, int attributeBytes, int stride) {
    uint64_t components = attribute;
    int count = 1;
    for (int padding = vertexLoaderPadding(attributeBytes, stride); padding > 0;) {
        const int words = padding < 16 ? padding / 4 : 4;
        // The GPU aligns padding to a 4-byte boundary. Codes 12..15 skip 1..4 words.
        components |= uint64_t(11 + words) << (4 * count++);
        padding -= 4 * words;
    }
    return {uint32_t(components), uint32_t(components >> 32) | (uint32_t(stride) << 16) | (uint32_t(count) << 28)};
}

}  // namespace gl3ds
