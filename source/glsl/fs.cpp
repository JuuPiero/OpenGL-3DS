// GLSL fragment shader -> PICA200 texture combiner (TEV) program.
//
// The PICA has no programmable fragment stage: six combiner stages each compute
// func(src0, src1, src2) for RGB and for alpha (replace / modulate / add / add-signed /
// interpolate / subtract / dot3 / multiply-add / add-multiply, x1 / x2 / x4, clamped to 0..1)
// over texture units 0-2, the interpolated vertex color, the fragment lighting colors, a
// constant per stage, the previous stage and a one-entry buffer.
//
// 1. Eval<FsGen> runs the shader symbolically: every component becomes a scalar expression
//    node (hash-consed) over those sources, uniforms and constants. Uniform-only
//    subexpressions stay as CPU-evaluated expressions (stage constants recomputed when uniforms
//    change). Anything per-pixel the combiners can't do (branches, division, floor, min / max,
//    gl_FragCoord...) becomes an error node, reported with its line if it reaches the output.
// 2. `discard` under `x < k` (and the other comparisons) becomes the alpha test.
// 3. Varyings used as values are packed into the vertex color lanes, varyings used as texture
//    coordinates are routed to the texcoord outputs of the PICA unit their lookup gets.
// 4. The RGB lanes are re-vectorized (same operation on r, g, b; leaves = a source's rgb or a
//    broadcast lane), then stages are allocated (after GoatEngine's goat-shader planner):
//    computed operands get their own stages, the first of two kept in the combiner buffer.
#include "link.h"
#include "eval.h"
#include <cstdio>
#include <cmath>
#include <new>

namespace glsl {

namespace {

enum NodeKind : uint8_t { N_CONST, N_UNIF, N_SRC, N_VAR, N_ADD, N_SUB, N_MUL, N_LERP, N_DOT3, N_PRIM, N_CMP, N_ERR };
// sources (N_SRC): TEV source codes for the color / lighting, texture uses are remapped later
enum : uint8_t { S_VCOLOR = 0, S_FRAG_PRI = 1, S_FRAG_SEC = 2, S_TEXUSE = 0x40 };

struct Node {
    uint8_t kind;
    uint8_t op;      // N_PRIM: Prim, N_CMP: P_LT / P_LE / P_EQ / P_NE
    uint8_t src;     // N_SRC: source, N_VAR: varying index
    uint8_t lane;    // N_SRC / N_VAR / N_UNIF: component
    uint16_t slot;   // N_UNIF
    bool uniform;    // uniform-only (CPU-evaluable)
    uint8_t nk;
    float value;     // N_CONST
    Node* k[6];
    const char* msg; // N_ERR
    int line;
    uint32_t hash;
};

struct TexUse {
    Symbol* sampler;
    int kind;        // CtrUnitKind
    int varying;     // index in the shader's varying list
    uint8_t comps[3];
    int ncomps;
    int unit;
};

// Vector (RGB) / alpha combiner expression.
enum VKind : uint8_t { VL_LEAF, VL_CONST, VL_ADD, VL_SUB, VL_MUL, VL_LERP, VL_DOT3 };
enum VOpnd : uint8_t { VO_BASE = 0, VO_R = 1, VO_G = 2, VO_B = 3, VO_A = 4 };   // rgb part: BASE = rgb; alpha part: BASE = a
struct VNode {
    uint8_t kind;
    uint8_t src;     // TEV source
    uint8_t opnd;    // VOpnd
    Node* c[3];      // VL_CONST: lanes (rgb part) / c[0] (alpha part)
    VNode* k[3];
};

enum ArgKind : uint8_t { A_SRC, A_PREV, A_BUF, A_CONST };
struct Arg {
    uint8_t kind;
    uint8_t src;
    uint8_t op;      // TEV operand code
    Node* c[3];
};
struct PStage {
    uint8_t func;
    Arg args[3];
    int nargs;
    uint8_t scale;   // 1, 2, 4
    bool buffer;
};

}  // namespace

struct FsGen {
    typedef Node* Comp;
    Arena& A;
    Strings& S;
    Diag& D;
    Shader* sh = nullptr;
    int line = 0;
    // hash-consing
    Node** tab = nullptr;
    int cap = 0, count = 0;
    Node* outColor[4] = {nullptr, nullptr, nullptr, nullptr};
    bool wroteColor = false;
    Node* outNormal[3] = {nullptr, nullptr, nullptr};   // gl3ds_Normal
    bool wroteNormal = false;
    Node* discardCond = nullptr;
    int discardLine = 0;
    Vec<TexUse> tex;
    Vec<UniformLeaf>* leaves = nullptr;
    int slots = 0;

    FsGen(Arena& a, Strings& s, Diag& d) : A(a), S(s), D(d) {}

    // ------------------------------------------------------------------ nodes
    static uint32_t hashNode(const Node& n) {
        uint32_t h = (uint32_t)n.kind * 31u + n.op * 131u + n.src * 7u + n.lane * 17u + n.slot * 257u;
        uint32_t v;
        memcpy(&v, &n.value, 4);
        h = h * 16777619u ^ v;
        for (int i = 0; i < n.nk; i++) h = h * 16777619u ^ (uint32_t)(uintptr_t)n.k[i];
        return h;
    }
    static bool eqNode(const Node& a, const Node& b) {
        if (a.kind != b.kind || a.op != b.op || a.src != b.src || a.lane != b.lane || a.slot != b.slot || a.nk != b.nk) return false;
        if (memcmp(&a.value, &b.value, 4)) return false;
        for (int i = 0; i < a.nk; i++) if (a.k[i] != b.k[i]) return false;
        return a.kind != N_ERR;
    }
    Node* intern(Node& n) {
        n.uniform = n.kind == N_CONST || n.kind == N_UNIF;
        if (n.kind == N_PRIM) {
            n.uniform = true;
            for (int i = 0; i < n.nk; i++) n.uniform = n.uniform && n.k[i]->uniform;
        }
        n.hash = hashNode(n);
        if (count * 2 >= cap) {
            int nc = cap ? cap * 2 : 1024;
            Node** t = A.arr<Node*>((size_t)nc);
            for (int i = 0; i < cap; i++) {
                if (!tab[i]) continue;
                int j = (int)(tab[i]->hash & (uint32_t)(nc - 1));
                while (t[j]) j = (j + 1) & (nc - 1);
                t[j] = tab[i];
            }
            tab = t;
            cap = nc;
        }
        int j = (int)(n.hash & (uint32_t)(cap - 1));
        while (tab[j]) {
            if (tab[j]->hash == n.hash && eqNode(*tab[j], n)) return tab[j];
            j = (j + 1) & (cap - 1);
        }
        Node* p = A.make<Node>();
        *p = n;
        tab[j] = p;
        count++;
        return p;
    }
    Node* mkNode(uint8_t kind, uint8_t op = 0, Node* a = nullptr, Node* b = nullptr, Node* c = nullptr) {
        Node n;
        memset(&n, 0, sizeof(n));
        n.kind = kind;
        n.op = op;
        if (a) n.k[n.nk++] = a;
        if (b) n.k[n.nk++] = b;
        if (c) n.k[n.nk++] = c;
        // errors propagate
        for (int i = 0; i < n.nk; i++) if (n.k[i]->kind == N_ERR) return n.k[i];
        return intern(n);
    }
    Node* kc(float v) { Node n; memset(&n, 0, sizeof(n)); n.kind = N_CONST; n.value = v; return intern(n); }
    Node* err(const char* msg) {
        Node* e = A.make<Node>();
        e->kind = N_ERR;
        e->msg = msg;
        e->line = line;
        return e;
    }
    static bool isK(Node* n, float v) { return n->kind == N_CONST && n->value == v; }

