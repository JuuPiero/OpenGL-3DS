// GLSL compiler tests: instruction encoding against picasso's output, then many shaders
// compiled to program containers and executed two ways on random inputs:
//   - reference: the checked AST run by the float evaluator (plain GLSL semantics),
//   - target: the container's .shbin decoded and run by a PICA vertex shader interpreter, its
//     outputs fed to a simulation of the planned texture combiner stages.
#include "test.h"
#include "glsl/glsl.h"
#include "glsl/link.h"
#include "glsl/floatdomain.h"
#include "glsl/pica_asm.h"
#include "glsl/container.h"
#include <cstring>
#include <string>
#include <cstdlib>
#include <cmath>

using namespace glsl;

// ============================================================================ PICA VS interpreter

struct PicaVM {
    float in[16][4], tmp[16][4], unif[96][4], out[16][4];
    int a0[2] = {0, 0}, aL = 0;
    bool cmp[2] = {false, false};
    const uint32_t* code = nullptr;
    int ncode = 0;
    const uint32_t* desc = nullptr;
    int ndesc = 0;
    int steps = 0;

    void src(int reg, int idx, uint8_t swz, bool neg, float r[4]) {
        const float* s;
        if (reg < 0x10) s = in[reg];
        else if (reg < 0x20) s = tmp[reg - 0x10];
        else {
            int u = reg - 0x20;
            if (idx == 1) u += a0[0];
            else if (idx == 2) u += a0[1];
            else if (idx == 3) u += aL;
            if (u < 0 || u >= 96) u = 0;
            s = unif[u];
        }
        for (int i = 0; i < 4; i++) {
            float v = s[(swz >> (6 - 2 * i)) & 3];
            r[i] = neg ? -v : v;
        }
    }
    void dst(int reg, uint8_t mask, const float v[4]) {
        float* d = reg < 0x10 ? out[reg] : tmp[reg - 0x10];
        for (int i = 0; i < 4; i++) if (mask & (8 >> i)) d[i] = v[i];
    }
    static float mulz(float a, float b) { return (a == 0 || b == 0) ? 0.0f : a * b; }   // PICA: 0 * inf = 0
    void run() {
        for (int pc = 0; pc < ncode && steps < 10000; pc++, steps++) {
            uint32_t w = code[pc];
            uint32_t op = w >> 26;
            float a[4], b[4], c[4], r[4];
            if (op >= 0x38 || (op >= 0x30 && op < 0x38)) {
                bool madi = (w >> 29) == 6;
                uint32_t d = desc[w & 0x1F];
                int dreg = (w >> 24) & 0x1F, idx = (w >> 22) & 3, s1 = (w >> 17) & 0x1F;
                int s2, s3;
                if (madi) { s2 = (w >> 12) & 0x1F; s3 = (w >> 5) & 0x7F; }
                else { s2 = (w >> 10) & 0x7F; s3 = (w >> 5) & 0x1F; }
                src(s1, 0, (uint8_t)(d >> 5), (d >> 4) & 1, a);
                src(s2, madi ? 0 : idx, (uint8_t)(d >> 14), (d >> 13) & 1, b);
                src(s3, madi ? idx : 0, (uint8_t)(d >> 23), (d >> 22) & 1, c);
                for (int i = 0; i < 4; i++) r[i] = mulz(a[i], b[i]) + c[i];
                dst(dreg, d & 0xF, r);
                continue;
            }
            if ((w >> 27) == 0x17) {  // CMP
                uint32_t d = desc[w & 0x7F];
                src((w >> 12) & 0x7F, (w >> 19) & 3, (uint8_t)(d >> 5), (d >> 4) & 1, a);
                src((w >> 7) & 0x1F, 0, (uint8_t)(d >> 14), (d >> 13) & 1, b);
                int ops[2] = {(int)((w >> 24) & 7), (int)((w >> 21) & 7)};
                for (int i = 0; i < 2; i++) {
                    float x = a[i], y = b[i];
                    bool v = false;
                    switch (ops[i]) { case 0: v = x == y; break; case 1: v = x != y; break; case 2: v = x < y; break; case 3: v = x <= y; break; case 4: v = x > y; break; case 5: v = x >= y; break; }
                    cmp[i] = v;
                }
                continue;
            }
            if (op == OP_END) return;
            if (op == OP_NOP) continue;
            uint32_t d = desc[w & 0x7F];
            int dreg = (w >> 21) & 0x1F, idx = (w >> 19) & 3;
            bool inv = op == OP_DPHI || op == OP_SGEI || op == OP_SLTI;
            int s1, s2;
            if (inv) { s1 = (w >> 14) & 0x1F; s2 = (w >> 7) & 0x7F; }
            else { s1 = (w >> 12) & 0x7F; s2 = (w >> 7) & 0x1F; }
            src(s1, inv ? 0 : idx, (uint8_t)(d >> 5), (d >> 4) & 1, a);
            src(s2, inv ? idx : 0, (uint8_t)(d >> 14), (d >> 13) & 1, b);
            switch (op) {
                case OP_ADD: for (int i = 0; i < 4; i++) r[i] = a[i] + b[i]; break;
                case OP_MUL: for (int i = 0; i < 4; i++) r[i] = mulz(a[i], b[i]); break;
                case OP_DP3: { float s = mulz(a[0], b[0]) + mulz(a[1], b[1]) + mulz(a[2], b[2]); for (int i = 0; i < 4; i++) r[i] = s; break; }
                case OP_DP4: { float s = mulz(a[0], b[0]) + mulz(a[1], b[1]) + mulz(a[2], b[2]) + mulz(a[3], b[3]); for (int i = 0; i < 4; i++) r[i] = s; break; }
                case OP_DPH: case OP_DPHI: { float s = mulz(a[0], b[0]) + mulz(a[1], b[1]) + mulz(a[2], b[2]) + b[3]; for (int i = 0; i < 4; i++) r[i] = s; break; }
                case OP_SGE: case OP_SGEI: for (int i = 0; i < 4; i++) r[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
                case OP_SLT: case OP_SLTI: for (int i = 0; i < 4; i++) r[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
                case OP_FLR: for (int i = 0; i < 4; i++) r[i] = floorf(a[i]); break;
                case OP_MAX: for (int i = 0; i < 4; i++) r[i] = a[i] > b[i] ? a[i] : b[i]; break;
                case OP_MIN: for (int i = 0; i < 4; i++) r[i] = a[i] < b[i] ? a[i] : b[i]; break;
                case OP_RCP: for (int i = 0; i < 4; i++) r[i] = 1.0f / a[0]; break;
                case OP_RSQ: for (int i = 0; i < 4; i++) r[i] = 1.0f / sqrtf(a[0]); break;
                case OP_EX2: for (int i = 0; i < 4; i++) r[i] = exp2f(a[0]); break;
                case OP_LG2: for (int i = 0; i < 4; i++) r[i] = log2f(a[0]); break;
                case OP_MOV: for (int i = 0; i < 4; i++) r[i] = a[i]; break;
                case OP_MOVA:
                    if (d & 8) a0[0] = (int)a[0];
                    if (d & 4) a0[1] = (int)a[1];
                    continue;
                default:
                    std::printf("  VM: unsupported opcode 0x%x\n", op);
                    return;
            }
            dst(dreg, d & 0xF, r);
        }
    }
};

// shbin parsing (independent of the writer)
struct ShbinView {
    const uint32_t* code;
    int ncode;
    uint32_t opd[128];
    int nopd;
    struct Out { int type, reg, mask; } outs[16];
    int nouts;
    struct Const { int reg; float v[4]; } consts[96];
    int nconsts;
};
static bool parseShbin(const uint8_t* p, size_t n, ShbinView* v) {
    auto u32 = [&](size_t o) { uint32_t x; memcpy(&x, p + o, 4); return x; };
    auto u16 = [&](size_t o) { uint16_t x; memcpy(&x, p + o, 2); return x; };
    if (u32(0) != 0x424C5644) return false;
    size_t dvlp = 12;
    size_t dvle = u32(8);
    v->ncode = (int)u32(dvlp + 12);
    v->code = (const uint32_t*)(p + dvlp + u32(dvlp + 8));
    v->nopd = (int)u32(dvlp + 20);
    for (int i = 0; i < v->nopd && i < 128; i++) v->opd[i] = u32(dvlp + u32(dvlp + 16) + 8 * (size_t)i);
    size_t co = dvle + u32(dvle + 0x18);
    v->nconsts = (int)u32(dvle + 0x1C);
    for (int i = 0; i < v->nconsts; i++) {
        size_t e = co + 20 * (size_t)i;
        v->consts[i].reg = u16(e + 2);
        for (int k = 0; k < 4; k++) v->consts[i].v[k] = fromFloat24(u32(e + 4 + 4 * (size_t)k));
    }
    size_t oo = dvle + u32(dvle + 0x28);
    v->nouts = (int)u32(dvle + 0x2C);
    for (int i = 0; i < v->nouts; i++) {
        v->outs[i].type = u16(oo + 8 * (size_t)i);
        v->outs[i].reg = u16(oo + 8 * (size_t)i + 2);
        v->outs[i].mask = p[oo + 8 * (size_t)i + 4];
    }
    (void)n;
    return true;
}

// ============================================================================ encoding vs picasso

TEST(glsl_encoding_matches_picasso) {
    // words / descriptors taken from picasso's output for the same instructions
    struct Case { PInst p; uint32_t word; uint32_t desc; };
    auto mk = [](uint8_t op, uint8_t dst, uint8_t mask, uint8_t s0, uint8_t z0, uint8_t n0, uint8_t s1, uint8_t z1, uint8_t n1, uint8_t s2 = 0, uint8_t z2 = 0x1B, uint8_t n2 = 0) {
        PInst p;
        memset(&p, 0, sizeof(p));
        p.op = op; p.dst = dst; p.mask = mask;
        p.src[0] = s0; p.swz[0] = z0; p.neg[0] = n0;
        p.src[1] = s1; p.swz[1] = z1; p.neg[1] = n1;
        p.src[2] = s2; p.swz[2] = z2; p.neg[2] = n2;
        return p;
    };
    Case cs[] = {
        {mk(OP_DP4, 0x00, 8, 0x20, 0x1B, 0, 0x00, 0x1B, 0), 0x08020000, 0x0006c368},
        {mk(OP_ADD, 0x10, 0xE, 0x21, 0xE4, 0, 0x00, 0x4B, 1), 0x02021001, 0x0012fc8e},
        {mk(OP_MUL, 0x11, 0xF, 0x7F, 0x55, 0, 0x10, 0x1B, 0), 0x2227f802, 0},
        {mk(OP_MAD, 0x12, 0xF, 0x10, 0x1B, 0, 0x7F, 0x00, 0, 0x11, 0x1B, 0), 0xf221fe23, 0},
        {mk(OP_MADI, 0x12, 0xF, 0x10, 0x1B, 0, 0x11, 0x1B, 0, 0x7F, 0x00, 0), 0xd2211fe4, 0},
        {mk(OP_MOV, 0x01, 0xF, 0x24, 0x1B, 0, 0, 0x1B, 0), 0x4c224003, 0},
        {mk(OP_SGEI, 0x14, 0xF, 0x10, 0x1B, 0, 0x7F, 0x1B, 0), 0x6a843f84, 0},
    };
    for (Case& c : cs) {
        uint32_t w, d[128];
        int nd = 0;
        const char* err = nullptr;
        CHECK(encodeShader(&c.p, 1, &w, d, &nd, &err));
        bool mad = c.p.op == OP_MAD || c.p.op == OP_MADI;
        uint32_t dm = mad ? 0x1F : 0x7F;
        CHECK_EQ(w & ~dm, c.word & ~dm);
        if (c.desc) CHECK_EQ(d[0], c.desc);
    }
    // relative addressing (mov r3, m[a0.x+1]) and CMP (cmp c95.x, lt, ge, r2.y)
    PInst rel = mk(OP_MOV, 0x13, 0xF, 0x21, 0x1B, 0, 0, 0x1B, 0);
    rel.idx = 1;
    uint32_t w, d[128];
    int nd;
    const char* err;
    encodeShader(&rel, 1, &w, d, &nd, &err);
    CHECK_EQ(w & ~0x7Fu, 0x4e6a1003u & ~0x7Fu);
    PInst cmpi = mk(OP_CMP, 0, 0xF, 0x7F, 0x00, 0, 0x12, 0x55, 0);
    cmpi.cmpx = CMP_LT;
    cmpi.cmpy = CMP_GE;
    encodeShader(&cmpi, 1, &w, d, &nd, &err);
    CHECK_EQ(w & ~0x7Fu, 0xbaa7f906u & ~0x7Fu);
    // float24
    CHECK_EQ(toFloat24(1.0f), 0x3f0000u);
    CHECK_EQ(toFloat24(-1.0f), 0xbf0000u);
    CHECK_EQ(toFloat24(0.5f), 0x3e0000u);
    CHECK_NEAR(fromFloat24(toFloat24(3.25f)), 3.25f, 1e-6);
}

// ============================================================================ harness

static float hval(const char* name, int i, int salt) {
    uint32_t h = hashBytes(name, strlen(name)) ^ (uint32_t)(i * 2654435761u) ^ (uint32_t)(salt * 40503u);
    h ^= h >> 13; h *= 0x5bd1e995; h ^= h >> 15;
    return (float)(h & 0xFFFF) / 65535.0f;   // 0..1
}

struct Ref {
    int salt;
    float range;     // inputs in [lo, lo + range]
    float lo;
    struct Outv { const char* name; float v[16]; int n; } outs[16];
    int nouts = 0;
    bool discarded = false;
    static void uniformFn(void* u, Symbol* s, float* out) {
        Ref* r = (Ref*)u;
        int n = typeComps(s->type);
        for (int i = 0; i < n; i++) out[i] = r->lo + r->range * hval(s->name, i, r->salt);
    }
    static void inputFn(void* u, Symbol* s, float* out) {
        Ref* r = (Ref*)u;
        int n = typeComps(s->type);
        for (int i = 0; i < n; i++) out[i] = r->lo + r->range * hval(s->name, i, r->salt + 1000);
    }
    static void outputFn(void* u, Symbol* s, const float* v) {
        Ref* r = (Ref*)u;
        Outv& o = r->outs[r->nouts++];
        o.name = s->name;
        o.n = typeComps(s->type);
        memcpy(o.v, v, sizeof(float) * (size_t)o.n);
    }
    const float* find(const char* n) {
        for (int i = 0; i < nouts; i++) if (!strcmp(outs[i].name, n)) return outs[i].v;
        return nullptr;
    }
};

// smooth texture function of (GL unit, s, t, r)
static void texFn(int unit, const float* c, int n, float* o) {
    float u = c[0], v = c[1], w = n > 2 ? c[2] : 0;
    o[0] = 0.5f + 0.4f * sinf(u * 3 + unit + w);
    o[1] = 0.5f + 0.4f * cosf(v * 2 + unit);
    o[2] = 0.5f + 0.3f * sinf(u + v + w);
    o[3] = 0.6f + 0.3f * cosf(u - v + unit);
}
static int samplerUnit(const char* name) { return (int)(hashBytes(name, strlen(name)) % 3); }
static void refTexFn(void*, int builtin, Symbol* s, const float* c, int n, float* o) {
    float cc[3] = {c[0], c[1], n > 2 ? c[2] : 0};
    if (builtin == B_TEXTURE2DPROJ) { float q = c[n - 1]; cc[0] /= q; cc[1] /= q; n = 2; }
    texFn(samplerUnit(s->name), cc, n, o);
}

static bool runRef(const char* src, Stage st, Ref* r) {
    Arena A;
    Strings S;
    Diag D;
    jmp_buf jb;
    D.jb = &jb;
    volatile bool ok = false;
    if (setjmp(jb) == 0) {
        Shader* sh = parseShader(A, S, D, st, src, strlen(src));
        FloatDomain fd;
        fd.user = r;
        fd.uniformFn = Ref::uniformFn;
        fd.inputFn = Ref::inputFn;
        fd.outputFn = Ref::outputFn;
        fd.textureFn = refTexFn;
        Eval<FloatDomain> ev(fd, A, D);
        ev.run(sh);
        r->discarded = fd.discarded;
        ok = true;
    } else {
        std::printf("  reference failed: %s", D.log.buf ? D.log.buf : "");
    }
    // names must survive the arena: copy
    for (int i = 0; i < r->nouts; i++) {
        static char names[64][64];
        static int nn = 0;
        char* d = names[nn++ & 63];
        snprintf(d, 64, "%s", r->outs[i].name);
        r->outs[i].name = d;
    }
    A.freeAll();
    free(D.log.buf);
    return ok;
}

// Loads a container into the VM (uniforms / inputs with the same deterministic values).
struct Target {
    const CtrHeader* h;
    ShbinView sv;
    PicaVM vm;
    float slots[96][4];
};
static const char* ctrStr(const CtrHeader* h, uint32_t off) { return (const char*)h + h->strOff + off; }

// GLSL-order component index of (element e, lane, row) for a basic-type uniform entry
static void setupTarget(Target& t, const uint8_t* ctr, Ref& r) {
    t.h = (const CtrHeader*)ctr;
    t.vm = PicaVM();
    memset(t.slots, 0, sizeof(t.slots));
    parseShbin(ctr + t.h->shbinOff, t.h->shbinSize, &t.sv);
    t.vm.code = t.sv.code;
    t.vm.ncode = t.sv.ncode;
    t.vm.desc = t.sv.opd;
    t.vm.ndesc = t.sv.nopd;
    for (int i = 0; i < t.sv.nconsts; i++) memcpy(t.vm.unif[t.sv.consts[i].reg], t.sv.consts[i].v, 16);
    const CtrUniform* U = (const CtrUniform*)(ctr + t.h->unifOff);
    for (uint32_t i = 0; i < t.h->unifCount; i++) {
        const CtrUniform& u = U[i];
        const char* name = ctrStr(t.h, u.name);
        if (u.base >= BT_SAMPLER2D) continue;
        // value of GLSL component index for the base symbol (entries without '.' only)
        int ec = u.rows * u.cols;
        for (int e = 0; e < u.count; e++)
            for (int c = 0; c < u.cols; c++)
                for (int row = 0; row < u.rows; row++) {
                    int gi = e * ec + c * u.rows + row;
                    float v = r.lo + r.range * hval(name, gi, r.salt);
                    int reg = e * u.regStride + (u.cols > 1 ? row : 0);
                    int lane = u.cols > 1 ? c : row;
                    if (u.vsReg >= 0) t.vm.unif[u.vsReg + reg][lane] = v;
                    if (u.fsSlot >= 0) t.slots[u.fsSlot + reg][lane] = v;
                }
    }
    // clip fix = identity orientation (x' = x, y' = y)
    if (t.h->clipFixReg >= 0) { float* cf = t.vm.unif[t.h->clipFixReg]; cf[0] = 1; cf[1] = 1; cf[2] = 0; cf[3] = 0; }
    const CtrAttrib* At = (const CtrAttrib*)(ctr + t.h->attrOff);
    for (uint32_t i = 0; i < t.h->attrCount; i++) {
        const char* name = ctrStr(t.h, At[i].name);
        for (int c = 0; c < At[i].regs; c++)
            for (int row = 0; row < 4; row++)
                t.vm.in[At[i].reg + c][row] = row < At[i].rows ? r.lo + r.range * hval(name, c * At[i].rows + row, r.salt + 1000) : (row == 3 ? 1.0f : 0.0f);
    }
}
// sets a vec4 uniform of the vertex shader (false: not there)
static bool setUniform4(Target& t, const uint8_t* ctr, const char* name, const float v[4]) {
    const CtrUniform* U = (const CtrUniform*)(ctr + t.h->unifOff);
    for (uint32_t i = 0; i < t.h->unifCount; i++)
        if (!strcmp(ctrStr(t.h, U[i].name), name) && U[i].vsReg >= 0) { memcpy(t.vm.unif[U[i].vsReg], v, 16); return true; }
    return false;
}
// semantic value from the VM outputs
static bool semValue(Target& t, int type, float o[4]) {
    for (int i = 0; i < t.sv.nouts; i++)
        if (t.sv.outs[i].type == type) { memcpy(o, t.vm.out[t.sv.outs[i].reg], 16); return true; }
    return false;
}

static uint8_t* compile(const char* vs, const char* fs, char** log, size_t* size) {
    uint8_t* c = buildProgram(vs, strlen(vs), fs, fs ? strlen(fs) : 0, nullptr, 0, size, log);
    if (!c) std::printf("  compile failed:\n%s", *log);
    return c;
}

// ============================================================================ vertex shader tests

// PICA hardware rule (Citra does not enforce it): every output register but o0 is written by exactly
// one instruction, with the full xyzw mask — several partial writes, or unwritten components, hang
// the GPU on a real 3DS. Scans the program container's DVLB (straight-line, main .. end).
static void checkOutputWrites(const uint8_t* c, size_t size, const char* name) {
    size_t at = 0;
    while (at + 4 <= size && memcmp(c + at, "DVLB", 4) != 0) at++;
    CHECK(at + 4 <= size);
    if (at + 4 > size) return;
    const uint8_t* b = c + at;
    auto u = [&](size_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; };
    uint32_t ndvle = u(4), dvlp = 8 + 4 * ndvle;
    uint32_t codeOff = u(dvlp + 8), ncode = u(dvlp + 12), opOff = u(dvlp + 16);
    for (uint32_t d = 0; d < ndvle; d++) {
        uint32_t e = u(8 + 4 * d);
        if (b[e + 6] & 1) continue;  // geometry shader
        uint32_t main = u(e + 8), end = u(e + 12);
        int writes[16] = {0};
        uint8_t masks[16] = {0};
        for (uint32_t i = main; i <= end && i < ncode; i++) {
            uint32_t w = u(dvlp + codeOff + 4 * i), op = w >> 26;
            if (op == 0x12 || (op >= 0x20 && op <= 0x2F)) continue;  // MOVA, flow control, CMP
            bool mad = op >= 0x30;
            uint32_t dst = mad ? (w >> 24) & 0x1F : (w >> 21) & 0x1F;
            if (dst >= 0x10) continue;
            uint32_t desc = u(dvlp + opOff + 8 * (mad ? (w & 0x1F) : (w & 0x7F)));
            writes[dst]++;
            masks[dst] = (uint8_t)(desc & 0xF);
        }
        for (int r = 1; r < 16; r++) {
            if (!writes[r]) continue;
            bool ok = writes[r] == 1 && masks[r] == 0xF;
            if (!ok) std::printf("  %s: o%d written %d time(s), last mask 0x%x\n", name, r, writes[r], masks[r]);
            CHECK(ok);
        }
    }
}

static int g_vsCases = 0;
// Compares gl_Position (through the clip fix) and the routed varyings.
static void checkVS(const char* vs, const char* name, float range = 2.0f, float lo = -1.0f, float tol = 2e-3f);
void checkVSdbg(const char* vs, const char* name) { checkVS(vs, name, 1.0f, 0.0f); }
static void checkVS(const char* vs, const char* name, float range, float lo, float tol) {
    char* log = nullptr;
    size_t size = 0;
    uint8_t* ctr = compile(vs, nullptr, &log, &size);
    CHECK(ctr != nullptr);
    if (!ctr) { std::printf("  in %s\n", name); free(log); return; }
    g_vsCases++;
    checkOutputWrites(ctr, size, name);
    int bad = 0;
    for (int salt = 1; salt <= 20; salt++) {
        Ref r;
        r.salt = salt; r.range = range; r.lo = lo;
        if (!runRef(vs, STAGE_VERTEX, &r)) { bad++; break; }
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        t->vm.run();
        const float* gp = r.find("gl_Position");
        float exp[4] = {0, 0, 0, 1};
        if (gp) memcpy(exp, gp, 16);
        float fix[4] = {exp[0], exp[1], 0.5f * exp[2] - 0.5f * exp[3], exp[3]};
        float pos[4];
        semValue(*t, 0, pos);
        for (int i = 0; i < 4; i++) {
            float e = fix[i], a = pos[i];
            float tl = tol * (1 + fabsf(e));
            if (!(fabsf(e - a) <= tl)) { if (bad < 3) std::printf("  %s salt %d: pos[%d] %g vs %g\n", name, salt, i, a, e); bad++; }
        }
        // varyings by default routing: color-named -> color, others texcoord0..2 (xy)
        int tc = 0;
        bool color = false;
        for (int i = 0; i < r.nouts; i++) {
            const char* vn = r.outs[i].name;
            if (!strncmp(vn, "gl_", 3) || !strncmp(vn, "gl3ds_", 6)) continue;
            float o[4];
            int type, n = r.outs[i].n;
            if (!color && strstr(vn, "col")) { type = 2; color = true; }
            else { type = tc == 0 ? 3 : tc == 1 ? 5 : 6; tc++; if (n > 2) n = 2; }
            if (!semValue(*t, type, o)) { std::printf("  %s: output for %s missing\n", name, vn); bad++; continue; }
            for (int c = 0; c < n; c++) {
                float e = r.outs[i].v[c], a = o[c];
                if (!(fabsf(e - a) <= tol * (1 + fabsf(e)))) { if (bad < 3) std::printf("  %s salt %d: %s[%d] %g vs %g\n", name, salt, vn, c, a, e); bad++; }
            }
        }
        free(t);
    }
    CHECK_EQ(bad, 0);
    free(ctr);
    free(log);
}

TEST(glsl_vs_basic) {
    checkVS(
        "attribute vec4 a_pos; uniform mat4 u_mvp;\n"
        "void main() { gl_Position = u_mvp * a_pos; }\n", "mvp");
    checkVS(
        "attribute vec3 a_pos; attribute vec4 a_color; attribute vec2 a_uv;\n"
        "uniform mat4 u_proj; uniform mat4 u_view;\n"
        "varying vec4 v_color; varying vec2 v_uv;\n"
        "void main() { v_color = a_color; v_uv = a_uv * 2.0 + vec2(0.5, -0.25); gl_Position = u_proj * (u_view * vec4(a_pos, 1.0)); }\n",
        "mvp+varyings");
    checkVS(
        "#version 300 es\n"
        "layout(location = 2) in vec3 pos; in vec3 nrm; uniform mat3 nm; uniform vec3 L; out vec4 col;\n"
        "void main() { vec3 n = normalize(nm * nrm); float d = max(dot(n, normalize(L)), 0.0); col = vec4(vec3(d), 1.0); gl_Position = vec4(pos, 1.0); }\n",
        "lambert es3");
    checkVS(
        "attribute vec4 p; varying vec4 v_color;\n"
        "void main() { v_color = vec4(p.x - p.y, p.y * p.z, -p.w, p.x / (2.0 + p.y)); gl_Position = p.wzyx; }\n",
        "arith");
}

TEST(glsl_vs_builtins) {
    checkVS(
        "attribute vec4 p; varying vec4 v_color; varying vec4 v_t0; varying vec4 v_t1;\n"
        "void main() {\n"
        "  v_color = vec4(sin(p.x * 3.0), cos(p.y * 5.0), sin(p.z - 10.0), cos(p.w + 7.0));\n"
        "  v_t0 = vec4(floor(p.x * 4.0), fract(p.y * 3.0), abs(p.z), sign(p.w));\n"
        "  v_t1 = vec4(mod(p.x * 5.0, 1.3), clamp(p.y, -0.2, 0.3), step(0.1, p.z), smoothstep(-0.5, 0.5, p.w));\n"
        "  gl_Position = vec4(min(p.x, p.y), max(p.z, p.w), mix(p.x, p.w, 0.25), 1.0);\n"
        "}\n", "builtins1", 2.0f, -1.0f, 5e-3f);
    checkVS(
        "attribute vec4 p; varying vec4 v_color; varying vec4 v_t0;\n"
        "void main() {\n"
        "  vec4 q = p + 1.5;\n"
        "  v_color = vec4(pow(q.x, 1.7), exp(p.y), log(q.z), sqrt(q.w));\n"
        "  v_t0 = vec4(inversesqrt(q.x), exp2(p.y), log2(q.z), length(p.xyz));\n"
        "  gl_Position = vec4(cross(p.xyz, p.wzy), distance(p.xy, p.zw));\n"
        "}\n", "builtins2", 2.0f, -1.0f, 5e-3f);
    checkVS(
        "attribute vec3 i; attribute vec3 n; varying vec4 v_color; varying vec4 v_t0;\n"
        "void main() {\n"
        "  vec3 nn = normalize(n);\n"
        "  v_color = vec4(reflect(i, nn), 0.0);\n"
        "  v_t0 = vec4(refract(normalize(i), nn, 0.7), 1.0);\n"
        "  gl_Position = vec4(faceforward(nn, i, nn), 1.0);\n"
        "}\n", "reflect", 2.0f, -1.0f, 5e-3f);
    checkVS(
        "attribute vec4 p; varying vec4 v_color;\n"
        "void main() { v_color = vec4(atan(p.x), atan(p.y, p.z), asin(p.w * 0.9), acos(p.x * 0.9)); gl_Position = vec4(tan(p.x), radians(p.y * 90.0), degrees(p.z), 1.0); }\n",
        "inverse trig", 2.0f, -1.0f, 2e-3f);
}

// gl3ds_EyeNormal becomes the normal quaternion (ff_lit's: rotation of +Z onto the normal by 180
// degrees about the bisector, (n.xy / 2s, s, 0) with s = sqrt((1 + n.z) / 2)) and gl3ds_EyePosition
// the view vector (-position). Both names start with "gl3ds_Eye": the normal was once routed as a
// position (quaternion = -normal), which lit env-mapped meshes from the wrong side.
TEST(glsl_vs_eye_normal_quaternion) {
    const char* vs =
        "#version 300 es\n#extension GL_3DS_fragment_lighting : enable\n"
        "in vec4 p; in vec3 n; uniform vec4 u;\n"
        "void main() { gl3ds_EyeNormal = n; gl3ds_EyePosition = p.xyz * 2.0; gl_Position = p + u * 0.0; }\n";
    const char* fs =
        "#version 300 es\n#extension GL_3DS_fragment_lighting : enable\nprecision mediump float;\nout vec4 c;\n"
        "void main() { c = gl3ds_FragmentPrimaryColor; }\n";
    char* log = nullptr;
    size_t size = 0;
    uint8_t* ctr = compile(vs, fs, &log, &size);
    CHECK(ctr != nullptr);
    if (!ctr) { free(log); return; }
    const float normals[4][3] = {{0, 0, 1}, {0, 1, 0}, {0.6f, 0, 0.8f}, {-0.48f, 0.6f, -0.64f}};
    for (int k = 0; k < 4; k++) {
        Ref r;
        r.salt = 1; r.range = 1; r.lo = 0;
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        const CtrAttrib* At = (const CtrAttrib*)(ctr + t->h->attrOff);
        float pos[4] = {0.25f, -0.5f, -2, 1};
        for (uint32_t i = 0; i < t->h->attrCount; i++) {
            const char* name = ctrStr(t->h, At[i].name);
            float* in = t->vm.in[At[i].reg];
            if (!strcmp(name, "n")) { in[0] = normals[k][0] * 3; in[1] = normals[k][1] * 3; in[2] = normals[k][2] * 3; }
            else memcpy(in, pos, 16);
        }
        t->vm.run();
        const float* nn = normals[k];
        float s = sqrtf((1 + nn[2]) / 2);
        float exp[4] = {nn[0] / (2 * s), nn[1] / (2 * s), s, 0};
        float q[4] = {0, 0, 0, 0}, view[4] = {0, 0, 0, 0};
        CHECK(semValue(*t, 1, q));      // shbin output types: 1 = normalquat, 8 = view
        CHECK(semValue(*t, 8, view));
        for (int c = 0; c < 4; c++) CHECK(fabsf(q[c] - exp[c]) < 2e-3f);
        for (int c = 0; c < 3; c++) CHECK(fabsf(view[c] + 2 * pos[c]) < 2e-3f);
        free(t);
    }
    free(ctr);
    free(log);
}

// Normal maps in GLSL: gl3ds_EyeQuaternion (vertex) goes out as the normal quaternion unchanged;
// gl3ds_Normal (fragment) from one lookup sets FS_BUMP with that lookup's unit (z from the map or
// reconstructed); other forms are refused / ignored.
TEST(glsl_normal_map) {
    const char* vs =
        "#extension GL_3DS_fragment_lighting : enable\n"
        "attribute vec4 p; attribute vec4 q; attribute vec2 uv; varying vec2 v_uv; varying vec2 v_uv2; uniform vec4 mvq;\n"
        "vec4 qmul(vec4 a, vec4 b) { return vec4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz)); }\n"
        "void main() { gl3ds_EyeQuaternion = qmul(mvq, q); gl3ds_EyeNormal = vec3(0.0, 0.0, 1.0); gl3ds_EyePosition = p.xyz; v_uv = uv; v_uv2 = uv * 2.0; gl_Position = p; }\n";
    const char* lit = "#extension GL_3DS_fragment_lighting : enable\nvarying vec2 v_uv; varying vec2 v_uv2; uniform sampler2D albedo; uniform sampler2D bump;\n";
    struct Case {
        const char* main;
        bool ok;
        int unit;      // -1: no FS_BUMP
        bool rz;
    } cases[] = {
        {"void main() { gl3ds_Normal = texture2D(bump, v_uv2).xyz * 2.0 - 1.0; gl_FragColor = texture2D(albedo, v_uv) * gl3ds_FragmentPrimaryColor; }", true, 0, false},
        {"void main() { vec3 n = texture2D(bump, v_uv).xyz * 2.0 - 1.0; n.xy *= 0.5; gl3ds_Normal = n; gl_FragColor = gl3ds_FragmentPrimaryColor; }", true, 0, false},
        {"void main() { vec2 xy = texture2D(bump, v_uv).xy * 2.0 - 1.0; gl3ds_Normal = vec3(xy, 1.0); gl_FragColor = gl3ds_FragmentPrimaryColor; }", true, 0, true},
        {"void main() { gl3ds_Normal = vec3(0.0, 0.0, 1.0); gl_FragColor = gl3ds_FragmentPrimaryColor; }", true, -1, false},
        {"void main() { gl3ds_Normal = normalize(texture2D(bump, v_uv).xyz * 2.0 - 1.0); gl_FragColor = gl3ds_FragmentPrimaryColor; }", false, -1, false},
        {"void main() { gl3ds_Normal = texture2D(bump, v_uv).yxz; gl_FragColor = gl3ds_FragmentPrimaryColor; }", false, -1, false},
        {"void main() { gl3ds_Normal = vec3(v_uv, 1.0); gl_FragColor = gl3ds_FragmentPrimaryColor; }", false, -1, false},
    };
    for (const Case& c : cases) {
        std::string fs = std::string(lit) + c.main;
        char* log = nullptr;
        size_t size = 0;
        uint8_t* ctr = buildProgram(vs, strlen(vs), fs.c_str(), fs.size(), nullptr, 0, &size, &log);
        CHECK_EQ(ctr != nullptr, c.ok);
        if (!ctr) {
            if (c.ok) std::printf("  refused: %s\n%s", c.main, log);
            free(log);
            continue;
        }
        const CtrHeader* h = (const CtrHeader*)ctr;
        bool bump = (h->fs.flags & FS_BUMP) != 0;
        CHECK_EQ(bump, c.unit >= 0);
        if (bump) {
            CHECK_EQ((int)(h->fs.bump & 3), c.unit);
            CHECK_EQ((h->fs.bump & 0x100) != 0, c.rz);
            // the bump unit samples the map
            const CtrUniform* U = (const CtrUniform*)(ctr + h->unifOff);
            const CtrUnit& u = h->fs.units[c.unit];
            CHECK(u.kind == UNIT_2D && u.uniform >= 0);
            if (u.uniform >= 0 && strcmp(ctrStr(h, U[u.uniform].name), "bump")) { std::printf("  unit %d samples %s (%s)\n", c.unit, ctrStr(h, U[u.uniform].name), c.main); CHECK(false); }
        }
        checkOutputWrites(ctr, size, "normal map");
        // the quaternion output = mvq * q
        Ref r;
        r.salt = 3; r.range = 1; r.lo = -0.5f;
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        const float qa[4] = {0.1f, 0.2f, 0.3f, 0.927f}, qb[4] = {-0.3f, 0.5f, 0.1f, 0.806f};
        const CtrAttrib* At = (const CtrAttrib*)(ctr + h->attrOff);
        for (uint32_t i = 0; i < h->attrCount; i++)
            if (!strcmp(ctrStr(h, At[i].name), "q")) memcpy(t->vm.in[At[i].reg], qb, 16);
        bool set = setUniform4(*t, ctr, "mvq", qa);
        CHECK(set);
        t->vm.run();
        float exp[4] = {qa[3] * qb[0] + qb[3] * qa[0] + (qa[1] * qb[2] - qa[2] * qb[1]),
                        qa[3] * qb[1] + qb[3] * qa[1] + (qa[2] * qb[0] - qa[0] * qb[2]),
                        qa[3] * qb[2] + qb[3] * qa[2] + (qa[0] * qb[1] - qa[1] * qb[0]),
                        qa[3] * qb[3] - (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2])};
        float q[4] = {0, 0, 0, 0};
        CHECK(semValue(*t, 1, q));
        for (int k = 0; k < 4; k++) CHECK(fabsf(q[k] - exp[k]) < 2e-3f);
        free(t);
        free(ctr);
        free(log);
    }
    // PiaEngine's vertex shader: meshes without a tangent frame (q = 0) fall back to the rotation of +Z onto
    // the normal (= the quaternion gl3ds_EyeNormal gives)
    const char* vsPia =
        "#extension GL_3DS_fragment_lighting : enable\n"
        "attribute vec4 p; attribute vec3 n; attribute vec4 q; attribute vec2 uv; varying vec2 v_uv; varying vec2 v_uv2; uniform vec4 mvq;\n"
        "vec4 qmul(vec4 a, vec4 b) { return vec4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz)); }\n"
        "void main() { vec3 en = normalize(n); float s = sqrt(max(0.5 + 0.5 * en.z, 0.0001)); vec4 qn = vec4(en.xy * (0.5 / s), s, 0.0);\n"
        "  gl3ds_EyeQuaternion = dot(q, q) > 0.5 ? qmul(mvq, q) : qn; gl3ds_EyeNormal = en; gl3ds_EyePosition = p.xyz; v_uv = uv; v_uv2 = uv; gl_Position = p; }\n";
    std::string fs = std::string(lit) + cases[0].main;
    char* log = nullptr;
    size_t size = 0;
    uint8_t* ctr = buildProgram(vsPia, strlen(vsPia), fs.c_str(), fs.size(), nullptr, 0, &size, &log);
    CHECK(ctr != nullptr);
    if (!ctr) {
        std::printf("%s", log);
        free(log);
        return;
    }
    checkOutputWrites(ctr, size, "normal map (Pia)");
    const CtrHeader* h = (const CtrHeader*)ctr;
    const CtrAttrib* At = (const CtrAttrib*)(ctr + h->attrOff);
    const float qa[4] = {0.1f, 0.2f, 0.3f, 0.927f}, qb[4] = {-0.3f, 0.5f, 0.1f, 0.806f}, nv[4] = {0.6f, -0.48f, 0.64f, 0};
    for (int withQ = 0; withQ < 2; withQ++) {
        Ref r;
        r.salt = 5; r.range = 1; r.lo = -0.5f;
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        const float zero[4] = {0, 0, 0, 0};
        for (uint32_t i = 0; i < h->attrCount; i++) {
            if (!strcmp(ctrStr(h, At[i].name), "q")) memcpy(t->vm.in[At[i].reg], withQ ? qb : zero, 16);
            if (!strcmp(ctrStr(h, At[i].name), "n")) memcpy(t->vm.in[At[i].reg], nv, 16);
        }
        CHECK(setUniform4(*t, ctr, "mvq", qa));
        t->vm.run();
        float exp[4];
        if (withQ) {
            exp[0] = qa[3] * qb[0] + qb[3] * qa[0] + (qa[1] * qb[2] - qa[2] * qb[1]);
            exp[1] = qa[3] * qb[1] + qb[3] * qa[1] + (qa[2] * qb[0] - qa[0] * qb[2]);
            exp[2] = qa[3] * qb[2] + qb[3] * qa[2] + (qa[0] * qb[1] - qa[1] * qb[0]);
            exp[3] = qa[3] * qb[3] - (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2]);
        } else {
            // what the same vertex shader gives with gl3ds_EyeNormal alone (glsl2pica's own normal quaternion)
            std::string vsN = vsPia;
            vsN.replace(vsN.find("gl3ds_EyeQuaternion = "), strlen("gl3ds_EyeQuaternion = dot(q, q) > 0.5 ? qmul(mvq, q) : qn; "), "");
            char* logN = nullptr;
            size_t sizeN = 0;
            uint8_t* ctrN = buildProgram(vsN.c_str(), vsN.size(), fs.c_str(), fs.size(), nullptr, 0, &sizeN, &logN);
            CHECK(ctrN != nullptr);
            if (!ctrN) { std::printf("%s", logN); free(logN); free(t); continue; }
            const CtrHeader* hN = (const CtrHeader*)ctrN;
            const CtrAttrib* AN = (const CtrAttrib*)(ctrN + hN->attrOff);
            Target* tN = (Target*)calloc(1, sizeof(Target));
            setupTarget(*tN, ctrN, r);
            for (uint32_t i = 0; i < hN->attrCount; i++)
                if (!strcmp(ctrStr(hN, AN[i].name), "n")) memcpy(tN->vm.in[AN[i].reg], nv, 16);
            tN->vm.run();
            CHECK(semValue(*tN, 1, exp));
            free(tN);
            free(ctrN);
            free(logN);
        }
        float q[4] = {0, 0, 0, 0};
        CHECK(semValue(*t, 1, q));
        for (int k = 0; k < 4; k++)
            if (fabsf(q[k] - exp[k]) >= 2e-3f) { std::printf("  Pia quaternion (q %s) [%d] = %g, expected %g\n", withQ ? "set" : "zero", k, q[k], exp[k]); CHECK(false); }
        free(t);
    }
    free(ctr);
    free(log);
}

