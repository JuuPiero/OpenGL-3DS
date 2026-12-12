// GLSL front end: preprocessor, lexer, recursive-descent parser and type checker.
// Accepts GLSL ES 1.00 (attribute / varying / gl_FragColor / texture2D) and the GLSL ES 3.00
// spellings (in / out, layout(location), texture()). Implicit int -> float conversions are
// accepted (as desktop GLSL does) since ints are floats on the PICA anyway.
#include "ast.h"
#include "eval.h"
#include "floatdomain.h"
#include <cstdio>
#include <cmath>
#include <new>

namespace glsl {

// ============================================================================ types

int elemComps(const Type& t) {
    if (t.base == BT_STRUCT) return t.st ? t.st->comps : 0;
    if (t.base == BT_VOID) return 0;
    return t.rows * t.cols;
}
int typeComps(const Type& t) { return elemComps(t) * (t.array ? t.array : 1); }
bool sameType(const Type& a, const Type& b) {
    return a.base == b.base && a.rows == b.rows && a.cols == b.cols && a.array == b.array && a.st == b.st;
}
Type mkType(uint8_t base, int rows, int cols) {
    Type t;
    memset(&t, 0, sizeof(t));
    t.base = base;
    t.rows = (uint8_t)rows;
    t.cols = (uint8_t)cols;
    return t;
}
Type elemType(const Type& t) {
    Type r = t;
    r.array = 0;
    return r;
}
const char* typeName(const Type& t, char* buf, int n) {
    const char* b = "?";
    char tmp[32];
    switch (t.base) {
        case BT_VOID: b = "void"; break;
        case BT_SAMPLER2D: b = "sampler2D"; break;
        case BT_SAMPLERCUBE: b = "samplerCube"; break;
        case BT_SAMPLER2DSHADOW: b = "sampler2DShadow"; break;
        case BT_STRUCT: b = t.st ? t.st->name : "struct"; break;
        default: {
            const char* pre = t.base == BT_BOOL ? "b" : t.base == BT_INT ? "i" : "";
            const char* sc = t.base == BT_BOOL ? "bool" : t.base == BT_INT ? "int" : "float";
            if (t.cols > 1) snprintf(tmp, sizeof(tmp), "mat%d", t.cols);
            else if (t.rows > 1) snprintf(tmp, sizeof(tmp), "%svec%d", pre, t.rows);
            else snprintf(tmp, sizeof(tmp), "%s", sc);
            b = tmp;
        }
    }
    if (t.array) snprintf(buf, (size_t)n, "%s[%d]", b, t.array);
    else snprintf(buf, (size_t)n, "%s", b);
    return buf;
}

// ============================================================================ tokens

enum TokKind : uint8_t { T_EOF, T_IDENT, T_INT, T_FLOAT, T_PUNCT };
enum {
    TK_INC = 256, TK_DEC, TK_ADDEQ, TK_SUBEQ, TK_MULEQ, TK_DIVEQ, TK_MODEQ, TK_EQ, TK_NE, TK_LE, TK_GE,
    TK_ANDAND, TK_OROR, TK_XORXOR, TK_SHL, TK_SHR, TK_ANDEQ, TK_OREQ, TK_XOREQ, TK_SHLEQ, TK_SHREQ, TK_HASHHASH,
};

struct Token {
    uint8_t kind;
    uint16_t p;
    int line;
    const char* id;
    double num;
};

struct Macro {
    const char* name;
    bool func;
    bool disabled;
    int nparams;
    const char** params;
    Token* body;
    int nbody;
};

struct CondState {
    bool active, taken, parent, seenElse;
};

// ============================================================================ front end state

struct Front {
    Arena& A;
    Strings& S;
    Diag& D;
    Stage stage;
    Shader* sh;
    // preprocessor
    Vec<Token> out;
    Vec<Token> pending;
    Vec<Macro> macros;
    Vec<CondState> conds;
    int version = 100;
    int nextLine = 0;
    bool es3 = false;
    // parser
    Token* toks = nullptr;
    int ntoks = 0, pos = 0;
    struct Scope { Vec<Symbol*> syms; Vec<StructDef*> structs; };
    Vec<Scope*> scopes;
    FuncDef* curFn = nullptr;
    int loopDepth = 0;
    // keywords
    const char *kw_attribute, *kw_uniform, *kw_varying, *kw_const, *kw_in, *kw_out, *kw_inout, *kw_struct,
        *kw_void, *kw_float, *kw_int, *kw_bool, *kw_true, *kw_false, *kw_if, *kw_else, *kw_for, *kw_while,
        *kw_do, *kw_return, *kw_break, *kw_continue, *kw_discard, *kw_precision, *kw_highp, *kw_mediump,
        *kw_lowp, *kw_invariant, *kw_centroid, *kw_flat, *kw_smooth, *kw_layout, *kw_location, *kw_length,
        *kw_defined, *kw_main;
    const char *n_line, *n_version, *n_gles, *n_3ds;

    Front(Arena& a, Strings& s, Diag& d, Stage st) : A(a), S(s), D(d), stage(st) {}

    const char* I(const char* s) { return S.intern(A, s); }
    void initKeywords() {
        kw_attribute = I("attribute"); kw_uniform = I("uniform"); kw_varying = I("varying"); kw_const = I("const");
        kw_in = I("in"); kw_out = I("out"); kw_inout = I("inout"); kw_struct = I("struct"); kw_void = I("void");
        kw_float = I("float"); kw_int = I("int"); kw_bool = I("bool"); kw_true = I("true"); kw_false = I("false");
        kw_if = I("if"); kw_else = I("else"); kw_for = I("for"); kw_while = I("while"); kw_do = I("do");
        kw_return = I("return"); kw_break = I("break"); kw_continue = I("continue"); kw_discard = I("discard");
        kw_precision = I("precision"); kw_highp = I("highp"); kw_mediump = I("mediump"); kw_lowp = I("lowp");
        kw_invariant = I("invariant"); kw_centroid = I("centroid"); kw_flat = I("flat"); kw_smooth = I("smooth");
        kw_layout = I("layout"); kw_location = I("location"); kw_length = I("length"); kw_defined = I("defined");
        kw_main = I("main");
        n_line = I("__LINE__"); n_version = I("__VERSION__"); n_gles = I("GL_ES"); n_3ds = I("GL_3DS");
    }

    // ======================================================================== lexer
    static bool isIdStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    // Tokenizes [p, end) (one logical line, comments already removed).
    void lexLine(const char* p, const char* end, int line, Vec<Token>& dst) {
        while (p < end) {
            char c = *p;
            if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { p++; continue; }
            Token t;
            memset(&t, 0, sizeof(t));
            t.line = line;
            if (isIdStart(c)) {
                const char* s = p;
                while (p < end && (isIdStart(*p) || isDigit(*p))) p++;
                t.kind = T_IDENT;
                t.id = S.intern(A, s, (size_t)(p - s));
            } else if (isDigit(c) || (c == '.' && p + 1 < end && isDigit(p[1]))) {
                const char* s = p;
                bool isFloat = false;
                if (c == '0' && p + 1 < end && (p[1] == 'x' || p[1] == 'X')) {
                    p += 2;
                    unsigned long v = 0;
                    while (p < end && ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F'))) {
                        char h = *p++;
                        v = v * 16 + (unsigned long)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
                    }
                    t.num = (double)v;
                } else {
                    while (p < end && isDigit(*p)) p++;
                    if (p < end && *p == '.') { isFloat = true; p++; while (p < end && isDigit(*p)) p++; }
                    if (p < end && (*p == 'e' || *p == 'E')) {
                        isFloat = true;
                        p++;
                        if (p < end && (*p == '+' || *p == '-')) p++;
                        while (p < end && isDigit(*p)) p++;
                    }
                    char buf[64];
                    size_t n = (size_t)(p - s) < sizeof(buf) - 1 ? (size_t)(p - s) : sizeof(buf) - 1;
                    memcpy(buf, s, n);
                    buf[n] = 0;
                    if (!isFloat && s[0] == '0' && n > 1) t.num = (double)strtoul(buf, nullptr, 8);
                    else t.num = strtod(buf, nullptr);
                    if (p < end && (*p == 'f' || *p == 'F')) { isFloat = true; p++; }
                    if (p < end && (*p == 'u' || *p == 'U')) p++;
                }
                t.kind = isFloat ? T_FLOAT : T_INT;
            } else {
                t.kind = T_PUNCT;
                char n1 = p + 1 < end ? p[1] : 0, n2 = p + 2 < end ? p[2] : 0;
                int code = c, len = 1;
                switch (c) {
                    case '+': if (n1 == '+') { code = TK_INC; len = 2; } else if (n1 == '=') { code = TK_ADDEQ; len = 2; } break;
                    case '-': if (n1 == '-') { code = TK_DEC; len = 2; } else if (n1 == '=') { code = TK_SUBEQ; len = 2; } break;
                    case '*': if (n1 == '=') { code = TK_MULEQ; len = 2; } break;
                    case '/': if (n1 == '=') { code = TK_DIVEQ; len = 2; } break;
                    case '%': if (n1 == '=') { code = TK_MODEQ; len = 2; } break;
                    case '=': if (n1 == '=') { code = TK_EQ; len = 2; } break;
                    case '!': if (n1 == '=') { code = TK_NE; len = 2; } break;
                    case '<':
                        if (n1 == '<') { code = n2 == '=' ? TK_SHLEQ : TK_SHL; len = n2 == '=' ? 3 : 2; }
                        else if (n1 == '=') { code = TK_LE; len = 2; }
                        break;
                    case '>':
                        if (n1 == '>') { code = n2 == '=' ? TK_SHREQ : TK_SHR; len = n2 == '=' ? 3 : 2; }
                        else if (n1 == '=') { code = TK_GE; len = 2; }
                        break;
                    case '&': if (n1 == '&') { code = TK_ANDAND; len = 2; } else if (n1 == '=') { code = TK_ANDEQ; len = 2; } break;
                    case '|': if (n1 == '|') { code = TK_OROR; len = 2; } else if (n1 == '=') { code = TK_OREQ; len = 2; } break;
                    case '^': if (n1 == '^') { code = TK_XORXOR; len = 2; } else if (n1 == '=') { code = TK_XOREQ; len = 2; } break;
                    case '#': if (n1 == '#') { code = TK_HASHHASH; len = 2; } break;
                    default:
                        if (!strchr("(){}[];,.?:~", c)) D.error(line, "unexpected character '%c'", c);
                }
                t.p = (uint16_t)code;
                p += len;
            }
            dst.push(A, t);
        }
    }

