// PICA200 shader instruction encoding and the .shbin (DVLB / DVLP / DVLE) container, as written
// by picasso (verified against picasso's output: tests/test_glsl.cpp). Pure, host-testable.
#pragma once
#include "common.h"

namespace glsl {

enum PicaOp : uint8_t {
    OP_ADD = 0x00, OP_DP3 = 0x01, OP_DP4 = 0x02, OP_DPH = 0x03, OP_DST = 0x04, OP_EX2 = 0x05, OP_LG2 = 0x06,
    OP_LITP = 0x07, OP_MUL = 0x08, OP_SGE = 0x09, OP_SLT = 0x0A, OP_FLR = 0x0B, OP_MAX = 0x0C, OP_MIN = 0x0D,
    OP_RCP = 0x0E, OP_RSQ = 0x0F, OP_MOVA = 0x12, OP_MOV = 0x13, OP_DPHI = 0x18, OP_DSTI = 0x19, OP_SGEI = 0x1A,
    OP_SLTI = 0x1B, OP_BREAK = 0x20, OP_NOP = 0x21, OP_END = 0x22, OP_BREAKC = 0x23, OP_CALL = 0x24,
    OP_CALLC = 0x25, OP_CALLU = 0x26, OP_IFU = 0x27, OP_IFC = 0x28, OP_LOOP = 0x29, OP_EMIT = 0x2A,
    OP_SETEMIT = 0x2B, OP_JMPC = 0x2C, OP_JMPU = 0x2D, OP_CMP = 0x2E, OP_MADI = 0x30, OP_MAD = 0x38,
};

// Comparison ops of CMP.
enum PicaCmp : uint8_t { CMP_EQ = 0, CMP_NE = 1, CMP_LT = 2, CMP_LE = 3, CMP_GT = 4, CMP_GE = 5 };

// Register numbers: sources 0x00-0x0F inputs v0-v15, 0x10-0x1F temporaries r0-r15, 0x20-0x7F
// float uniforms c0-c95; destinations 0x00-0x0F outputs o0-o15, 0x10-0x1F temporaries.
enum { REG_IN = 0x00, REG_TEMP = 0x10, REG_UNIF = 0x20 };

// Swizzle byte: selector of x in bits 6-7, y 4-5, z 2-3, w 0-1 (identity 0x1B).
inline uint8_t swzByte(const uint8_t s[4]) { return (uint8_t)((s[0] << 6) | (s[1] << 4) | (s[2] << 2) | s[3]); }

// One physical instruction.
struct PInst {
    uint8_t op;
    uint8_t dst;        // destination register (see above)
    uint8_t mask;       // destination mask, bit 3 = x .. bit 0 = w (opdesc order)
    uint8_t src[3];
    uint8_t swz[3];     // swizzle bytes
    uint8_t neg[3];
    uint8_t idx;        // relative addressing of the uniform operand: 0 none, 1 a0.x, 2 a0.y, 3 aL
    uint8_t cmpx, cmpy;
    // control flow
    uint16_t addr;
    uint8_t num, condop, refx, refy, uid;
};

struct ShbinConst { uint8_t reg; float v[4]; };
struct ShbinOutput { uint16_t type; uint16_t reg; uint8_t mask; };   // mask bit 0 = x
struct ShbinUniform { const char* name; uint16_t start, end; };     // start/end: 0x10 + float register, or input register

struct ShbinDesc {
    const PInst* code;
    int ncode;
    const ShbinConst* consts;
    int nconsts;
    const ShbinOutput* outputs;
    int noutputs;
    const ShbinUniform* uniforms;   // inputs (start < 0x10) and float uniforms
    int nuniforms;
    uint16_t inputMask, outputMask;
};

// Encodes the instructions (operand descriptors deduplicated, MAD descriptors first so they fit
// the 5-bit field). Returns false with a message when the code does not fit.
bool encodeShader(const PInst* code, int n, uint32_t* words, uint32_t* opdescs, int* nopdesc, const char** err);

// Builds a complete .shbin (one vertex shader DVLE). Returns a malloc'd buffer, or null.
uint8_t* buildShbin(const ShbinDesc& d, size_t* size, const char** err);

enum { MAX_VS_INSTRUCTIONS = 512, MAX_OPDESCS = 128 };

}  // namespace glsl
