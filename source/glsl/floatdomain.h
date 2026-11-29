// Float value domain of the evaluator: constant folding in the front end and the reference
// interpreter of the host tests. Inputs / uniforms / textures come from optional callbacks.
#pragma once
#include "eval.h"
#include <cmath>

namespace glsl {

struct FloatDomain {
    typedef float Comp;
    void* user = nullptr;
    void (*uniformFn)(void* user, Symbol* s, float* out) = nullptr;
    void (*inputFn)(void* user, Symbol* s, float* out) = nullptr;
    void (*outputFn)(void* user, Symbol* s, const float* v) = nullptr;
    void (*textureFn)(void* user, int builtin, Symbol* sampler, const float* coord, int n, float* out4) = nullptr;
    bool discarded = false;
    int line = 0;

    float k(float v) { return v; }
    bool constant(float c, float* v) { *v = c; return true; }
    bool same(float a, float b) { return a == b; }
    static float b(bool x) { return x ? 1.0f : 0.0f; }
    void op(int p, int n, float* r, const float* a, const float* bb, const float* c) {
        for (int i = 0; i < n; i++) {
            float x = a[i], y = bb ? bb[i] : 0.0f, z = c ? c[i] : 0.0f;
            float v = 0;
            switch (p) {
                case P_ADD: v = x + y; break;
                case P_SUB: v = x - y; break;
                case P_MUL: v = x * y; break;
                case P_DIV: v = x / y; break;
                case P_NEG: v = -x; break;
                case P_MIN: v = y < x ? y : x; break;
                case P_MAX: v = x < y ? y : x; break;
                case P_MAD: v = x * y + z; break;
                case P_LT: v = b(x < y); break;
                case P_LE: v = b(x <= y); break;
                case P_EQ: v = b(x == y); break;
                case P_NE: v = b(x != y); break;
                case P_AND: v = b(x != 0 && y != 0); break;
                case P_OR: v = b(x != 0 || y != 0); break;
                case P_NOT: v = b(x == 0); break;
                case P_FLOOR: v = floorf(x); break;
                case P_RCP: v = 1.0f / x; break;
                case P_RSQ: v = 1.0f / sqrtf(x); break;
                case P_EX2: v = exp2f(x); break;
                case P_LG2: v = log2f(x); break;
                case P_SIN: v = sinf(x); break;
                case P_COS: v = cosf(x); break;
                case P_ABS: v = fabsf(x); break;
                case P_SELECT: v = x != 0 ? y : z; break;
            }
            r[i] = v;
        }
    }
    void dots(int count, int n, float* r, const float* const* as, const float* bb) {
        for (int i = 0; i < count; i++) {
            float s = 0;
            for (int j = 0; j < n; j++) s += as[i][j] * bb[j];
            r[i] = s;
        }
    }
    void texture(int builtin, Symbol* sampler, const float* coord, int n, const float* extra, float* out4, int line) {
        (void)extra; (void)line;
        if (textureFn) textureFn(user, builtin, sampler, coord, n, out4);
        else out4[0] = out4[1] = out4[2] = out4[3] = 0.0f;
    }
    void discard(float cond, int line) { (void)line; if (cond != 0) discarded = true; }
    bool uniformIndex(Symbol*, int, float, int, int, float*, int) { return false; }
    void bindUniform(Symbol* s, float* out) {
        int n = typeComps(s->type);
        if (uniformFn) uniformFn(user, s, out);
        else for (int i = 0; i < n; i++) out[i] = 0;
    }
    void bindInput(Symbol* s, float* out) {
        int n = typeComps(s->type);
        if (inputFn) inputFn(user, s, out);
        else for (int i = 0; i < n; i++) out[i] = 0;
    }
    void output(Symbol* s, const float* v) { if (outputFn) outputFn(user, s, v); }
};

}  // namespace glsl
