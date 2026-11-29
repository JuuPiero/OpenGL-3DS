// Program container helpers used by the loader (kept out of the compiler so that a library
// built with GL3DS_NO_GLSL_COMPILER can still load baked programs).
#include "container.h"
#include "eval.h"
#include <cmath>

namespace glsl {

float ctrEvalNode(const CtrNode* nodes, int i, const float* slots) {
    const CtrNode& n = nodes[i];
    if (n.op == NODE_CONST) return n.value;
    if (n.op == NODE_UNIF) return slots[n.slot * 4 + n.comp];
    float x = n.a >= 0 ? ctrEvalNode(nodes, n.a, slots) : 0.0f;
    float y = n.b >= 0 ? ctrEvalNode(nodes, n.b, slots) : 0.0f;
    float z = n.c >= 0 ? ctrEvalNode(nodes, n.c, slots) : 0.0f;
    switch (n.op) {
        case P_ADD: return x + y;
        case P_SUB: return x - y;
        case P_MUL: return x * y;
        case P_DIV: return x / y;
        case P_NEG: return -x;
        case P_MIN: return y < x ? y : x;
        case P_MAX: return x < y ? y : x;
        case P_MAD: return x * y + z;
        case P_LT: return x < y ? 1.0f : 0.0f;
        case P_LE: return x <= y ? 1.0f : 0.0f;
        case P_EQ: return x == y ? 1.0f : 0.0f;
        case P_NE: return x != y ? 1.0f : 0.0f;
        case P_AND: return (x != 0 && y != 0) ? 1.0f : 0.0f;
        case P_OR: return (x != 0 || y != 0) ? 1.0f : 0.0f;
        case P_NOT: return x == 0 ? 1.0f : 0.0f;
        case P_FLOOR: return floorf(x);
        case P_RCP: return 1.0f / x;
        case P_RSQ: return 1.0f / sqrtf(x);
        case P_EX2: return exp2f(x);
        case P_LG2: return log2f(x);
        case P_SIN: return sinf(x);
        case P_COS: return cosf(x);
        case P_ABS: return fabsf(x);
        case P_SELECT: return x != 0 ? y : z;
    }
    return 0.0f;
}

}  // namespace glsl