    // ------------------------------------------------------------------ domain
    Node* k(float v) { return kc(v); }
    bool constant(Node* c, float* v) { if (c->kind != N_CONST) return false; *v = c->value; return true; }
    bool same(Node* a, Node* b) { return a == b; }

    Node* prim(int p, Node* a, Node* b, Node* c) {
        // uniform-only: CPU expression (folded when constant)
        int na = (p == P_NEG || p == P_NOT || p == P_FLOOR || p == P_RCP || p == P_RSQ || p == P_EX2 || p == P_LG2 || p == P_SIN || p == P_COS || p == P_ABS) ? 1
                 : (p == P_MAD || p == P_SELECT) ? 3 : 2;
        Node* ks[3] = {a, b, c};
        bool uni = true, allK = true;
        for (int i = 0; i < na; i++) {
            if (ks[i]->kind == N_ERR) return ks[i];
            uni = uni && ks[i]->uniform;
            allK = allK && ks[i]->kind == N_CONST;
        }
        if (allK) {
            float x = a->value, y = na > 1 ? b->value : 0, z = na > 2 ? c->value : 0, r = 0;
            switch (p) {
                case P_ADD: r = x + y; break; case P_SUB: r = x - y; break; case P_MUL: r = x * y; break; case P_DIV: r = x / y; break;
                case P_NEG: r = -x; break; case P_MIN: r = y < x ? y : x; break; case P_MAX: r = x < y ? y : x; break;
                case P_MAD: r = x * y + z; break; case P_LT: r = x < y; break; case P_LE: r = x <= y; break; case P_EQ: r = x == y; break;
                case P_NE: r = x != y; break; case P_AND: r = x != 0 && y != 0; break; case P_OR: r = x != 0 || y != 0; break;
                case P_NOT: r = x == 0; break; case P_FLOOR: r = floorf(x); break; case P_RCP: r = 1.0f / x; break;
                case P_RSQ: r = 1.0f / sqrtf(x); break; case P_EX2: r = exp2f(x); break; case P_LG2: r = log2f(x); break;
                case P_SIN: r = sinf(x); break; case P_COS: r = cosf(x); break; case P_ABS: r = fabsf(x); break;
                case P_SELECT: r = x != 0 ? y : z; break;
            }
            return kc(r);
        }
        if (uni) {
            // light algebra on CPU expressions
            if (p == P_MUL && (isK(a, 1) || isK(b, 1))) return isK(a, 1) ? b : a;
            if (p == P_ADD && (isK(a, 0) || isK(b, 0))) return isK(a, 0) ? b : a;
            if (p == P_SELECT && a->kind == N_CONST) return a->value != 0 ? b : c;
            return mkNode(N_PRIM, (uint8_t)p, a, na > 1 ? b : nullptr, na > 2 ? c : nullptr);
        }
        // per-pixel
        switch (p) {
            case P_ADD: return mkNode(N_ADD, 0, a, b);
            case P_SUB: return mkNode(N_SUB, 0, a, b);
            case P_MUL:
                // (x * k1) * k2 = x * (k1 k2): constants reassociated (no clamped intermediate)
                if (b->kind == N_CONST && a->kind == N_MUL && a->k[1]->kind == N_CONST) return prim(P_MUL, a->k[0], prim(P_MUL, a->k[1], b, nullptr), nullptr);
                if (a->kind == N_CONST && b->kind == N_MUL && b->k[1]->kind == N_CONST) return prim(P_MUL, b->k[0], prim(P_MUL, b->k[1], a, nullptr), nullptr);
                if (a->uniform && !b->uniform) return mkNode(N_MUL, 0, b, a);
                if (b->uniform && isK(b, 1)) return a;
                return mkNode(N_MUL, 0, a, b);
            case P_MAD:
                // mix(x, y, t) = (y - x) * t + x: a lerp, not a (clamped) subtraction
                if (a->kind == N_SUB && a->k[1] == c) return mkNode(N_LERP, 0, c, a->k[0], b);
                if (b->kind == N_SUB && b->k[1] == c) return mkNode(N_LERP, 0, c, b->k[0], a);
                return prim(P_ADD, prim(P_MUL, a, b, nullptr), c, nullptr);
            case P_NEG: return mkNode(N_SUB, 0, kc(0), a);
            case P_DIV:
                if (b->uniform) return mkNode(N_MUL, 0, a, prim(P_RCP, b, nullptr, nullptr));
                return err("division by a per-pixel value is not available on the PICA texture combiners");
            case P_MIN:
                // combiner values are in 0..1
                if (b->uniform && b->kind == N_CONST && b->value >= 1.0f) return a;
                if (a->uniform && a->kind == N_CONST && a->value >= 1.0f) return b;
                return err("min() of per-pixel values is not available on the PICA texture combiners");
            case P_MAX:
                if (b->kind == N_CONST && b->value <= 0.0f) return a;
                if (a->kind == N_CONST && a->value <= 0.0f) return b;
                return err("max() of per-pixel values is not available on the PICA texture combiners");
            case P_ABS: return a;
            case P_LT: case P_LE: case P_EQ: case P_NE: return mkNode(N_CMP, (uint8_t)p, a, b);
            case P_NOT:
                if (a->kind == N_CMP) {
                    switch (a->op) {
                        case P_LT: return mkNode(N_CMP, P_LE, a->k[1], a->k[0]);
                        case P_LE: return mkNode(N_CMP, P_LT, a->k[1], a->k[0]);
                        case P_EQ: return mkNode(N_CMP, P_NE, a->k[0], a->k[1]);
                        case P_NE: return mkNode(N_CMP, P_EQ, a->k[0], a->k[1]);
                    }
                }
                return err("per-pixel conditions are not available on the PICA texture combiners (only `if (x < k) discard;`)");
            case P_SELECT:
                if (a->uniform) return mkNode(N_LERP, 0, c, b, prim(P_NE, a, kc(0), nullptr));   // c + (b - c) * (cond != 0)
                return err("per-pixel branches / ?: are not available on the PICA texture combiners (only `if (x < k) discard;`)");
            case P_AND: case P_OR:
                return err("per-pixel conditions combined with && / || are not available (one alpha test)");
            case P_FLOOR: return err("floor() / fract() / mod() of per-pixel values are not available on the PICA texture combiners");
            case P_RCP: case P_RSQ: return err("division / sqrt / normalize of per-pixel values are not available on the PICA texture combiners");
            case P_EX2: case P_LG2: return err("pow() / exp() / log() of per-pixel values are not available on the PICA texture combiners");
            case P_SIN: case P_COS: return err("sin() / cos() of per-pixel values are not available on the PICA texture combiners");
        }
        return err("operation not available on the PICA texture combiners");
    }
    void op(int p, int n, Node** r, Node* const* a, Node* const* b, Node* const* c) {
        for (int i = 0; i < n; i++) r[i] = prim(p, a[i], b ? b[i] : nullptr, c ? c[i] : nullptr);
    }
    void dots(int count, int n, Node** r, Node* const* const* as, Node* const* b) {
        for (int i = 0; i < count; i++) {
            const Node* const* a = as[i];
            bool uni = true;
            for (int j = 0; j < n; j++) uni = uni && a[j]->uniform && b[j]->uniform;
            if (uni || n != 3) {
                Node* s = prim(P_MUL, (Node*)a[0], b[0], nullptr);
                for (int j = 1; j < n; j++) s = prim(P_ADD, s, prim(P_MUL, (Node*)a[j], b[j], nullptr), nullptr);
                r[i] = s;
                continue;
            }
            Node t;
            memset(&t, 0, sizeof(t));
            t.kind = N_DOT3;
            t.nk = 6;
            for (int j = 0; j < 3; j++) { t.k[j] = (Node*)a[j]; t.k[3 + j] = b[j]; }
            Node* e = nullptr;
            for (int j = 0; j < 6; j++) if (t.k[j]->kind == N_ERR) e = t.k[j];
            r[i] = e ? e : intern(t);
        }
    }
    void texture(int builtin, Symbol* sampler, Node* const* coord, int n, Node* const* extra, Node** out4, int ln) {
        line = ln;
        if (extra) D.warn(ln, "the LOD bias argument of texture lookups is ignored (use GL_TEXTURE_LOD_BIAS)");
        int kind = builtin == B_TEXTURECUBE ? UNIT_CUBE : builtin == B_SHADOW2D ? UNIT_SHADOW : builtin == B_TEXTURE2DPROJ ? UNIT_PROJ : UNIT_2D;
        if (builtin == B_SHADOW2DPROJ) D.error(ln, "shadow2DProj is not supported (use shadow2D)");
        int need = kind == UNIT_2D ? 2 : 3;
        if (builtin == B_TEXTURE2DPROJ && n == 4) {
            D.warn(ln, "texture2DProj with a vec4: the PICA divides by w; z is ignored");
        }
        // coordinates: components of one varying
        int var = -1;
        uint8_t comps[3];
        for (int j = 0; j < need; j++) {
            int ci = j;
            if (builtin == B_TEXTURE2DPROJ && n == 4 && j == 2) ci = 3;
            Node* c = coord[ci];
            if (c->kind != N_VAR) D.error(ln, "texture coordinates must be components of a varying on the PICA (no per-pixel coordinate math)");
            if (var >= 0 && c->src != var) D.error(ln, "texture coordinates must come from one varying");
            var = c->src;
            comps[j] = c->lane;
        }
        int use = -1;
        for (int i = 0; i < tex.n; i++) {
            TexUse& t = tex[i];
            if (t.sampler == sampler && t.kind == kind && t.varying == var && !memcmp(t.comps, comps, (size_t)need)) use = i;
        }
        if (use < 0) {
            TexUse t;
            memset(&t, 0, sizeof(t));
            t.sampler = sampler;
            t.kind = kind;
            t.varying = var;
            memcpy(t.comps, comps, 3);
            t.ncomps = need;
            t.unit = -1;
            tex.push(A, t);
            use = tex.n - 1;
        }
        for (int l = 0; l < 4; l++) {
            Node nn;
            memset(&nn, 0, sizeof(nn));
            nn.kind = N_SRC;
            nn.src = (uint8_t)(S_TEXUSE + use);
            nn.lane = (uint8_t)l;
            out4[l] = intern(nn);
        }
    }
    void discard(Node* cond, int ln) {
        if (cond->kind == N_CONST && cond->value == 0) return;
        if (discardCond && discardCond != cond)
            D.error(ln, "only one discard condition is available (the PICA alpha test); merge the conditions");
        discardCond = cond;
        discardLine = ln;
    }
    bool uniformIndex(Symbol*, int, Node*, int, int, Node**, int) { return false; }
    void bindUniform(Symbol* s, Node** out) {
        int n = typeComps(s->type);
        if (!s->used) { for (int i = 0; i < n; i++) out[i] = kc(0); return; }
        CompRef* refs = A.arr<CompRef>((size_t)n);
        int reg = slots;
        layoutUniform(A, S, s, &reg, *leaves, refs);
        slots = reg;
        for (int i = 0; i < n; i++) {
            Node nn;
            memset(&nn, 0, sizeof(nn));
            nn.kind = N_UNIF;
            nn.slot = refs[i].reg;
            nn.lane = refs[i].comp;
            out[i] = intern(nn);
        }
    }
    void bindInput(Symbol* s, Node** out) {
        if (s->qual == Q_BUILTIN_IN) {
            for (int l = 0; l < 4; l++) {
                Node nn;
                memset(&nn, 0, sizeof(nn));
                nn.kind = N_SRC;
                nn.src = s->builtin == BV_3DS_FRAG_PRIMARY ? S_FRAG_PRI : S_FRAG_SEC;
                nn.lane = (uint8_t)l;
                out[l] = intern(nn);
            }
            return;
        }
        int vi = -1;
        for (int i = 0; i < sh->varyings.n; i++) if (sh->varyings[i] == s) vi = i;
        for (int c = 0; c < s->type.rows; c++) {
            Node nn;
            memset(&nn, 0, sizeof(nn));
            nn.kind = N_VAR;
            nn.src = (uint8_t)vi;
            nn.lane = (uint8_t)c;
            out[c] = intern(nn);
        }
    }
    void output(Symbol* s, Node* const* v) {
        if (s->builtin == BV_FRAGCOLOR || s->builtin == BV_FRAGDATA || s->qual == Q_FRAG_OUT) {
            if (!s->written) return;
            for (int i = 0; i < 4; i++) outColor[i] = v[i];
            wroteColor = true;
        }
        if (s->builtin == BV_3DS_NORMAL && s->written) {
            for (int i = 0; i < 3; i++) outNormal[i] = v[i];
            wroteNormal = true;
        }
    }
};

// ============================================================================ planning

struct Planner {
    FsGen& g;
    Arena& A;
    Diag& D;
    int line;
    uint8_t colorLane[16][4];   // varying index, component -> vertex color lane (0xFF none)
    Node** remapMemo = nullptr;
    int remapCap = 0;

