// Generic symbolic evaluator of a checked GLSL AST.
//
// The PICA has no fragment ALU and its vertex unit has no memory, so every shader is executed
// "abstractly" once at compile time over a value domain D:
//   - the vertex code generator's domain (values = constants or virtual registers; operations
//     emit PICA instructions),
//   - the fragment lowering's domain (values = symbolic combiner expressions),
//   - the float domain (constant folding, and the host reference interpreter in the tests).
// Functions are inlined, loops are unrolled (their conditions must fold to constants, as GLSL
// ES 1.00 Appendix A requires), and control flow becomes predication: a statement under a
// runtime condition assigns select(pred, new, old). return / break / continue set predicate
// flags. The domain folds constants, so code with constant conditions costs nothing.
//
// Domain interface (D):
//   typedef ... Comp;                       one scalar component
//   Comp k(float v);                        constant
//   bool constant(Comp c, float* v);        is it a known constant?
//   bool same(Comp a, Comp b);              identical values (predicate identity)
//   void op(int prim, int n, Comp* r, const Comp* a, const Comp* b, const Comp* c);  // P_*
//   void dots(int count, int n, Comp* r, const Comp* const* as, const Comp* b);
//   void texture(int builtin, Symbol* sampler, const Comp* coord, int ncoord, const Comp* extra, Comp* out4, int line);
//   void discard(Comp cond, int line);
//   bool uniformIndex(Symbol* arr, int elemComps, Comp index, int off, int n, Comp* out, int line);
//   void bindUniform(Symbol* s, Comp* out);   (typeComps comps)
//   void bindInput(Symbol* s, Comp* out);
//   void output(Symbol* s, const Comp* v);
#pragma once
#include "ast.h"

namespace glsl {

// Componentwise primitives every domain implements. Booleans are 0 / 1.
enum Prim {
    P_ADD, P_SUB, P_MUL, P_DIV, P_NEG, P_MIN, P_MAX, P_MAD,    // MAD: a * b + c
    P_LT, P_LE, P_EQ, P_NE, P_AND, P_OR, P_NOT,
    P_FLOOR, P_RCP, P_RSQ, P_EX2, P_LG2, P_SIN, P_COS, P_ABS,
    P_SELECT,                                                   // a ? b : c (a boolean)
};

template <class D>
struct Eval {
    typedef typename D::Comp C;

    struct Value {
        C* c;
        int n;
        Symbol* sampler;
    };
    struct Binding {
        C* c;
        int n;
        C declPred;
        Symbol* sampler;
    };
    struct LVal {
        C* base;          // storage
        int* offs;        // component offsets (element 0 when dynamic)
        int n;
        C declPred;
        // dynamic index: element e lives at offs[k] + e * stride, e < count
        bool dyn;
        C index;
        int stride, count;
    };
    struct LoopCtx {
        C brk, cont;
        C iterPred;
    };
    struct FnCtx {
        C ret;
        C entryPred;
        C* retVal;
        int retN;
    };

    D& d;
    Arena& A;
    Diag& diag;
    Shader* sh = nullptr;
    C pred;
    C blockBase;
    LoopCtx* loop = nullptr;
    FnCtx* fn = nullptr;
    int depth = 0;
    long steps = 0;

    Eval(D& dom, Arena& a, Diag& dg) : d(dom), A(a), diag(dg) { pred = d.k(1.0f); }

    // ------------------------------------------------------------------ helpers
    bool isTrue(C c) { float v; return d.constant(c, &v) && v != 0.0f; }
    bool isFalse(C c) { float v; return d.constant(c, &v) && v == 0.0f; }
    C k(float v) { return d.k(v); }
    C* comps(int n) { return A.arr<C>((size_t)(n > 0 ? n : 1)); }
    C op1(int p, C a) { C r; d.op(p, 1, &r, &a, nullptr, nullptr); return r; }
    C op2(int p, C a, C b) { C r; d.op(p, 1, &r, &a, &b, nullptr); return r; }
    C band(C a, C b) {
        if (isTrue(a)) return b;
        if (isTrue(b)) return a;
        if (isFalse(a) || isFalse(b)) return k(0);
        if (d.same(a, b)) return a;
        return op2(P_AND, a, b);
    }
    C bor(C a, C b) {
        if (isFalse(a)) return b;
        if (isFalse(b)) return a;
        if (isTrue(a) || isTrue(b)) return k(1);
        if (d.same(a, b)) return a;
        return op2(P_OR, a, b);
    }
    C bnot(C a) {
        float v;
        if (d.constant(a, &v)) return k(v != 0.0f ? 0.0f : 1.0f);
        return op1(P_NOT, a);
    }
    Value val(int n) { Value v; v.c = comps(n); v.n = n; v.sampler = nullptr; return v; }
    Value constVal(const float* f, int n) {
        Value v = val(n);
        for (int i = 0; i < n; i++) v.c[i] = k(f[i]);
        return v;
    }
    Value splat(C c, int n) { Value v = val(n); for (int i = 0; i < n; i++) v.c[i] = c; return v; }