    // ======================================================================== preprocessor
    Macro* findMacro(const char* name) {
        for (int i = macros.n - 1; i >= 0; i--)
            if (macros[i].name == name) return &macros[i];
        return nullptr;
    }
    void defineMacro(const char* name, const char* text) {
        Macro m;
        memset(&m, 0, sizeof(m));
        m.name = I(name);
        Vec<Token> body;
        lexLine(text, text + strlen(text), 0, body);
        m.body = body.data;
        m.nbody = body.n;
        macros.push(A, m);
    }
    bool isPunct(const Token& t, int p) { return t.kind == T_PUNCT && t.p == p; }

    void expand(const Token* in, int n, Vec<Token>& dst, int depth) {
        if (depth > 64) D.error(in[0].line, "macro expansion too deep");
        for (int i = 0; i < n;) {
            const Token& t = in[i];
            if (t.kind == T_IDENT) {
                if (t.id == n_line) { Token r = t; r.kind = T_INT; r.num = t.line; dst.push(A, r); i++; continue; }
                Macro* m = findMacro(t.id);
                if (m && !m->disabled) {
                    if (!m->func) {
                        m->disabled = true;
                        Vec<Token> body;
                        for (int k = 0; k < m->nbody; k++) { Token b = m->body[k]; b.line = t.line; body.push(A, b); }
                        expand(body.data, body.n, dst, depth + 1);
                        m->disabled = false;
                        i++;
                        continue;
                    }
                    if (i + 1 < n && isPunct(in[i + 1], '(')) {
                        // collect arguments
                        Vec<Token>* args = A.arr<Vec<Token>>((size_t)(m->nparams > 0 ? m->nparams : 1) + 1);
                        int nargs = 0, level = 0, j = i + 2;
                        bool any = false;
                        for (; j < n; j++) {
                            const Token& a = in[j];
                            if (isPunct(a, '(')) level++;
                            else if (isPunct(a, ')')) { if (level == 0) break; level--; }
                            else if (isPunct(a, ',') && level == 0) {
                                nargs++;
                                if (nargs >= m->nparams && m->nparams > 0) D.error(t.line, "too many arguments for macro '%s'", m->name);
                                continue;
                            }
                            if (m->nparams > 0) args[nargs].push(A, a);
                            any = true;
                        }
                        if (j >= n) D.error(t.line, "unterminated call of macro '%s'", m->name);
                        if (any || m->nparams > 0) nargs++;
                        if (m->nparams == 0 && any) D.error(t.line, "macro '%s' takes no arguments", m->name);
                        if (m->nparams > 0 && nargs != m->nparams) D.error(t.line, "macro '%s' expects %d arguments", m->name, m->nparams);
                        // pre-expand the arguments
                        Vec<Token>* ex = A.arr<Vec<Token>>((size_t)(m->nparams > 0 ? m->nparams : 1));
                        for (int k = 0; k < m->nparams; k++) expand(args[k].data, args[k].n, ex[k], depth + 1);
                        Vec<Token> body;
                        for (int k = 0; k < m->nbody; k++) {
                            Token b = m->body[k];
                            b.line = t.line;
                            int pi = -1;
                            if (b.kind == T_IDENT)
                                for (int q = 0; q < m->nparams; q++) if (m->params[q] == b.id) pi = q;
                            if (pi >= 0) for (int q = 0; q < ex[pi].n; q++) body.push(A, ex[pi][q]);
                            else if (!isPunct(b, TK_HASHHASH)) body.push(A, b);
                        }
                        m->disabled = true;
                        expand(body.data, body.n, dst, depth + 1);
                        m->disabled = false;
                        i = j + 1;
                        continue;
                    }
                }
            }
            dst.push(A, t);
            i++;
        }
    }

    void flushPending() {
        if (pending.n) expand(pending.data, pending.n, out, 0);
        pending.n = 0;
    }

    bool active() { return conds.n == 0 || conds.back().active; }

    // #if expression evaluation
    const Token* ex_t;
    int ex_n, ex_i, ex_line;
    long ppPrimary() {
        if (ex_i >= ex_n) D.error(ex_line, "bad #if expression");
        const Token& t = ex_t[ex_i++];
        if (t.kind == T_INT || t.kind == T_FLOAT) return (long)t.num;
        if (t.kind == T_IDENT) return 0;
        if (isPunct(t, '(')) { long v = ppExpr(0); if (ex_i >= ex_n || !isPunct(ex_t[ex_i], ')')) D.error(ex_line, "missing ')' in #if"); ex_i++; return v; }
        if (isPunct(t, '!')) return !ppPrimary();
        if (isPunct(t, '-')) return -ppPrimary();
        if (isPunct(t, '+')) return ppPrimary();
        if (isPunct(t, '~')) return ~ppPrimary();
        D.error(ex_line, "bad token in #if expression");
    }
    static int ppPrec(int p) {
        switch (p) {
            case TK_OROR: return 1; case TK_ANDAND: return 2; case '|': return 3; case '^': return 4; case '&': return 5;
            case TK_EQ: case TK_NE: return 6; case '<': case '>': case TK_LE: case TK_GE: return 7;
            case TK_SHL: case TK_SHR: return 8; case '+': case '-': return 9; case '*': case '/': case '%': return 10;
        }
        return -1;
    }
    long ppExpr(int minPrec) {
        long l = ppPrimary();
        for (;;) {
            if (ex_i >= ex_n || ex_t[ex_i].kind != T_PUNCT) break;
            int p = ex_t[ex_i].p, pr = ppPrec(p);
            if (pr < 0 || pr < minPrec) break;
            ex_i++;
            long r = ppExpr(pr + 1);
            switch (p) {
                case TK_OROR: l = l || r; break; case TK_ANDAND: l = l && r; break;
                case '|': l |= r; break; case '^': l ^= r; break; case '&': l &= r; break;
                case TK_EQ: l = l == r; break; case TK_NE: l = l != r; break;
                case '<': l = l < r; break; case '>': l = l > r; break; case TK_LE: l = l <= r; break; case TK_GE: l = l >= r; break;
                case TK_SHL: l <<= r; break; case TK_SHR: l >>= r; break;
                case '+': l += r; break; case '-': l -= r; break; case '*': l *= r; break;
                case '/': if (!r) D.error(ex_line, "division by zero in #if"); l /= r; break;
                case '%': if (!r) D.error(ex_line, "division by zero in #if"); l %= r; break;
            }
        }
        return l;
    }
    bool evalIf(Vec<Token>& t, int start, int line) {
        // `defined X` / `defined(X)` before macro expansion
        Vec<Token> pre;
        for (int i = start; i < t.n; i++) {
            if (t[i].kind == T_IDENT && t[i].id == kw_defined) {
                int j = i + 1;
                bool paren = j < t.n && isPunct(t[j], '(');
                if (paren) j++;
                if (j >= t.n || t[j].kind != T_IDENT) D.error(line, "defined needs a name");
                Token r = t[j];
                r.kind = T_INT;
                r.num = findMacro(t[j].id) ? 1 : 0;
                pre.push(A, r);
                i = j;
                if (paren) { if (i + 1 >= t.n || !isPunct(t[i + 1], ')')) D.error(line, "missing ')' after defined"); i++; }
                continue;
            }
            pre.push(A, t[i]);
        }
        Vec<Token> ex;
        if (pre.n) expand(pre.data, pre.n, ex, 0);
        if (!ex.n) D.error(line, "#if with no expression");
        ex_t = ex.data; ex_n = ex.n; ex_i = 0; ex_line = line;
        long v = ppExpr(0);
        if (ex_i != ex_n) D.error(line, "garbage at the end of #if expression");
        return v != 0;
    }

    void directive(const char* p, const char* end, int line, bool& seenCode) {
        Vec<Token> t;
        lexLine(p, end, line, t);
        if (t.n == 0) return;  // null directive
        if (t[0].kind != T_IDENT) { if (active()) D.error(line, "bad preprocessor directive"); return; }
        const char* d = t[0].id;
        bool act = active();
        if (!strcmp(d, "ifdef") || !strcmp(d, "ifndef") || !strcmp(d, "if")) {
            bool v = false;
            if (act) {
                if (!strcmp(d, "if")) v = evalIf(t, 1, line);
                else {
                    if (t.n < 2 || t[1].kind != T_IDENT) D.error(line, "#%s needs a name", d);
                    v = findMacro(t[1].id) != nullptr;
                    if (d[2] == 'n') v = !v;
                }
            }
            CondState c = {act && v, act && v, act, false};
            conds.push(A, c);
            return;
        }
        if (!strcmp(d, "elif")) {
            if (!conds.n) D.error(line, "#elif without #if");
            CondState& c = conds.back();
            if (c.seenElse) D.error(line, "#elif after #else");
            if (c.parent && !c.taken) { bool v = evalIf(t, 1, line); c.active = v; c.taken = v; }
            else c.active = false;
            return;
        }
        if (!strcmp(d, "else")) {
            if (!conds.n) D.error(line, "#else without #if");
            CondState& c = conds.back();
            if (c.seenElse) D.error(line, "#else after #else");
            c.seenElse = true;
            c.active = c.parent && !c.taken;
            c.taken = true;
            return;
        }
        if (!strcmp(d, "endif")) {
            if (!conds.n) D.error(line, "#endif without #if");
            conds.n--;
            return;
        }
        if (!act) return;
        if (!strcmp(d, "define")) {
            if (t.n < 2 || t[1].kind != T_IDENT) D.error(line, "#define needs a name");
            const char* name = t[1].id;
            if (!strncmp(name, "GL_", 3)) D.error(line, "macro names beginning with GL_ are reserved");
            Macro m;
            memset(&m, 0, sizeof(m));
            m.name = name;
            int i = 2;
            // function-like only if '(' follows the name without a space
            const char* after = nullptr;
            {
                // find the name in the raw text to check the next character
                const char* q = p;
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                q += 6;  // "define"
                while (q < end && (*q == ' ' || *q == '\t')) q++;
                q += strlen(name);
                after = q;
            }
            if (after < end && *after == '(' && t.n > 2 && isPunct(t[2], '(')) {
                m.func = true;
                Vec<const char*> params;
                i = 3;
                while (i < t.n && !isPunct(t[i], ')')) {
                    if (t[i].kind != T_IDENT) D.error(line, "bad macro parameter");
                    params.push(A, t[i].id);
                    i++;
                    if (i < t.n && isPunct(t[i], ',')) i++;
                }
                if (i >= t.n) D.error(line, "missing ')' in macro parameters");
                i++;
                m.params = params.data;
                m.nparams = params.n;
            }
            m.body = t.data + i;
            m.nbody = t.n - i;
            macros.push(A, m);
            return;
        }
        if (!strcmp(d, "undef")) {
            if (t.n < 2 || t[1].kind != T_IDENT) D.error(line, "#undef needs a name");
            Macro* m = findMacro(t[1].id);
            if (m) m->name = I(" undefined");
            return;
        }
        if (!strcmp(d, "version")) {
            if (seenCode) D.error(line, "#version must come before anything else");
            if (t.n < 2 || t[1].kind != T_INT) D.error(line, "#version needs a number");
            version = (int)t[1].num;
            es3 = version >= 300;
            if (version != 100 && version != 110 && version != 120 && version != 300)
                D.warn(line, "#version %d: compiled as GLSL ES %s", version, es3 ? "3.00" : "1.00");
            Macro* m = findMacro(n_version);
            if (m) { m->body = A.make<Token>(); m->body->kind = T_INT; m->body->num = version; m->nbody = 1; }
            return;
        }
        if (!strcmp(d, "extension")) {
            if (t.n < 2 || t[1].kind != T_IDENT) D.error(line, "#extension needs a name");
            const char* name = t[1].id;
            const char* behavior = t.n >= 4 && t[3].kind == T_IDENT ? t[3].id : "enable";
            bool known = !strcmp(name, "GL_3DS_fragment_lighting") || !strcmp(name, "GL_EXT_shadow_samplers") ||
                         !strcmp(name, "all") || !strcmp(name, "GL_OES_standard_derivatives");
            if (!strcmp(name, "GL_3DS_fragment_lighting") && strcmp(behavior, "disable")) sh->ext3dsLighting = true;
            if (!known) {
                if (!strcmp(behavior, "require")) D.error(line, "extension %s is not supported", name);
                D.warn(line, "extension %s is not supported", name);
            }
            return;
        }
        if (!strcmp(d, "line")) {
            if (t.n >= 2 && t[1].kind == T_INT) nextLine = (int)t[1].num;
            return;
        }
        if (!strcmp(d, "pragma")) return;
        if (!strcmp(d, "error")) {
            D.error(line, "#error%.*s", (int)(end - p - 5 > 0 ? end - p - 5 : 0), p + 5);
        }
        D.error(line, "unknown directive #%s", d);
    }

