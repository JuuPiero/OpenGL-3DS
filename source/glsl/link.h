// Internal interfaces between the GLSL front end, the vertex code generator and the fragment
// lowering (not part of the library's public API).
#pragma once
#include "ast.h"
#include "container.h"
#include "glsl.h"

namespace glsl {

// PICA vertex output semantics (outmap values).
enum : uint8_t {
    SEM_POS = 0x00, SEM_NQ = 0x04, SEM_COLOR = 0x08, SEM_TC0 = 0x0C, SEM_TC1 = 0x0E, SEM_TC0W = 0x10,
    SEM_VIEW = 0x12, SEM_TC2 = 0x16, SEM_NONE = 0x1F,
};

// One vertex output component: varying `name` component `comp` -> semantic `sem`.
// Names "gl3ds_EyeNormal" / "gl3ds_EyePosition" request the fragment lighting outputs.
struct VaryingRoute {
    const char* name;
    uint8_t comp;
    uint8_t sem;
};

// A flattened uniform (struct members / arrays of structs expanded).
struct UniformLeaf {
    const char* name;
    uint8_t base, rows, cols;
    int count;           // array elements
    int stride;          // registers / slots per element
    int first;           // first register / slot
};

struct VsResult {
    uint8_t* shbin;      // malloc'd
    size_t size;
    Vec<UniformLeaf> uniforms;
    Vec<CtrAttrib> attribs;   // name = pointer to an interned string cast to uintptr (fixed later)
    Vec<const char*> attribNames;
    int clipFixReg;
    int ninst;
};

struct FsResult {
    CtrFs fs;
    Vec<CtrNode> nodes;
    Vec<VaryingRoute> routes;
    Vec<UniformLeaf> uniforms;     // fragment uniform slots
    Vec<UniformLeaf> samplers;     // first = sampler index
    int slots;
};

// Assigns registers to the uniform `s` starting at *reg, calls leaf(..) for every flattened
// member, writes per component the register / component pair (comps may be null).
struct CompRef { uint16_t reg; uint8_t comp; };
void layoutUniform(Arena& A, Strings& S, Symbol* s, int* reg, Vec<UniformLeaf>& leaves, CompRef* comps);

void compileVertex(Arena& A, Strings& S, Diag& D, Shader* vs, const VaryingRoute* routes, int nroutes,
                   const AttribBinding* bindings, int nbindings, VsResult* out);
void compileFragment(Arena& A, Strings& S, Diag& D, Shader* fs, FsResult* out);

// Varying routes when there is no fragment shader: names containing "color" / "colour" go to
// the color output, the other varyings to texcoord0..2 in declaration order.
void defaultRoutes(Arena& A, Shader* vs, Vec<VaryingRoute>& routes);

}  // namespace glsl