    // n-wide primitive (any n: processed in chunks of 4)
    void opN(int p, int n, C* r, const C* a, const C* b, const C* c) {
        for (int i = 0; i < n; i += 4) {
            int m = n - i < 4 ? n - i : 4;
            d.op(p, m, r + i, a + i, b ? b + i : nullptr, c ? c + i : nullptr);
        }
    }
    Value apply(int p, const Value& a) { Value r = val(a.n); opN(p, a.n, r.c, a.c, nullptr, nullptr); return r; }
    Value apply(int p, const Value& a, const Value& b) {
        int n = a.n > b.n ? a.n : b.n;
        Value x = widen(a, n), y = widen(b, n), r = val(n);
        opN(p, n, r.c, x.c, y.c, nullptr);
        return r;
    }
    Value apply(int p, const Value& a, const Value& b, const Value& c) {
        int n = a.n > b.n ? a.n : b.n;
        if (c.n > n) n = c.n;
        Value x = widen(a, n), y = widen(b, n), z = widen(c, n), r = val(n);
        opN(p, n, r.c, x.c, y.c, z.c);
        return r;
    }
    Value widen(const Value& a, int n) {
        if (a.n == n) return a;
        if (a.n == 1) return splat(a.c[0], n);
        diag.error(0, "internal: size mismatch (%d vs %d)", a.n, n);
    }
    Value kv(float f, int n) { return splat(k(f), n); }
    Value select(C cond, const Value& a, const Value& b) {
        if (isTrue(cond)) return a;
        if (isFalse(cond)) return b;
        Value r = val(a.n);
        Value cc = splat(cond, a.n);
        opN(P_SELECT, a.n, r.c, cc.c, a.c, b.c);
        return r;
    }
    C dot(const Value& a, const Value& b) {
        C r;
        const C* rows[1] = {a.c};
        d.dots(1, a.n, &r, rows, b.c);
        return r;
    }

    // ------------------------------------------------------------------ bindings
    Binding* bindingOf(Symbol* s) { return (Binding*)s->binding; }
    Binding* declare(Symbol* s) {
        Binding* b = A.make<Binding>();
        b->n = typeComps(s->type);
        b->c = comps(b->n);
        for (int i = 0; i < b->n; i++) b->c[i] = k(0);
        b->declPred = pred;
        s->binding = b;
        return b;
    }

    // ------------------------------------------------------------------ predicate flags
    void refreshPred() {
        C p = blockBase;
        if (fn) p = band(p, bnot(fn->ret));
        if (loop) p = band(p, band(bnot(loop->brk), bnot(loop->cont)));
        pred = p;
    }
    // flag |= pred, exact when pred is the context's entry predicate
    C setFlag(C flag, C entry) {
        if (d.same(pred, entry)) return k(1);
        return bor(flag, pred);
    }

    // ------------------------------------------------------------------ statements
    void execBlock(Stmt** list, int n) {
        C savedBase = blockBase;
        blockBase = pred;
        for (int i = 0; i < n; i++) {
            if (isFalse(pred)) break;
            exec(list[i]);
            refreshPred();
        }
        blockBase = savedBase;
    }

    void exec(Stmt* s) {
        if (!s) return;
        d.line = s->line;
        if (++steps > 2000000) diag.error(s->line, "shader too complex to evaluate (loop unrolling)");
        switch (s->kind) {
            case S_EMPTY: break;
            case S_EXPR: if (s->e) eval(s->e); break;
            case S_DECL:
                for (int i = 0; i < s->ndecl; i++) {
                    Symbol* sym = s->decls[i];
                    if (isSampler(sym->type)) {
                        Binding* b = A.make<Binding>();
                        b->declPred = pred;
                        sym->binding = b;
                        if (s->inits[i]) b->sampler = eval(s->inits[i]).sampler;
                        continue;
                    }
                    Value init;
                    bool hasInit = s->inits[i] != nullptr;
                    if (hasInit) init = eval(s->inits[i]);
                    Binding* b = declare(sym);
                    if (hasInit) for (int k2 = 0; k2 < b->n; k2++) b->c[k2] = init.c[k2];
                }
                break;
            case S_BLOCK: execBlock(s->list, s->n); break;
            case S_IF: {
                Value c = eval(s->e);
                C cv = c.c[0];
                if (isTrue(cv)) { exec(s->body); break; }
                if (isFalse(cv)) { exec(s->els); break; }
                C p = pred, base = blockBase;
                pred = band(p, cv);
                blockBase = pred;
                exec(s->body);
                if (s->els) {
                    pred = band(p, bnot(cv));
                    blockBase = pred;
                    exec(s->els);
                }
                pred = p;
                blockBase = base;
                break;
            }
            case S_FOR: case S_WHILE: case S_DO: execLoop(s); break;
            case S_RETURN: {
                if (!fn) diag.error(s->line, "return outside a function");
                if (s->e) {
                    Value v = eval(s->e);
                    LVal lv;
                    lv.base = fn->retVal;
                    lv.n = fn->retN;
                    lv.offs = A.arr<int>((size_t)lv.n);
                    for (int i = 0; i < lv.n; i++) lv.offs[i] = i;
                    lv.declPred = fn->entryPred;
                    lv.dyn = false;
                    store(lv, v.c);
                }
                fn->ret = setFlag(fn->ret, fn->entryPred);
                break;
            }
            case S_BREAK:
                if (!loop) diag.error(s->line, "break outside a loop");
                loop->brk = setFlag(loop->brk, loop->iterPred);
                break;
            case S_CONTINUE:
                if (!loop) diag.error(s->line, "continue outside a loop");
                loop->cont = setFlag(loop->cont, loop->iterPred);
                break;
            case S_DISCARD:
                // values computed after a discard do not matter: no predicate flag
                d.discard(pred, s->line);
                break;
        }
    }