    void preprocess(const char* src, size_t len) {
        // 1. comments and line continuations removed; newlines kept for line numbers
        char* buf = (char*)A.alloc(len + 2);
        size_t o = 0;
        int pendingNl = 0;
        for (size_t i = 0; i < len;) {
            char c = src[i];
            if (c == '\\' && i + 1 < len && (src[i + 1] == '\n' || (src[i + 1] == '\r' && i + 2 < len && src[i + 2] == '\n'))) {
                i += src[i + 1] == '\n' ? 2 : 3;
                pendingNl++;
                continue;
            }
            if (c == '/' && i + 1 < len && src[i + 1] == '/') {
                while (i < len && src[i] != '\n') i++;
                continue;
            }
            if (c == '/' && i + 1 < len && src[i + 1] == '*') {
                i += 2;
                buf[o++] = ' ';
                while (i < len && !(src[i] == '*' && i + 1 < len && src[i + 1] == '/')) {
                    if (src[i] == '\n') buf[o++] = '\n';
                    i++;
                }
                i += 2;
                continue;
            }
            buf[o++] = c;
            i++;
            if (c == '\n') while (pendingNl) { buf[o++] = '\n'; pendingNl--; }
        }
        buf[o] = 0;
        // 2. lines
        defineMacro("GL_ES", "1");
        defineMacro("GL_3DS", "1");
        defineMacro("__VERSION__", "100");
        macros[macros.n - 3].name = n_gles;   // GL_ names bypass the reserved check
        macros[macros.n - 2].name = n_3ds;
        bool seenCode = false;
        int line = 1;
        const char* p = buf;
        const char* end = buf + o;
        while (p < end || p == buf) {
            const char* e = p;
            while (e < end && *e != '\n') e++;
            const char* q = p;
            while (q < e && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
            if (q < e && *q == '#') {
                flushPending();
                directive(q + 1, e, line, seenCode);
            } else if (active()) {
                int before = pending.n;
                lexLine(p, e, line, pending);
                if (pending.n > before) seenCode = true;
            }
            if (e >= end) break;
            p = e + 1;
            if (nextLine) { line = nextLine; nextLine = 0; }
            else line++;
        }
        if (conds.n) D.error(line, "missing #endif");
        flushPending();
        Token eof;
        memset(&eof, 0, sizeof(eof));
        eof.kind = T_EOF;
        eof.line = line;
        out.push(A, eof);
        toks = out.data;
        ntoks = out.n;
    }

    // ======================================================================== parser helpers
    Token& cur() { return toks[pos]; }
    Token& peek(int k) { return toks[pos + k < ntoks ? pos + k : ntoks - 1]; }
    int line() { return toks[pos].line; }
    bool isP(int p) { return cur().kind == T_PUNCT && cur().p == p; }
    bool isK(const char* k) { return cur().kind == T_IDENT && cur().id == k; }
    bool acceptP(int p) { if (isP(p)) { pos++; return true; } return false; }
    bool acceptK(const char* k) { if (isK(k)) { pos++; return true; } return false; }
    void expectP(int p, const char* what) {
        if (!acceptP(p)) {
            char tk[64];
            D.error(line(), "expected %s before %s", what, tokText(cur(), tk));
        }
    }
    const char* tokText(const Token& t, char* buf) {
        switch (t.kind) {
            case T_EOF: return "end of file";
            case T_IDENT: snprintf(buf, 64, "'%s'", t.id); return buf;
            case T_INT: case T_FLOAT: snprintf(buf, 64, "'%g'", t.num); return buf;
            default:
                if (t.p < 256) snprintf(buf, 64, "'%c'", (char)t.p);
                else snprintf(buf, 64, "operator");
                return buf;
        }
    }
    const char* expectIdent(const char* what) {
        if (cur().kind != T_IDENT) { char tk[64]; D.error(line(), "expected %s before %s", what, tokText(cur(), tk)); }
        return toks[pos++].id;
    }

    // ======================================================================== scopes
    void pushScope() { Scope* s = A.make<Scope>(); scopes.push(A, s); }
    void popScope() { scopes.n--; }
    Symbol* lookup(const char* name) {
        for (int i = scopes.n - 1; i >= 0; i--) {
            Scope* s = scopes[i];
            for (int j = s->syms.n - 1; j >= 0; j--)
                if (s->syms[j]->name == name) return s->syms[j];
        }
        return nullptr;
    }
    StructDef* lookupStruct(const char* name) {
        for (int i = scopes.n - 1; i >= 0; i--) {
            Scope* s = scopes[i];
            for (int j = 0; j < s->structs.n; j++)
                if (s->structs[j]->name == name) return s->structs[j];
        }
        return nullptr;
    }
    FuncDef* lookupFunc(const char* name) {
        for (int i = 0; i < sh->funcs.n; i++)
            if (sh->funcs[i]->name == name) return sh->funcs[i];
        return nullptr;
    }
    void addSymbol(Symbol* s) {
        Scope* sc = scopes.back();
        for (int j = 0; j < sc->syms.n; j++)
            if (sc->syms[j]->name == s->name) D.error(s->line, "'%s' redefined", s->name);
        if (!strncmp(s->name, "gl_", 3)) D.error(s->line, "names beginning with gl_ are reserved");
        sc->syms.push(A, s);
    }
    Symbol* newSymbol(const char* name, const Type& t, uint8_t q, int ln) {
        Symbol* s = A.make<Symbol>();
        s->name = name;
        s->type = t;
        s->qual = q;
        s->line = ln;
        return s;
    }

    // ======================================================================== types
    bool isTypeStart() {
        if (cur().kind != T_IDENT) return false;
        const char* id = cur().id;
        Type t;
        if (builtinType(id, &t)) return true;
        if (id == kw_struct) return true;
        return lookupStruct(id) != nullptr;
    }
    bool builtinType(const char* id, Type* t) {
        static const struct { const char* n; uint8_t b, r, c; } tab[] = {
            {"void", BT_VOID, 1, 1}, {"float", BT_FLOAT, 1, 1}, {"int", BT_INT, 1, 1}, {"bool", BT_BOOL, 1, 1},
            {"uint", BT_INT, 1, 1},
            {"vec2", BT_FLOAT, 2, 1}, {"vec3", BT_FLOAT, 3, 1}, {"vec4", BT_FLOAT, 4, 1},
            {"ivec2", BT_INT, 2, 1}, {"ivec3", BT_INT, 3, 1}, {"ivec4", BT_INT, 4, 1},
            {"uvec2", BT_INT, 2, 1}, {"uvec3", BT_INT, 3, 1}, {"uvec4", BT_INT, 4, 1},
            {"bvec2", BT_BOOL, 2, 1}, {"bvec3", BT_BOOL, 3, 1}, {"bvec4", BT_BOOL, 4, 1},
            {"mat2", BT_FLOAT, 2, 2}, {"mat3", BT_FLOAT, 3, 3}, {"mat4", BT_FLOAT, 4, 4},
            {"mat2x2", BT_FLOAT, 2, 2}, {"mat3x3", BT_FLOAT, 3, 3}, {"mat4x4", BT_FLOAT, 4, 4},
            {"sampler2D", BT_SAMPLER2D, 1, 1}, {"samplerCube", BT_SAMPLERCUBE, 1, 1},
            {"sampler2DShadow", BT_SAMPLER2DSHADOW, 1, 1},
        };
        for (auto& e : tab)
            if (!strcmp(e.n, id)) { *t = mkType(e.b, e.r, e.c); return true; }
        return false;
    }
    void skipPrecision() {
        while (isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) pos++;
    }
    Type parseTypeSpec() {
        skipPrecision();
        int ln = line();
        const char* id = expectIdent("a type");
        Type t;
        if (builtinType(id, &t)) return t;
        if (id == kw_struct) return parseStruct(ln);
        StructDef* sd = lookupStruct(id);
        if (!sd) D.error(ln, "'%s' is not a type", id);
        t = mkType(BT_STRUCT);
        t.st = sd;
        return t;
    }
    Type parseStruct(int ln) {
        const char* name = nullptr;
        if (cur().kind == T_IDENT) name = toks[pos++].id;
        expectP('{', "'{'");
        Vec<Field> fields;
        int off = 0;
        while (!acceptP('}')) {
            Type ft = parseTypeSpec();
            if (ft.base == BT_STRUCT && !ft.st) D.error(line(), "bad struct field type");
            if (isSampler(ft)) D.error(line(), "samplers are not allowed in structs");
            do {
                Field f;
                f.name = expectIdent("a field name");
                f.type = ft;
                if (acceptP('[')) { f.type.array = (int16_t)constInt(parseExpr(), "array size"); expectP(']', "']'"); }
                for (int i = 0; i < fields.n; i++) if (fields[i].name == f.name) D.error(line(), "duplicate field '%s'", f.name);
                f.offset = off;
                off += typeComps(f.type);
                fields.push(A, f);
            } while (acceptP(','));
            expectP(';', "';'");
        }
        StructDef* sd = A.make<StructDef>();
        sd->name = name ? name : I("<anonymous>");
        sd->fields = fields.data;
        sd->nfields = fields.n;
        sd->comps = off;
        if (name) scopes.back()->structs.push(A, sd);
        Type t = mkType(BT_STRUCT);
        t.st = sd;
        (void)ln;
        return t;
    }

    int constInt(Expr* e, const char* what) {
        float* v = foldConst(e);
        if (!v || !isScalar(e->type)) D.error(e->line, "%s must be a constant integer expression", what);
        int n = (int)v[0];
        if (n <= 0 || n > 4096) D.error(e->line, "%s out of range", what);
        return n;
    }

    // ======================================================================== constant folding
    bool isConstExpr(Expr* e) {
        if (!e) return true;
        switch (e->op) {
            case E_CONST: return true;
            case E_VAR: return e->sym->constVal != nullptr;
            case E_CALL: case E_ASSIGN: case E_ADDASSIGN: case E_SUBASSIGN: case E_MULASSIGN: case E_DIVASSIGN:
            case E_PREINC: case E_PREDEC: case E_POSTINC: case E_POSTDEC: return false;
            case E_BUILTIN:
                if (e->builtin >= B_TEXTURE2D) return false;
                break;
            default: break;
        }
        if (!isConstExpr(e->a) || !isConstExpr(e->b) || !isConstExpr(e->c)) return false;
        for (int i = 0; i < e->nargs; i++) if (!isConstExpr(e->args[i])) return false;
        return true;
    }
    float* foldConst(Expr* e) {
        if (e->op == E_CONST) return e->cval;
        if (!isConstExpr(e) || isSampler(e->type) || e->type.base == BT_VOID) return nullptr;
        FloatDomain fd;
        Eval<FloatDomain> ev(fd, A, D);
        Eval<FloatDomain>::Value v = ev.eval(e);
        float* r = A.arr<float>((size_t)v.n);
        for (int i = 0; i < v.n; i++) r[i] = v.c[i];
        return r;
    }
    Expr* foldIfConst(Expr* e) {
        if (e->op == E_CONST || !isConstExpr(e) || isSampler(e->type) || e->type.base == BT_VOID) return e;
        float* v = foldConst(e);
        if (!v) return e;
        Expr* c = A.make<Expr>();
        c->op = E_CONST;
        c->type = e->type;
        c->line = e->line;
        c->cval = v;
        return c;
    }

    // ======================================================================== expressions
    Expr* mk(uint8_t op, const Type& t, int ln) {
        Expr* e = A.make<Expr>();
        e->op = op;
        e->type = t;
        e->line = ln;
        return e;
    }
    Expr* constF(float v, int ln) {
        Expr* e = mk(E_CONST, mkType(BT_FLOAT), ln);
        e->cval = A.arr<float>(1);
        e->cval[0] = v;
        return e;
    }

    Expr* parseExpr() {
        Expr* e = parseAssign();
        while (isP(',')) {
            int ln = line();
            pos++;
            Expr* r = parseAssign();
            Expr* s = mk(E_SEQ, r->type, ln);
            s->a = e;
            s->b = r;
            e = s;
        }
        return e;
    }

    Expr* parseAssign() {
        Expr* l = parseTernary();
        int op = -1;
        if (isP('=')) op = E_ASSIGN;
        else if (isP(TK_ADDEQ)) op = E_ADDASSIGN;
        else if (isP(TK_SUBEQ)) op = E_SUBASSIGN;
        else if (isP(TK_MULEQ)) op = E_MULASSIGN;
        else if (isP(TK_DIVEQ)) op = E_DIVASSIGN;
        else if (cur().kind == T_PUNCT && (cur().p == TK_MODEQ || cur().p == TK_ANDEQ || cur().p == TK_OREQ || cur().p == TK_XOREQ || cur().p == TK_SHLEQ || cur().p == TK_SHREQ))
            D.error(line(), "bitwise / modulo assignment operators are not supported");
        if (op < 0) return l;
        int ln = line();
        pos++;
        Expr* r = parseAssign();
        checkLvalue(l, ln);
        Type rt = r->type;
        if (op == E_ASSIGN) {
            r = coerce(r, l->type, ln, "assignment");
        } else {
            int bop = op == E_ADDASSIGN ? E_ADD : op == E_SUBASSIGN ? E_SUB : op == E_MULASSIGN ? E_MUL : E_DIV;
            Type res = binaryType(bop, l->type, rt, ln);
            if (!sameType(res, l->type) && !(res.base == BT_FLOAT && l->type.base == BT_INT && res.rows == l->type.rows && res.cols == l->type.cols))
                D.error(ln, "compound assignment changes the type");
        }
        Expr* e = mk((uint8_t)op, l->type, ln);
        e->a = l;
        e->b = r;
        markWritten(l);
        return e;
    }
    void markWritten(Expr* l) {
        while (l->op == E_SWIZZLE || l->op == E_FIELD || l->op == E_INDEX) l = l->a;
        if (l->op == E_VAR) l->sym->written = true;
    }
    void checkLvalue(Expr* e, int ln) {
        Expr* r = e;
        if (!e->lvalue) D.error(ln, "left side of an assignment is not assignable");
        while (r->op == E_SWIZZLE || r->op == E_FIELD || r->op == E_INDEX) r = r->a;
        if (r->op != E_VAR) D.error(ln, "left side of an assignment is not assignable");
        Symbol* s = r->sym;
        if (s->qual == Q_CONST || s->qual == Q_UNIFORM || s->qual == Q_ATTRIBUTE)
            D.error(ln, "'%s' is read-only", s->name);
        if (s->qual == Q_VARYING && stage == STAGE_FRAGMENT) D.error(ln, "varying '%s' is read-only in a fragment shader", s->name);
        if (s->qual == Q_BUILTIN_IN) D.error(ln, "'%s' is read-only", s->name);
    }
    // Implicit conversions: int -> float (scalar / vector), else exact.
    Expr* coerce(Expr* e, const Type& to, int ln, const char* what) {
        if (sameType(e->type, to)) return e;
        if (to.base == BT_FLOAT && e->type.base == BT_INT && e->type.rows == to.rows && e->type.cols == to.cols && !e->type.array && !to.array) {
            Expr* c = mk(E_CTOR, to, ln);
            c->args = A.arr<Expr*>(1);
            c->args[0] = e;
            c->nargs = 1;
            return foldIfConst(c);
        }
        char a[48], b[48];
        D.error(ln, "%s: cannot convert %s to %s", what, typeName(e->type, a, 48), typeName(to, b, 48));
    }

    Expr* parseTernary() {
        Expr* c = parseBinary(1);
        if (!isP('?')) return c;
        int ln = line();
        pos++;
        Expr* a = parseAssign();
        expectP(':', "':'");
        Expr* b = parseAssign();
        if (!isScalar(c->type) || c->type.base != BT_BOOL) D.error(ln, "condition of ?: must be a bool");
        if (!sameType(a->type, b->type)) {
            if (a->type.base == BT_INT && b->type.base == BT_FLOAT) a = coerce(a, b->type, ln, "?:");
            else if (b->type.base == BT_INT && a->type.base == BT_FLOAT) b = coerce(b, a->type, ln, "?:");
            else D.error(ln, "operands of ?: have different types");
        }
        Expr* e = mk(E_TERNARY, a->type, ln);
        e->a = c;
        e->b = a;
        e->c = b;
        return foldIfConst(e);
    }

    static int binPrec(int p) {
        switch (p) {
            case TK_OROR: return 1; case TK_XORXOR: return 2; case TK_ANDAND: return 3;
            case '|': return 4; case '^': return 5; case '&': return 6;
            case TK_EQ: case TK_NE: return 7; case '<': case '>': case TK_LE: case TK_GE: return 8;
            case TK_SHL: case TK_SHR: return 9; case '+': case '-': return 10; case '*': case '/': case '%': return 11;
        }
        return -1;
    }
    Expr* parseBinary(int minPrec) {
        Expr* l = parseUnary();
        for (;;) {
            if (cur().kind != T_PUNCT) break;
            int p = cur().p, pr = binPrec(p);
            if (pr < 0 || pr < minPrec) break;
            int ln = line();
            pos++;
            Expr* r = parseBinary(pr + 1);
            l = binary(p, l, r, ln);
        }
        return l;
    }

    Type binaryType(int op, const Type& a, const Type& b, int ln) {
        char x[48], y[48];
        if (a.array || b.array || a.base == BT_STRUCT || b.base == BT_STRUCT || isSampler(a) || isSampler(b) || a.base == BT_VOID || b.base == BT_VOID) {
            if ((op == E_EQ || op == E_NE) && sameType(a, b) && !isSampler(a)) return mkType(BT_BOOL);
            D.error(ln, "invalid operands %s and %s", typeName(a, x, 48), typeName(b, y, 48));
        }
        switch (op) {
            case E_AND: case E_OR: case E_XOR:
                if (!isScalar(a) || !isScalar(b) || a.base != BT_BOOL || b.base != BT_BOOL) D.error(ln, "logical operators need bool operands");
                return mkType(BT_BOOL);
            case E_EQ: case E_NE:
                if (a.rows != b.rows || a.cols != b.cols) D.error(ln, "comparing %s with %s", typeName(a, x, 48), typeName(b, y, 48));
                return mkType(BT_BOOL);
            case E_LT: case E_LE: case E_GT: case E_GE:
                if (!isScalar(a) || !isScalar(b) || a.base == BT_BOOL || b.base == BT_BOOL) D.error(ln, "relational operators need scalar numbers");
                return mkType(BT_BOOL);
            default: break;
        }
        if (a.base == BT_BOOL || b.base == BT_BOOL) D.error(ln, "arithmetic on bool");
        uint8_t base = (a.base == BT_FLOAT || b.base == BT_FLOAT) ? BT_FLOAT : BT_INT;
        if (op == E_MOD && base != BT_INT) {}  // allowed as mod()
        if (isScalar(a)) { Type t = b; t.base = base; return t; }
        if (isScalar(b)) { Type t = a; t.base = base; return t; }
        if (op == E_MUL) {
            if (isMatrix(a) && isMatrix(b)) {
                if (a.cols != b.rows) D.error(ln, "matrix sizes do not match");
                return mkType(BT_FLOAT, a.rows, b.cols);
            }
            if (isMatrix(a) && isVector(b)) {
                if (a.cols != b.rows) D.error(ln, "matrix * vector sizes do not match");
                return mkType(BT_FLOAT, a.rows, 1);
            }
            if (isVector(a) && isMatrix(b)) {
                if (a.rows != b.rows) D.error(ln, "vector * matrix sizes do not match");
                return mkType(BT_FLOAT, b.cols, 1);
            }
        }
        if (a.rows != b.rows || a.cols != b.cols) D.error(ln, "invalid operands %s and %s", typeName(a, x, 48), typeName(b, y, 48));
        Type t = a;
        t.base = base;
        return t;
    }

    Expr* binary(int p, Expr* l, Expr* r, int ln) {
        int op;
        switch (p) {
            case '+': op = E_ADD; break; case '-': op = E_SUB; break; case '*': op = E_MUL; break; case '/': op = E_DIV; break;
            case '%': op = E_MOD; break;
            case '<': op = E_LT; break; case '>': op = E_GT; break; case TK_LE: op = E_LE; break; case TK_GE: op = E_GE; break;
            case TK_EQ: op = E_EQ; break; case TK_NE: op = E_NE; break;
            case TK_ANDAND: op = E_AND; break; case TK_OROR: op = E_OR; break; case TK_XORXOR: op = E_XOR; break;
            default: D.error(ln, "bitwise operators are not supported");
        }
        Type t = binaryType(op, l->type, r->type, ln);
        if (op != E_AND && op != E_OR && op != E_XOR && (l->type.base == BT_INT) != (r->type.base == BT_INT)) {
            // promote the int side
            if (l->type.base == BT_INT) l = coerce(l, mkType(BT_FLOAT, l->type.rows, l->type.cols), ln, "operator");
            if (r->type.base == BT_INT) r = coerce(r, mkType(BT_FLOAT, r->type.rows, r->type.cols), ln, "operator");
        }
        Expr* e = mk((uint8_t)op, t, ln);
        e->a = l;
        e->b = r;
        return foldIfConst(e);
    }

    Expr* parseUnary() {
        int ln = line();
        if (acceptP('+')) return parseUnary();
        if (acceptP('-')) {
            Expr* a = parseUnary();
            if (!isNumeric(a->type) && !(a->type.base == BT_FLOAT)) D.error(ln, "unary - needs a number");
            Expr* e = mk(E_NEG, a->type, ln);
            e->a = a;
            return foldIfConst(e);
        }
        if (acceptP('!')) {
            Expr* a = parseUnary();
            if (!isScalar(a->type) || a->type.base != BT_BOOL) D.error(ln, "! needs a bool");
            Expr* e = mk(E_NOT, a->type, ln);
            e->a = a;
            return foldIfConst(e);
        }
        if (acceptP('~')) D.error(ln, "bitwise operators are not supported");
        if (isP(TK_INC) || isP(TK_DEC)) {
            bool inc = isP(TK_INC);
            pos++;
            Expr* a = parseUnary();
            checkLvalue(a, ln);
            if (!isNumeric(a->type) && a->type.base != BT_FLOAT) D.error(ln, "++/-- need a number");
            Expr* e = mk(inc ? E_PREINC : E_PREDEC, a->type, ln);
            e->a = a;
            markWritten(a);
            return e;
        }
        return parsePostfix(parsePrimary());
    }

    Expr* parsePostfix(Expr* e) {
        for (;;) {
            int ln = line();
            if (acceptP('[')) {
                Expr* idx = parseExpr();
                expectP(']', "']'");
                if (!isScalar(idx->type) || idx->type.base == BT_BOOL) D.error(ln, "index must be an integer");
                Type t;
                if (e->type.array) t = elemType(e->type);
                else if (isMatrix(e->type)) t = mkType(BT_FLOAT, e->type.rows, 1);
                else if (isVector(e->type)) t = mkType(e->type.base, 1, 1);
                else D.error(ln, "indexing something that is not an array, vector or matrix");
                float* iv = foldConst(idx);
                if (iv) {
                    int n = e->type.array ? e->type.array : isMatrix(e->type) ? e->type.cols : e->type.rows;
                    if ((int)iv[0] < 0 || (int)iv[0] >= n) D.error(ln, "index %d out of range", (int)iv[0]);
                }
                Expr* x = mk(E_INDEX, t, ln);
                x->a = e;
                x->b = idx;
                x->lvalue = e->lvalue;
                e = foldIfConst(x);
                continue;
            }
            if (acceptP('.')) {
                const char* name = expectIdent("a field or swizzle");
                if (name == kw_length && isP('(')) {
                    pos++;
                    expectP(')', "')'");
                    if (!e->type.array) D.error(ln, "length() of something that is not an array");
                    Expr* c = constF((float)e->type.array, ln);
                    c->type = mkType(BT_INT);
                    e = c;
                    continue;
                }
                if (e->type.base == BT_STRUCT && !e->type.array) {
                    StructDef* sd = e->type.st;
                    int fi = -1;
                    for (int i = 0; i < sd->nfields; i++) if (sd->fields[i].name == name) fi = i;
                    if (fi < 0) D.error(ln, "'%s' has no field '%s'", sd->name, name);
                    Expr* x = mk(E_FIELD, sd->fields[fi].type, ln);
                    x->a = e;
                    x->field = fi;
                    x->lvalue = e->lvalue;
                    e = foldIfConst(x);
                    continue;
                }
                if ((isVector(e->type) || isScalar(e->type)) && e->type.base != BT_VOID) {
                    e = swizzle(e, name, ln);
                    continue;
                }
                D.error(ln, "'.%s' on a value without fields", name);
            }
            if (isP(TK_INC) || isP(TK_DEC)) {
                bool inc = isP(TK_INC);
                pos++;
                checkLvalue(e, ln);
                Expr* x = mk(inc ? E_POSTINC : E_POSTDEC, e->type, ln);
                x->a = e;
                markWritten(e);
                e = x;
                continue;
            }
            return e;
        }
    }

    Expr* swizzle(Expr* e, const char* s, int ln) {
        static const char* sets[3] = {"xyzw", "rgba", "stpq"};
        int n = (int)strlen(s);
        if (n < 1 || n > 4) D.error(ln, "bad swizzle '.%s'", s);
        int set = -1;
        uint8_t sw[4];
        bool dup = false;
        for (int i = 0; i < n; i++) {
            int found = -1, fs = -1;
            for (int k = 0; k < 3 && found < 0; k++) {
                const char* q = strchr(sets[k], s[i]);
                if (q) { found = (int)(q - sets[k]); fs = k; }
            }
            if (found < 0 || (set >= 0 && fs != set)) D.error(ln, "bad swizzle '.%s'", s);
            set = fs;
            if (found >= e->type.rows) D.error(ln, "swizzle '.%s' out of range", s);
            for (int j = 0; j < i; j++) if (sw[j] == found) dup = true;
            sw[i] = (uint8_t)found;
        }
        Expr* x = mk(E_SWIZZLE, mkType(e->type.base, n, 1), ln);
        x->a = e;
        x->nswz = (uint8_t)n;
        memcpy(x->swz, sw, 4);
        x->lvalue = e->lvalue && !dup;
        return foldIfConst(x);
    }

    Expr* parsePrimary() {
        int ln = line();
        Token& t = cur();
        if (t.kind == T_INT || t.kind == T_FLOAT) {
            pos++;
            Expr* e = constF((float)t.num, ln);
            if (t.kind == T_INT) e->type = mkType(BT_INT);
            return e;
        }
        if (acceptP('(')) {
            Expr* e = parseExpr();
            expectP(')', "')'");
            return e;
        }
        if (t.kind != T_IDENT) { char tk[64]; D.error(ln, "unexpected %s", tokText(t, tk)); }
        if (t.id == kw_true || t.id == kw_false) {
            pos++;
            Expr* e = constF(t.id == kw_true ? 1.0f : 0.0f, ln);
            e->type = mkType(BT_BOOL);
            return e;
        }
        // constructors
        Type ct;
        if (builtinType(t.id, &ct) || lookupStruct(t.id)) {
            if (!builtinType(t.id, &ct)) { ct = mkType(BT_STRUCT); ct.st = lookupStruct(t.id); }
            pos++;
            if (acceptP('[')) {
                ct.array = (int16_t)constInt(parseExpr(), "array size");
                expectP(']', "']'");
            }
            expectP('(', "'(' (constructor)");
            Vec<Expr*> args;
            parseArgs(args);
            return construct(ct, args, ln);
        }
        const char* name = t.id;
        pos++;
        if (isP('(')) {
            pos++;
            Vec<Expr*> args;
            parseArgs(args);
            return callFunc(name, args, ln);
        }
        Symbol* s = lookup(name);
        if (!s) s = builtinVar(name, ln);
        if (!s) D.error(ln, "'%s' is not declared", name);
        s->used = true;
        Expr* e = mk(E_VAR, s->type, ln);
        e->sym = s;
        e->lvalue = true;
        if (s->constVal) return foldIfConst(e);
        return e;
    }

    void parseArgs(Vec<Expr*>& args) {
        if (acceptP(')')) return;
        if (isK(kw_void) && peek(1).kind == T_PUNCT && peek(1).p == ')') { pos += 2; return; }
        do args.push(A, parseAssign()); while (acceptP(','));
        expectP(')', "')'");
    }

    Symbol* builtinVar(const char* name, int ln) {
        if (strncmp(name, "gl_", 3) && strncmp(name, "gl3ds_", 6)) return nullptr;
        int id = BV_NONE;
        Type t = mkType(BT_FLOAT, 4);
        uint8_t q = Q_BUILTIN_OUT;
        if (stage == STAGE_VERTEX) {
            if (!strcmp(name, "gl_Position")) id = BV_POSITION;
            else if (!strcmp(name, "gl_PointSize")) { id = BV_POINTSIZE; t = mkType(BT_FLOAT); }
            else if (!strcmp(name, "gl3ds_EyeNormal")) { id = BV_3DS_EYENORMAL; t = mkType(BT_FLOAT, 3); }
            else if (!strcmp(name, "gl3ds_EyePosition")) { id = BV_3DS_EYEPOSITION; t = mkType(BT_FLOAT, 3); }
            else if (!strcmp(name, "gl3ds_EyeQuaternion")) id = BV_3DS_EYEQUATERNION;
        } else {
            if (!strcmp(name, "gl_FragColor")) id = BV_FRAGCOLOR;
            else if (!strcmp(name, "gl_FragData")) { id = BV_FRAGDATA; t.array = 1; }
            else if (!strcmp(name, "gl_FragCoord")) D.error(ln, "gl_FragCoord is not available: the PICA200 has no fragment shader (only texture combiners)");
            else if (!strcmp(name, "gl_FrontFacing")) D.error(ln, "gl_FrontFacing is not available on the PICA200 texture combiners");
            else if (!strcmp(name, "gl_PointCoord")) D.error(ln, "gl_PointCoord is not available on the PICA200 texture combiners");
            else if (!strcmp(name, "gl3ds_FragmentPrimaryColor")) { id = BV_3DS_FRAG_PRIMARY; q = Q_BUILTIN_IN; }
            else if (!strcmp(name, "gl3ds_FragmentSecondaryColor")) { id = BV_3DS_FRAG_SECONDARY; q = Q_BUILTIN_IN; }
            else if (!strcmp(name, "gl3ds_Normal")) { id = BV_3DS_NORMAL; t = mkType(BT_FLOAT, 3); }
        }
        if (id == BV_NONE) return nullptr;
        if ((id >= BV_3DS_EYENORMAL) && !sh->ext3dsLighting)
            D.error(ln, "%s needs #extension GL_3DS_fragment_lighting : enable", name);
        if (sh->builtins[id]) return sh->builtins[id];
        Symbol* s = newSymbol(I(name), t, q, ln);
        s->builtin = id;
        sh->builtins[id] = s;
        return s;
    }

    Expr* construct(Type t, Vec<Expr*>& args, int ln) {
        char a[48];
        if (t.base == BT_VOID || isSampler(t)) D.error(ln, "cannot construct %s", typeName(t, a, 48));
        if (t.base == BT_STRUCT || t.array) {
            int need = t.array ? t.array : t.st->nfields;
            if (args.n != need) D.error(ln, "constructor of %s needs %d arguments", typeName(t, a, 48), need);
            for (int i = 0; i < args.n; i++) {
                Type ft = t.array ? elemType(t) : t.st->fields[i].type;
                args[i] = coerce(args[i], ft, ln, "constructor argument");
            }
        } else {
            if (args.n == 0) D.error(ln, "constructor needs arguments");
            int need = t.rows * t.cols, have = 0;
            for (int i = 0; i < args.n; i++) {
                const Type& at = args[i]->type;
                if (at.array || at.base == BT_STRUCT || isSampler(at) || at.base == BT_VOID) D.error(ln, "bad constructor argument");
                if (have >= need && !(args.n == 1)) D.error(ln, "too many arguments for %s", typeName(t, a, 48));
                have += at.rows * at.cols;
            }
            bool single = args.n == 1 && (isScalar(args[0]->type) || (isMatrix(t) && isMatrix(args[0]->type)));
            if (!single && have < need) D.error(ln, "not enough data for %s", typeName(t, a, 48));
            if (isMatrix(t) && args.n > 1)
                for (int i = 0; i < args.n; i++) if (isMatrix(args[i]->type)) D.error(ln, "matrix argument in a matrix constructor with several arguments");
        }
        Expr* e = mk(E_CTOR, t, ln);
        e->args = args.data;
        e->nargs = args.n;
        return foldIfConst(e);
    }

    // ======================================================================== calls
    struct BuiltinDesc { const char* name; int id; };
    int builtinId(const char* n) {
        static const BuiltinDesc tab[] = {
            {"radians", B_RADIANS}, {"degrees", B_DEGREES}, {"sin", B_SIN}, {"cos", B_COS}, {"tan", B_TAN},
            {"asin", B_ASIN}, {"acos", B_ACOS}, {"atan", B_ATAN}, {"pow", B_POW}, {"exp", B_EXP}, {"log", B_LOG},
            {"exp2", B_EXP2}, {"log2", B_LOG2}, {"sqrt", B_SQRT}, {"inversesqrt", B_INVERSESQRT}, {"abs", B_ABS},
            {"sign", B_SIGN}, {"floor", B_FLOOR}, {"ceil", B_CEIL}, {"fract", B_FRACT}, {"trunc", B_TRUNC},
            {"round", B_ROUND}, {"mod", B_MOD}, {"min", B_MIN}, {"max", B_MAX}, {"clamp", B_CLAMP}, {"mix", B_MIX},
            {"step", B_STEP}, {"smoothstep", B_SMOOTHSTEP}, {"length", B_LENGTH}, {"distance", B_DISTANCE},
            {"dot", B_DOT}, {"cross", B_CROSS}, {"normalize", B_NORMALIZE}, {"faceforward", B_FACEFORWARD},
            {"reflect", B_REFLECT}, {"refract", B_REFRACT}, {"matrixCompMult", B_MATRIXCOMPMULT},
            {"transpose", B_TRANSPOSE}, {"lessThan", B_LESSTHAN}, {"lessThanEqual", B_LESSTHANEQUAL},
            {"greaterThan", B_GREATERTHAN}, {"greaterThanEqual", B_GREATERTHANEQUAL}, {"equal", B_EQUAL},
            {"notEqual", B_NOTEQUAL}, {"any", B_ANY}, {"all", B_ALL}, {"not", B_NOT},
            {"texture2D", B_TEXTURE2D}, {"texture2DProj", B_TEXTURE2DPROJ}, {"textureCube", B_TEXTURECUBE},
            {"shadow2DEXT", B_SHADOW2D}, {"shadow2DProjEXT", B_SHADOW2DPROJ}, {"shadow2D", B_SHADOW2D},
            {"shadow2DProj", B_SHADOW2DPROJ}, {"texture", B_TEXTURE2D}, {"textureProj", B_TEXTURE2DPROJ},
        };
        for (auto& b : tab) if (!strcmp(b.name, n)) return b.id;
        if (!strcmp(n, "texture2DLod") || !strcmp(n, "textureCubeLod") || !strcmp(n, "dFdx") || !strcmp(n, "dFdy") || !strcmp(n, "fwidth") ||
            !strcmp(n, "texture2DProjLod") || !strcmp(n, "textureLod") || !strcmp(n, "inverse") || !strcmp(n, "determinant") ||
            !strcmp(n, "outerProduct") || !strcmp(n, "sinh") || !strcmp(n, "cosh") || !strcmp(n, "tanh") || !strcmp(n, "textureSize") ||
            !strcmp(n, "texelFetch") || !strcmp(n, "isnan") || !strcmp(n, "isinf"))
            return -2;
        return -1;
    }

    Expr* callFunc(const char* name, Vec<Expr*>& args, int ln) {
        FuncDef* f = lookupFunc(name);
        if (f) {
            // exact match first, then with int -> float conversions
            for (int pass = 0; pass < 2; pass++) {
                for (FuncDef* g = f; g; g = g->next) {
                    if (g->nparams != args.n) continue;
                    bool ok = true;
                    for (int i = 0; i < args.n && ok; i++) {
                        const Type& pt = g->params[i]->type;
                        const Type& at = args[i]->type;
                        if (sameType(pt, at)) continue;
                        if (pass == 1 && pt.base == BT_FLOAT && at.base == BT_INT && pt.rows == at.rows && pt.cols == at.cols && !pt.array && !at.array &&
                            g->params[i]->qual == Q_PARAM_IN)
                            continue;
                        ok = false;
                    }
                    if (!ok) continue;
                    for (int i = 0; i < args.n; i++) {
                        Symbol* p = g->params[i];
                        if (p->qual != Q_PARAM_IN) {
                            checkLvalue(args[i], ln);
                            markWritten(args[i]);
                        } else {
                            args[i] = coerce(args[i], p->type, ln, "argument");
                        }
                    }
                    Expr* e = mk(E_CALL, g->ret, ln);
                    e->fn = g;
                    e->args = args.data;
                    e->nargs = args.n;
                    return e;
                }
            }
            D.error(ln, "no matching overload of '%s'", name);
        }
        int id = builtinId(name);
        if (id == -2) D.error(ln, "'%s' is not available on the PICA200", name);
        if (id < 0) D.error(ln, "'%s' is not a function", name);
        return callBuiltin(id, name, args, ln);
    }

    bool isGen(const Type& t) { return t.base == BT_FLOAT && t.cols == 1 && !t.array; }
    Expr* callBuiltin(int id, const char* name, Vec<Expr*>& args, int ln) {
        int n = args.n;
        // int arguments of float functions are converted
        if (id < B_LESSTHAN || id == B_MATRIXCOMPMULT)
            for (int i = 0; i < n; i++)
                if (args[i]->type.base == BT_INT && !args[i]->type.array)
                    args[i] = coerce(args[i], mkType(BT_FLOAT, args[i]->type.rows, 1), ln, name);
        auto need = [&](int k) { if (n != k) D.error(ln, "%s() takes %d arguments", name, k); };
        auto gen = [&](int i) { if (!isGen(args[i]->type)) D.error(ln, "%s(): argument %d must be float or vecN", name, i + 1); };
        Type rt = n ? args[0]->type : mkType(BT_VOID);
        switch (id) {
            case B_RADIANS: case B_DEGREES: case B_SIN: case B_COS: case B_TAN: case B_ASIN: case B_ACOS: case B_EXP: case B_LOG:
            case B_EXP2: case B_LOG2: case B_SQRT: case B_INVERSESQRT: case B_ABS: case B_SIGN: case B_FLOOR: case B_CEIL:
            case B_FRACT: case B_TRUNC: case B_ROUND: case B_NORMALIZE:
                need(1); gen(0); break;
            case B_ATAN:
                if (n == 2) { gen(0); gen(1); if (!sameType(args[0]->type, args[1]->type)) D.error(ln, "atan(): argument types differ"); id = B_ATAN2; }
                else { need(1); gen(0); }
                break;
            case B_POW: case B_STEP:
                need(2); gen(0); gen(1);
                if (id == B_STEP) { rt = args[1]->type; if (!isScalar(args[0]->type) && !sameType(args[0]->type, args[1]->type)) D.error(ln, "step(): bad argument types"); }
                else if (!sameType(args[0]->type, args[1]->type)) D.error(ln, "pow(): argument types differ");
                break;
            case B_MOD: case B_MIN: case B_MAX:
                need(2); gen(0); gen(1);
                if (!sameType(args[0]->type, args[1]->type) && !isScalar(args[1]->type)) D.error(ln, "%s(): bad argument types", name);
                break;
            case B_CLAMP:
                need(3); gen(0); gen(1); gen(2);
                if (!(sameType(args[0]->type, args[1]->type) && sameType(args[0]->type, args[2]->type)) && !(isScalar(args[1]->type) && isScalar(args[2]->type)))
                    D.error(ln, "clamp(): bad argument types");
                break;
            case B_MIX:
                need(3); gen(0); gen(1); gen(2);
                if (!sameType(args[0]->type, args[1]->type) || !(sameType(args[0]->type, args[2]->type) || isScalar(args[2]->type)))
                    D.error(ln, "mix(): bad argument types");
                break;
            case B_SMOOTHSTEP:
                need(3); gen(0); gen(1); gen(2); rt = args[2]->type;
                if (!(isScalar(args[0]->type) && isScalar(args[1]->type)) && !(sameType(args[0]->type, args[2]->type) && sameType(args[1]->type, args[2]->type)))
                    D.error(ln, "smoothstep(): bad argument types");
                break;
            case B_LENGTH: need(1); gen(0); rt = mkType(BT_FLOAT); break;
            case B_DISTANCE: case B_DOT:
                need(2); gen(0); gen(1);
                if (!sameType(args[0]->type, args[1]->type)) D.error(ln, "%s(): argument types differ", name);
                rt = mkType(BT_FLOAT);
                break;
            case B_CROSS:
                need(2);
                if (!sameType(args[0]->type, mkType(BT_FLOAT, 3)) || !sameType(args[1]->type, mkType(BT_FLOAT, 3))) D.error(ln, "cross() takes two vec3");
                break;
            case B_FACEFORWARD: case B_REFLECT:
                need(id == B_FACEFORWARD ? 3 : 2);
                for (int i = 0; i < n; i++) { gen(i); if (!sameType(args[i]->type, args[0]->type)) D.error(ln, "%s(): argument types differ", name); }
                break;
            case B_REFRACT:
                need(3); gen(0); gen(1);
                if (!sameType(args[0]->type, args[1]->type) || !isScalar(args[2]->type) || args[2]->type.base != BT_FLOAT) D.error(ln, "refract(): bad argument types");
                break;
            case B_MATRIXCOMPMULT:
                need(2);
                if (!isMatrix(args[0]->type) || !sameType(args[0]->type, args[1]->type)) D.error(ln, "matrixCompMult() takes two matrices of one type");
                break;
            case B_TRANSPOSE:
                need(1);
                if (!isMatrix(args[0]->type)) D.error(ln, "transpose() takes a matrix");
                rt = mkType(BT_FLOAT, args[0]->type.cols, args[0]->type.rows);
                break;
            case B_LESSTHAN: case B_LESSTHANEQUAL: case B_GREATERTHAN: case B_GREATERTHANEQUAL: case B_EQUAL: case B_NOTEQUAL:
                need(2);
                if (!isVector(args[0]->type) || !sameType(args[0]->type, args[1]->type) ||
                    (args[0]->type.base == BT_BOOL && id != B_EQUAL && id != B_NOTEQUAL))
                    D.error(ln, "%s(): bad argument types", name);
                rt = mkType(BT_BOOL, args[0]->type.rows);
                break;
            case B_ANY: case B_ALL: case B_NOT:
                need(1);
                if (!isVector(args[0]->type) || args[0]->type.base != BT_BOOL) D.error(ln, "%s() takes a bvec", name);
                rt = id == B_NOT ? args[0]->type : mkType(BT_BOOL);
                break;
            case B_TEXTURE2D: case B_TEXTURE2DPROJ: case B_TEXTURECUBE: case B_SHADOW2D: case B_SHADOW2DPROJ: {
                if (stage == STAGE_VERTEX) D.error(ln, "texture lookups in a vertex shader are not available on the PICA200");
                if (n < 2 || n > 3) D.error(ln, "%s() takes 2 or 3 arguments", name);
                const Type& st = args[0]->type;
                if (!isSampler(st)) D.error(ln, "%s(): first argument must be a sampler", name);
                // texture() / textureProj() (GLSL ES 3.00) pick the variant from the sampler
                if (st.base == BT_SAMPLERCUBE && id == B_TEXTURE2D) id = B_TEXTURECUBE;
                if (st.base == BT_SAMPLER2DSHADOW && id == B_TEXTURE2D) id = B_SHADOW2D;
                if (st.base == BT_SAMPLER2DSHADOW && id == B_TEXTURE2DPROJ) id = B_SHADOW2DPROJ;
                int want = 2;
                uint8_t sb = BT_SAMPLER2D;
                switch (id) {
                    case B_TEXTURE2D: want = 2; break;
                    case B_TEXTURE2DPROJ: want = args[1]->type.rows == 4 ? 4 : 3; break;
                    case B_TEXTURECUBE: want = 3; sb = BT_SAMPLERCUBE; break;
                    case B_SHADOW2D: want = 3; sb = BT_SAMPLER2DSHADOW; break;
                    case B_SHADOW2DPROJ: want = 4; sb = BT_SAMPLER2DSHADOW; break;
                }
                if (st.base != sb) D.error(ln, "%s(): wrong sampler type", name);
                if (!isGen(args[1]->type) || args[1]->type.rows != want) D.error(ln, "%s(): coordinate must be vec%d", name, want);
                if (n == 3 && !(isScalar(args[2]->type))) D.error(ln, "%s(): bias must be a float", name);
                rt = (id == B_SHADOW2D || id == B_SHADOW2DPROJ) && sh->es3 ? mkType(BT_FLOAT) : mkType(BT_FLOAT, 4);
                if (id == B_SHADOW2D || id == B_SHADOW2DPROJ) rt = mkType(BT_FLOAT, 4);
                break;
            }
            default: D.error(ln, "internal: builtin %s", name);
        }
        Expr* e = mk(E_BUILTIN, rt, ln);
        e->builtin = id;
        e->args = args.data;
        e->nargs = n;
        return foldIfConst(e);
    }

    // ======================================================================== statements
    Stmt* mkS(uint8_t k, int ln) {
        Stmt* s = A.make<Stmt>();
        s->kind = k;
        s->line = ln;
        return s;
    }
    Expr* boolCond(Expr* e, const char* what) {
        if (!isScalar(e->type) || e->type.base != BT_BOOL) D.error(e->line, "%s must be a bool", what);
        return e;
    }

    Stmt* parseStatement() {
        int ln = line();
        if (isP('{')) {
            pos++;
            pushScope();
            Stmt* s = parseBlockBody(ln);
            popScope();
            return s;
        }
        if (acceptP(';')) return mkS(S_EMPTY, ln);
        if (acceptK(kw_if)) {
            Stmt* s = mkS(S_IF, ln);
            expectP('(', "'('");
            s->e = boolCond(parseExpr(), "if condition");
            expectP(')', "')'");
            pushScope(); s->body = parseStatement(); popScope();
            if (acceptK(kw_else)) { pushScope(); s->els = parseStatement(); popScope(); }
            return s;
        }
        if (acceptK(kw_for)) {
            Stmt* s = mkS(S_FOR, ln);
            expectP('(', "'('");
            pushScope();
            if (isTypeStart() || isK(kw_const) || isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) s->init = parseDecl(Q_LOCAL);
            else if (!acceptP(';')) { s->init = mkS(S_EXPR, ln); s->init->e = parseExpr(); expectP(';', "';'"); }
            if (!isP(';')) s->e = boolCond(parseCondition(), "for condition");
            expectP(';', "';'");
            if (!isP(')')) s->step = parseExpr();
            expectP(')', "')'");
            loopDepth++;
            pushScope(); s->body = parseStatement(); popScope();
            loopDepth--;
            popScope();
            return s;
        }
        if (acceptK(kw_while)) {
            Stmt* s = mkS(S_WHILE, ln);
            expectP('(', "'('");
            pushScope();
            s->e = boolCond(parseCondition(), "while condition");
            expectP(')', "')'");
            loopDepth++;
            s->body = parseStatement();
            loopDepth--;
            popScope();
            return s;
        }
        if (acceptK(kw_do)) {
            Stmt* s = mkS(S_DO, ln);
            loopDepth++;
            pushScope(); s->body = parseStatement(); popScope();
            loopDepth--;
            if (!acceptK(kw_while)) D.error(line(), "expected 'while' after do body");
            expectP('(', "'('");
            s->e = boolCond(parseExpr(), "do-while condition");
            expectP(')', "')'");
            expectP(';', "';'");
            return s;
        }
        if (acceptK(kw_return)) {
            Stmt* s = mkS(S_RETURN, ln);
            if (!isP(';')) {
                Expr* e = parseExpr();
                if (curFn->ret.base == BT_VOID) D.error(ln, "void function returns a value");
                s->e = coerce(e, curFn->ret, ln, "return");
            } else if (curFn->ret.base != BT_VOID) D.error(ln, "missing return value");
            expectP(';', "';'");
            return s;
        }
        if (acceptK(kw_break)) { if (!loopDepth) D.error(ln, "break outside a loop"); expectP(';', "';'"); return mkS(S_BREAK, ln); }
        if (acceptK(kw_continue)) { if (!loopDepth) D.error(ln, "continue outside a loop"); expectP(';', "';'"); return mkS(S_CONTINUE, ln); }
        if (acceptK(kw_discard)) {
            if (stage != STAGE_FRAGMENT) D.error(ln, "discard in a vertex shader");
            expectP(';', "';'");
            return mkS(S_DISCARD, ln);
        }
        if (isK(kw_precision)) { parsePrecisionStmt(); return mkS(S_EMPTY, ln); }
        if (isDeclStart()) return parseDecl(Q_LOCAL);
        Stmt* s = mkS(S_EXPR, ln);
        s->e = parseExpr();
        expectP(';', "';'");
        return s;
    }
    // condition of for / while: an expression or `type name = init`
    Expr* parseCondition() {
        if (isTypeStart()) {
            int ln = line();
            Type t = parseTypeSpec();
            const char* name = expectIdent("a name");
            expectP('=', "'='");
            Expr* init = coerce(parseAssign(), t, ln, "initializer");
            Symbol* s = newSymbol(name, t, Q_LOCAL, ln);
            addSymbol(s);
            Expr* v = mk(E_VAR, t, ln);
            v->sym = s;
            v->lvalue = true;
            Expr* as = mk(E_ASSIGN, t, ln);
            as->a = v;
            as->b = init;
            return as;
        }
        return parseExpr();
    }
    bool isDeclStart() {
        if (isK(kw_const) || isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) return true;
        if (!isTypeStart()) return false;
        // `vec3(1.0)` at statement start is an expression (constructor)
        Token& n = peek(1);
        if (n.kind == T_PUNCT && (n.p == '(' || n.p == '.' || n.p == '[')) {
            if (n.p == '[') return true;  // `float a[3];`
            return false;
        }
        return true;
    }
    Stmt* parseBlockBody(int ln) {
        Vec<Stmt*> list;
        while (!acceptP('}')) {
            if (cur().kind == T_EOF) D.error(line(), "missing '}'");
            list.push(A, parseStatement());
        }
        Stmt* s = mkS(S_BLOCK, ln);
        s->list = list.data;
        s->n = list.n;
        return s;
    }
    void parsePrecisionStmt() {
        pos++;
        if (!(isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp))) D.error(line(), "expected a precision qualifier");
        pos++;
        Type t = parseTypeSpec();
        (void)t;
        expectP(';', "';'");
    }

