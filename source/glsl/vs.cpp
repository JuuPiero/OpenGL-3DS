// GLSL vertex shader -> PICA200 vertex shader code.
//
// The shader is executed abstractly by Eval<VsGen> (functions inlined, loops unrolled, branches
// predicated); every value component is a constant, an input / uniform register component or a
// component of a virtual register. Operations emit instructions into a straight-line IR over
// virtual registers (constant folding, algebraic simplification and CSE on the fly). Then:
// outputs (with the PICA clip-space fix on gl_Position), dead code elimination, retargeting of
// the last write of a varying into its output register, linear-scan allocation of the virtual
// registers onto the 16 temporaries (per component: a vec2 and a vec2 share a register), PICA
// operand rules (one uniform per instruction, inverted forms), encoding and the .shbin.
#include "link.h"
#include "eval.h"
#include "pica_asm.h"
#include <cstdio>
#include <cmath>
#include <new>

namespace glsl {

// ============================================================================ uniform layout

static void layoutRec(Arena& A, Strings& S, const Type& t, const char* name, int* reg, Vec<UniformLeaf>& leaves, CompRef* comps, int* o,
                      bool topArray) {
    char buf[160];
    if (t.array) {
        Type et = elemType(t);
        if (et.base != BT_STRUCT) {
            // one leaf for the whole array of a basic type
            UniformLeaf l;
            l.name = name;
            l.base = et.base;
            l.rows = et.rows;
            l.cols = et.cols;
            l.count = t.array;
            l.stride = et.cols;   // matrices: one register per row... rows == cols for square
            l.first = *reg;
            if (et.cols > 1) l.stride = et.rows;
            leaves.push(A, l);
            for (int e = 0; e < t.array; e++) layoutRec(A, S, et, nullptr, reg, leaves, comps, o, false);
            return;
        }
        for (int e = 0; e < t.array; e++) {
            snprintf(buf, sizeof(buf), "%s[%d]", name, e);
            layoutRec(A, S, et, S.intern(A, buf), reg, leaves, comps, o, false);
        }
        return;
    }
    if (t.base == BT_STRUCT) {
        for (int i = 0; i < t.st->nfields; i++) {
            const Field& f = t.st->fields[i];
            snprintf(buf, sizeof(buf), "%s.%s", name ? name : "", f.name);
            layoutRec(A, S, f.type, name ? S.intern(A, buf) : nullptr, reg, leaves, comps, o, false);
        }
        return;
    }
    if (name) {
        UniformLeaf l;
        l.name = name;
        l.base = t.base;
        l.rows = t.rows;
        l.cols = t.cols;
        l.count = 1;
        l.stride = t.cols > 1 ? t.rows : 1;
        l.first = *reg;
        leaves.push(A, l);
    }
    (void)topArray;
    if (t.cols > 1) {
        // matrix: one register per row; component (c, r) = register base + r, lane c
        for (int c = 0; c < t.cols; c++)
            for (int r = 0; r < t.rows; r++) {
                if (comps) { comps[*o].reg = (uint16_t)(*reg + r); comps[*o].comp = (uint8_t)c; }
                (*o)++;
            }
        *reg += t.rows;
        return;
    }
    for (int i = 0; i < t.rows; i++) {
        if (comps) { comps[*o].reg = (uint16_t)*reg; comps[*o].comp = (uint8_t)i; }
        (*o)++;
    }
    *reg += 1;
}

void layoutUniform(Arena& A, Strings& S, Symbol* s, int* reg, Vec<UniformLeaf>& leaves, CompRef* comps) {
    int o = 0;
    layoutRec(A, S, s->type, s->name, reg, leaves, comps, &o, true);
}

// ============================================================================ IR

enum ValKind : uint8_t { VK_CONST, VK_VREG, VK_INPUT, VK_UNIF };

struct Val {
    uint8_t kind;
    uint8_t comp;
    bool neg;
    uint8_t pad;
    uint16_t reg;
    float f;
};

struct Opnd {
    uint8_t kind;    // VK_VREG / VK_INPUT / VK_UNIF
    uint8_t rel;     // relative addressing (uniforms): 0, 1 = a0.x, 2 = a0.y, 3 = aL
    bool neg;
    uint8_t pad;
    uint16_t reg;
    uint8_t swz[4];  // logical positions -> component of the source (vreg comp / register lane)
};

enum { DST_OUT = 0x10000, DST_A0 = 0x20000 };
enum { IF_POS = 1 };   // operands are positional (DP3/DP4/DPH, scalar ops, CMP, MOVA)

struct Inst {
    uint8_t op, flags, mask, nsrc;
    int dst;
    Opnd src[3];
    uint8_t cmpx, cmpy;
    bool dead;
};

struct VReg {
    uint8_t n;
    int8_t phys;
    uint8_t slot[4];
    int def, last;
    int ndefs, reads;
};

struct MemoEntry {
    uint32_t h;
    int len;
    const uint8_t* key;
    Val* res;
    int n;
};

struct VsGen {
    typedef Val Comp;
    Arena& A;
    Strings& S;
    Diag& D;
    Shader* sh;
    Vec<Inst> code;
    Vec<VReg> vregs;
    // constant pool (registers from 95 down)
    struct PoolReg { float v[4]; int n; };
    PoolReg pool[96];
    int npool = 0;
    int unifTop = 0;          // registers used by uniforms (0..unifTop-1)
    // memo (CSE)
    MemoEntry* memo = nullptr;
    int memoCap = 0, memoCount = 0;
    // outputs captured at the end of evaluation
    struct OutVal { Symbol* sym; Val* v; };
    Vec<OutVal> outs;
    // inputs
    int inputReg[64];
    int line = 0;

    VsGen(Arena& a, Strings& s, Diag& d) : A(a), S(s), D(d) {}

    // ------------------------------------------------------------------ values
    Val k(float f) { Val v; memset(&v, 0, sizeof(v)); v.kind = VK_CONST; v.f = f; return v; }
    bool constant(Val c, float* v) { if (c.kind != VK_CONST) return false; *v = c.f; return true; }
    bool same(Val a, Val b) {
        if (a.kind != b.kind) return false;
        if (a.kind == VK_CONST) return a.f == b.f;
        return a.reg == b.reg && a.comp == b.comp && a.neg == b.neg;
    }
    Val regVal(uint8_t kind, int reg, int comp) { Val v; memset(&v, 0, sizeof(v)); v.kind = kind; v.reg = (uint16_t)reg; v.comp = (uint8_t)comp; return v; }
    Val negv(Val v) { if (v.kind == VK_CONST) v.f = -v.f; else v.neg = !v.neg; return v; }

    int newVreg(int n) {
        VReg r;
        memset(&r, 0, sizeof(r));
        r.n = (uint8_t)n;
        r.phys = -1;
        r.def = -1;
        r.last = -1;
        vregs.push(A, r);
        return vregs.n - 1;
    }