    void execLoop(Stmt* s) {
        LoopCtx ctx;
        ctx.brk = k(0);
        ctx.cont = k(0);
        LoopCtx* saved = loop;
        C savedBase = blockBase;
        if (s->kind == S_FOR) exec(s->init);
        C entry = pred;
        loop = &ctx;
        for (int iter = 0;; iter++) {
            if (iter >= 1024) diag.error(s->line, "loop does not end after 1024 iterations at compile time: loop bounds must be constant and loop counters updated in the for-step (a counter changed after a run-time break / continue / return is not a compile-time value)");
            if (s->kind != S_DO || iter > 0) {
                if (s->e) {
                    loop = saved;  // the condition is evaluated outside the body's flags
                    pred = entry;
                    C c = eval(s->e).c[0];
                    loop = &ctx;
                    if (isFalse(c)) break;
                    if (!isTrue(c)) {
                        // runtime condition: leave when it becomes false (needs a bound that folds)
                        pred = band(entry, bnot(ctx.brk));
                        ctx.brk = bor(ctx.brk, band(pred, bnot(c)));
                    }
                }
            }
            if (isTrue(ctx.brk)) break;
            ctx.cont = k(0);
            pred = band(entry, bnot(ctx.brk));
            if (isFalse(pred)) break;
            ctx.iterPred = pred;
            blockBase = pred;
            exec(s->body);
            pred = entry;
            blockBase = entry;
            if (s->kind == S_FOR && s->step) {
                loop = saved;
                eval(s->step);
                loop = &ctx;
            }
            if (isTrue(ctx.brk)) break;
        }
        loop = saved;
        pred = entry;
        blockBase = savedBase;
    }

    // ------------------------------------------------------------------ lvalues
    LVal lval(Expr* e) {
        LVal lv;
        memset(&lv, 0, sizeof(lv));
        switch (e->op) {
            case E_VAR: {
                Binding* b = bindingOf(e->sym);
                if (!b) b = declare(e->sym);
                lv.base = b->c;
                lv.n = b->n;
                lv.offs = A.arr<int>((size_t)lv.n);
                for (int i = 0; i < lv.n; i++) lv.offs[i] = i;
                lv.declPred = b->declPred;
                return lv;
            }
            case E_SWIZZLE: {
                LVal in = lval(e->a);
                if (in.dyn) diag.error(e->line, "swizzle of a dynamically indexed value cannot be assigned");
                lv = in;
                lv.n = e->nswz;
                lv.offs = A.arr<int>(4);
                for (int i = 0; i < e->nswz; i++) lv.offs[i] = in.offs[e->swz[i]];
                return lv;
            }
            case E_FIELD: {
                LVal in = lval(e->a);
                if (in.dyn) diag.error(e->line, "field of a dynamically indexed struct cannot be assigned");
                const Field& f = e->a->type.st->fields[e->field];
                lv = in;
                lv.n = typeComps(f.type);
                lv.offs = in.offs + f.offset;
                return lv;
            }
            case E_INDEX: {
                LVal in = lval(e->a);
                if (in.dyn) diag.error(e->line, "nested dynamic indexing is not supported");
                Value iv = eval(e->b);
                int esz = typeComps(e->type);
                int count = indexCount(e->a->type);
                float f;
                lv = in;
                lv.n = esz;
                if (d.constant(iv.c[0], &f)) {
                    int i = (int)f;
                    if (i < 0 || i >= count) diag.error(e->line, "index %d out of range [0, %d)", i, count);
                    lv.offs = in.offs + i * esz;
                } else {
                    lv.dyn = true;
                    lv.index = iv.c[0];
                    lv.stride = esz;
                    lv.count = count;
                    lv.offs = in.offs;
                }
                return lv;
            }
            default:
                diag.error(e->line, "expression is not assignable");
        }
    }
    int indexCount(const Type& t) {
        if (t.array) return t.array;
        if (isMatrix(t)) return t.cols;
        return t.rows;
    }

    // Writes v (lv.n comps) under the current predicate.
    void store(const LVal& lv, const C* v) {
        if (isFalse(pred)) return;
        if (!lv.dyn) {
            bool direct = d.same(pred, lv.declPred) || isTrue(pred);
            if (direct) {
                for (int i = 0; i < lv.n; i++) lv.base[lv.offs[i]] = v[i];
            } else {
                Value nv; nv.c = (C*)v; nv.n = lv.n;
                Value old = val(lv.n);
                for (int i = 0; i < lv.n; i++) old.c[i] = lv.base[lv.offs[i]];
                Value r = select(pred, nv, old);
                for (int i = 0; i < lv.n; i++) lv.base[lv.offs[i]] = r.c[i];
            }
            return;
        }
        // dynamic index: each element is written when index == e
        C saved = pred;
        for (int e = 0; e < lv.count; e++) {
            C hit = op2(P_EQ, lv.index, k((float)e));
            pred = band(saved, hit);
            LVal el = lv;
            el.dyn = false;
            el.offs = A.arr<int>((size_t)lv.n);
            for (int i = 0; i < lv.n; i++) el.offs[i] = lv.offs[i] + e * lv.stride;
            el.declPred = k(-1);  // never "same": always select
            store(el, v);
        }
        pred = saved;
    }