    Planner(FsGen& gen) : g(gen), A(gen.A), D(gen.D), line(0) { memset(colorLane, 0xFF, sizeof(colorLane)); }

    void check(Node* n) {
        if (n->kind == N_ERR) D.error(n->line, "%s", n->msg);
        if (n->kind == N_CMP) D.error(line, "comparisons can only drive `discard` on the PICA (alpha test)");
    }

    // varyings used as values -> vertex color lanes
    void collectVars(Node* n, uint8_t* used /* [16] lane masks per varying */) {
        if (n->kind == N_VAR) { used[n->src] |= (uint8_t)(1u << n->lane); return; }
        for (int i = 0; i < n->nk; i++) collectVars(n->k[i], used);
    }
    Node* remap(Node* n) {
        if (n->kind == N_VAR) {
            uint8_t l = colorLane[n->src][n->lane];
            Node nn;
            memset(&nn, 0, sizeof(nn));
            nn.kind = N_SRC;
            nn.src = S_VCOLOR;
            nn.lane = l;
            return g.intern(nn);
        }
        if (n->kind == N_SRC && n->src >= S_TEXUSE) {
            Node nn;
            memset(&nn, 0, sizeof(nn));
            nn.kind = N_SRC;
            nn.src = (uint8_t)(3 + g.tex[n->src - S_TEXUSE].unit);   // SRC_TEXTURE0 + unit
            nn.lane = n->lane;
            return g.intern(nn);
        }
        if (!n->nk || n->uniform) return n;
        Node nn = *n;
        bool changed = false;
        for (int i = 0; i < n->nk; i++) { nn.k[i] = remap(n->k[i]); changed |= nn.k[i] != n->k[i]; }
        if (!changed) return n;
        return g.intern(nn);
    }
    bool usesSource(Node* n, uint8_t src) {
        if (n->kind == N_SRC && n->src == src) return true;
        for (int i = 0; i < n->nk; i++) if (usesSource(n->k[i], src)) return true;
        return false;
    }

