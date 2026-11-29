#include "pica_asm.h"

namespace glsl {

static uint32_t opdescOf(const PInst& p, int nsrc) {
    uint32_t d = p.mask & 0xF;
    static const uint8_t ident = 0x1B;
    uint8_t s0 = nsrc > 0 ? p.swz[0] : ident, s1 = nsrc > 1 ? p.swz[1] : ident, s2 = nsrc > 2 ? p.swz[2] : ident;
    d |= (uint32_t)(nsrc > 0 && p.neg[0]) << 4;
    d |= (uint32_t)s0 << 5;
    d |= (uint32_t)(nsrc > 1 && p.neg[1]) << 13;
    d |= (uint32_t)s1 << 14;
    d |= (uint32_t)(nsrc > 2 && p.neg[2]) << 22;
    if (nsrc > 2) d |= (uint32_t)s2 << 23;
    return d;
}

static int srcCount(uint8_t op) {
    switch (op) {
        case OP_ADD: case OP_DP3: case OP_DP4: case OP_DPH: case OP_DST: case OP_MUL: case OP_SGE: case OP_SLT:
        case OP_MAX: case OP_MIN: case OP_DPHI: case OP_DSTI: case OP_SGEI: case OP_SLTI: case OP_CMP:
            return 2;
        case OP_EX2: case OP_LG2: case OP_LITP: case OP_FLR: case OP_RCP: case OP_RSQ: case OP_MOVA: case OP_MOV:
            return 1;
        case OP_MAD: case OP_MADI: return 3;
        default: return 0;
    }
}

bool encodeShader(const PInst* code, int n, uint32_t* words, uint32_t* opdescs, int* nopdesc, const char** err) {
    int nd = 0;
    // pass 1: MAD descriptors (5-bit index), pass 2: the rest
    int* descIdx = (int*)malloc(sizeof(int) * (size_t)(n ? n : 1));
    if (!descIdx) { *err = "out of memory"; return false; }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n; i++) {
            const PInst& p = code[i];
            int ns = srcCount(p.op);
            bool mad = p.op == OP_MAD || p.op == OP_MADI;
            if (ns == 0 || (pass == 0) != mad) continue;
            uint32_t d = opdescOf(p, ns);
            int k = 0;
            for (; k < nd; k++) if (opdescs[k] == d) break;
            if (k == nd) {
                if (nd >= MAX_OPDESCS) { free(descIdx); *err = "too many operand descriptors (128)"; return false; }
                opdescs[nd++] = d;
            }
            if (mad && k >= 32) { free(descIdx); *err = "too many MAD operand descriptors (32)"; return false; }
            descIdx[i] = k;
        }
    }
    for (int i = 0; i < n; i++) {
        const PInst& p = code[i];
        uint32_t w = 0;
        uint32_t desc = (uint32_t)descIdx[i];
        switch (p.op) {
            case OP_ADD: case OP_DP3: case OP_DP4: case OP_DPH: case OP_DST: case OP_MUL: case OP_SGE: case OP_SLT:
            case OP_MAX: case OP_MIN:
                w = (uint32_t)p.op << 26 | (uint32_t)p.dst << 21 | (uint32_t)p.idx << 19 | (uint32_t)(p.src[0] & 0x7F) << 12 |
                    (uint32_t)(p.src[1] & 0x1F) << 7 | desc;
                break;
            case OP_EX2: case OP_LG2: case OP_LITP: case OP_FLR: case OP_RCP: case OP_RSQ: case OP_MOVA: case OP_MOV:
                w = (uint32_t)p.op << 26 | (uint32_t)p.dst << 21 | (uint32_t)p.idx << 19 | (uint32_t)(p.src[0] & 0x7F) << 12 | desc;
                break;
            case OP_DPHI: case OP_DSTI: case OP_SGEI: case OP_SLTI:
                w = (uint32_t)p.op << 26 | (uint32_t)p.dst << 21 | (uint32_t)p.idx << 19 | (uint32_t)(p.src[0] & 0x1F) << 14 |
                    (uint32_t)(p.src[1] & 0x7F) << 7 | desc;
                break;
            case OP_CMP:
                w = (uint32_t)(OP_CMP >> 1) << 27 | (uint32_t)p.cmpx << 24 | (uint32_t)p.cmpy << 21 | (uint32_t)p.idx << 19 |
                    (uint32_t)(p.src[0] & 0x7F) << 12 | (uint32_t)(p.src[1] & 0x1F) << 7 | desc;
                break;
            case OP_MAD:
                w = 7u << 29 | (uint32_t)p.dst << 24 | (uint32_t)p.idx << 22 | (uint32_t)(p.src[0] & 0x1F) << 17 |
                    (uint32_t)(p.src[1] & 0x7F) << 10 | (uint32_t)(p.src[2] & 0x1F) << 5 | desc;
                break;
            case OP_MADI:
                w = 6u << 29 | (uint32_t)p.dst << 24 | (uint32_t)p.idx << 22 | (uint32_t)(p.src[0] & 0x1F) << 17 |
                    (uint32_t)(p.src[1] & 0x1F) << 12 | (uint32_t)(p.src[2] & 0x7F) << 5 | desc;
                break;
            case OP_END: case OP_NOP: case OP_BREAK: case OP_EMIT:
                w = (uint32_t)p.op << 26;
                break;
            case OP_IFC: case OP_JMPC: case OP_CALLC: case OP_BREAKC:
                w = (uint32_t)p.op << 26 | (uint32_t)p.refx << 25 | (uint32_t)p.refy << 24 | (uint32_t)p.condop << 22 |
                    (uint32_t)(p.addr & 0xFFF) << 10 | p.num;
                break;
            case OP_IFU: case OP_JMPU: case OP_CALLU: case OP_LOOP: case OP_CALL:
                w = (uint32_t)p.op << 26 | (uint32_t)(p.uid & 0xF) << 22 | (uint32_t)(p.addr & 0xFFF) << 10 | p.num;
                break;
            default:
                free(descIdx);
                *err = "internal: unknown opcode";
                return false;
        }
        words[i] = w;
    }
    free(descIdx);
    *nopdesc = nd;
    return true;
}