    Value load(const LVal& lv) {
        Value r = val(lv.n);
        if (!lv.dyn) {
            for (int i = 0; i < lv.n; i++) r.c[i] = lv.base[lv.offs[i]];
            return r;
        }
        for (int i = 0; i < lv.n; i++) r.c[i] = lv.base[lv.offs[i]];
        for (int e = 1; e < lv.count; e++) {
            Value el = val(lv.n);
            for (int i = 0; i < lv.n; i++) el.c[i] = lv.base[lv.offs[i] + e * lv.stride];
            r = select(op2(P_EQ, lv.index, k((float)e)), el, r);
        }
        return r;
    }

    // ------------------------------------------------------------------ expressions
    Value eval(Expr* e) {
        d.line = e->line;
        switch (e->op) {
            case E_CONST: return constVal(e->cval, typeComps(e->type));
            case E_VAR: {
                Symbol* s = e->sym;
                if (s->constVal) return constVal(s->constVal, typeComps(s->type));
                Binding* b = bindingOf(s);
                if (!b) {
                    if (isSampler(s->type)) { Value v = val(1); v.sampler = s; return v; }
                    b = declare(s);
                }
                if (isSampler(s->type)) { Value v = val(1); v.sampler = b->sampler ? b->sampler : s; return v; }
                Value v = val(b->n);
                for (int i = 0; i < b->n; i++) v.c[i] = b->c[i];
                return v;
            }
            case E_SWIZZLE: {
                Value a = eval(e->a);
                Value r = val(e->nswz);
                for (int i = 0; i < e->nswz; i++) r.c[i] = a.c[e->swz[i]];
                return r;
            }
            case E_FIELD: {
                Value a = eval(e->a);
                const Field& f = e->a->type.st->fields[e->field];
                Value r = val(typeComps(f.type));
                for (int i = 0; i < r.n; i++) r.c[i] = a.c[f.offset + i];
                return r;
            }
            case E_INDEX: return evalIndex(e);
            case E_CALL: return call(e);
            case E_BUILTIN: return builtin(e);
            case E_CTOR: return ctor(e);
            case E_NEG: return apply(P_NEG, eval(e->a));
            case E_NOT: return apply(P_NOT, eval(e->a));
            case E_PREINC: case E_PREDEC: case E_POSTINC: case E_POSTDEC: {
                LVal lv = lval(e->a);
                Value old = load(lv);
                Value nv = apply(e->op == E_PREINC || e->op == E_POSTINC ? P_ADD : P_SUB, old, kv(1.0f, old.n));
                store(lv, nv.c);
                return (e->op == E_PREINC || e->op == E_PREDEC) ? nv : old;
            }
            case E_AND: case E_OR: {
                Value a = eval(e->a);
                C av = a.c[0];
                if (e->op == E_AND && isFalse(av)) return a;
                if (e->op == E_OR && isTrue(av)) return a;
                C p = pred;
                pred = e->op == E_AND ? band(p, av) : band(p, bnot(av));
                Value b = eval(e->b);
                pred = p;
                Value r = val(1);
                r.c[0] = e->op == E_AND ? band(av, b.c[0]) : bor(av, b.c[0]);
                return r;
            }
            case E_XOR: {
                Value a = eval(e->a), b = eval(e->b);
                return apply(P_NE, a, b);
            }
            case E_ASSIGN: {
                Value v = eval(e->b);
                LVal lv = lval(e->a);
                store(lv, v.c);
                return v;
            }
            case E_ADDASSIGN: case E_SUBASSIGN: case E_MULASSIGN: case E_DIVASSIGN: {
                LVal lv = lval(e->a);
                Value old = load(lv);
                Value b = eval(e->b);
                int op = e->op == E_ADDASSIGN ? E_ADD : e->op == E_SUBASSIGN ? E_SUB : e->op == E_MULASSIGN ? E_MUL : E_DIV;
                Value nv = binary(op, old, e->a->type, b, e->b->type, e->a->type, e->line);
                store(lv, nv.c);
                return nv;
            }
            case E_TERNARY: {
                Value c = eval(e->a);
                C cv = c.c[0];
                if (isTrue(cv)) return eval(e->b);
                if (isFalse(cv)) return eval(e->c);
                C p = pred;
                pred = band(p, cv);
                Value a = eval(e->b);
                pred = band(p, bnot(cv));
                Value b = eval(e->c);
                pred = p;
                if (a.sampler || b.sampler) diag.error(e->line, "selecting a sampler at run time is not supported");
                return select(cv, a, b);
            }
            case E_SEQ: eval(e->a); return eval(e->b);
            default:
                return binary(e->op, eval(e->a), e->a->type, eval(e->b), e->b->type, e->type, e->line);
        }
    }

    Value evalIndex(Expr* e) {
        Value iv = eval(e->b);
        float f;
        int esz = typeComps(e->type);
        int count = indexCount(e->a->type);
        if (d.constant(iv.c[0], &f)) {
            int i = (int)f;
            if (i < 0 || i >= count) diag.error(e->line, "index %d out of range [0, %d)", i, count);
            // uniform array element: read straight from the binding (no copy of the array)
            Value a = eval(e->a);
            Value r = val(esz);
            for (int k2 = 0; k2 < esz; k2++) r.c[k2] = a.c[i * esz + k2];
            return r;
        }
        // dynamic: uniform arrays may be indexed by the domain (PICA relative addressing)
        Expr* root = e->a;
        int off = 0;
        if (root->op == E_VAR && root->sym->qual == Q_UNIFORM && root->type.array) {
            Value r = val(esz);
            if (d.uniformIndex(root->sym, esz, iv.c[0], off, esz, r.c, e->line)) return r;
        }
        LVal lv;
        memset(&lv, 0, sizeof(lv));
        Value a = eval(e->a);
        lv.base = a.c;
        lv.n = esz;
        lv.offs = A.arr<int>((size_t)esz);
        for (int i = 0; i < esz; i++) lv.offs[i] = i;
        lv.dyn = true;
        lv.index = iv.c[0];
        lv.stride = esz;
        lv.count = count;
        return load(lv);
    }