TEST(glsl_vs_control_flow) {
    checkVS(
        "attribute vec4 p; uniform vec4 lights[4]; varying vec4 v_color;\n"
        "float f(float x) { if (x > 0.0) return x * 2.0; return -x; }\n"
        "void g(in vec4 a, out vec4 b, inout float c) { b = a * c; c += 1.0; }\n"
        "void main() {\n"
        "  vec4 acc = vec4(0.0); float c = 0.5;\n"
        "  for (int i = 0; i < 4; i++) { acc += lights[i] * f(p[i]); }\n"
        "  vec4 o; g(acc, o, c);\n"
        "  if (p.x > p.y) { o.x = 1.0; } else if (p.z > 0.0) { o.y = c; } else { o = -o; }\n"
        "  for (int k = 0; k < 3; k++) { if (p.w > 0.5) break; o.w += 1.0; }\n"
        "  for (int j = 0; j < 5; j++) { if (j == 2) continue; o.z += float(j); }\n"
        "  v_color = o; gl_Position = p.x > 0.0 ? p : p.yxwz;\n"
        "}\n", "control flow");
    checkVS(
        "#define N 3\n#if N > 2 && defined(N)\n#define SCALE(x) ((x) * 0.5)\n#else\n#error no\n#endif\n"
        "attribute vec4 p; uniform mat4 bones[N]; attribute vec4 w; attribute vec4 idx;\n"
        "struct L { vec3 dir; float k; }; uniform L lt;\n"
        "const float K = 2.0 * 3.0;\n"
        "varying vec4 v_color;\n"
        "void main() {\n"
        "  int i0 = int(idx.x * 2.99);\n"
        "  vec4 s = bones[i0] * p * w.x + bones[1] * p * w.y;\n"
        "  v_color = vec4(SCALE(s.xyz), K) + vec4(lt.dir, lt.k) * 0.0;\n"
        "  gl_Position = s;\n"
        "}\n", "skinning+pp", 1.0f, 0.0f);
    checkVS(
        "attribute vec4 p; varying vec4 v_color;\n"
        "void main() { bool b = p.x < 0.5 && p.y >= 0.25 || !(p.z == p.z); bvec4 m = lessThan(p, vec4(0.5)); v_color = vec4(float(b), float(any(m)), float(all(m)), float(m.y)); mat2 r = mat2(p.x, p.y, p.z, p.w); vec2 q = r * p.xy + p.zw * r; gl_Position = vec4(q, transpose(r)[0]); }\n",
        "bools+mat2", 1.0f, 0.0f);
}