    // ------------------------------------------------------------------ memo
    uint32_t hashKey(const uint8_t* k2, int n) { return hashBytes(k2, (size_t)n); }
    Val* memoFind(const uint8_t* key, int len, int* n) {
        if (!memoCap) return nullptr;
        uint32_t h = hashKey(key, len);
        for (int i = (int)(h & (uint32_t)(memoCap - 1));; i = (i + 1) & (memoCap - 1)) {
            MemoEntry& e = memo[i];
            if (!e.key) return nullptr;
            if (e.h == h && e.len == len && !memcmp(e.key, key, (size_t)len)) { *n = e.n; return e.res; }
        }
    }
    void memoPut(const uint8_t* key, int len, const Val* res, int n) {
        if (memoCount * 2 >= memoCap) {
            int nc = memoCap ? memoCap * 2 : 1024;
            MemoEntry* m = A.arr<MemoEntry>((size_t)nc);
            for (int i = 0; i < memoCap; i++) {
                if (!memo[i].key) continue;
                int j = (int)(memo[i].h & (uint32_t)(nc - 1));
                while (m[j].key) j = (j + 1) & (nc - 1);
                m[j] = memo[i];
            }
            memo = m;
            memoCap = nc;
        }
        uint32_t h = hashKey(key, len);
        int j = (int)(h & (uint32_t)(memoCap - 1));
        while (memo[j].key) j = (j + 1) & (memoCap - 1);
        uint8_t* kc = (uint8_t*)A.alloc((size_t)len);
        memcpy(kc, key, (size_t)len);
        Val* rc = A.arr<Val>((size_t)n);
        memcpy(rc, res, sizeof(Val) * (size_t)n);
        memo[j].h = h;
        memo[j].len = len;
        memo[j].key = kc;
        memo[j].res = rc;
        memo[j].n = n;
        memoCount++;
    }

    // ------------------------------------------------------------------ constants
    Opnd constOpnd(const float* v, int m) {
        Opnd o;
        memset(&o, 0, sizeof(o));
        o.kind = VK_UNIF;
        for (int pass = 0; pass < 2; pass++) {
            for (int r = 0; r < npool; r++) {
                PoolReg& p = pool[r];
                uint8_t sel[4];
                int added = 0;
                bool ok = true;
                float tmp[4];
                memcpy(tmp, p.v, sizeof(tmp));
                int n = p.n;
                for (int j = 0; j < m && ok; j++) {
                    int f = -1;
                    for (int q = 0; q < n; q++) if (tmp[q] == v[j]) { f = q; break; }
                    if (f < 0) {
                        if (pass == 0 || n >= 4) { ok = false; break; }
                        tmp[n] = v[j];
                        f = n++;
                        added++;
                    }
                    sel[j] = (uint8_t)f;
                }
                if (!ok) continue;
                memcpy(p.v, tmp, sizeof(tmp));
                p.n = n;
                (void)added;
                o.reg = (uint16_t)(95 - r);
                for (int j = 0; j < 4; j++) o.swz[j] = j < m ? sel[j] : sel[m - 1];
                return o;
            }
        }
        if (95 - npool < unifTop) D.error(line, "too many uniforms and constants for the 96 PICA uniform registers");
        PoolReg& p = pool[npool++];
        p.n = 0;
        uint8_t sel[4];
        for (int j = 0; j < m; j++) {
            int f = -1;
            for (int q = 0; q < p.n; q++) if (p.v[q] == v[j]) f = q;
            if (f < 0) { p.v[p.n] = v[j]; f = p.n++; }
            sel[j] = (uint8_t)f;
        }
        for (int q = p.n; q < 4; q++) p.v[q] = 0.0f;
        o.reg = (uint16_t)(95 - (npool - 1));
        for (int j = 0; j < 4; j++) o.swz[j] = j < m ? sel[j] : sel[m - 1];
        return o;
    }

    // ------------------------------------------------------------------ operands
    Opnd opnd(const Val* v, int m) {
        bool allConst = true;
        for (int j = 0; j < m; j++) if (v[j].kind != VK_CONST) allConst = false;
        if (allConst) {
            float f[4];
            for (int j = 0; j < m; j++) f[j] = v[j].f;
            return constOpnd(f, m);
        }
        bool same1 = true;
        for (int j = 1; j < m; j++)
            if (v[j].kind != v[0].kind || v[j].reg != v[0].reg || v[j].neg != v[0].neg) same1 = false;
        if (same1) {
            Opnd o;
            memset(&o, 0, sizeof(o));
            o.kind = v[0].kind;
            o.reg = v[0].reg;
            o.neg = v[0].neg;
            for (int j = 0; j < 4; j++) o.swz[j] = v[j < m ? j : m - 1].comp;
            return o;
        }
        return gather(v, m);
    }

    // Builds a fresh vreg from mixed components (masked moves).
    Opnd gather(const Val* v, int m) {
        uint8_t key[1 + 4 * sizeof(Val)];
        key[0] = 0xF0;
        memcpy(key + 1, v, sizeof(Val) * (size_t)m);
        int len = 1 + (int)sizeof(Val) * m;
        int rn = 0;
        Val* hit = memoFind(key, len, &rn);
        int r;
        if (hit) {
            r = hit[0].reg;
        } else {
            r = newVreg(m);
            bool done[4] = {false, false, false, false};
            for (int j = 0; j < m; j++) {
                if (done[j]) continue;
                Val grp[4];
                uint8_t mask = 0;
                for (int q = j; q < m; q++) {
                    bool sameSrc = v[q].kind == v[j].kind &&
                                   (v[j].kind == VK_CONST || (v[q].reg == v[j].reg && v[q].neg == v[j].neg));
                    if (done[q] || !sameSrc) continue;
                    done[q] = true;
                    mask |= (uint8_t)(1u << q);
                }
                // source operand positioned per destination component
                for (int q = 0; q < 4; q++) grp[q] = v[j];
                for (int q = 0; q < m; q++) if (mask & (1u << q)) grp[q] = v[q];
                Opnd s = opnd(grp, m);
                emitRaw(OP_MOV, r, mask, 1, &s, 0);
            }
            Val res = regVal(VK_VREG, r, 0);
            memoPut(key, len, &res, 1);
        }
        Opnd o;
        memset(&o, 0, sizeof(o));
        o.kind = VK_VREG;
        o.reg = (uint16_t)r;
        for (int j = 0; j < 4; j++) o.swz[j] = (uint8_t)(j < m ? j : m - 1);
        return o;
    }

    Opnd toTemp(const Opnd& s) {
        uint8_t key[1 + sizeof(Opnd)];
        key[0] = 0xC0;
        memcpy(key + 1, &s, sizeof(Opnd));
        int rn = 0;
        Val* hit = s.rel ? nullptr : memoFind(key, (int)sizeof(key), &rn);
        int r;
        if (hit) r = hit[0].reg;
        else {
            r = newVreg(4);
            emitRaw(OP_MOV, r, 0xF, 1, &s, 0);
            if (!s.rel) { Val v = regVal(VK_VREG, r, 0); memoPut(key, (int)sizeof(key), &v, 1); }
        }
        Opnd o;
        memset(&o, 0, sizeof(o));
        o.kind = VK_VREG;
        o.reg = (uint16_t)r;
        for (int j = 0; j < 4; j++) o.swz[j] = (uint8_t)j;
        return o;
    }

    // Appends an instruction; enforces "at most one uniform register per instruction".
    void emitRaw(uint8_t op, int dst, uint8_t mask, int nsrc, const Opnd* src, uint8_t flags) {
        Inst in;
        memset(&in, 0, sizeof(in));
        in.op = op;
        in.dst = dst;
        in.mask = mask;
        in.nsrc = (uint8_t)nsrc;
        in.flags = flags;
        for (int i = 0; i < nsrc; i++) in.src[i] = src[i];
        int nu = 0;
        for (int i = 0; i < nsrc; i++) if (in.src[i].kind == VK_UNIF) nu++;
        for (int i = nsrc - 1; i >= 0 && nu > 1; i--)
            if (in.src[i].kind == VK_UNIF) { in.src[i] = toTemp(in.src[i]); nu--; }
        code.push(A, in);
    }