    // componentwise binary op with GLSL's scalar / vector / matrix rules
    Value binary(int op, Value a, const Type& ta, Value b, const Type& tb, const Type& tr, int line) {
        switch (op) {
            case E_LT: return apply(P_LT, a, b);
            case E_GT: return apply(P_LT, b, a);
            case E_LE: return apply(P_LE, a, b);
            case E_GE: return apply(P_LE, b, a);
            case E_EQ: case E_NE: {
                // whole-value comparison
                Value eq = apply(P_EQ, a, b);
                C r = eq.c[0];
                for (int i = 1; i < eq.n; i++) r = band(r, eq.c[i]);
                Value v = val(1);
                v.c[0] = op == E_EQ ? r : bnot(r);
                return v;
            }
            case E_MOD: {
                Value q = apply(P_FLOOR, apply(P_DIV, a, b));
                return apply(P_SUB, a, apply(P_MUL, widen(b, q.n), q));
            }
            case E_MUL:
                if (isMatrix(ta) && isMatrix(tb)) return matMat(a, ta, b, tb);
                if (isMatrix(ta) && isVector(tb)) return matVec(a, ta, b);
                if (isVector(ta) && isMatrix(tb)) return vecMat(a, b, tb);
                break;
            default: break;
        }
        int p = op == E_ADD ? P_ADD : op == E_SUB ? P_SUB : op == E_MUL ? P_MUL : op == E_DIV ? P_DIV : -1;
        if (p < 0) diag.error(line, "internal: bad binary operator %d", op);
        Value r = apply(p, a, b);
        if (p == P_DIV && ta.base == BT_INT && tb.base == BT_INT) r = trunc(r);
        return r;
    }
    Value trunc(const Value& x) {
        // sign(x) * floor(|x|)
        Value ax = apply(P_ABS, x);
        Value fl = apply(P_FLOOR, ax);
        Value neg = apply(P_LT, x, kv(0, x.n));
        return select1(neg, apply(P_NEG, fl), fl);
    }
    Value select1(const Value& cond, const Value& a, const Value& b) {
        Value r = val(a.n);
        opN(P_SELECT, a.n, r.c, cond.c, a.c, b.c);
        return r;
    }
    // matrices are column-major component lists: m[c * rows + r]
    Value matVec(const Value& m, const Type& tm, const Value& v) {
        int R = tm.rows, Cn = tm.cols;
        Value r = val(R);
        C* rowc = comps(R * Cn);
        const C* rows[4];
        for (int i = 0; i < R; i++) {
            for (int c = 0; c < Cn; c++) rowc[i * Cn + c] = m.c[c * R + i];
            rows[i] = rowc + i * Cn;
        }
        d.dots(R, Cn, r.c, rows, v.c);
        return r;
    }
    Value vecMat(const Value& v, const Value& m, const Type& tm) {
        int R = tm.rows, Cn = tm.cols;
        Value r = val(Cn);
        const C* cols[4];
        for (int c = 0; c < Cn; c++) cols[c] = m.c + c * R;
        d.dots(Cn, R, r.c, cols, v.c);
        return r;
    }
    Value matMat(const Value& a, const Type& ta, const Value& b, const Type& tb) {
        int R = ta.rows, Cn = tb.cols, Kn = ta.cols;
        Value r = val(R * Cn);
        for (int c = 0; c < Cn; c++) {
            Value col; col.c = b.c + c * tb.rows; col.n = Kn; col.sampler = nullptr;
            Value rc = matVec(a, ta, col);
            for (int i = 0; i < R; i++) r.c[c * R + i] = rc.c[i];
        }
        return r;
    }

    Value ctor(Expr* e) {
        const Type& t = e->type;
        int n = typeComps(t);
        Value r = val(n);
        if (t.base == BT_STRUCT || t.array) {
            int o = 0;
            for (int i = 0; i < e->nargs; i++) {
                Value a = eval(e->args[i]);
                for (int k2 = 0; k2 < a.n && o < n; k2++) r.c[o++] = a.c[k2];
            }
            return r;
        }
        if (isMatrix(t)) {
            if (e->nargs == 1 && isScalar(e->args[0]->type)) {
                Value a = eval(e->args[0]);
                for (int c = 0; c < t.cols; c++)
                    for (int rr = 0; rr < t.rows; rr++) r.c[c * t.rows + rr] = c == rr ? a.c[0] : k(0);
                return r;
            }
            if (e->nargs == 1 && isMatrix(e->args[0]->type)) {
                const Type& sa = e->args[0]->type;
                Value a = eval(e->args[0]);
                for (int c = 0; c < t.cols; c++)
                    for (int rr = 0; rr < t.rows; rr++)
                        r.c[c * t.rows + rr] = (c < sa.cols && rr < sa.rows) ? a.c[c * sa.rows + rr] : k(c == rr ? 1.0f : 0.0f);
                return r;
            }
        }
        // vectors / scalars / matrices from components
        int o = 0;
        for (int i = 0; i < e->nargs; i++) {
            Value a = eval(e->args[i]);
            Value cv = convert(a, e->args[i]->type, t.base);
            for (int k2 = 0; k2 < cv.n && o < n; k2++) r.c[o++] = cv.c[k2];
        }
        if (o == 1 && n > 1)
            for (int i = 1; i < n; i++) r.c[i] = r.c[0];
        return r;
    }
    Value convert(const Value& a, const Type& from, uint8_t to) {
        if (from.base == to) return a;
        if (to == BT_BOOL) return apply(P_NE, a, kv(0, a.n));
        if (to == BT_INT && from.base == BT_FLOAT) return trunc(a);
        return a;  // bool -> 0 / 1, int -> float: same representation
    }