TEST(glsl_vs_errors) {
    const char* bad[] = {
        "void main() { gl_Position = vec4(1.0) }",                                   // missing ;
        "attribute vec4 p; void main() { gl_Position = p + vec3(1.0); }",            // type
        "uniform sampler2D t; varying vec2 u; void main() { gl_Position = texture2D(t, u); }",
        "void main() { gl_Position = undefined_thing; }",
        "attribute vec4 p; void main() { for (int i = 0; i < int(p.x); i++) gl_Position += p; }",
    };
    for (const char* s : bad) {
        char* log = nullptr;
        bool ok = checkShader(STAGE_VERTEX, s, strlen(s), &log);
        CHECK(!ok);
        CHECK(log && strstr(log, "ERROR: 0:") != nullptr);
        free(log);
    }
    // file:line format for the offline tool
    char* log = nullptr;
    size_t size;
    uint8_t* c = buildProgram("void main() {\n gl_Position = x;\n}", 34, nullptr, 0, nullptr, 0, &size, &log, "wave.vert");
    CHECK(!c);
    CHECK(log && strstr(log, "wave.vert:2: error:") != nullptr);
    free(log);
}

// ============================================================================ fragment shader tests

struct TevIn {
    float color[4];
    float tex[4][4];
    float pri[4], sec[4];
};
static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static void tevRun(const CtrHeader* h, const float slots[96][4], const TevIn& in, float out[4], bool* kept) {
    const CtrNode* nodes = (const CtrNode*)((const uint8_t*)h + h->nodesOff);
    float prev[4] = {0, 0, 0, 0}, buf[4], next[4];
    // Citra: stage 0 reads a zero buffer, the buffer color shows from stage 1 on
    for (int i = 0; i < 4; i++) {
        buf[i] = 0;
        next[i] = ((h->fs.bufColor >> (8 * i)) & 0xFF) / 255.0f;
        if (h->fs.bufNode[i] >= 0) next[i] = clamp01(ctrEvalNode(nodes, h->fs.bufNode[i], &slots[0][0]));
    }
    for (uint32_t s = 0; s < h->fs.nstages; s++) {
        const CtrStage& st = h->fs.st[s];
        float cst[4];
        for (int l = 0; l < 4; l++) cst[l] = st.constNode[l] >= 0 ? clamp01(ctrEvalNode(nodes, st.constNode[l], &slots[0][0])) : ((st.color >> (8 * l)) & 0xFF) / 255.0f;
        auto srcv = [&](int sc, float* v) {
            switch (sc) {
                case 0: memcpy(v, in.color, 16); break;
                case 1: memcpy(v, in.pri, 16); break;
                case 2: memcpy(v, in.sec, 16); break;
                case 3: case 4: case 5: case 6: memcpy(v, in.tex[sc - 3], 16); break;
                case 0xD: memcpy(v, buf, 16); break;
                case 0xE: memcpy(v, cst, 16); break;
                default: memcpy(v, prev, 16); break;
            }
        };
        float res[4];
        for (int part = 0; part < 2; part++) {
            uint16_t srcs = part ? st.srcAlpha : st.srcRgb, ops = part ? st.opAlpha : st.opRgb;
            int func = part ? st.funcAlpha : st.funcRgb, scale = part ? st.scaleAlpha : st.scaleRgb;
            float a[3][3];
            for (int q = 0; q < 3; q++) {
                float v[4];
                srcv((srcs >> (4 * q)) & 0xF, v);
                int o = (ops >> (4 * q)) & 0xF;
                for (int l = 0; l < 3; l++) {
                    float x;
                    if (!part) {
                        int sel = o >> 1;   // 0 color, 1 alpha, 2 r, 4 g, 6 b
                        switch (sel) { case 0: x = v[l]; break; case 1: x = v[3]; break; case 2: x = v[0]; break; case 4: x = v[1]; break; case 6: x = v[2]; break; default: x = v[l]; }
                    } else {
                        int sel = o >> 1;   // 0 a, 1 r, 2 g, 3 b
                        x = sel == 0 ? v[3] : v[sel - 1];
                    }
                    a[q][l] = (o & 1) ? 1 - x : x;
                }
            }
            for (int l = 0; l < (part ? 1 : 3); l++) {
                float x = a[0][l], y = a[1][l], z = a[2][l], r = 0;
                switch (func) {
                    case 0: r = x; break; case 1: r = x * y; break; case 2: r = x + y; break; case 3: r = x + y - 0.5f; break;
                    case 4: r = x * z + y * (1 - z); break; case 5: r = x - y; break;
                    case 6: case 7: r = 4 * ((a[0][0] - .5f) * (a[1][0] - .5f) + (a[0][1] - .5f) * (a[1][1] - .5f) + (a[0][2] - .5f) * (a[1][2] - .5f)); break;
                    case 8: r = x * y + z; break; case 9: r = (x + y) * z; break;
                }
                r *= scale == 2 ? 4 : scale == 1 ? 2 : 1;
                res[part ? 3 : l] = clamp01(r);
            }
        }
        // buffer: a write by stage s is visible from stage s + 2 (Citra's model)
        memcpy(buf, next, 16);
        if (s < 4) {
            if (h->fs.bufRgb & (1u << s)) memcpy(next, res, 12);
            if (h->fs.bufAlpha & (1u << s)) next[3] = res[3];
        }
        memcpy(prev, res, 16);
    }
    memcpy(out, prev, 16);
    *kept = true;
    if (h->fs.alphaTest) {
        float ref = h->fs.alphaRefNode >= 0 ? ctrEvalNode(nodes, h->fs.alphaRefNode, &slots[0][0]) : h->fs.alphaRef;
        int a = (int)(clamp01(out[3]) * 255 + 0.5f), r = (int)(clamp01(ref) * 255 + 0.5f);
        switch (h->fs.alphaFunc) {
            case 0: *kept = false; break; case 1: break; case 2: *kept = a == r; break; case 3: *kept = a != r; break;
            case 4: *kept = a < r; break; case 5: *kept = a <= r; break; case 6: *kept = a > r; break; case 7: *kept = a >= r; break;
        }
    }
}

