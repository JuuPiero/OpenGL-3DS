// GLSL ES 1.00 (and the GLSL ES 3.00 in / out / texture() spellings) abstract syntax tree.
// Everything is a POD allocated in the compilation's Arena.
#pragma once
#include "common.h"

namespace glsl {

enum Stage : uint8_t { STAGE_VERTEX = 0, STAGE_FRAGMENT = 1 };

enum BaseType : uint8_t {
    BT_VOID, BT_BOOL, BT_INT, BT_FLOAT, BT_SAMPLER2D, BT_SAMPLERCUBE, BT_SAMPLER2DSHADOW, BT_STRUCT,
};

struct StructDef;

struct Type {
    uint8_t base;    // BaseType
    uint8_t rows;    // vector size 1..4 (matrices: rows)
    uint8_t cols;    // 1, or the column count of a matrix
    int16_t array;   // 0 = not an array, else the element count
    StructDef* st;
};

struct Field {
    const char* name;
    Type type;
    int offset;      // component offset in the struct
};

struct StructDef {
    const char* name;
    Field* fields;
    int nfields;
    int comps;       // flattened component count
};

inline bool isSampler(const Type& t) { return t.base == BT_SAMPLER2D || t.base == BT_SAMPLERCUBE || t.base == BT_SAMPLER2DSHADOW; }
inline bool isMatrix(const Type& t) { return t.cols > 1 && t.array == 0; }
inline bool isScalar(const Type& t) { return t.rows == 1 && t.cols == 1 && t.array == 0 && t.base != BT_STRUCT && t.base != BT_VOID; }
inline bool isVector(const Type& t) { return t.rows > 1 && t.cols == 1 && t.array == 0; }
inline bool isNumeric(const Type& t) { return (t.base == BT_FLOAT || t.base == BT_INT) && t.array == 0; }
// Flattened component count of one element (no array).
int elemComps(const Type& t);
// Flattened component count (arrays included).
int typeComps(const Type& t);
bool sameType(const Type& a, const Type& b);
Type mkType(uint8_t base, int rows = 1, int cols = 1);
Type elemType(const Type& t);   // array element (array = 0)
const char* typeName(const Type& t, char* buf, int n);

enum Qual : uint8_t {
    Q_LOCAL, Q_GLOBAL, Q_CONST, Q_ATTRIBUTE, Q_UNIFORM, Q_VARYING, Q_PARAM_IN, Q_PARAM_OUT, Q_PARAM_INOUT,
    Q_BUILTIN_OUT,   // gl_Position, gl_PointSize, gl_FragColor, gl_FragData, gl3ds_* outputs
    Q_FRAG_OUT,      // GLSL ES 3.00 `out vec4 color;` in a fragment shader
    Q_BUILTIN_IN,    // gl3ds_FragmentPrimaryColor...
};

struct Expr;
struct Stmt;

struct Symbol {
    const char* name;
    Type type;
    uint8_t qual;
    bool used;           // referenced by the code
    bool written;
    int line;
    int builtin;         // BV_* id for built-in variables, 0 otherwise
    float* constVal;     // const with a folded initializer (typeComps values)
    Expr* init;          // initializer of a global (evaluated at the start of main)
    void* binding;       // evaluator: current storage (set while the scope is live)
    int index;           // position in the shader's attribute / uniform / varying list
};

enum BuiltinVar {
    BV_NONE, BV_POSITION, BV_POINTSIZE, BV_FRAGCOLOR, BV_FRAGDATA, BV_FRAGCOORD, BV_FRONTFACING,
    BV_POINTCOORD,
    // GL_3DS_fragment_lighting (vertex outputs / fragment inputs)
    BV_3DS_EYENORMAL, BV_3DS_EYEPOSITION, BV_3DS_FRAG_PRIMARY, BV_3DS_FRAG_SECONDARY,
    // GL_3DS_fragment_lighting normal maps: full tangent frame (vertex) / normal from a texture (fragment)
    BV_3DS_EYEQUATERNION, BV_3DS_NORMAL,
};

enum ExprOp : uint8_t {
    E_CONST, E_VAR, E_SWIZZLE, E_FIELD, E_INDEX, E_CALL, E_BUILTIN, E_CTOR,
    E_NEG, E_NOT, E_PREINC, E_PREDEC, E_POSTINC, E_POSTDEC,
    E_ADD, E_SUB, E_MUL, E_DIV, E_MOD, E_LT, E_LE, E_GT, E_GE, E_EQ, E_NE, E_AND, E_OR, E_XOR,
    E_ASSIGN, E_ADDASSIGN, E_SUBASSIGN, E_MULASSIGN, E_DIVASSIGN,
    E_TERNARY, E_SEQ,
};

enum Builtin {
    B_NONE,
    B_RADIANS, B_DEGREES, B_SIN, B_COS, B_TAN, B_ASIN, B_ACOS, B_ATAN, B_ATAN2,
    B_POW, B_EXP, B_LOG, B_EXP2, B_LOG2, B_SQRT, B_INVERSESQRT,
    B_ABS, B_SIGN, B_FLOOR, B_CEIL, B_FRACT, B_TRUNC, B_ROUND, B_MOD, B_MIN, B_MAX, B_CLAMP, B_MIX,
    B_STEP, B_SMOOTHSTEP,
    B_LENGTH, B_DISTANCE, B_DOT, B_CROSS, B_NORMALIZE, B_FACEFORWARD, B_REFLECT, B_REFRACT,
    B_MATRIXCOMPMULT, B_TRANSPOSE,
    B_LESSTHAN, B_LESSTHANEQUAL, B_GREATERTHAN, B_GREATERTHANEQUAL, B_EQUAL, B_NOTEQUAL, B_ANY, B_ALL, B_NOT,
    B_TEXTURE2D, B_TEXTURE2DPROJ, B_TEXTURECUBE, B_SHADOW2D, B_SHADOW2DPROJ,
    B_COUNT
};

struct FuncDef;

struct Expr {
    uint8_t op;
    uint8_t nswz;
    uint8_t swz[4];
    bool lvalue;
    Type type;
    int line;
    Expr *a, *b, *c;
    Expr** args;
    int nargs;
    Symbol* sym;
    FuncDef* fn;
    int builtin;
    int field;           // E_FIELD: field index
    float* cval;         // E_CONST: typeComps(type) values
};

enum StmtKind : uint8_t {
    S_EMPTY, S_EXPR, S_DECL, S_BLOCK, S_IF, S_FOR, S_WHILE, S_DO, S_RETURN, S_BREAK, S_CONTINUE, S_DISCARD,
};

struct Stmt {
    uint8_t kind;
    int line;
    Expr* e;             // S_EXPR, S_RETURN (may be null), S_IF / loops: condition
    Stmt *body, *els;    // S_IF then / else, loops: body
    Stmt* init;          // S_FOR
    Expr* step;          // S_FOR
    Stmt** list;         // S_BLOCK
    int n;
    Symbol** decls;      // S_DECL
    Expr** inits;
    int ndecl;
};

struct FuncDef {
    const char* name;
    Type ret;
    Symbol** params;
    int nparams;
    Stmt* body;          // null for a prototype without definition
    FuncDef* next;       // overloads with the same name
    int line;
    bool reachable;
};

struct Shader {
    uint8_t stage;
    int version;
    bool es3;            // #version 300 es
    bool ext3dsLighting; // #extension GL_3DS_fragment_lighting
    Vec<Symbol*> attributes, uniforms, varyings, globals, outputs;
    Vec<FuncDef*> funcs;
    FuncDef* main;
    Symbol* builtins[16];    // BV_* -> symbol (when declared / referenced)
};

// Front end: preprocess + parse + check. Returns null after reporting errors in `diag`.
struct Front;
Shader* parseShader(Arena& arena, Strings& strings, Diag& diag, Stage stage, const char* src, size_t len);


}  // namespace glsl