    Value call(Expr* e) {
        FuncDef* f = e->fn;
        if (!f->body) diag.error(e->line, "function '%s' is declared but not defined", f->name);
        if (++depth > 32) diag.error(e->line, "recursion is not allowed in GLSL");
        // evaluate the arguments in the caller's context
        Value* in = A.arr<Value>((size_t)f->nparams);
        LVal* outs = A.arr<LVal>((size_t)f->nparams);
        for (int i = 0; i < f->nparams; i++) {
            Symbol* p = f->params[i];
            if (p->qual != Q_PARAM_OUT) in[i] = eval(e->args[i]);
            if (p->qual == Q_PARAM_OUT || p->qual == Q_PARAM_INOUT) outs[i] = lval(e->args[i]);
        }
        void** savedBind = A.arr<void*>((size_t)f->nparams);
        for (int i = 0; i < f->nparams; i++) {
            Symbol* p = f->params[i];
            savedBind[i] = p->binding;
            if (isSampler(p->type)) {
                Binding* b = A.make<Binding>();
                b->sampler = in[i].sampler;
                p->binding = b;
                continue;
            }
            Binding* b = declare(p);
            if (p->qual != Q_PARAM_OUT) {
                Value cv = convert(in[i], e->args[i]->type, p->type.base);
                for (int k2 = 0; k2 < b->n; k2++) b->c[k2] = cv.c[k2];
            }
        }
        FnCtx ctx;
        ctx.ret = k(0);
        ctx.entryPred = pred;
        ctx.retN = f->ret.base == BT_VOID ? 0 : typeComps(f->ret);
        ctx.retVal = comps(ctx.retN);
        for (int i = 0; i < ctx.retN; i++) ctx.retVal[i] = k(0);
        FnCtx* savedFn = fn;
        LoopCtx* savedLoop = loop;
        C savedPred = pred, savedBase = blockBase;
        fn = &ctx;
        loop = nullptr;
        exec(f->body);
        fn = savedFn;
        loop = savedLoop;
        pred = savedPred;
        blockBase = savedBase;
        // copy out parameters back (caller predicate)
        for (int i = 0; i < f->nparams; i++) {
            Symbol* p = f->params[i];
            if (p->qual == Q_PARAM_OUT || p->qual == Q_PARAM_INOUT) {
                Binding* b = bindingOf(p);
                store(outs[i], b->c);
            }
            p->binding = savedBind[i];
        }
        depth--;
        Value r;
        r.c = ctx.retVal;
        r.n = ctx.retN;
        r.sampler = nullptr;
        return r;
    }