static int g_fsCases = 0;
// Full pipeline: VS in the VM -> outputs -> TEV simulation, against the float reference of both shaders.
static void checkProgram(const char* vs, const char* fs, const char* name, float tol = 0.012f, bool ignoreAlpha = false) {
    char* log = nullptr;
    size_t size = 0;
    uint8_t* ctr = compile(vs, fs, &log, &size);
    CHECK(ctr != nullptr);
    if (!ctr) { std::printf("  in %s\n", name); free(log); return; }
    g_fsCases++;
    if (getenv("GL3DS_TEST_TRACE")) std::printf("  program %s\n", name);
    const CtrHeader* h = (const CtrHeader*)ctr;
    const CtrUniform* U = (const CtrUniform*)(ctr + h->unifOff);
    int bad = 0;
    for (int salt = 1; salt <= 40; salt++) {
        Ref r;
        r.salt = salt; r.range = 1.0f; r.lo = 0.0f;
        if (!runRef(vs, STAGE_VERTEX, &r)) { bad++; break; }
        // fragment reference with the varyings of the vertex reference
        Ref fr;
        fr.salt = salt; fr.range = 1.0f; fr.lo = 0.0f;
        struct Ctx { Ref* vsr; Ref* fsr; } ctx = {&r, &fr};
        {
            Arena A; Strings S; Diag D; jmp_buf jb; D.jb = &jb;
            if (setjmp(jb) == 0) {
                Shader* sh = parseShader(A, S, D, STAGE_FRAGMENT, fs, strlen(fs));
                FloatDomain fd;
                fd.user = &ctx;
                fd.uniformFn = [](void* u, Symbol* s, float* o) { Ref::uniformFn(((Ctx*)u)->fsr, s, o); };
                fd.inputFn = [](void* u, Symbol* s, float* o) {
                    const float* v = ((Ctx*)u)->vsr->find(s->name);
                    int n = typeComps(s->type);
                    for (int i = 0; i < n; i++) o[i] = v ? v[i] : 0;
                    if (s->qual == Q_BUILTIN_IN) for (int i = 0; i < 4; i++) o[i] = 0.25f + 0.1f * i;
                };
                fd.outputFn = [](void* u, Symbol* s, const float* v) { Ref::outputFn(((Ctx*)u)->fsr, s, v); };
                fd.textureFn = refTexFn;
                Eval<FloatDomain> ev(fd, A, D);
                ev.run(sh);
                fr.discarded = fd.discarded;
            } else { std::printf("  fs reference failed: %s", D.log.buf); bad++; }
            static char fnames[16][64];
            for (int i = 0; i < fr.nouts && i < 16; i++) { snprintf(fnames[i], 64, "%s", fr.outs[i].name); fr.outs[i].name = fnames[i]; }
            A.freeAll();
            free(D.log.buf);
        }
        const float* fc = fr.find("gl_FragColor");
        if (!fc) fc = fr.find("fragColor");
        float exp[4] = {0, 0, 0, 0};
        if (fc) for (int i = 0; i < 4; i++) exp[i] = clamp01(fc[i]);
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        t->vm.run();
        TevIn in;
        memset(&in, 0, sizeof(in));
        float col[4] = {0, 0, 0, 1};
        semValue(*t, 2, col);
        for (int i = 0; i < 4; i++) in.color[i] = clamp01(col[i]);
        for (int i = 0; i < 4; i++) in.pri[i] = in.sec[i] = 0.25f + 0.1f * i;
        for (int u = 0; u < 3; u++) {
            const CtrUnit& cu = h->fs.units[u];
            if (cu.kind == UNIT_NONE) continue;
            float tc[4] = {0, 0, 0, 0}, w[4] = {0, 0, 0, 0};
            static const int types[3] = {3, 5, 6};
            semValue(*t, types[cu.coord], tc);
            int n = 2;
            if (cu.kind != UNIT_2D) {
                semValue(*t, 4, w);
                // tc0w shares the texcoord0 register (w lane)
                float reg[4];
                semValue(*t, 3, reg);
                tc[2] = reg[3];
                n = 3;
            }
            if (cu.kind == UNIT_PROJ) { tc[0] /= tc[2]; tc[1] /= tc[2]; n = 2; }
            texFn(samplerUnit(ctrStr(h, U[cu.uniform].name)), tc, n, in.tex[u]);
        }
        float got[4];
        bool kept;
        tevRun(h, t->slots, in, got, &kept);
        bool nearRef = false;
        if (h->fs.alphaTest && h->fs.alphaFunc > 1) {
            float ref = h->fs.alphaRefNode >= 0 ? ctrEvalNode((const CtrNode*)(ctr + h->nodesOff), h->fs.alphaRefNode, &t->slots[0][0]) : h->fs.alphaRef;
            nearRef = fabsf(got[3] - ref) < 2.5f / 255.0f;
        }
        if (nearRef) { }
        else if (kept == fr.discarded) {
            // near the threshold the 8-bit test may differ
            if (bad < 3) std::printf("  %s salt %d: discard mismatch (kept %d, ref discarded %d, a=%g)\n", name, salt, kept, fr.discarded, got[3]);
            bad++;
        } else if (kept) {
            for (int i = 0; i < (ignoreAlpha ? 3 : 4); i++)
                if (!(fabsf(got[i] - exp[i]) <= tol)) { if (bad < 3) std::printf("  %s salt %d: [%d] %g vs %g\n", name, salt, i, got[i], exp[i]); bad++; }
        }
        free(t);
    }
    CHECK_EQ(bad, 0);
    free(ctr);
    free(log);
}

