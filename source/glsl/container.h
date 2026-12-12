// Program container: what tools/glsl2pica writes and glShaderBinary(GL_SHADER_BINARY_GLSL_PICA_3DS)
// / glProgramBinary load. Little-endian, fixed-layout structs (memcpy'd; same layout on the host
// and the ARM11). Layout:
//
//   CtrHeader                         (magic "G3PS", version, offsets / counts below)
//   shbin bytes                       PICA vertex shader (DVLB with one DVLE), as picasso writes
//   CtrNode[nodeCount]                uniform expressions of the fragment plan (CPU-evaluated)
//   CtrUniform[unifCount]             uniforms: GL name -> vertex registers / fragment slots / sampler
//   CtrAttrib[attrCount]              attributes: GL name -> input register
//   strings                           NUL-terminated names (offsets relative to strOff)
//
// The fragment plan (CtrFs, in the header) is the 6 texture-combiner stages, the combiner
// buffer writes, the texture units (which sampler uniform feeds PICA unit 0..2 / the procedural
// unit and with which coordinates) and the alpha test produced by `discard`. Stage constant
// colors may come from uniform expressions (constNode >= 0: index of a CtrNode root per lane).
#pragma once
#include <cstdint>

namespace glsl {

enum : uint32_t { CTR_MAGIC = 0x53503347u /* "G3PS" */, CTR_VERSION = 1 };

struct CtrStage {
    uint16_t srcRgb, srcAlpha, opRgb, opAlpha, funcRgb, funcAlpha, scaleRgb, scaleAlpha;
    uint32_t color;          // literal constant 0xAABBGGRR (lanes whose constNode < 0)
    int16_t constNode[4];    // r, g, b, a: root node of a uniform expression, -1 = literal
};

enum CtrUnitKind : uint8_t { UNIT_NONE = 0, UNIT_2D = 1, UNIT_CUBE = 2, UNIT_SHADOW = 3, UNIT_PROJ = 4 };

struct CtrUnit {
    int16_t uniform;         // index into the uniform table (a sampler), -1 = unused
    uint8_t kind;            // CtrUnitKind
    uint8_t coord;           // texture coordinate set (0..2)
};

// FS_BUMP: the fragment shader writes gl3ds_Normal from a normal map (CtrFs::bump)
enum : uint32_t { FS_PRESENT = 1, FS_LIGHTING = 2, FS_SECONDARY = 4, FS_BUMP = 8 };

struct CtrFs {
    uint32_t nstages;
    CtrStage st[6];
    uint8_t bufRgb, bufAlpha;    // combiner buffer writes (bit n: stage n)
    uint8_t alphaTest;           // 1: `discard` became the alpha test
    uint8_t alphaFunc;           // PICA test function (keep when true)
    int16_t alphaRefNode;        // uniform expression of the reference, -1 = alphaRef
    uint16_t bump;               // FS_BUMP: normal-map unit (bits 0-1), bit 8 = z reconstructed (was padding: 0)
    float alphaRef;
    uint32_t bufColor;
    CtrUnit units[4];            // PICA texture units 0..2 and 3 (procedural)
    uint32_t flags;              // FS_*
    int16_t bufNode[4];          // buffer color lanes from uniform expressions (-1 = bufColor)
};

// Uniform expression node (evaluated on the CPU when uniforms change).
enum : uint8_t { NODE_CONST = 100, NODE_UNIF = 101 };   // other ops: glsl::Prim values
struct CtrNode {
    uint8_t op, comp;
    uint16_t slot;               // NODE_UNIF: fragment uniform slot (float4)
    int16_t a, b, c, pad;
    float value;                 // NODE_CONST
};

struct CtrUniform {
    uint32_t name;
    uint8_t base, rows, cols, pad;   // BaseType, vector size, matrix columns
    uint16_t count, regStride;       // array elements; registers per element
    int16_t vsReg, fsSlot;           // first vertex float register / fragment slot, -1 = unused there
};

struct CtrAttrib {
    uint32_t name;
    uint16_t reg;
    uint8_t regs, rows;
};

struct CtrHeader {
    uint32_t magic, version, size;
    uint32_t shbinOff, shbinSize;
    uint32_t nodesOff, nodeCount;
    uint32_t unifOff, unifCount;
    uint32_t attrOff, attrCount;
    uint32_t strOff, strSize;
    int32_t clipFixReg;          // hidden uniform register of the clip-space fix (-1: none)
    uint32_t vsInstructions;
    uint32_t fsSlots;            // fragment uniform slots (float4)
    CtrFs fs;
};

static_assert(sizeof(CtrStage) == 28, "layout");
static_assert(sizeof(CtrNode) == 16, "layout");
static_assert(sizeof(CtrUniform) == 16, "layout");
static_assert(sizeof(CtrAttrib) == 8, "layout");

// Validates a container; returns the header (pointer into data) or null.
inline const CtrHeader* ctrCheck(const void* data, uint32_t size) {
    if (!data || size < sizeof(CtrHeader) || ((uintptr_t)data & 3)) return nullptr;
    const CtrHeader* h = (const CtrHeader*)data;
    if (h->magic != CTR_MAGIC || h->version != CTR_VERSION || h->size > size) return nullptr;
    if (h->shbinOff + h->shbinSize > size || h->nodesOff + h->nodeCount * sizeof(CtrNode) > size ||
        h->unifOff + h->unifCount * sizeof(CtrUniform) > size || h->attrOff + h->attrCount * sizeof(CtrAttrib) > size ||
        h->strOff + h->strSize > size)
        return nullptr;
    if (h->fs.nstages > 6) return nullptr;
    return h;
}

// Evaluates uniform expression node `i` (slots: float4 per fragment uniform slot).
float ctrEvalNode(const CtrNode* nodes, int i, const float* slots);

}  // namespace glsl