    // ------------------------------------------------------------------ vectorization
    VNode* vmk(uint8_t kind, VNode* a = nullptr, VNode* b = nullptr, VNode* c = nullptr) {
        VNode* v = A.make<VNode>();
        v->kind = kind;
        v->k[0] = a; v->k[1] = b; v->k[2] = c;
        return v;
    }
    VNode* vconst(Node* r, Node* gg, Node* b) { VNode* v = vmk(VL_CONST); v->c[0] = r; v->c[1] = gg; v->c[2] = b; return v; }
    VNode* vleaf(uint8_t src, uint8_t opnd) { VNode* v = vmk(VL_LEAF); v->src = src; v->opnd = opnd; return v; }

    // all three lanes equal: a scalar broadcast
    VNode* vecScalar(Node* x) {
        check(x);
        if (x->uniform) return vconst(x, x, x);
        switch (x->kind) {
            case N_SRC: return vleaf(x->src, (uint8_t)(VO_R + x->lane));
            case N_ADD: return vmk(VL_ADD, vecScalar(x->k[0]), vecScalar(x->k[1]));
            case N_SUB: return vmk(VL_SUB, vecScalar(x->k[0]), vecScalar(x->k[1]));
            case N_MUL: return vmk(VL_MUL, vecScalar(x->k[0]), vecScalar(x->k[1]));
            case N_LERP: return vmk(VL_LERP, vecScalar(x->k[0]), vecScalar(x->k[1]), vecScalar(x->k[2]));
            case N_DOT3: return vmk(VL_DOT3, vec3(x->k[0], x->k[1], x->k[2]), vec3(x->k[3], x->k[4], x->k[5]));
        }
        D.error(line, "internal: cannot vectorize node %d", x->kind);
    }
    VNode* vec3(Node* r, Node* gg, Node* b) {
        check(r); check(gg); check(b);
        if (r == gg && gg == b) return vecScalar(r);
        if (r->uniform && gg->uniform && b->uniform) return vconst(r, gg, b);
        if (r->kind == N_SRC && gg->kind == N_SRC && b->kind == N_SRC && r->src == gg->src && gg->src == b->src &&
            r->lane == 0 && gg->lane == 1 && b->lane == 2)
            return vleaf(r->src, VO_BASE);
        // a lane folded by a neutral constant (x * 1, x + 0) while the others were not
        uint8_t kind = 0xFF;
        Node* ln[3] = {r, gg, b};
        for (int i = 0; i < 3; i++) if (ln[i]->kind == N_ADD || ln[i]->kind == N_SUB || ln[i]->kind == N_MUL || ln[i]->kind == N_LERP) { kind = ln[i]->kind; break; }
        if (kind != 0xFF) {
            Node* a[3][3];
            for (int i = 0; i < 3; i++) {
                Node* x = ln[i];
                if (x->kind == kind) { for (int q = 0; q < x->nk; q++) a[i][q] = x->k[q]; continue; }
                // neutral form of x for this operation
                switch (kind) {
                    case N_ADD: a[i][0] = x; a[i][1] = g.kc(0); break;
                    case N_SUB: a[i][0] = x; a[i][1] = g.kc(0); break;
                    case N_MUL: a[i][0] = x; a[i][1] = g.kc(1); break;
                    case N_LERP: a[i][0] = x; a[i][1] = x; a[i][2] = g.kc(0); break;
                }
            }
            VKind vk = kind == N_ADD ? VL_ADD : kind == N_SUB ? VL_SUB : kind == N_MUL ? VL_MUL : VL_LERP;
            int nk = kind == N_LERP ? 3 : 2;
            VNode* kids[3] = {nullptr, nullptr, nullptr};
            for (int q = 0; q < nk; q++) kids[q] = vec3(a[0][q], a[1][q], a[2][q]);
            return vmk(vk, kids[0], kids[1], kids[2]);
        }
        D.error(line, "the color channels are computed differently (r, g, b must be the same operation on the PICA texture combiners)");
    }
    // alpha part: scalar tree, leaves select a lane
    VNode* vecAlpha(Node* x) {
        check(x);
        if (x->uniform) return vconst(x, x, x);
        switch (x->kind) {
            case N_SRC: return vleaf(x->src, x->lane == 3 ? (uint8_t)VO_BASE : (uint8_t)(VO_R + x->lane));
            case N_ADD: return vmk(VL_ADD, vecAlpha(x->k[0]), vecAlpha(x->k[1]));
            case N_SUB: return vmk(VL_SUB, vecAlpha(x->k[0]), vecAlpha(x->k[1]));
            case N_MUL: return vmk(VL_MUL, vecAlpha(x->k[0]), vecAlpha(x->k[1]));
            case N_LERP: return vmk(VL_LERP, vecAlpha(x->k[0]), vecAlpha(x->k[1]), vecAlpha(x->k[2]));
            case N_DOT3: D.error(line, "dot() into the alpha channel is not available on the PICA combiners");
        }
        D.error(line, "internal: cannot plan alpha node %d", x->kind);
    }

    // ------------------------------------------------------------------ vector folding
    static bool litAll(const VNode* v, float f, bool alpha) {
        if (v->kind != VL_CONST) return false;
        int n = alpha ? 1 : 3;
        for (int i = 0; i < n; i++) if (!(v->c[i]->kind == N_CONST && v->c[i]->value == f)) return false;
        return true;
    }
    VNode* fold(VNode* v, bool alpha) {
        for (int i = 0; i < 3; i++) if (v->k[i]) v->k[i] = fold(v->k[i], alpha);
        VNode *a = v->k[0], *b = v->k[1];
        auto constOp = [&](int p) -> VNode* {
            Node* r[3];
            for (int i = 0; i < 3; i++) r[i] = g.prim(p, a->c[i], b->c[i], nullptr);
            return vconst(r[0], r[1], r[2]);
        };
        switch (v->kind) {
            case VL_MUL:
                if (a->kind == VL_CONST && b->kind == VL_CONST) return constOp(P_MUL);
                if (litAll(a, 1, alpha)) return b;
                if (litAll(b, 1, alpha)) return a;
                if (litAll(a, 0, alpha) || litAll(b, 0, alpha)) return vconst(g.kc(0), g.kc(0), g.kc(0));
                break;
            case VL_ADD:
                if (a->kind == VL_CONST && b->kind == VL_CONST) return constOp(P_ADD);
                if (litAll(a, 0, alpha)) return b;
                if (litAll(b, 0, alpha)) return a;
                break;
            case VL_SUB:
                if (a->kind == VL_CONST && b->kind == VL_CONST) return constOp(P_SUB);
                if (litAll(b, 0, alpha)) return a;
                break;
            case VL_LERP:
                if (litAll(v->k[2], 0, alpha)) return a;
                if (litAll(v->k[2], 1, alpha)) return b;
                break;
        }
        return v;
    }