static const char* VS_STD =
    "attribute vec4 a_pos; attribute vec4 a_color; attribute vec2 a_uv; attribute vec2 a_uv2;\n"
    "varying vec4 v_color; varying vec2 v_uv; varying vec2 v_uv2; varying float v_k;\n"
    "void main() { v_color = a_color; v_uv = a_uv; v_uv2 = a_uv2; v_k = a_pos.x; gl_Position = a_pos; }\n";

TEST(glsl_fs_programs) {
    checkProgram(VS_STD, "varying vec4 v_color; void main() { gl_FragColor = v_color; }", "vertex color");
    checkProgram(VS_STD, "precision mediump float; varying vec4 v_color; varying vec2 v_uv; uniform sampler2D tex;\n"
                         "void main() { gl_FragColor = texture2D(tex, v_uv) * v_color; }", "modulate");
    checkProgram(VS_STD, "varying vec2 v_uv; varying vec2 v_uv2; uniform sampler2D a; uniform sampler2D b; uniform float t;\n"
                         "void main() { gl_FragColor = mix(texture2D(a, v_uv), texture2D(b, v_uv2), t); }", "mix uniform");
    checkProgram(VS_STD, "varying vec4 v_color; varying vec2 v_uv; uniform sampler2D a; uniform vec4 tint;\n"
                         "void main() { vec4 c = texture2D(a, v_uv); gl_FragColor = vec4(c.rgb * tint.rgb + v_color.rgb * 0.25, c.a * v_color.a); }", "madd");
    checkProgram(VS_STD, "varying vec4 v_color; varying float v_k; uniform sampler2D a; varying vec2 v_uv;\n"
                         "void main() { vec4 c = texture2D(a, v_uv); gl_FragColor = vec4(c.rgb * v_k, 1.0 - c.a); }", "scalar varying + one minus");
    checkProgram(VS_STD, "varying vec2 v_uv; uniform sampler2D a; uniform float cut;\n"
                         "void main() { vec4 c = texture2D(a, v_uv); if (c.a < cut) discard; gl_FragColor = c; }", "discard uniform");
    checkProgram(VS_STD, "varying vec2 v_uv; uniform sampler2D a;\n"
                         "void main() { vec4 c = texture2D(a, v_uv); if (c.r >= 0.6) discard; gl_FragColor = vec4(c.rgb, 1.0); }", "discard red", 0.012f, true);
    checkProgram(VS_STD, "varying vec2 v_uv; varying vec4 v_color; uniform sampler2D a;\n"
                         "void main() { vec3 n = texture2D(a, v_uv).rgb * 2.0 - 1.0; vec3 l = v_color.rgb * 2.0 - 1.0; float d = dot(n, l); gl_FragColor = vec4(vec3(d), 1.0); }", "dot3 normal map");
    checkProgram(VS_STD, "varying vec2 v_uv; uniform sampler2D a;\n"
                         "void main() { vec4 c = texture2D(a, v_uv); float y = dot(c.rgb, vec3(0.299, 0.587, 0.114)); gl_FragColor = vec4(y, y, y, c.a); }", "luminance dot");
    checkProgram(VS_STD, "uniform vec3 base; uniform float k; varying vec4 v_color;\n"
                         "void main() { vec3 c = clamp(base * k + 0.1, 0.0, 1.0); gl_FragColor = vec4(c * v_color.rgb, 1.0) * 2.0 * 0.5; }", "uniform expressions");
    checkProgram(VS_STD, "varying vec2 v_uv; varying vec2 v_uv2; varying vec4 v_color; uniform sampler2D a; uniform sampler2D b; uniform sampler2D c;\n"
                         "void main() { vec4 x = texture2D(a, v_uv), y = texture2D(b, v_uv2), z = texture2D(c, v_uv); gl_FragColor = (x * y + z * 0.1) * v_color; }", "three units + buffer");
    checkProgram(VS_STD, "#version 300 es\nprecision mediump float; in vec2 v_uv; uniform sampler2D a; out vec4 fragColor;\n"
                         "vec4 tone(vec4 c) { return c * c; }\n"
                         "void main() { fragColor = tone(texture(a, v_uv)); }", "es3 + function");
    checkProgram(VS_STD, "varying vec2 v_uv; uniform sampler2D a; uniform bool useTex; varying vec4 v_color;\n"
                         "void main() { vec4 c = v_color; if (useTex) c *= texture2D(a, v_uv); gl_FragColor = c; }", "uniform branch");
    checkProgram(VS_STD, "varying vec2 v_uv; uniform sampler2D a; uniform vec3 deep;\n"
                         "void main() { vec4 t = texture2D(a, v_uv); gl_FragColor = vec4(mix(deep, t.rgb, 0.6), 1.0); }", "two constants (buffer color)");
}