    // One instruction computing m components into a fresh vreg (memoized).
    void emitOp(uint8_t op, int nsrc, const Val* const* srcs, int m, Val* out, uint8_t flags = 0, int resultN = -1) {
        Opnd o[3];
        for (int i = 0; i < nsrc; i++) o[i] = opnd(srcs[i], (flags & IF_POS) ? (op == OP_DP3 ? 3 : op == OP_DP4 || op == OP_DPH ? 4 : 1) : m);
        uint8_t key[4 + 3 * sizeof(Opnd)];
        key[0] = op; key[1] = (uint8_t)m; key[2] = flags; key[3] = (uint8_t)nsrc;
        memcpy(key + 4, o, sizeof(Opnd) * (size_t)nsrc);
        int len = 4 + (int)sizeof(Opnd) * nsrc;
        bool rel = false;
        for (int i = 0; i < nsrc; i++) if (o[i].rel) rel = true;
        int rn = 0;
        Val* hit = rel ? nullptr : memoFind(key, len, &rn);
        if (hit) { for (int j = 0; j < m; j++) out[j] = hit[j]; return; }
        int n = resultN > 0 ? resultN : m;
        int r = newVreg(n);
        emitRaw(op, r, (uint8_t)((1u << n) - 1), nsrc, o, flags);
        for (int j = 0; j < m; j++) out[j] = regVal(VK_VREG, r, (flags & IF_POS) ? 0 : j);
        if (!rel) memoPut(key, len, out, m);
    }

    // ------------------------------------------------------------------ domain operations
    static float fold(int p, float x, float y, float z) {
        switch (p) {
            case P_ADD: return x + y; case P_SUB: return x - y; case P_MUL: return x * y; case P_DIV: return x / y;
            case P_NEG: return -x; case P_MIN: return y < x ? y : x; case P_MAX: return x < y ? y : x; case P_MAD: return x * y + z;
            case P_LT: return x < y; case P_LE: return x <= y; case P_EQ: return x == y; case P_NE: return x != y;
            case P_AND: return x != 0 && y != 0; case P_OR: return x != 0 || y != 0; case P_NOT: return x == 0;
            case P_FLOOR: return floorf(x); case P_RCP: return 1.0f / x; case P_RSQ: return 1.0f / sqrtf(x);
            case P_EX2: return exp2f(x); case P_LG2: return log2f(x); case P_SIN: return sinf(x); case P_COS: return cosf(x);
            case P_ABS: return fabsf(x); case P_SELECT: return x != 0 ? y : z;
        }
        return 0;
    }
    static int nargs(int p) {
        switch (p) {
            case P_NEG: case P_NOT: case P_FLOOR: case P_RCP: case P_RSQ: case P_EX2: case P_LG2: case P_SIN: case P_COS: case P_ABS: return 1;
            case P_MAD: case P_SELECT: return 3;
            default: return 2;
        }
    }
    static bool isK(const Val& v, float f) { return v.kind == VK_CONST && v.f == f; }

    // Simplifies one component; true when no instruction is needed.
    bool simplify(int p, const Val& a, const Val* b, const Val* c, Val* r) {
        int na = nargs(p);
        bool allK = a.kind == VK_CONST && (na < 2 || b->kind == VK_CONST) && (na < 3 || c->kind == VK_CONST);
        if (allK) { *r = k(fold(p, a.f, na > 1 ? b->f : 0, na > 2 ? c->f : 0)); return true; }
        switch (p) {
            case P_NEG: *r = negv(a); return true;
            case P_ADD:
                if (isK(*b, 0)) { *r = a; return true; }
                if (isK(a, 0)) { *r = *b; return true; }
                break;
            case P_SUB:
                if (isK(*b, 0)) { *r = a; return true; }
                if (isK(a, 0)) { *r = negv(*b); return true; }
                if (same(a, *b)) { *r = k(0); return true; }
                break;
            case P_MUL:
                if (isK(*b, 1)) { *r = a; return true; }
                if (isK(a, 1)) { *r = *b; return true; }
                if (isK(*b, -1)) { *r = negv(a); return true; }
                if (isK(a, -1)) { *r = negv(*b); return true; }
                if (isK(a, 0) || isK(*b, 0)) { *r = k(0); return true; }
                break;
            case P_MAD:
                if (isK(a, 0) || isK(*b, 0)) { *r = *c; return true; }
                break;
            case P_AND:
                if (isK(*b, 1)) { *r = a; return true; }
                if (isK(a, 1)) { *r = *b; return true; }
                if (isK(a, 0) || isK(*b, 0)) { *r = k(0); return true; }
                if (same(a, *b)) { *r = a; return true; }
                break;
            case P_OR:
                if (isK(*b, 0)) { *r = a; return true; }
                if (isK(a, 0)) { *r = *b; return true; }
                if (isK(a, 1) || isK(*b, 1)) { *r = k(1); return true; }
                break;
            case P_SELECT:
                if (a.kind == VK_CONST) { *r = a.f != 0 ? *b : *c; return true; }
                if (same(*b, *c)) { *r = *b; return true; }
                if (isK(*b, 1) && isK(*c, 0)) { *r = a; return true; }
                break;
            case P_MIN: case P_MAX:
                if (same(a, *b)) { *r = a; return true; }
                break;
            default: break;
        }
        return false;
    }

    void op(int p, int n, Val* r, const Val* a, const Val* b, const Val* c) {
        int idx[4], m = 0;
        for (int i = 0; i < n; i++) {
            if (simplify(p, a[i], b ? &b[i] : nullptr, c ? &c[i] : nullptr, &r[i])) continue;
            idx[m++] = i;
        }
        if (!m) return;
        Val A2[4], B2[4], C2[4], R2[4];
        memset(A2, 0, sizeof(A2)); memset(B2, 0, sizeof(B2)); memset(C2, 0, sizeof(C2));
        for (int j = 0; j < m; j++) {
            A2[j] = a[idx[j]];
            if (b) B2[j] = b[idx[j]];
            if (c) C2[j] = c[idx[j]];
        }
        prim(p, m, R2, A2, B2, C2);
        for (int j = 0; j < m; j++) r[idx[j]] = R2[j];
    }

    void ops(int p, int m, Val* r, const Val* a, const Val* b = nullptr, const Val* c = nullptr) { op(p, m, r, a, b, c); }
    void splat(Val v, int m, Val* r) { for (int j = 0; j < m; j++) r[j] = v; }

    void scalarOp(uint8_t pop, int m, Val* r, const Val* a) {
        // all components equal: one instruction, broadcast
        bool allSame = true;
        for (int j = 1; j < m; j++) if (!same(a[j], a[0])) allSame = false;
        uint8_t key[2 + 4 * sizeof(Val)];
        key[0] = 0xE0;
        key[1] = pop;
        memcpy(key + 2, a, sizeof(Val) * (size_t)m);
        int len = 2 + (int)sizeof(Val) * m, rn = 0;
        Val* hit = memoFind(key, len, &rn);
        if (hit && rn == m) { for (int j = 0; j < m; j++) r[j] = hit[j]; return; }
        if (allSame) {
            const Val* s[1] = {a};
            Val one;
            emitOp(pop, 1, s, 1, &one, IF_POS, 1);
            for (int j = 0; j < m; j++) r[j] = one;
        } else {
            int v = newVreg(m);
            for (int j = 0; j < m; j++) {
                Opnd s = opnd(&a[j], 1);
                emitRaw(pop, v, (uint8_t)(1u << j), 1, &s, IF_POS);
                r[j] = regVal(VK_VREG, v, j);
            }
        }
        memoPut(key, len, r, m);
    }