    // Declaration (local or global) after the qualifiers.
    Stmt* parseDecl(uint8_t qual) {
        int ln = line();
        bool isConst = false;
        while (isK(kw_const) || isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) { if (isK(kw_const)) isConst = true; pos++; }
        Type t = parseTypeSpec();
        if (isP(';') && t.base == BT_STRUCT) { pos++; return mkS(S_EMPTY, ln); }
        Vec<Symbol*> syms;
        Vec<Expr*> inits;
        do {
            int dl = line();
            const char* name = expectIdent("a variable name");
            Type vt = t;
            if (acceptP('[')) {
                vt.array = (int16_t)constInt(parseExpr(), "array size");
                expectP(']', "']'");
            }
            if (vt.base == BT_VOID) D.error(dl, "variable of type void");
            if (isSampler(vt) && qual != Q_UNIFORM) D.error(dl, "samplers must be uniforms");
            Expr* init = nullptr;
            if (acceptP('=')) init = coerce(parseAssign(), vt, dl, "initializer");
            Symbol* s = newSymbol(name, vt, isConst ? (uint8_t)Q_CONST : qual, dl);
            if (isConst) {
                if (!init) D.error(dl, "const '%s' needs an initializer", name);
                float* v = foldConst(init);
                if (v) s->constVal = v;
                else s->qual = qual;  // computed once (still read-only by intent)
            }
            addSymbol(s);
            syms.push(A, s);
            inits.push(A, init);
        } while (acceptP(','));
        expectP(';', "';'");
        Stmt* s = mkS(S_DECL, ln);
        s->decls = syms.data;
        s->inits = inits.data;
        s->ndecl = syms.n;
        return s;
    }