    // ------------------------------------------------------------------ built-in functions
    Value builtin(Expr* e) {
        Value a[3];
        int n = e->nargs;
        for (int i = 0; i < n && i < 3; i++) a[i] = eval(e->args[i]);
        const float PI = 3.14159265358979f;
        switch (e->builtin) {
            case B_RADIANS: return apply(P_MUL, a[0], kv(PI / 180.0f, a[0].n));
            case B_DEGREES: return apply(P_MUL, a[0], kv(180.0f / PI, a[0].n));
            case B_SIN: return apply(P_SIN, a[0]);
            case B_COS: return apply(P_COS, a[0]);
            case B_TAN: return apply(P_DIV, apply(P_SIN, a[0]), apply(P_COS, a[0]));
            case B_ASIN: return asinV(a[0]);
            case B_ACOS: return apply(P_SUB, kv(PI / 2, a[0].n), asinV(a[0]));
            case B_ATAN: return atanV(a[0]);
            case B_ATAN2: return atan2V(a[0], a[1]);
            case B_POW: return apply(P_EX2, apply(P_MUL, a[1], apply(P_LG2, a[0])));
            case B_EXP: return apply(P_EX2, apply(P_MUL, a[0], kv(1.44269504f, a[0].n)));
            case B_LOG: return apply(P_MUL, apply(P_LG2, a[0]), kv(0.69314718f, a[0].n));
            case B_EXP2: return apply(P_EX2, a[0]);
            case B_LOG2: return apply(P_LG2, a[0]);
            case B_SQRT: return apply(P_RCP, apply(P_RSQ, a[0]));
            case B_INVERSESQRT: return apply(P_RSQ, a[0]);
            case B_ABS: return apply(P_ABS, a[0]);
            case B_SIGN: return apply(P_SUB, apply(P_LT, kv(0, a[0].n), a[0]), apply(P_LT, a[0], kv(0, a[0].n)));
            case B_FLOOR: return apply(P_FLOOR, a[0]);
            case B_CEIL: return apply(P_NEG, apply(P_FLOOR, apply(P_NEG, a[0])));
            case B_FRACT: return apply(P_SUB, a[0], apply(P_FLOOR, a[0]));
            case B_TRUNC: return trunc(a[0]);
            case B_ROUND: return apply(P_FLOOR, apply(P_ADD, a[0], kv(0.5f, a[0].n)));
            case B_MOD: {
                Value b = widen(a[1], a[0].n);
                Value q = apply(P_FLOOR, apply(P_DIV, a[0], b));
                return apply(P_SUB, a[0], apply(P_MUL, b, q));
            }
            case B_MIN: return apply(P_MIN, a[0], a[1]);
            case B_MAX: return apply(P_MAX, a[0], a[1]);
            case B_CLAMP: return apply(P_MIN, apply(P_MAX, a[0], a[1]), widen(a[2], a[0].n));
            case B_MIX: {
                int m = a[0].n;
                return apply(P_MAD, apply(P_SUB, a[1], a[0]), widen(a[2], m), a[0]);
            }
            case B_STEP: {
                int m = a[1].n;
                return apply(P_LE, widen(a[0], m), a[1]);
            }
            case B_SMOOTHSTEP: {
                int m = a[2].n;
                Value e0 = widen(a[0], m), e1 = widen(a[1], m);
                Value t = apply(P_DIV, apply(P_SUB, a[2], e0), apply(P_SUB, e1, e0));
                t = apply(P_MIN, apply(P_MAX, t, kv(0, m)), kv(1, m));
                Value w = apply(P_MAD, t, kv(-2.0f, m), kv(3.0f, m));
                return apply(P_MUL, apply(P_MUL, t, t), w);
            }
            case B_LENGTH: { Value r = val(1); r.c[0] = op1(P_RCP, op1(P_RSQ, dot(a[0], a[0]))); return r; }
            case B_DISTANCE: {
                Value df = apply(P_SUB, a[0], a[1]);
                Value r = val(1);
                r.c[0] = op1(P_RCP, op1(P_RSQ, dot(df, df)));
                return r;
            }
            case B_DOT: { Value r = val(1); r.c[0] = dot(a[0], a[1]); return r; }
            case B_CROSS: {
                Value x = val(3), y = val(3), z = val(3), w = val(3);
                static const int s1[3] = {1, 2, 0}, s2[3] = {2, 0, 1};
                for (int i = 0; i < 3; i++) {
                    x.c[i] = a[0].c[s1[i]]; y.c[i] = a[1].c[s2[i]];
                    z.c[i] = a[0].c[s2[i]]; w.c[i] = a[1].c[s1[i]];
                }
                return apply(P_SUB, apply(P_MUL, x, y), apply(P_MUL, z, w));
            }
            case B_NORMALIZE: {
                if (a[0].n == 1) return apply(P_SUB, apply(P_LT, kv(0, 1), a[0]), apply(P_LT, a[0], kv(0, 1)));
                C inv = op1(P_RSQ, dot(a[0], a[0]));
                return apply(P_MUL, a[0], splat(inv, a[0].n));
            }
            case B_FACEFORWARD: {
                C neg = op2(P_LT, dot(a[2], a[1]), k(0));
                return select(neg, a[0], apply(P_NEG, a[0]));
            }
            case B_REFLECT: {
                // I - 2 dot(N, I) N
                C dn = dot(a[1], a[0]);
                C m2 = op2(P_MUL, dn, k(-2.0f));
                return apply(P_MAD, splat(m2, a[0].n), a[1], a[0]);
            }
            case B_REFRACT: {
                int m = a[0].n;
                C dni = dot(a[1], a[0]);
                C eta = a[2].c[0];
                // k = 1 - eta^2 (1 - dni^2)
                C one_d2 = op2(P_SUB, k(1), op2(P_MUL, dni, dni));
                C kk = op2(P_SUB, k(1), op2(P_MUL, op2(P_MUL, eta, eta), one_d2));
                C coef = op2(P_ADD, op2(P_MUL, eta, dni), op1(P_RCP, op1(P_RSQ, kk)));
                Value r = apply(P_SUB, apply(P_MUL, splat(eta, m), a[0]), apply(P_MUL, splat(coef, m), a[1]));
                return select(op2(P_LT, kk, k(0)), kv(0, m), r);
            }
            case B_MATRIXCOMPMULT: return apply(P_MUL, a[0], a[1]);
            case B_TRANSPOSE: {
                const Type& t = e->args[0]->type;
                Value r = val(a[0].n);
                for (int c = 0; c < t.cols; c++)
                    for (int rr = 0; rr < t.rows; rr++) r.c[rr * t.cols + c] = a[0].c[c * t.rows + rr];
                return r;
            }
            case B_LESSTHAN: return apply(P_LT, a[0], a[1]);
            case B_LESSTHANEQUAL: return apply(P_LE, a[0], a[1]);
            case B_GREATERTHAN: return apply(P_LT, a[1], a[0]);
            case B_GREATERTHANEQUAL: return apply(P_LE, a[1], a[0]);
            case B_EQUAL: return apply(P_EQ, a[0], a[1]);
            case B_NOTEQUAL: return apply(P_NE, a[0], a[1]);
            case B_ANY: { C r = a[0].c[0]; for (int i = 1; i < a[0].n; i++) r = bor(r, a[0].c[i]); return splat(r, 1); }
            case B_ALL: { C r = a[0].c[0]; for (int i = 1; i < a[0].n; i++) r = band(r, a[0].c[i]); return splat(r, 1); }
            case B_NOT: return apply(P_NOT, a[0]);
            case B_TEXTURE2D: case B_TEXTURE2DPROJ: case B_TEXTURECUBE: case B_SHADOW2D: case B_SHADOW2DPROJ: {
                Value r = val(4);
                d.texture(e->builtin, a[0].sampler, a[1].c, a[1].n, n > 2 ? a[2].c : nullptr, r.c, e->line);
                return r;
            }
            default:
                diag.error(e->line, "built-in function not supported");
        }
    }