    void prim(int p, int m, Val* r, const Val* a, const Val* b, const Val* c) {
        Val t[4], u[4], w[4];
        switch (p) {
            case P_ADD: { const Val* s[2] = {a, b}; emitOp(OP_ADD, 2, s, m, r); return; }
            case P_SUB: { for (int j = 0; j < m; j++) t[j] = negv(b[j]); const Val* s[2] = {a, t}; emitOp(OP_ADD, 2, s, m, r); return; }
            case P_MUL: { const Val* s[2] = {a, b}; emitOp(OP_MUL, 2, s, m, r); return; }
            case P_MAD: { const Val* s[3] = {a, b, c}; emitOp(OP_MAD, 3, s, m, r); return; }
            case P_MIN: { const Val* s[2] = {a, b}; emitOp(OP_MIN, 2, s, m, r); return; }
            case P_MAX: { const Val* s[2] = {a, b}; emitOp(OP_MAX, 2, s, m, r); return; }
            case P_DIV: {
                bool allK = true;
                for (int j = 0; j < m; j++) if (b[j].kind != VK_CONST) allK = false;
                if (allK) { for (int j = 0; j < m; j++) t[j] = k(1.0f / b[j].f); }
                else scalarOp(OP_RCP, m, t, b);
                ops(P_MUL, m, r, a, t);
                return;
            }
            case P_LT: { const Val* s[2] = {a, b}; emitOp(OP_SLT, 2, s, m, r); return; }
            case P_LE: { const Val* s[2] = {b, a}; emitOp(OP_SGE, 2, s, m, r); return; }
            case P_EQ: {
                const Val* s1[2] = {a, b}; emitOp(OP_SGE, 2, s1, m, t);
                const Val* s2[2] = {b, a}; emitOp(OP_SGE, 2, s2, m, u);
                ops(P_MUL, m, r, t, u);
                return;
            }
            case P_NE: {
                const Val* s1[2] = {a, b}; emitOp(OP_SLT, 2, s1, m, t);
                const Val* s2[2] = {b, a}; emitOp(OP_SLT, 2, s2, m, u);
                ops(P_MAX, m, r, t, u);
                return;
            }
            case P_AND: ops(P_MUL, m, r, a, b); return;
            case P_OR: ops(P_MAX, m, r, a, b); return;
            case P_NOT: splat(k(1), m, t); for (int j = 0; j < m; j++) u[j] = negv(a[j]); ops(P_ADD, m, r, t, u); return;
            case P_FLOOR: { const Val* s[1] = {a}; emitOp(OP_FLR, 1, s, m, r); return; }
            case P_RCP: scalarOp(OP_RCP, m, r, a); return;
            case P_RSQ: scalarOp(OP_RSQ, m, r, a); return;
            case P_EX2: scalarOp(OP_EX2, m, r, a); return;
            case P_LG2: scalarOp(OP_LG2, m, r, a); return;
            case P_ABS: for (int j = 0; j < m; j++) t[j] = negv(a[j]); ops(P_MAX, m, r, a, t); return;
            case P_SIN: case P_COS: trig(p == P_SIN, m, r, a); return;
            case P_SELECT: {
                // r = b * cond + c * (1 - cond)   (exact for cond in {0, 1}, 0 * inf = 0 on the PICA)
                bool bk = true, ck = true;
                for (int j = 0; j < m; j++) { if (b[j].kind != VK_CONST) bk = false; if (c[j].kind != VK_CONST) ck = false; }
                if (bk && ck) {
                    for (int j = 0; j < m; j++) t[j] = k(b[j].f - c[j].f);
                    ops(P_MAD, m, r, a, t, c);
                    return;
                }
                bool c0 = true, b0 = true;
                for (int j = 0; j < m; j++) { if (!isK(c[j], 0)) c0 = false; if (!isK(b[j], 0)) b0 = false; }
                if (c0) { ops(P_MUL, m, r, b, a); return; }
                ops(P_NOT, m, t, a);
                if (b0) { ops(P_MUL, m, r, c, t); return; }
                ops(P_MUL, m, u, c, t);
                ops(P_MAD, m, r, b, a, u);
                (void)w;
                return;
            }
        }
        D.error(line, "internal: primitive %d", p);
    }

    // cos(x) = sin(pi/2 v), v = |4 fract(x / 2pi) - 2| - 1 (a triangle wave in [-1, 1]);
    // sin(x) = cos(x - pi/2). Odd Taylor polynomial of degree 9 in v: |error| < 4e-6.
    void trig(bool isSin, int m, Val* r, const Val* x) {
        Val t[4], u[4], kk[4], v2[4], p[4];
        memset(kk, 0, sizeof(kk));
        memset(u, 0, sizeof(u));
        splat(k(0.15915494f), m, kk);
        splat(k(isSin ? -0.25f : 0.0f), m, u);
        ops(P_MAD, m, t, x, kk, u);                       // turns
        ops(P_FLOOR, m, u, t);
        ops(P_SUB, m, t, t, u);                           // fract
        splat(k(4.0f), m, kk);
        splat(k(-2.0f), m, u);
        ops(P_MAD, m, t, t, kk, u);                       // 4u - 2
        ops(P_ABS, m, t, t);
        splat(k(-1.0f), m, u);
        ops(P_ADD, m, t, t, u);                           // v
        ops(P_MUL, m, v2, t, t);
        static const float c[5] = {1.5707963f, -0.6459641f, 0.0796926f, -0.0046817f, 0.00016044f};
        splat(k(c[4]), m, p);
        for (int i = 3; i >= 0; i--) {
            splat(k(c[i]), m, kk);
            ops(P_MAD, m, p, p, v2, kk);
        }
        ops(P_MUL, m, r, p, t);
    }

    void dots(int count, int n, Val* r, const Val* const* as, const Val* b) {
        // constant rows / vectors fold
        bool bK = true;
        for (int j = 0; j < n; j++) if (b[j].kind != VK_CONST) bK = false;
        uint8_t key[3 + 5 * 4 * sizeof(Val)];
        key[0] = 0xD0; key[1] = (uint8_t)count; key[2] = (uint8_t)n;
        int len = 3;
        for (int i = 0; i < count; i++) { memcpy(key + len, as[i], sizeof(Val) * (size_t)n); len += (int)sizeof(Val) * n; }
        memcpy(key + len, b, sizeof(Val) * (size_t)n);
        len += (int)sizeof(Val) * n;
        int rn = 0;
        Val* hit = memoFind(key, len, &rn);
        if (hit) { for (int i = 0; i < count; i++) r[i] = hit[i]; return; }
        int v = -1;
        for (int i = 0; i < count; i++) {
            const Val* a = as[i];
            bool aK = true;
            for (int j = 0; j < n; j++) if (a[j].kind != VK_CONST) aK = false;
            if (aK && bK) {
                float s = 0;
                for (int j = 0; j < n; j++) s += a[j].f * b[j].f;
                r[i] = k(s);
                continue;
            }
            // zero terms reduce the size (e.g. a constant row with zeros)
            if (n == 1) { Val t; op(P_MUL, 1, &t, a, b, nullptr); r[i] = t; continue; }
            if (n == 2) {
                Val t, u;
                op(P_MUL, 1, &t, a + 1, b + 1, nullptr);
                op(P_MAD, 1, &u, a, b, &t);
                r[i] = u;
                continue;
            }
            if (v < 0) v = newVreg(count);
            uint8_t opc = n == 3 ? OP_DP3 : OP_DP4;
            Opnd s[2];
            if (n == 4 && isK(a[3], 1) && !isK(b[3], 1)) {
                opc = OP_DPH;
                s[0] = opnd(a, 3);
                s[1] = opnd(b, 4);
            } else if (n == 4 && isK(b[3], 1)) {
                opc = OP_DPH;
                s[0] = opnd(b, 3);
                s[1] = opnd(a, 4);
            } else {
                s[0] = opnd(a, n);
                s[1] = opnd(b, n);
            }
            emitRaw(opc, v, (uint8_t)(1u << i), 2, s, IF_POS);
            r[i] = regVal(VK_VREG, v, i);
        }
        memoPut(key, len, r, count);
    }