    // ------------------------------------------------------------------ stage allocation
    static uint8_t operandCode(uint8_t opnd, bool alpha) {
        if (alpha) {
            switch (opnd) { case VO_BASE: case VO_A: return 0; case VO_R: return 2; case VO_G: return 4; case VO_B: return 6; }
        } else {
            switch (opnd) { case VO_BASE: return 0; case VO_A: return 2; case VO_R: return 4; case VO_G: return 8; case VO_B: return 0xC; }
        }
        return 0;
    }
    Arg constArg(VNode* v) { Arg a; memset(&a, 0, sizeof(a)); a.kind = A_CONST; a.src = 0xE; for (int i = 0; i < 3; i++) a.c[i] = v->c[i]; return a; }
    bool leaf(VNode* v, bool alpha, Arg* out) {
        memset(out, 0, sizeof(*out));
        switch (v->kind) {
            case VL_CONST: *out = constArg(v); return true;
            case VL_LEAF: out->kind = A_SRC; out->src = v->src; out->op = operandCode(v->opnd, alpha); return true;
            case VL_SUB:
                if (litAll(v->k[0], 1, alpha)) {
                    Arg x;
                    if (!leaf(v->k[1], alpha, &x)) return false;
                    if (x.kind == A_SRC) { x.op ^= 1; *out = x; return true; }
                    if (x.kind == A_CONST) {
                        for (int i = 0; i < 3; i++) x.c[i] = g.prim(P_SUB, g.kc(1), x.c[i], nullptr);
                        *out = x;
                        return true;
                    }
                }
                return false;
            default: return false;
        }
    }
    bool bigConst(VNode* v, bool alpha) {
        if (v->kind != VL_CONST) return false;
        for (int i = 0; i < (alpha ? 1 : 3); i++)
            if (v->c[i]->kind == N_CONST && (v->c[i]->value > 1.0f || v->c[i]->value < 0.0f)) return true;
        return false;
    }
    VNode* half() { Node* h = g.kc(0.5f); return vconst(h, h, h); }

    // value of `v` as a combiner argument (stages appended for computed values)
    Arg gen(VNode* v, bool alpha, Vec<PStage>& out) {
        Arg a;
        if (leaf(v, alpha, &a)) {
            if (a.kind == A_CONST && bigConst(v, alpha)) D.error(line, "constant outside 0..1 used as a combiner input (PICA combiner constants are 8-bit 0..1)");
            return a;
        }
        switch (v->kind) {
            case VL_MUL: {
                for (int s = 0; s < 2; s++) {
                    VNode* kk = v->k[1 - s];
                    VNode* x = v->k[s];
                    if (kk->kind != VL_CONST) continue;
                    float f = kk->c[0]->kind == N_CONST ? kk->c[0]->value : -1;
                    bool even = alpha || (kk->c[1] == kk->c[0] && kk->c[2] == kk->c[0]);
                    if ((f == 2.0f || f == 4.0f) && even) {
                        Arg r = gen(x, alpha, out);
                        if (r.kind == A_PREV && out.n && out.back().scale == 1) out.back().scale = (uint8_t)f;
                        else { PStage st; memset(&st, 0, sizeof(st)); st.func = 0; st.args[0] = r; st.nargs = 1; st.scale = (uint8_t)f; out.push(A, st); }
                        return prev();
                    }
                }
                // (a + b) * c in one stage
                for (int s = 0; s < 2; s++) {
                    VNode* sum = v->k[s];
                    if (sum->kind == VL_ADD) {
                        Arg x, y, z;
                        if (leaf(sum->k[0], alpha, &x) && leaf(sum->k[1], alpha, &y) && leaf(v->k[1 - s], alpha, &z) && oneConst(x, y, z, alpha) &&
                            !bigConst(sum->k[0], alpha) && !bigConst(sum->k[1], alpha) && !bigConst(v->k[1 - s], alpha)) {
                            VNode* args[3] = {sum->k[0], sum->k[1], v->k[1 - s]};
                            return op(9 /*ADD_MULTIPLY*/, args, 3, alpha, out);
                        }
                    }
                }
                VNode* args[2] = {v->k[0], v->k[1]};
                return op(1 /*MODULATE*/, args, 2, alpha, out);
            }
            case VL_ADD: {
                for (int s = 0; s < 2; s++) {
                    VNode* m = v->k[s];
                    VNode* c = v->k[1 - s];
                    if (m->kind != VL_MUL || bigConst(m->k[0], alpha) || bigConst(m->k[1], alpha) || bigConst(c, alpha)) continue;
                    if (!oneConstV(m->k[0], m->k[1], c, alpha)) continue;
                    VNode* args[3] = {m->k[0], m->k[1], c};
                    return op(8 /*MULTIPLY_ADD*/, args, 3, alpha, out);
                }
                VNode* args[2] = {v->k[0], v->k[1]};
                return op(2 /*ADD*/, args, 2, alpha, out);
            }
            case VL_SUB: {
                // x + (-k): ADD_SIGNED-free form; a - b
                VNode* args[2] = {v->k[0], v->k[1]};
                return op(5 /*SUBTRACT*/, args, 2, alpha, out);
            }
            case VL_LERP: {
                // a + (b - a) t = INTERPOLATE(b, a, t)
                VNode* args[3] = {v->k[1], v->k[0], v->k[2]};
                return op(4 /*INTERPOLATE*/, args, 3, alpha, out);
            }
            case VL_DOT3: {
                if (alpha) D.error(line, "dot() into the alpha channel is not available on the PICA combiners");
                // dot(a, b) = DOT3_RGB(a', b') with a' = a / 2 + 1/2 (DOT3 computes 4 (a'-1/2).(b'-1/2))
                VNode* args[2];
                for (int s = 0; s < 2; s++) args[s] = biasHalf(v->k[s]);
                return op(6 /*DOT3_RGB*/, args, 2, alpha, out);
            }
        }
        D.error(line, "internal: cannot combine node %d", v->kind);
    }
    // a / 2 + 1/2, recognizing a = x * 2 - 1 (normal maps) and constants
    VNode* biasHalf(VNode* a) {
        if (a->kind == VL_CONST) {
            Node* r[3];
            for (int i = 0; i < 3; i++) r[i] = g.prim(P_MAD, a->c[i], g.kc(0.5f), g.kc(0.5f));
            for (int i = 0; i < 3; i++)
                if (r[i]->kind == N_CONST && (r[i]->value < 0 || r[i]->value > 1)) D.error(line, "dot() with a constant vector: components must be in -1..1");
            return vconst(r[0], r[1], r[2]);
        }
        // x * 2 - 1  /  x * 2 + (-1)
        VNode* m = nullptr;
        if (a->kind == VL_SUB && litAll(a->k[1], 1, false)) m = a->k[0];
        if (a->kind == VL_ADD && litAll(a->k[1], -1, false)) m = a->k[0];
        if (m && m->kind == VL_MUL) {
            if (litAll(m->k[1], 2, false)) return m->k[0];
            if (litAll(m->k[0], 2, false)) return m->k[1];
        }
        return vmk(VL_ADD, vmk(VL_MUL, a, half()), half());
    }
    static Arg prev() { Arg a; memset(&a, 0, sizeof(a)); a.kind = A_PREV; a.src = 0xF; return a; }
    static bool constEq(const Arg& x, const Arg& y, bool alpha) {
        if (alpha) return x.c[0] == y.c[0];
        return x.c[0] == y.c[0] && x.c[1] == y.c[1] && x.c[2] == y.c[2];
    }
    bool oneConst(const Arg& x, const Arg& y, const Arg& z, bool alpha) {
        const Arg* l[3] = {&x, &y, &z};
        const Arg* seen = nullptr;
        for (int i = 0; i < 3; i++) {
            if (l[i]->kind != A_CONST) continue;
            if (seen && !constEq(*seen, *l[i], alpha)) return false;
            seen = l[i];
        }
        return true;
    }
    bool oneConstV(VNode* a, VNode* b, VNode* c, bool alpha) {
        VNode* l[3] = {a, b, c};
        VNode* seen = nullptr;
        for (int i = 0; i < 3; i++) {
            Arg t;
            bool lf = leaf(l[i], alpha, &t);
            if (!lf || t.kind != A_CONST) continue;
            Arg s;
            if (seen) { leaf(seen, alpha, &s); if (!constEq(s, t, alpha)) return false; }
            seen = l[i];
        }
        return true;
    }