    // ======================================================================== globals
    void parseGlobal() {
        int ln = line();
        if (isK(kw_precision)) { parsePrecisionStmt(); return; }
        if (isK(kw_invariant) && peek(1).kind == T_IDENT && peek(2).kind == T_PUNCT && (peek(2).p == ';' || peek(2).p == ',')) {
            // `invariant gl_Position;`
            pos++;
            expectIdent("a name");
            while (acceptP(',')) expectIdent("a name");
            expectP(';', "';'");
            return;
        }
        int location = -1;
        if (acceptK(kw_layout)) {
            expectP('(', "'('");
            while (!acceptP(')')) {
                const char* k = expectIdent("a layout qualifier");
                if (acceptP('=')) {
                    if (cur().kind != T_INT) D.error(line(), "layout value must be an integer");
                    if (k == kw_location) location = (int)cur().num;
                    pos++;
                }
                acceptP(',');
            }
        }
        uint8_t qual = Q_GLOBAL;
        bool isConst = false;
        for (;;) {
            if (acceptK(kw_invariant) || acceptK(kw_centroid) || acceptK(kw_smooth)) continue;
            if (acceptK(kw_flat)) { D.warn(ln, "flat varyings are interpolated (use glShadeModel(GL_FLAT) for the fixed pipeline)"); continue; }
            if (isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) { pos++; continue; }
            if (acceptK(kw_const)) { isConst = true; continue; }
            if (acceptK(kw_attribute)) {
                if (stage != STAGE_VERTEX) D.error(ln, "attribute in a fragment shader");
                qual = Q_ATTRIBUTE;
                continue;
            }
            if (acceptK(kw_uniform)) { qual = Q_UNIFORM; continue; }
            if (acceptK(kw_varying)) { qual = Q_VARYING; continue; }
            if (acceptK(kw_in)) { qual = stage == STAGE_VERTEX ? Q_ATTRIBUTE : Q_VARYING; continue; }
            if (acceptK(kw_out)) { qual = stage == STAGE_VERTEX ? Q_VARYING : Q_FRAG_OUT; continue; }
            break;
        }
        Type t = parseTypeSpec();
        // function?
        if (qual == Q_GLOBAL && !isConst && cur().kind == T_IDENT && peek(1).kind == T_PUNCT && peek(1).p == '(') {
            parseFunction(t, ln);
            return;
        }
        if (isP(';')) { pos++; return; }  // struct definition only
        do {
            int dl = line();
            const char* name = expectIdent("a variable name");
            Type vt = t;
            if (acceptP('[')) {
                vt.array = (int16_t)constInt(parseExpr(), "array size");
                expectP(']', "']'");
            }
            if (vt.base == BT_VOID) D.error(dl, "variable of type void");
            Expr* init = nullptr;
            if (acceptP('=')) {
                if (qual == Q_UNIFORM || qual == Q_ATTRIBUTE || qual == Q_VARYING) D.error(dl, "%s cannot have an initializer", name);
                init = coerce(parseAssign(), vt, dl, "initializer");
            }
            Symbol* s = newSymbol(name, vt, isConst ? (uint8_t)Q_CONST : qual, dl);
            switch (qual) {
                case Q_ATTRIBUTE:
                    if (vt.base != BT_FLOAT || vt.array) D.error(dl, "attributes must be float, vecN or matN");
                    s->index = location;
                    sh->attributes.push(A, s);
                    break;
                case Q_UNIFORM:
                    if (isSampler(vt) && vt.array) D.error(dl, "arrays of samplers are not supported");
                    sh->uniforms.push(A, s);
                    break;
                case Q_VARYING:
                    if (vt.base != BT_FLOAT || isMatrix(vt) || vt.array) D.error(dl, "varyings must be float or vecN on the PICA200");
                    sh->varyings.push(A, s);
                    break;
                case Q_FRAG_OUT:
                    if (!sameType(vt, mkType(BT_FLOAT, 4))) D.error(dl, "fragment outputs must be vec4");
                    if (sh->outputs.n) D.error(dl, "only one fragment output (one color buffer)");
                    sh->outputs.push(A, s);
                    break;
                default:
                    if (isSampler(vt)) D.error(dl, "samplers must be uniforms");
                    if (isConst) {
                        if (!init) D.error(dl, "const '%s' needs an initializer", name);
                        float* v = foldConst(init);
                        if (v) s->constVal = v;
                        else { s->qual = Q_GLOBAL; s->init = init; sh->globals.push(A, s); }
                    } else {
                        s->init = init;
                        sh->globals.push(A, s);
                    }
            }
            addSymbol(s);
        } while (acceptP(','));
        expectP(';', "';'");
    }
    Type dummyT;

