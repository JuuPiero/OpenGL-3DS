// GLSL -> PICA200 compiler: public (library-internal) interface.
//
// A vertex + fragment pair compiles into one "program container" (format in container.h): the
// PICA vertex shader as a .shbin, the texture combiner (TEV) plan of the fragment shader and
// the uniform / attribute name tables. The offline tool (tools/glsl2pica) writes containers at
// build time; glShaderBinary(GL_SHADER_BINARY_GLSL_PICA_3DS) / glProgramBinary load them. The
// optional runtime compiler (glShaderSource + glCompileShader + glLinkProgram) builds the same
// container in memory and loads it through the same path.
#pragma once
#include <cstddef>
#include <cstdint>

namespace glsl {

struct AttribBinding {
    const char* name;
    int index;
};

// Checks one shader on its own (glCompileShader). stage: 0 vertex, 1 fragment.
// Returns true when it compiles; *log = malloc'd info log (warnings / errors, may be "").
bool checkShader(int stage, const char* src, size_t len, char** log);

// Compiles and links a pair into a program container (malloc'd, *size bytes). fs may be null:
// varyings are then routed by name (see README). Returns null on errors (*log explains).
// `file` names the sources in messages ("file:line: ..."), may be null.
uint8_t* buildProgram(const char* vs, size_t vlen, const char* fs, size_t flen, const AttribBinding* bindings, int nbindings,
                      size_t* size, char** log, const char* vsFile = nullptr, const char* fsFile = nullptr);

}  // namespace glsl