    Arg op(uint8_t func, VNode** args, int n, bool alpha, Vec<PStage>& out) {
        Arg list[3];
        int computed[3], nc = 0;
        for (int i = 0; i < n; i++) {
            if (leaf(args[i], alpha, &list[i])) {
                if (list[i].kind == A_CONST && bigConst(args[i], alpha)) D.error(line, "constant outside 0..1 used as a combiner input (PICA combiner constants are 8-bit 0..1)");
                continue;
            }
            computed[nc++] = i;
        }
        if (nc == 1) {
            list[computed[0]] = gen(args[computed[0]], alpha, out);
        } else if (nc == 2) {
            Arg first = gen(args[computed[0]], alpha, out);
            if (first.kind != A_PREV) list[computed[0]] = first;
            else {
                int last = out.n - 1;
                if (last >= 4) D.error(line, "expression too long for the combiners (the buffer keeps stages 0-3 only)");
                out[last].buffer = true;
                Arg b;
                memset(&b, 0, sizeof(b));
                b.kind = A_BUF;
                b.src = 0xD;
                list[computed[0]] = b;
            }
            int mark = out.n;
            Arg second = gen(args[computed[1]], alpha, out);
            for (int i = mark; i < out.n; i++) {
                if (out[i].buffer) D.error(line, "expression too deeply nested for the combiners (one buffer)");
                for (int q = 0; q < out[i].nargs; q++) if (out[i].args[q].kind == A_BUF) D.error(line, "expression too deeply nested for the combiners (one buffer)");
            }
            if (out.n == mark) D.error(line, "internal: computed operand without a stage");
            list[computed[1]] = second;
        } else if (nc == 3) {
            D.error(line, "three computed operands in one combiner operation (simplify the expression)");
        }
        PStage st;
        memset(&st, 0, sizeof(st));
        st.func = func;
        for (int i = 0; i < n; i++) st.args[i] = list[i];
        st.nargs = n;
        st.scale = 1;
        out.push(A, st);
        return prev();
    }

    void partStages(VNode* v, bool alpha, Vec<PStage>& out) {
        Arg r = gen(v, alpha, out);
        if (r.kind != A_PREV) {
            PStage st;
            memset(&st, 0, sizeof(st));
            st.func = 0;
            st.args[0] = r;
            st.nargs = 1;
            st.scale = 1;
            out.push(A, st);
        }
    }