TEST(glsl_fs_errors) {
    const char* bad[] = {
        "varying vec2 v; void main() { gl_FragColor = vec4(v.x / v.y); }",
        "varying vec4 c; void main() { if (c.r > 0.5) gl_FragColor = c; else gl_FragColor = c * 0.5; }",
        "varying vec4 c; void main() { gl_FragColor = c.bgra; }",
        "varying vec2 v; uniform sampler2D t; void main() { gl_FragColor = texture2D(t, v * v); }",
        "void main() { gl_FragColor = gl_FragCoord; }",
        "varying vec4 c; void main() { gl_FragColor = vec4(floor(c.r)); }",
    };
    for (const char* s : bad) {
        char* log = nullptr;
        bool ok = checkShader(STAGE_FRAGMENT, s, strlen(s), &log);
        CHECK(!ok);
        if (ok) std::printf("  accepted: %s\n", s);
        free(log);
    }
}

// gl3ds_EyeNormal goes out as the PICA normal quaternion (rotation of +Z onto the normal, the
// fixed-function shaders' convention): rotating (0, 0, 1) by it (Citra: v + 2 q.xyz x (q.xyz x v +
// q.w v)) must give the normalized eye normal. It used to go out as -n (the name test matched
// gl3ds_EyePosition's), which lit GLSL fragment-lighting shaders and the texgen variant wrongly.
TEST(glsl_eye_normal_quaternion) {
    const char* vs = "#extension GL_3DS_fragment_lighting : enable\n"
                     "attribute vec4 pos; attribute vec3 nrm;\n"
                     "void main() { gl3ds_EyeNormal = normalize(nrm); gl3ds_EyePosition = pos.xyz; gl_Position = pos; }";
    char* log = nullptr;
    size_t size = 0;
    uint8_t* ctr = compile(vs, nullptr, &log, &size);
    CHECK(ctr != nullptr);
    if (!ctr) { free(log); return; }
    int bad = 0, checked = 0;
    for (int salt = 1; salt <= 20; salt++) {
        Ref r;
        r.salt = salt; r.range = 2.0f; r.lo = -1.0f;
        Target* t = (Target*)calloc(1, sizeof(Target));
        setupTarget(*t, ctr, r);
        // the normal attribute the VM got
        const CtrAttrib* At = (const CtrAttrib*)(ctr + t->h->attrOff);
        float n[3] = {0, 0, 1};
        for (uint32_t i = 0; i < t->h->attrCount; i++)
            if (!strcmp(ctrStr(t->h, At[i].name), "nrm")) memcpy(n, t->vm.in[At[i].reg], 12);
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-3f || n[2] / len < -0.95f) { free(t); continue; }  // degenerate (-Z) keeps the identity
        for (int c = 0; c < 3; c++) n[c] /= len;
        t->vm.run();
        float q[4];
        CHECK(semValue(*t, 1, q));
        // v = (0, 0, 1): c1 = q.xyz x v + q.w v, v' = v + 2 q.xyz x c1
        float c1[3] = {q[1], -q[0], q[3]};
        float v[3] = {2 * (q[1] * c1[2] - q[2] * c1[1]), 2 * (q[2] * c1[0] - q[0] * c1[2]), 1 + 2 * (q[0] * c1[1] - q[1] * c1[0])};
        checked++;
        for (int c = 0; c < 3; c++)
            if (!(fabsf(v[c] - n[c]) <= 5e-3f)) {
                if (bad < 3) std::printf("  salt %d: rotated (0,0,1)[%d] %g vs normal %g\n", salt, c, v[c], n[c]);
                bad++;
            }
        free(t);
    }
    CHECK(checked > 10);
    CHECK_EQ(bad, 0);
    free(ctr);
    free(log);
}

TEST(glsl_counts) { std::printf("  %d vertex shaders, %d programs checked\n", g_vsCases, g_fsCases); }