    void texture(int, Symbol*, const Val*, int, const Val*, Val*, int ln) { D.error(ln, "texture lookups are not available in PICA vertex shaders"); }
    void discard(Val, int ln) { D.error(ln, "discard in a vertex shader"); }

    // Dynamic index into a uniform array: MOVA + relative addressing.
    bool uniformIndex(Symbol* arr, int elemComps, Val index, int off, int n, Val* out, int ln) {
        Binding0* b = (Binding0*)arr->binding;
        if (!b) return false;
        int stride = elemRegs(elemType(arr->type));
        if (stride <= 0) return false;
        // element 0 registers of the needed components
        if (stride > 1) { Val ks = k((float)stride), si; op(P_MUL, 1, &si, &index, &ks, nullptr); index = si; }
        Opnd io = opnd(&index, 1);
        emitRaw(OP_MOVA, DST_A0, 1, 1, &io, IF_POS);
        int regs[16], nregs = 0, vreg[16];
        for (int j = 0; j < n; j++) {
            Val c = b->c[off + j];
            if (c.kind != VK_UNIF) return false;
            int q = 0;
            for (; q < nregs; q++) if (regs[q] == c.reg) break;
            if (q == nregs) {
                regs[nregs] = c.reg;
                Opnd s;
                memset(&s, 0, sizeof(s));
                s.kind = VK_UNIF;
                s.reg = c.reg;
                s.rel = 1;
                for (int z = 0; z < 4; z++) s.swz[z] = (uint8_t)z;
                vreg[nregs] = newVreg(4);
                emitRaw(OP_MOV, vreg[nregs], 0xF, 1, &s, 0);
                nregs++;
            }
            out[j] = regVal(VK_VREG, vreg[q], c.comp);
        }
        (void)elemComps;
        (void)ln;
        return true;
    }
    struct Binding0 { Val* c; int n; };   // prefix of Eval<VsGen>::Binding
    static int elemRegs(const Type& t) {
        if (t.base == BT_STRUCT) {
            int n = 0;
            for (int i = 0; i < t.st->nfields; i++) n += elemRegs(t.st->fields[i].type) * (t.st->fields[i].type.array ? t.st->fields[i].type.array : 1);
            return n;
        }
        return t.cols > 1 ? t.rows : 1;
    }

    // uniform / input / output binding
    CompRef* compScratch = nullptr;
    Vec<UniformLeaf>* leaves = nullptr;
    void bindUniform(Symbol* s, Val* out) {
        int n = typeComps(s->type);
        if (!s->used) {
            for (int i = 0; i < n; i++) out[i] = k(0);
            return;
        }
        CompRef* refs = A.arr<CompRef>((size_t)n);
        int reg = unifTop;
        layoutUniform(A, S, s, &reg, *leaves, refs);
        if (reg > 96 - npool - 1) D.error(s->line, "uniforms need more than the 96 PICA float registers");
        unifTop = reg;
        for (int i = 0; i < n; i++) out[i] = regVal(VK_UNIF, refs[i].reg, refs[i].comp);
    }
    void bindInput(Symbol* s, Val* out) {
        int r = s->index;
        int n = typeComps(s->type);
        if (r < 0) {
            for (int i = 0; i < n; i++) out[i] = k(0);
            return;
        }
        Type t = s->type;
        for (int c = 0; c < t.cols; c++)
            for (int i = 0; i < t.rows; i++) out[c * t.rows + i] = regVal(VK_INPUT, r + c, i);
    }
    void output(Symbol* s, const Val* v) {
        OutVal o;
        o.sym = s;
        int n = typeComps(s->type);
        o.v = A.arr<Val>((size_t)n);
        memcpy(o.v, v, sizeof(Val) * (size_t)n);
        outs.push(A, o);
    }
    Val* outputOf(const char* name) {
        for (int i = 0; i < outs.n; i++) if (!strcmp(outs[i].sym->name, name)) return outs[i].v;
        return nullptr;
    }
};

// ============================================================================ backend

struct Backend {
    VsGen& g;
    Arena& A;
    Diag& D;
    Backend(VsGen& gen) : g(gen), A(gen.A), D(gen.D) {}

    // dead code elimination (straight-line code: one backward pass)
    void dce() {
        uint8_t* live = (uint8_t*)A.alloc((size_t)g.vregs.n + 1);
        for (int i = g.code.n - 1; i >= 0; i--) {
            Inst& in = g.code[i];
            bool l = in.dst >= DST_OUT || live[in.dst];
            in.dead = !l;
            if (!l) continue;
            for (int s = 0; s < in.nsrc; s++) if (in.src[s].kind == VK_VREG) live[in.src[s].reg] = 1;
        }
    }

    void countUses() {
        for (int v = 0; v < g.vregs.n; v++) { g.vregs[v].ndefs = 0; g.vregs[v].reads = 0; g.vregs[v].def = -1; g.vregs[v].last = -1; }
        for (int i = 0; i < g.code.n; i++) {
            Inst& in = g.code[i];
            if (in.dead) continue;
            if (in.dst < DST_OUT) {
                VReg& r = g.vregs[in.dst];
                if (r.def < 0) r.def = i;
                r.ndefs++;
                if (r.last < i) r.last = i;   // a write keeps the register until then
            }
            for (int s = 0; s < in.nsrc; s++)
                if (in.src[s].kind == VK_VREG) {
                    VReg& r = g.vregs[in.src[s].reg];
                    r.reads++;
                    r.last = i;
                }
        }
    }

    // mov o.mask, v.swz where v is written by one instruction and read only here: write o directly
    void retarget() {
        countUses();
        for (int i = 0; i < g.code.n; i++) {
            Inst& mv = g.code[i];
            if (mv.dead || mv.op != OP_MOV || mv.dst < DST_OUT || mv.dst >= DST_A0) continue;
            const Opnd& s = mv.src[0];
            if (s.kind != VK_VREG || s.neg) continue;
            VReg& r = g.vregs[s.reg];
            if (r.ndefs != 1 || r.reads != 1) continue;
            Inst& df = g.code[r.def];
            if (df.dst != (int)s.reg || df.mask != (uint8_t)((1u << r.n) - 1)) continue;
            Inst nd = df;
            nd.dst = mv.dst;
            nd.mask = mv.mask;
            if (!(df.flags & IF_POS)) {
                for (int q = 0; q < df.nsrc; q++)
                    for (int slot = 0; slot < 4; slot++)
                        if (mv.mask & (1u << slot)) nd.src[q].swz[slot] = df.src[q].swz[s.swz[slot]];
            } else {
                // broadcast result: every written slot must read the single component
                bool ok = true;
                for (int slot = 0; slot < 4; slot++) if ((mv.mask & (1u << slot)) && s.swz[slot] != 0) ok = false;
                if (!ok || r.n != 1) continue;
            }
            // the defining instruction moves to the position of the mov (its sources are still
            // live there since they are read later than the definition or at it)
            df.dead = true;
            mv = nd;
        }
    }