    // ------------------------------------------------------------------ uniform expression nodes
    Vec<CtrNode>* nodes = nullptr;
    struct Emitted { Node* n; int idx; };
    Vec<Emitted> emitted;
    int emitNode(Node* n) {
        for (int i = 0; i < emitted.n; i++) if (emitted[i].n == n) return emitted[i].idx;
        CtrNode c;
        memset(&c, 0, sizeof(c));
        c.a = c.b = c.c = -1;
        if (n->kind == N_CONST) { c.op = NODE_CONST; c.value = n->value; }
        else if (n->kind == N_UNIF) { c.op = NODE_UNIF; c.slot = n->slot; c.comp = n->lane; }
        else if (n->kind == N_PRIM) {
            c.op = n->op;
            int16_t kids[3] = {-1, -1, -1};
            for (int i = 0; i < n->nk; i++) kids[i] = (int16_t)emitNode(n->k[i]);
            c.a = kids[0]; c.b = kids[1]; c.c = kids[2];
        } else D.error(line, "internal: uniform node %d", n->kind);
        nodes->push(A, c);
        Emitted e = {n, nodes->n - 1};
        emitted.push(A, e);
        return nodes->n - 1;
    }
};

// What a gl3ds_Normal lane depends on: texture uses (one allowed) and their lanes, anything else
// per-pixel (varyings, lighting colors), per-pixel math the combiners can't do (error nodes).
struct NormalLeaves {
    int tex = -1;
    uint8_t lanes = 0;   // bit l: lane l of the texture use
    bool other = false, err = false;
};
static void normalLeaves(Node* n, NormalLeaves& L) {
    if (n->kind == N_ERR) { L.err = true; return; }
    if (n->kind == N_VAR) { L.other = true; return; }
    if (n->kind == N_SRC) {
        if (n->src < S_TEXUSE) { L.other = true; return; }
        int t = n->src - S_TEXUSE;
        if (L.tex >= 0 && L.tex != t) L.other = true;
        L.tex = t;
        L.lanes |= (uint8_t)(1u << n->lane);
        return;
    }
    if (n->uniform) return;
    for (int i = 0; i < n->nk; i++) normalLeaves(n->k[i], L);
}

void compileFragment(Arena& A, Strings& S, Diag& D, Shader* fs, FsResult* out) {
    FsGen* g = A.make<FsGen>();
    new (g) FsGen(A, S, D);
    g->sh = fs;
    g->leaves = &out->uniforms;
    Eval<FsGen> ev(*g, A, D);
    ev.run(fs);
    out->slots = g->slots;
    Planner* pl = A.make<Planner>();
    new (pl) Planner(*g);
    pl->nodes = &out->nodes;
    pl->line = fs->main ? fs->main->line : 0;
    if (fs->varyings.n > 16) D.error(0, "too many varyings");

    Node* col[4];
    for (int i = 0; i < 4; i++) col[i] = g->wroteColor ? g->outColor[i] : g->kc(0);
    if (!g->wroteColor) D.warn(0, "the fragment shader never writes gl_FragColor");

    // ---------------------------------------------------------------- alpha test from discard
    memset(&out->fs, 0, sizeof(out->fs));
    out->fs.alphaRefNode = -1;
    if (g->discardCond) {
        Node* c = g->discardCond;
        pl->line = g->discardLine;
        if (c->kind == N_ERR) D.error(c->line, "%s", c->msg);
        if (c->kind == N_CONST) {
            if (c->value != 0) { out->fs.alphaTest = 1; out->fs.alphaFunc = 0 /*NEVER*/; }
        } else {
            if (c->kind != N_CMP) D.error(g->discardLine, "discard needs a single comparison `x < k` (the PICA alpha test)");
            Node *a = c->k[0], *b = c->k[1];
            Node *x, *kk;
            bool kRight;
            if (b->uniform && !a->uniform) { x = a; kk = b; kRight = true; }
            else if (a->uniform && !b->uniform) { x = b; kk = a; kRight = false; }
            else D.error(g->discardLine, "discard condition must compare a per-pixel value with a constant / uniform");
            // keep-test (PICA): NEVER 0 ALWAYS 1 EQUAL 2 NOTEQUAL 3 LESS 4 LEQUAL 5 GREATER 6 GEQUAL 7
            uint8_t func = 1;
            switch (c->op) {
                case P_LT: func = kRight ? 7 : 5; break;   // x < k: keep x >= k ; k < x: keep x <= k
                case P_LE: func = kRight ? 6 : 4; break;   // x <= k: keep x > k ; k <= x: keep x < k
                case P_EQ: func = 3; break;
                case P_NE: func = 2; break;
            }
            // x must be the output alpha (or the output alpha is the constant 1: x replaces it)
            if (col[3] != x) {
                if (col[3]->kind == N_CONST && col[3]->value == 1.0f) col[3] = x;
                else D.error(g->discardLine, "discard can only test the output alpha on the PICA (alpha test): write gl_FragColor.a = <tested value>, or test gl_FragColor's alpha");
            }
            out->fs.alphaTest = 1;
            out->fs.alphaFunc = func;
            if (kk->kind == N_CONST) out->fs.alphaRef = kk->value;
            else out->fs.alphaRefNode = (int16_t)pl->emitNode(kk);
        }
    }
    pl->line = fs->main ? fs->main->line : 0;
    for (int i = 0; i < 4; i++) pl->check(col[i]);

    // ---------------------------------------------------------------- texture units
    int ntex = g->tex.n;
    if (ntex > 3) D.error(0, "the fragment shader samples %d texture / coordinate pairs; the PICA has 3 texture units", ntex);
    int special = -1;
    for (int i = 0; i < ntex; i++) {
        if (g->tex[i].kind != UNIT_2D) {
            if (special >= 0) D.error(0, "only one cube map / shadow / projective lookup (PICA texture unit 0)");
            special = i;
        }
    }
    int nextUnit = 0;
    if (special >= 0) { g->tex[special].unit = 0; nextUnit = 1; }
    for (int i = 0; i < ntex; i++) if (g->tex[i].unit < 0) g->tex[i].unit = nextUnit++;
    for (int i = 0; i < 4; i++) { out->fs.units[i].uniform = -1; out->fs.units[i].kind = UNIT_NONE; }
    for (int i = 0; i < ntex; i++) {
        TexUse& t = g->tex[i];
        CtrUnit& u = out->fs.units[t.unit];
        // sampler index: position in out->samplers
        int si = -1;
        for (int s = 0; s < out->samplers.n; s++) if (!strcmp(out->samplers[s].name, t.sampler->name)) si = s;
        if (si < 0) {
            UniformLeaf l;
            memset(&l, 0, sizeof(l));
            l.name = t.sampler->name;
            l.base = t.sampler->type.base;
            l.rows = l.cols = 1;
            l.count = 1;
            l.first = out->samplers.n;
            out->samplers.push(A, l);
            si = out->samplers.n - 1;
        }
        u.uniform = (int16_t)si;
        u.kind = (uint8_t)t.kind;
        uint8_t coordSet = (uint8_t)t.unit;
        // unit 2 can read texcoord1 when its coordinates equal unit 1's
        if (t.unit == 2) {
        }
        u.coord = coordSet;
        const char* vname = fs->varyings[t.varying]->name;
        static const uint8_t base[3] = {SEM_TC0, SEM_TC1, SEM_TC2};
        if (!(t.unit == 2 && coordSet == 1)) {
            for (int c = 0; c < 2; c++) { VaryingRoute r = {vname, t.comps[c], (uint8_t)(base[t.unit] + c)}; out->routes.push(A, r); }
        }
        if (t.ncomps == 3) { VaryingRoute r = {vname, t.comps[2], SEM_TC0W}; out->routes.push(A, r); }
    }

    // ---------------------------------------------------------------- vertex color lanes
    uint8_t used[16];
    memset(used, 0, sizeof(used));
    for (int i = 0; i < 4; i++) pl->collectVars(col[i], used);
    uint8_t laneFree = 0xF;
    // larger varyings first: vec4 / vec3 at lane 0, vec2 at 0-1 or 2-3, scalars anywhere
    for (int pass = 4; pass >= 1; pass--) {
        for (int v = 0; v < fs->varyings.n; v++) {
            if (!used[v]) continue;
            int n = 0, hi = 0;
            for (int c = 0; c < 4; c++) if (used[v] & (1u << c)) { n++; hi = c + 1; }
            int span = n == 1 ? 1 : hi;
            if (span != pass) continue;
            if (span == 1) {
                int comp = 0;
                while (!(used[v] & (1u << comp))) comp++;
                int lane = -1;
                for (int l = 3; l >= 0; l--) if (laneFree & (1u << l)) { lane = l; break; }
                if (lane < 0) D.error(fs->varyings[v]->line, "too many varyings used as colors: the PICA interpolates one color (4 components)");
                pl->colorLane[v][comp] = (uint8_t)lane;
                laneFree &= (uint8_t)~(1u << lane);
                continue;
            }
            int start = -1;
            for (int s = 0; s + span <= 4; s += (span == 2 ? 2 : 4)) {
                uint8_t m = (uint8_t)(((1u << span) - 1) << s);
                if ((laneFree & m) == m) { start = s; break; }
            }
            if (start < 0) D.error(fs->varyings[v]->line, "too many varyings used as colors: the PICA interpolates one color (4 components)");
            for (int c = 0; c < span; c++) {
                pl->colorLane[v][c] = (uint8_t)(start + c);
                laneFree &= (uint8_t)~(1u << (start + c));
            }
        }
    }
    for (int v = 0; v < fs->varyings.n; v++)
        for (int c = 0; c < 4; c++)
            if (pl->colorLane[v][c] != 0xFF) {
                VaryingRoute r = {fs->varyings[v]->name, (uint8_t)c, (uint8_t)(SEM_COLOR + pl->colorLane[v][c])};
                out->routes.push(A, r);
            }
    for (int i = 0; i < 4; i++) col[i] = pl->remap(col[i]);
    uint32_t flags = FS_PRESENT;
    for (int i = 0; i < 4; i++) {
        if (pl->usesSource(col[i], S_FRAG_PRI) || pl->usesSource(col[i], S_FRAG_SEC)) flags |= FS_LIGHTING;
        if (pl->usesSource(col[i], S_FRAG_SEC)) flags |= FS_SECONDARY;
    }
    if (flags & FS_LIGHTING) {
        for (int c = 0; c < 4; c++) { VaryingRoute r = {"gl3ds_EyeNormal", (uint8_t)c, (uint8_t)(SEM_NQ + c)}; out->routes.push(A, r); }
        for (int c = 0; c < 3; c++) { VaryingRoute r = {"gl3ds_EyePosition", (uint8_t)c, (uint8_t)(SEM_VIEW + c)}; out->routes.push(A, r); }
    }

    // ---------------------------------------------------------------- stages
    VNode* rgb = pl->fold(pl->vec3(col[0], col[1], col[2]), false);
    VNode* alpha = pl->fold(pl->vecAlpha(col[3]), true);
    Vec<PStage> rs, as;
    pl->partStages(rgb, false, rs);
    pl->partStages(alpha, true, as);
    // A second constant comes from the combiner buffer's initial color, which the PICA shows from
    // stage 1 on (stage 0 reads zero): a first stage needing two constants is moved to stage 1.
    auto twoConsts = [&](Vec<PStage>& L, bool alpha) {
        if (!L.n) return false;
        const PStage& p = L[0];
        const Arg* seen = nullptr;
        for (int q = 0; q < p.nargs; q++) {
            if (p.args[q].kind != A_CONST) continue;
            if (seen && !Planner::constEq(*seen, p.args[q], alpha)) return true;
            seen = &p.args[q];
        }
        return false;
    };
    if (twoConsts(rs, false) || twoConsts(as, true)) {
        PStage pass;
        memset(&pass, 0, sizeof(pass));
        pass.func = 0;
        pass.args[0].kind = A_SRC;
        pass.args[0].src = 0;   // vertex color (ignored by the next stage)
        pass.nargs = 1;
        pass.scale = 1;
        for (int part = 0; part < 2; part++) {
            Vec<PStage>& L = part ? as : rs;
            L.push(A, pass);
            for (int i = L.n - 1; i > 0; i--) L[i] = L[i - 1];
            L[0] = pass;
            for (int i = 0; i < L.n; i++) if (L[i].buffer && i > 3) D.error(pl->line, "expression too long for the combiners (the buffer keeps stages 0-3 only)");
        }
    }
    int n = rs.n > as.n ? rs.n : as.n;
    if (n > 6) D.error(pl->line, "the fragment shader needs %d combiner stages (the PICA has 6)", n);
    out->fs.nstages = (uint32_t)n;
    for (int s = 0; s < 6; s++) {
        CtrStage& st = out->fs.st[s];
        st.srcRgb = st.srcAlpha = (uint16_t)(0xF | (0xF << 4) | (0xF << 8));
        st.opRgb = st.opAlpha = 0;
        st.funcRgb = st.funcAlpha = 0;
        st.scaleRgb = st.scaleAlpha = 0;
        st.color = 0;
        for (int l = 0; l < 4; l++) st.constNode[l] = -1;
    }
    // a stage needing a second, different constant reads it from the combiner buffer's initial
    // color (when that part never writes the buffer: then every stage sees the initial color)
    bool bufFree[2] = {true, true};
    for (int i = 0; i < rs.n; i++) if (rs[i].buffer) bufFree[0] = false;
    for (int i = 0; i < as.n; i++) if (as[i].buffer) bufFree[1] = false;
    Arg* bufConst[2] = {nullptr, nullptr};
    for (int s = 0; s < n; s++) {
        CtrStage& st = out->fs.st[s];
        Arg* rc = nullptr;
        Arg* ac = nullptr;
        for (int part = 0; part < 2; part++) {
            Vec<PStage>& L = part ? as : rs;
            if (s >= L.n) continue;
            PStage& p = L[s];
            uint16_t src = 0, opv = 0;
            for (int q = 0; q < 3; q++) {
                Arg a = q < p.nargs ? p.args[q] : Planner::prev();
                uint8_t sc = a.kind == A_SRC ? a.src : a.kind == A_PREV ? 0xF : a.kind == A_BUF ? 0xD : 0xE;
                uint8_t oc = a.kind == A_SRC ? a.op : 0;
                if (a.kind == A_CONST) {
                    Arg*& seen = part ? ac : rc;
                    if (seen && !Planner::constEq(*seen, p.args[q], part == 1)) {
                        Arg*& bc = bufConst[part];
                        if (bc && Planner::constEq(*bc, p.args[q], part == 1)) sc = 0xD;
                        else if (!bc && bufFree[part]) { bc = &p.args[q]; sc = 0xD; }
                        else D.error(pl->line, "three different constants in one combiner stage (simplify the expression)");
                    } else {
                        seen = &p.args[q];
                    }
                }
                src |= (uint16_t)(sc << (4 * q));
                opv |= (uint16_t)(oc << (4 * q));
            }
            uint16_t scale = p.scale == 4 ? 2 : p.scale == 2 ? 1 : 0;
            if (part == 0) {
                st.srcRgb = src; st.opRgb = opv; st.funcRgb = p.func; st.scaleRgb = scale;
                if (p.buffer) out->fs.bufRgb |= (uint8_t)(1u << s);
            } else {
                st.srcAlpha = src; st.opAlpha = opv; st.funcAlpha = p.func; st.scaleAlpha = scale;
                if (p.buffer) out->fs.bufAlpha |= (uint8_t)(1u << s);
            }
        }
        // constant color
        uint32_t color = 0;
        Node* lanes[4] = {nullptr, nullptr, nullptr, nullptr};
        if (rc) for (int i = 0; i < 3; i++) lanes[i] = rc->c[i];
        if (ac) lanes[3] = ac->c[0];
        for (int l = 0; l < 4; l++) {
            if (!lanes[l]) continue;
            if (lanes[l]->kind == N_CONST) {
                float f = lanes[l]->value;
                f = f < 0 ? 0 : f > 1 ? 1 : f;
                color |= (uint32_t)(f * 255.0f + 0.5f) << (8 * l);
            } else {
                st.constNode[l] = (int16_t)pl->emitNode(lanes[l]);
            }
        }
        st.color = color;
    }
    // buffer color: the second constants
    for (int l = 0; l < 4; l++) out->fs.bufNode[l] = -1;
    {
        uint32_t color = 0xFFFFFFFFu;
        Node* lanes[4] = {nullptr, nullptr, nullptr, nullptr};
        if (bufConst[0]) for (int i = 0; i < 3; i++) lanes[i] = bufConst[0]->c[i];
        if (bufConst[1]) lanes[3] = bufConst[1]->c[0];
        for (int l = 0; l < 4; l++) {
            if (!lanes[l]) continue;
            color &= ~(0xFFu << (8 * l));
            if (lanes[l]->kind == N_CONST) {
                float f = lanes[l]->value;
                f = f < 0 ? 0 : f > 1 ? 1 : f;
                color |= (uint32_t)(f * 255.0f + 0.5f) << (8 * l);
            } else {
                out->fs.bufNode[l] = (int16_t)pl->emitNode(lanes[l]);
            }
        }
        out->fs.bufColor = color;
    }
    // ---------------------------------------------------------------- normal map (gl3ds_Normal)
    // The lighting unit reads the normal straight from a texture unit (rgb * 2 - 1, rotated by
    // the interpolated tangent-frame quaternion): gl3ds_Normal must be the x, y (and z) of ONE
    // lookup, x from its red, y from its green; whatever scaling the shader does is not applied.
    // z from anything else (constant, sqrt(1 - x^2 - y^2)...) = z reconstructed by the PICA.
    if (g->wroteNormal) {
        NormalLeaves L[3];
        bool constant = true;
        for (int i = 0; i < 3; i++) {
            normalLeaves(g->outNormal[i], L[i]);
            constant = constant && g->outNormal[i]->uniform && L[i].lanes == 0;
        }
        if (constant) {
            Node** n = g->outNormal;
            bool up = n[0]->kind == N_CONST && n[1]->kind == N_CONST && n[2]->kind == N_CONST && n[0]->value == 0 && n[1]->value == 0 && n[2]->value > 0;
            if (!up) D.warn(0, "gl3ds_Normal is not from a texture: ignored (the lighting unit takes the normal from a normal map only)");
        } else {
            int tex = L[0].tex;
            bool ok = tex >= 0 && !L[0].err && !L[0].other && !L[1].err && !L[1].other && L[0].lanes == 1 && L[1].tex == tex && L[1].lanes == 2 && g->tex[tex].kind == UNIT_2D;
            if (!ok) D.error(0, "gl3ds_Normal must come from one normal-map lookup: x from its red, y from its green (e.g. texture2D(map, uv).xyz * 2.0 - 1.0)");
            bool zFromMap = !L[2].err && !L[2].other && L[2].tex == tex && L[2].lanes == 4;
            out->fs.bump = (uint16_t)(g->tex[tex].unit | (zFromMap ? 0 : 0x100));
            flags |= FS_BUMP;
            if (!(flags & FS_LIGHTING)) D.warn(0, "gl3ds_Normal has no effect: the shader does not use gl3ds_FragmentPrimaryColor / SecondaryColor");
        }
    }
    out->fs.flags = flags;
}

}  // namespace glsl