namespace {
struct Buf {
    uint8_t* p = nullptr;
    size_t n = 0, cap = 0;
    bool ok = true;
    void reserve(size_t need) {
        if (n + need <= cap) return;
        size_t nc = cap ? cap * 2 : 1024;
        while (nc < n + need) nc *= 2;
        uint8_t* q = (uint8_t*)realloc(p, nc);
        if (!q) { ok = false; return; }
        p = q;
        cap = nc;
    }
    void u8(uint8_t v) { reserve(1); if (ok) p[n++] = v; }
    void u16(uint16_t v) { u8((uint8_t)v); u8((uint8_t)(v >> 8)); }
    void u32(uint32_t v) { u16((uint16_t)v); u16((uint16_t)(v >> 16)); }
    void bytes(const void* s, size_t k) { reserve(k); if (ok) { memcpy(p + n, s, k); n += k; } }
    void align4() { while (n & 3) u8(0); }
    void put32(size_t at, uint32_t v) { if (!ok) return; p[at] = (uint8_t)v; p[at + 1] = (uint8_t)(v >> 8); p[at + 2] = (uint8_t)(v >> 16); p[at + 3] = (uint8_t)(v >> 24); }
};
}  // namespace

uint8_t* buildShbin(const ShbinDesc& d, size_t* size, const char** err) {
    if (d.ncode > MAX_VS_INSTRUCTIONS) { *err = "the vertex shader needs more than 512 PICA instructions"; return nullptr; }
    uint32_t* words = (uint32_t*)malloc(sizeof(uint32_t) * (size_t)(d.ncode ? d.ncode : 1));
    uint32_t opd[MAX_OPDESCS];
    int nopd = 0;
    if (!words) { *err = "out of memory"; return nullptr; }
    if (!encodeShader(d.code, d.ncode, words, opd, &nopd, err)) { free(words); return nullptr; }
    Buf b;
    // DVLB
    b.u32(0x424C5644);  // "DVLB"
    b.u32(1);
    size_t dvleOffAt = b.n;
    b.u32(0);
    // DVLP
    size_t dvlp = b.n;
    b.u32(0x504C5644);  // "DVLP"
    b.u32(0);
    b.u32(0x28);
    b.u32((uint32_t)d.ncode);
    size_t opdOffAt = b.n;
    b.u32(0);
    b.u32((uint32_t)nopd);
    size_t symAt = b.n;
    b.u32(0);
    b.u32(0);
    b.u32(0);
    b.u32(0);
    for (int i = 0; i < d.ncode; i++) b.u32(words[i]);
    b.put32(opdOffAt, (uint32_t)(b.n - dvlp));
    for (int i = 0; i < nopd; i++) { b.u32(opd[i]); b.u32(0); }
    // DVLE
    b.align4();
    size_t dvle = b.n;
    b.put32(dvleOffAt, (uint32_t)dvle);
    b.put32(symAt, (uint32_t)(dvle - dvlp));
    b.u32(0x454C5644);  // "DVLE"
    b.u16(0x1002);
    b.u8(0);            // vertex shader
    b.u8(0);            // flags
    b.u32(0);           // main
    b.u32((uint32_t)d.ncode);  // endmain
    b.u16(d.inputMask);
    b.u16(d.outputMask);
    b.u32(0);           // geometry shader settings
    size_t tables = b.n;
    for (int i = 0; i < 10; i++) b.u32(0);
    // constants
    size_t constOff = b.n - dvle;
    for (int i = 0; i < d.nconsts; i++) {
        b.u16(2);  // float24
        b.u16(d.consts[i].reg);
        for (int k = 0; k < 4; k++) b.u32(toFloat24(d.consts[i].v[k]));
    }
    size_t labelOff = b.n - dvle;
    size_t outOff = b.n - dvle;
    for (int i = 0; i < d.noutputs; i++) {
        b.u16(d.outputs[i].type);
        b.u16(d.outputs[i].reg);
        b.u8(d.outputs[i].mask);
        b.u8(0); b.u8(0); b.u8(0);
    }
    size_t unifOff = b.n - dvle;
    uint32_t symPos = 0;
    for (int i = 0; i < d.nuniforms; i++) {
        b.u32(symPos);
        b.u16(d.uniforms[i].start);
        b.u16(d.uniforms[i].end);
        symPos += (uint32_t)strlen(d.uniforms[i].name) + 1;
    }
    size_t symOff = b.n - dvle;
    for (int i = 0; i < d.nuniforms; i++) b.bytes(d.uniforms[i].name, strlen(d.uniforms[i].name) + 1);
    size_t symSize = b.n - dvle - symOff;
    b.align4();
    symSize = b.n - dvle - symOff;
    b.put32(tables + 0, (uint32_t)constOff);
    b.put32(tables + 4, (uint32_t)d.nconsts);
    b.put32(tables + 8, (uint32_t)labelOff);
    b.put32(tables + 12, 0);
    b.put32(tables + 16, (uint32_t)outOff);
    b.put32(tables + 20, (uint32_t)d.noutputs);
    b.put32(tables + 24, (uint32_t)unifOff);
    b.put32(tables + 28, (uint32_t)d.nuniforms);
    b.put32(tables + 32, (uint32_t)symOff);
    b.put32(tables + 36, (uint32_t)symSize);
    free(words);
    if (!b.ok) { free(b.p); *err = "out of memory"; return nullptr; }
    *size = b.n;
    return b.p;
}

}  // namespace glsl