    // linear scan over vregs, component slots
    void allocate() {
        countUses();
        uint8_t freeMask[16];
        for (int r = 0; r < 16; r++) freeMask[r] = 0xF;
        // vregs ending at each instruction
        int nv = g.vregs.n;
        int* endAt = (int*)A.alloc(sizeof(int) * (size_t)(nv + 1));
        int* nextEnd = (int*)A.alloc(sizeof(int) * (size_t)(nv + 1));
        int* head = (int*)A.alloc(sizeof(int) * (size_t)(g.code.n + 1));
        for (int i = 0; i <= g.code.n; i++) head[i] = -1;
        for (int v = 0; v < nv; v++) {
            endAt[v] = g.vregs[v].last;
            if (g.vregs[v].def >= 0 && endAt[v] >= 0) { nextEnd[v] = head[endAt[v]]; head[endAt[v]] = v; }
        }
        int maxLive = 0;
        for (int i = 0; i < g.code.n; i++) {
            Inst& in = g.code[i];
            if (in.dead) continue;
            // free vregs whose last use was before this instruction
            if (i > 0)
                for (int v = head[i - 1]; v >= 0; v = nextEnd[v]) release(g.vregs[v], freeMask);
            if (in.dst < DST_OUT) {
                VReg& r = g.vregs[in.dst];
                if (r.phys < 0) {
                    int best = -1, bestFree = 5;
                    for (int p = 0; p < 16; p++) {
                        int f = popcount(freeMask[p]);
                        if (f >= r.n && f < bestFree) { best = p; bestFree = f; }
                    }
                    if (best < 0) D.error(0, "vertex shader needs more than the 16 PICA temporary registers (simplify the shader)");
                    r.phys = (int8_t)best;
                    int k2 = 0;
                    for (int s = 0; s < 4 && k2 < r.n; s++)
                        if (freeMask[best] & (1u << s)) { r.slot[k2++] = (uint8_t)s; freeMask[best] &= (uint8_t)~(1u << s); }
                    int used = 0;
                    for (int p = 0; p < 16; p++) used += freeMask[p] != 0xF;
                    if (used > maxLive) maxLive = used;
                }
            }
        }
    }
    static int popcount(uint8_t m) { return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1) + ((m >> 3) & 1); }
    void release(VReg& r, uint8_t* freeMask) {
        if (r.phys < 0) return;
        for (int k2 = 0; k2 < r.n; k2++) freeMask[r.phys] |= (uint8_t)(1u << r.slot[k2]);
    }

    uint8_t physSel(const Opnd& o, int logical) {
        if (o.kind == VK_VREG) return g.vregs[o.reg].slot[logical];
        return (uint8_t)logical;
    }
    uint8_t physReg(const Opnd& o) {
        switch (o.kind) {
            case VK_VREG: return (uint8_t)(REG_TEMP + g.vregs[o.reg].phys);
            case VK_INPUT: return (uint8_t)(REG_IN + o.reg);
            default: return (uint8_t)(REG_UNIF + o.reg);
        }
    }

    void lower(Vec<PInst>& out) {
        for (int i = 0; i < g.code.n; i++) {
            Inst& in = g.code[i];
            if (in.dead) continue;
            PInst p;
            memset(&p, 0, sizeof(p));
            p.op = in.op;
            uint8_t slots[4] = {0, 1, 2, 3};
            if (in.dst >= DST_A0) {
                p.dst = 0;
            } else if (in.dst >= DST_OUT) {
                p.dst = (uint8_t)(in.dst - DST_OUT);
            } else {
                VReg& r = g.vregs[in.dst];
                p.dst = (uint8_t)(REG_TEMP + r.phys);
                for (int k2 = 0; k2 < r.n; k2++) slots[k2] = r.slot[k2];
            }
            uint8_t mask = 0;
            for (int c = 0; c < 4; c++) if (in.mask & (1u << c)) mask |= (uint8_t)(8u >> slots[c]);
            if (in.dst >= DST_A0) mask = 8;
            p.mask = mask;
            for (int s = 0; s < in.nsrc; s++) {
                const Opnd& o = in.src[s];
                uint8_t sw[4];
                if (in.flags & IF_POS) {
                    for (int q = 0; q < 4; q++) sw[q] = physSel(o, o.swz[q]);
                } else {
                    // position slot[c] reads logical swizzle c
                    uint8_t def = physSel(o, o.swz[0]);
                    for (int q = 0; q < 4; q++) sw[q] = def;
                    for (int c = 0; c < 4; c++) if (in.mask & (1u << c)) sw[slots[c]] = physSel(o, o.swz[c]);
                }
                p.src[s] = physReg(o);
                p.swz[s] = swzByte(sw);
                p.neg[s] = o.neg;
                if (o.kind == VK_UNIF && o.rel) p.idx = o.rel;
            }
            // operand forms: the 7-bit field is src1 (src2 for the inverted forms / MAD)
            bool u0 = in.nsrc > 0 && in.src[0].kind == VK_UNIF, u1 = in.nsrc > 1 && in.src[1].kind == VK_UNIF;
            switch (p.op) {
                case OP_ADD: case OP_MUL: case OP_MAX: case OP_MIN: case OP_DP3: case OP_DP4:
                    if (u1 && !u0) swapSrc(p, 0, 1);
                    break;
                case OP_SGE: if (u1) p.op = OP_SGEI; break;
                case OP_SLT: if (u1) p.op = OP_SLTI; break;
                case OP_DPH: if (u1) p.op = OP_DPHI; break;
                case OP_MAD: {
                    bool u2 = in.src[2].kind == VK_UNIF;
                    if (u0) swapSrc(p, 0, 1);
                    if (u2) p.op = OP_MADI;
                    break;
                }
                default: break;
            }
            out.push(A, p);
        }
        PInst e;
        memset(&e, 0, sizeof(e));
        e.op = OP_END;
        out.push(A, e);
    }
    static void swapSrc(PInst& p, int a, int b) {
        uint8_t t = p.src[a]; p.src[a] = p.src[b]; p.src[b] = t;
        t = p.swz[a]; p.swz[a] = p.swz[b]; p.swz[b] = t;
        t = p.neg[a]; p.neg[a] = p.neg[b]; p.neg[b] = t;
    }
};

// ============================================================================ driver

static uint8_t semGroup(uint8_t sem, uint8_t* slot) {
    // groups: 0 pos, 1 color, 2 tc0 (+w), 3 tc1, 4 tc2, 5 nq, 6 view
    if (sem <= 3) { *slot = sem; return 0; }
    if (sem >= SEM_NQ && sem < SEM_NQ + 4) { *slot = (uint8_t)(sem - SEM_NQ); return 5; }
    if (sem >= SEM_COLOR && sem < SEM_COLOR + 4) { *slot = (uint8_t)(sem - SEM_COLOR); return 1; }
    if (sem == SEM_TC0 || sem == SEM_TC0 + 1) { *slot = (uint8_t)(sem - SEM_TC0); return 2; }
    if (sem == SEM_TC0W) { *slot = 3; return 2; }
    if (sem == SEM_TC1 || sem == SEM_TC1 + 1) { *slot = (uint8_t)(sem - SEM_TC1); return 3; }
    if (sem == SEM_TC2 || sem == SEM_TC2 + 1) { *slot = (uint8_t)(sem - SEM_TC2); return 4; }
    if (sem >= SEM_VIEW && sem < SEM_VIEW + 3) { *slot = (uint8_t)(sem - SEM_VIEW); return 6; }
    *slot = 0;
    return 0xFF;
}