    // asin(x) = sign(x) (pi/2 - sqrt(1 - |x|) P(|x|)) (Abramowitz & Stegun 4.4.45, |err| < 7e-5)
    Value asinV(const Value& x) {
        int m = x.n;
        Value ax = apply(P_ABS, x);
        Value p = kv(-0.0187293f, m);
        p = apply(P_MAD, p, ax, kv(0.0742610f, m));
        p = apply(P_MAD, p, ax, kv(-0.2121144f, m));
        p = apply(P_MAD, p, ax, kv(1.5707288f, m));
        Value s = apply(P_RCP, apply(P_RSQ, apply(P_SUB, kv(1, m), ax)));
        Value r = apply(P_SUB, kv(1.5707963f, m), apply(P_MUL, s, p));
        Value neg = apply(P_LT, x, kv(0, m));
        return select1(neg, apply(P_NEG, r), r);
    }
    // atan(x) on |x| <= 1 by a minimax polynomial, |x| > 1 through pi/2 - atan(1/x)
    Value atanV(const Value& x) {
        int m = x.n;
        Value ax = apply(P_ABS, x);
        Value big = apply(P_LT, kv(1, m), ax);
        Value t = select1(big, apply(P_RCP, ax), ax);
        Value t2 = apply(P_MUL, t, t);
        Value p = kv(0.0208351f, m);
        p = apply(P_MAD, p, t2, kv(-0.0851330f, m));
        p = apply(P_MAD, p, t2, kv(0.1801410f, m));
        p = apply(P_MAD, p, t2, kv(-0.3302995f, m));
        p = apply(P_MAD, p, t2, kv(0.9998660f, m));
        Value r = apply(P_MUL, p, t);
        r = select1(big, apply(P_SUB, kv(1.5707963f, m), r), r);
        Value neg = apply(P_LT, x, kv(0, m));
        return select1(neg, apply(P_NEG, r), r);
    }
    Value atan2V(const Value& y, const Value& x) {
        int m = y.n;
        // atan(y / x) corrected by quadrant
        Value q = apply(P_MUL, y, apply(P_RCP, x));
        Value r = atanV(q);
        Value xneg = apply(P_LT, x, kv(0, m));
        Value yneg = apply(P_LT, y, kv(0, m));
        Value adj = select1(yneg, kv(-3.14159265f, m), kv(3.14159265f, m));
        return select1(xneg, apply(P_ADD, r, adj), r);
    }

    // ------------------------------------------------------------------ whole shader
    void run(Shader* s) {
        sh = s;
        pred = k(1);
        blockBase = pred;
        for (int i = 0; i < s->uniforms.n; i++) {
            Symbol* u = s->uniforms[i];
            Binding* b = A.make<Binding>();
            b->declPred = pred;
            if (isSampler(u->type)) { b->sampler = u; u->binding = b; continue; }
            b->n = typeComps(u->type);
            b->c = comps(b->n);
            d.bindUniform(u, b->c);
            u->binding = b;
        }
        for (int i = 0; i < s->attributes.n; i++) {
            Symbol* a = s->attributes[i];
            Binding* b = declare(a);
            d.bindInput(a, b->c);
        }
        if (s->stage == STAGE_FRAGMENT) {
            for (int i = 0; i < s->varyings.n; i++) {
                Symbol* v = s->varyings[i];
                Binding* b = declare(v);
                d.bindInput(v, b->c);
            }
        } else {
            for (int i = 0; i < s->varyings.n; i++) declare(s->varyings[i]);
        }
        for (int i = 0; i < 16; i++) {
            Symbol* b = s->builtins[i];
            if (!b) continue;
            Binding* bb = declare(b);
            if (b->qual == Q_BUILTIN_IN) d.bindInput(b, bb->c);
        }
        for (int i = 0; i < s->outputs.n; i++) declare(s->outputs[i]);
        for (int i = 0; i < s->globals.n; i++) {
            Symbol* g = s->globals[i];
            Binding* b = declare(g);
            if (g->init) {
                Value v = eval(g->init);
                for (int k2 = 0; k2 < b->n; k2++) b->c[k2] = v.c[k2];
            }
        }
        FnCtx ctx;
        ctx.ret = k(0);
        ctx.entryPred = pred;
        ctx.retN = 0;
        ctx.retVal = nullptr;
        fn = &ctx;
        exec(s->main->body);
        fn = nullptr;
        pred = k(1);
        if (s->stage == STAGE_VERTEX) {
            for (int i = 0; i < s->varyings.n; i++) d.output(s->varyings[i], bindingOf(s->varyings[i])->c);
        } else {
            for (int i = 0; i < s->outputs.n; i++) d.output(s->outputs[i], bindingOf(s->outputs[i])->c);
        }
        for (int i = 0; i < 16; i++) {
            Symbol* b = s->builtins[i];
            if (b && b->qual == Q_BUILTIN_OUT) d.output(b, bindingOf(b)->c);
        }
    }
};

}  // namespace glsl