    void parseFunction(Type ret, int ln) {
        const char* name = expectIdent("a function name");
        expectP('(', "'('");
        Vec<Symbol*> params;
        if (!(isK(kw_void) && peek(1).kind == T_PUNCT && peek(1).p == ')') && !isP(')')) {
            do {
                uint8_t q = Q_PARAM_IN;
                for (;;) {
                    if (acceptK(kw_const)) continue;
                    if (acceptK(kw_in)) { q = Q_PARAM_IN; continue; }
                    if (acceptK(kw_out)) { q = Q_PARAM_OUT; continue; }
                    if (acceptK(kw_inout)) { q = Q_PARAM_INOUT; continue; }
                    if (isK(kw_highp) || isK(kw_mediump) || isK(kw_lowp)) { pos++; continue; }
                    break;
                }
                int pl = line();
                Type pt = parseTypeSpec();
                const char* pn = nullptr;
                if (cur().kind == T_IDENT) pn = toks[pos++].id;
                if (acceptP('[')) { pt.array = (int16_t)constInt(parseExpr(), "array size"); expectP(']', "']'"); }
                if (isSampler(pt) && q != Q_PARAM_IN) D.error(pl, "sampler parameters must be 'in'");
                Symbol* s = newSymbol(pn ? pn : I("<unnamed>"), pt, q, pl);
                params.push(A, s);
            } while (acceptP(','));
        } else if (isK(kw_void)) pos++;
        expectP(')', "')'");
        // find an existing declaration with the same signature
        FuncDef* head = lookupFunc(name);
        FuncDef* f = nullptr;
        for (FuncDef* g = head; g; g = g->next) {
            if (g->nparams != params.n) continue;
            bool same = true;
            for (int i = 0; i < params.n; i++) if (!sameType(g->params[i]->type, params[i]->type)) same = false;
            if (same) { f = g; break; }
        }
        if (f && !sameType(f->ret, ret)) D.error(ln, "'%s' redeclared with another return type", name);
        if (!f) {
            f = A.make<FuncDef>();
            f->name = name;
            f->ret = ret;
            f->line = ln;
            if (head) { f->next = head->next; head->next = f; }
            else sh->funcs.push(A, f);
            if (lookup(name)) D.error(ln, "'%s' is already a variable", name);
        }
        f->params = params.data;
        f->nparams = params.n;
        if (acceptP(';')) return;
        if (f->body) D.error(ln, "function '%s' redefined", name);
        if (!isP('{')) D.error(line(), "expected '{' or ';' after the function header");
        int bl = line();
        pos++;
        curFn = f;
        pushScope();
        for (int i = 0; i < params.n; i++) if (params[i]->name[0] != '<') addSymbol(params[i]);
        f->body = parseBlockBody(bl);
        popScope();
        curFn = nullptr;
        if (name == kw_main) {
            if (params.n || ret.base != BT_VOID) D.error(ln, "main must be 'void main()'");
            sh->main = f;
        }
    }

    Shader* run(const char* src, size_t len) {
        initKeywords();
        sh = A.make<Shader>();
        sh->stage = stage;
        preprocess(src, len);
        sh->version = version;
        sh->es3 = es3;
        pushScope();
        while (cur().kind != T_EOF) parseGlobal();
        if (!sh->main) D.error(line(), "no main() function");
        if (stage == STAGE_VERTEX && !sh->builtins[BV_POSITION]) D.warn(1, "gl_Position is never written");
        return sh;
    }
};

Shader* parseShader(Arena& arena, Strings& strings, Diag& diag, Stage stage, const char* src, size_t len) {
    Front* f = arena.make<Front>();
    new (f) Front(arena, strings, diag, stage);
    return f->run(src, len);
}

}  // namespace glsl