void defaultRoutes(Arena& A, Shader* vs, Vec<VaryingRoute>& routes) {
    // fragment lighting outputs written by the vertex shader
    if (vs->builtins[BV_3DS_EYENORMAL])
        for (int c = 0; c < 4; c++) { VaryingRoute r = {"gl3ds_EyeNormal", (uint8_t)c, (uint8_t)(SEM_NQ + c)}; routes.push(A, r); }
    if (vs->builtins[BV_3DS_EYEPOSITION])
        for (int c = 0; c < 3; c++) { VaryingRoute r = {"gl3ds_EyePosition", (uint8_t)c, (uint8_t)(SEM_VIEW + c)}; routes.push(A, r); }
    int tc = 0;
    bool color = false;
    for (int i = 0; i < vs->varyings.n; i++) {
        Symbol* v = vs->varyings[i];
        char low[64];
        size_t n = strlen(v->name);
        if (n > 63) n = 63;
        for (size_t j = 0; j < n; j++) low[j] = (char)(v->name[j] | ((v->name[j] >= 'A' && v->name[j] <= 'Z') ? 32 : 0));
        low[n] = 0;
        if (!color && (strstr(low, "color") || strstr(low, "colour") || strstr(low, "col"))) {
            color = true;
            for (int c = 0; c < v->type.rows; c++) { VaryingRoute r = {v->name, (uint8_t)c, (uint8_t)(SEM_COLOR + c)}; routes.push(A, r); }
            continue;
        }
        if (tc >= 3) continue;
        uint8_t base = tc == 0 ? SEM_TC0 : tc == 1 ? SEM_TC1 : SEM_TC2;
        for (int c = 0; c < v->type.rows && c < 2; c++) { VaryingRoute r = {v->name, (uint8_t)c, (uint8_t)(base + c)}; routes.push(A, r); }
        if (tc == 0 && v->type.rows >= 3) { VaryingRoute r = {v->name, 2, SEM_TC0W}; routes.push(A, r); }
        tc++;
    }
}

void compileVertex(Arena& A, Strings& S, Diag& D, Shader* vs, const VaryingRoute* routes, int nroutes,
                   const AttribBinding* bindings, int nbindings, VsResult* out) {
    VsGen* g = A.make<VsGen>();
    new (g) VsGen(A, S, D);
    g->sh = vs;
    g->leaves = &out->uniforms;
    // attribute registers: explicit bindings / layout(location), then declaration order
    uint32_t taken = 0;
    for (int i = 0; i < vs->attributes.n; i++) {
        Symbol* a = vs->attributes[i];
        int want = a->index;  // layout(location) or -1
        for (int b = 0; b < nbindings; b++) if (!strcmp(bindings[b].name, a->name)) want = bindings[b].index;
        a->index = -1;
        if (!a->used) continue;
        int regs = a->type.cols;
        if (want >= 0) {
            if (want + regs > 16) D.error(a->line, "attribute '%s': location %d out of range", a->name, want);
            for (int r = 0; r < regs; r++) {
                if (taken & (1u << (want + r))) D.error(a->line, "attribute '%s': location %d is taken", a->name, want);
                taken |= 1u << (want + r);
            }
            a->index = want;
        }
    }
    for (int i = 0; i < vs->attributes.n; i++) {
        Symbol* a = vs->attributes[i];
        if (!a->used || a->index >= 0) continue;
        int regs = a->type.cols;
        int r = 0;
        for (; r + regs <= 16; r++) {
            bool ok = true;
            for (int q = 0; q < regs; q++) if (taken & (1u << (r + q))) ok = false;
            if (ok) break;
        }
        if (r + regs > 16) D.error(a->line, "too many attributes (16 PICA input registers)");
        for (int q = 0; q < regs; q++) taken |= 1u << (r + q);
        a->index = r;
    }
    for (int i = 0; i < vs->attributes.n; i++) {
        Symbol* a = vs->attributes[i];
        if (a->index < 0) continue;
        CtrAttrib e;
        memset(&e, 0, sizeof(e));
        e.reg = (uint16_t)a->index;
        e.regs = (uint8_t)a->type.cols;
        e.rows = a->type.rows;
        out->attribs.push(A, e);
        out->attribNames.push(A, a->name);
    }

    // abstract execution
    Eval<VsGen> ev(*g, A, D);
    ev.run(vs);

    // ------------------------------------------------------------------ outputs
    // the clip-space fix uniform: (sx, sy, rx, ry): x' = sx x + rx y, y' = sy y + ry x
    int clipReg = g->unifTop++;
    if (clipReg >= 96 - g->npool) D.error(0, "too many uniforms (96 PICA float registers)");
    out->clipFixReg = clipReg;
    Val pos[4];
    Val* gp = vs->builtins[BV_POSITION] ? g->outputOf("gl_Position") : nullptr;
    for (int i = 0; i < 4; i++) pos[i] = gp ? gp[i] : g->k(i == 3 ? 1.0f : 0.0f);
    {
        Val u[4];
        for (int i = 0; i < 4; i++) u[i] = g->regVal(VK_UNIF, clipReg, i);
        Val t[2];
        Val pxy[2] = {pos[0], pos[1]}, uxy[2] = {u[0], u[1]};
        const Val* s1[2] = {pxy, uxy};
        g->emitOp(OP_MUL, 2, s1, 2, t);
        Opnd m[3];
        Val pyx[2] = {pos[1], pos[0]}, uzw[2] = {u[2], u[3]};
        m[0] = g->opnd(pyx, 2);
        m[1] = g->opnd(uzw, 2);
        m[2] = g->opnd(t, 2);
        g->emitRaw(OP_MAD, DST_OUT + 0, 0x3, 3, m, 0);
        Val zr[4] = {g->k(0), g->k(0), g->k(0.5f), g->k(-0.5f)};
        Opnd d4[2];
        d4[0] = g->opnd(zr, 4);
        d4[1] = g->opnd(pos, 4);
        g->emitRaw(OP_DP4, DST_OUT + 0, 0x4, 2, d4, IF_POS);
        Val pw[4] = {pos[3], pos[3], pos[3], pos[3]};
        Opnd w = g->opnd(pw, 4);
        g->emitRaw(OP_MOV, DST_OUT + 0, 0x8, 1, &w, 0);
    }
    // semantic groups
    Val grp[7][4];
    bool has[7][4];
    memset(has, 0, sizeof(has));
    for (int r = 0; r < nroutes; r++) {
        const VaryingRoute& rt = routes[r];
        uint8_t slot;
        uint8_t gi = semGroup(rt.sem, &slot);
        if (gi == 0xFF || gi == 0) continue;
        Val* src = nullptr;
        Val tmp[4];
        if (!strcmp(rt.name, "gl3ds_EyeNormal") || !strcmp(rt.name, "gl3ds_EyePosition")) {
            bool isN = !strcmp(rt.name, "gl3ds_EyeNormal");  // (was name[6] == 'N': always false, the normal went out as -n)
            Symbol* bs = vs->builtins[isN ? BV_3DS_EYENORMAL : BV_3DS_EYEPOSITION];
            if (!bs) D.error(0, "the fragment shader uses fragment lighting: the vertex shader must write %s", rt.name);
            Val* v = g->outputOf(rt.name);
            if (!isN) {
                for (int c = 0; c < 3; c++) tmp[c] = g->negv(v[c]);   // view vector = -position
                tmp[3] = g->k(0);
            } else {
                // quaternion rotating +Z onto the normal (as the fixed-function shader computes it)
                Val n[3];
                Val d;
                const Val* rows[1] = {v};
                g->dots(1, 3, &d, rows, v);
                Val inv;
                g->op(P_RSQ, 1, &inv, &d, nullptr, nullptr);
                Val iv3[3] = {inv, inv, inv};
                g->op(P_MUL, 3, n, v, iv3, nullptr);
                Val half = g->k(0.5f), s, one = g->k(1.0f);
                Val nz1;
                g->op(P_ADD, 1, &nz1, &one, &n[2], nullptr);
                g->op(P_MUL, 1, &s, &half, &nz1, nullptr);      // s = (1 + n.z) / 2
                Val rs;
                g->op(P_RSQ, 1, &rs, &s, nullptr, nullptr);
                Val sq;
                g->op(P_RCP, 1, &sq, &rs, nullptr, nullptr);    // sqrt(s)
                Val hrs;
                g->op(P_MUL, 1, &hrs, &half, &rs, nullptr);
                Val q[4], hh[2] = {hrs, hrs};
                g->op(P_MUL, 2, q, n, hh, nullptr);
                q[2] = sq;
                q[3] = g->k(0);
                Val zero = g->k(0), ok;
                g->op(P_LT, 1, &ok, &zero, &s, nullptr);
                Val dflt[4] = {g->k(1), g->k(0), g->k(0), g->k(0)}, okv[4] = {ok, ok, ok, ok};
                g->op(P_SELECT, 4, tmp, okv, q, dflt);
            }
            src = tmp;
        } else {
            Symbol* vsym = nullptr;
            for (int i = 0; i < vs->varyings.n; i++) if (!strcmp(vs->varyings[i]->name, rt.name)) vsym = vs->varyings[i];
            if (!vsym) D.error(0, "the fragment shader reads varying '%s' that the vertex shader does not declare", rt.name);
            if (!vsym->written) D.warn(vsym->line, "varying '%s' is never written", rt.name);
            src = g->outputOf(rt.name);
            if (!src) D.error(0, "internal: varying %s", rt.name);
            if (rt.comp >= vsym->type.rows) D.error(0, "varying '%s' has no component %d", rt.name, rt.comp);
        }
        grp[gi][slot] = src[rt.comp];
        has[gi][slot] = true;
    }
    // output registers: o0 = position, then the used groups
    Vec<ShbinOutput> outTab;
    ShbinOutput po = {0 /*RESULT_POSITION*/, 0, 0xF};
    outTab.push(A, po);
    int oreg = 1;
    static const uint16_t gtype[7] = {0, 2, 3, 5, 6, 1, 8};  // RESULT_* per group
    for (int gi = 1; gi < 7; gi++) {
        bool any = false;
        for (int s = 0; s < 4; s++) any |= has[gi][s];
        if (!any) continue;
        if (oreg >= 7) D.error(0, "too many vertex outputs (the PICA has 7 output attributes)");
        // fill unused slots of the color with 1 (alpha) / 0
        if (gi == 1) for (int s = 0; s < 4; s++) if (!has[gi][s]) { grp[gi][s] = g->k(s == 3 ? 1.0f : 0.0f); has[gi][s] = true; }
        if (gi == 5) for (int s = 0; s < 4; s++) if (!has[gi][s]) { grp[gi][s] = g->k(0); has[gi][s] = true; }
        uint8_t mask = 0;
        for (int s = 0; s < 4; s++) if (has[gi][s]) mask |= (uint8_t)(1u << s);
        // masked moves grouped by source
        bool done[4] = {false, false, false, false};
        for (int s = 0; s < 4; s++) {
            if (!(mask & (1u << s)) || done[s]) continue;
            Val v[4];
            uint8_t m = 0;
            for (int q = 0; q < 4; q++) {
                if (!(mask & (1u << q)) || done[q]) continue;
                const Val& a = grp[gi][q];
                const Val& b = grp[gi][s];
                bool sameSrc = a.kind == b.kind && (a.kind == VK_CONST || (a.reg == b.reg && a.neg == b.neg));
                if (!sameSrc) continue;
                done[q] = true;
                m |= (uint8_t)(1u << q);
            }
            for (int q = 0; q < 4; q++) v[q] = grp[gi][s];
            for (int q = 0; q < 4; q++) if (m & (1u << q)) v[q] = grp[gi][q];
            Opnd o = g->opnd(v, 4);
            g->emitRaw(OP_MOV, DST_OUT + oreg, m, 1, &o, 0);
        }
        if (gi == 2) {
            ShbinOutput e = {3 /*TEXCOORD0*/, (uint16_t)oreg, 0x3};
            outTab.push(A, e);
            if (has[2][3]) { ShbinOutput w = {4 /*TEXCOORD0W*/, (uint16_t)oreg, 0x8}; outTab.push(A, w); }
        } else {
            uint8_t om = gi == 6 ? 0x7 : (gi == 3 || gi == 4) ? 0x3 : 0xF;
            ShbinOutput e = {gtype[gi], (uint16_t)oreg, om};
            outTab.push(A, e);
        }
        oreg++;
    }

    // ------------------------------------------------------------------ backend
    Backend be(*g);
    be.dce();
    be.retarget();
    be.dce();
    be.allocate();
    Vec<PInst> pcode;
    be.lower(pcode);
    out->ninst = pcode.n;
    if (pcode.n > MAX_VS_INSTRUCTIONS)
        D.error(0, "the vertex shader needs %d PICA instructions (the vertex unit holds 512)", pcode.n);
    // constants / uniforms / inputs tables
    Vec<ShbinConst> consts;
    for (int r = 0; r < g->npool; r++) {
        ShbinConst c;
        c.reg = (uint8_t)(95 - r);
        memcpy(c.v, g->pool[r].v, sizeof(c.v));
        consts.push(A, c);
    }
    if (95 - g->npool < g->unifTop - 1) D.error(0, "too many uniforms and constants (96 PICA float registers)");
    Vec<ShbinUniform> unifs;
    uint16_t inMask = 0;
    for (int i = 0; i < out->attribs.n; i++) {
        ShbinUniform u = {out->attribNames[i], out->attribs[i].reg, (uint16_t)(out->attribs[i].reg + out->attribs[i].regs - 1)};
        unifs.push(A, u);
        for (int r = 0; r < out->attribs[i].regs; r++) inMask |= (uint16_t)(1u << (out->attribs[i].reg + r));
    }
    for (int i = 0; i < out->uniforms.n; i++) {
        const UniformLeaf& l = out->uniforms[i];
        int regs = l.count * l.stride;
        ShbinUniform u = {l.name, (uint16_t)(0x10 + l.first), (uint16_t)(0x10 + l.first + regs - 1)};
        unifs.push(A, u);
    }
    ShbinUniform cf = {"gl3ds_ClipFix", (uint16_t)(0x10 + clipReg), (uint16_t)(0x10 + clipReg)};
    unifs.push(A, cf);
    ShbinDesc desc;
    memset(&desc, 0, sizeof(desc));
    desc.code = pcode.data;
    desc.ncode = pcode.n;
    desc.consts = consts.data;
    desc.nconsts = consts.n;
    desc.outputs = outTab.data;
    desc.noutputs = outTab.n;
    desc.uniforms = unifs.data;
    desc.nuniforms = unifs.n;
    desc.inputMask = inMask;
    desc.outputMask = (uint16_t)((1u << oreg) - 1);
    const char* err = nullptr;
    out->shbin = buildShbin(desc, &out->size, &err);
    if (!out->shbin) D.error(0, "%s", err ? err : "cannot build the shader binary");
}

}  // namespace glsl
