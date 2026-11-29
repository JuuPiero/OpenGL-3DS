// glsl2pica: offline GLSL -> PICA200 compiler (host tool).
//
//   glsl2pica [options] <shader.vert> [<shader.frag>] -o <out.g3ps>
//   glsl2pica [options] <shader.glsl> -o <out.g3ps>      (one file, stages split by #ifdef VERTEX / FRAGMENT)
//
// Writes a program container (vertex shader .shbin + texture combiner plan + name tables) that
// the library loads with glShaderBinary(GL_SHADER_BINARY_GLSL_PICA_3DS) or glProgramBinary.
// Options:
//   -o <file>          output container
//   -b <name>=<index>  attribute binding (like glBindAttribLocation), repeatable
//   --dump             print the PICA code, constants, outputs and the combiner stages
//   --shbin <file>     also write the vertex shader alone as a .shbin (picasso-compatible)
//   -D<name>[=<value>] macro definition prepended to both stages
// Errors are reported as "<file>:<line>: error: ..." (make / IDE friendly); exit code 1.
#include "glsl/glsl.h"
#include "glsl/container.h"
#include "glsl/pica_asm.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <string>

using namespace glsl;

static char* readFile(const char* path, size_t* n) {
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* b = (char*)malloc((size_t)sz + 1);
    if (!b) { fclose(f); return nullptr; }
    size_t r = fread(b, 1, (size_t)sz, f);
    fclose(f);
    b[r] = 0;
    *n = r;
    return b;
}

static const char* opName(uint32_t op) {
    switch (op) {
        case OP_ADD: return "add"; case OP_DP3: return "dp3"; case OP_DP4: return "dp4"; case OP_DPH: return "dph";
        case OP_EX2: return "ex2"; case OP_LG2: return "lg2"; case OP_MUL: return "mul"; case OP_SGE: return "sge";
        case OP_SLT: return "slt"; case OP_FLR: return "flr"; case OP_MAX: return "max"; case OP_MIN: return "min";
        case OP_RCP: return "rcp"; case OP_RSQ: return "rsq"; case OP_MOVA: return "mova"; case OP_MOV: return "mov";
        case OP_DPHI: return "dphi"; case OP_SGEI: return "sgei"; case OP_SLTI: return "slti"; case OP_END: return "end";
        case OP_NOP: return "nop";
    }
    return "?";
}
static void reg(char* b, int r, bool dst) {
    if (r < 0x10) sprintf(b, dst ? "o%d" : "v%d", r);
    else if (r < 0x20) sprintf(b, "r%d", r - 0x10);
    else sprintf(b, "c%d", r - 0x20);
}
static void opnd(char* b, int r, uint8_t swz, bool neg, int idx) {
    char rb[16];
    reg(rb, r, false);
    static const char* ix[4] = {"", "[a0.x]", "[a0.y]", "[aL]"};
    const char* c = "xyzw";
    char s[5];
    for (int i = 0; i < 4; i++) s[i] = c[(swz >> (6 - 2 * i)) & 3];
    s[4] = 0;
    sprintf(b, "%s%s%s.%s", neg ? "-" : "", rb, r >= 0x20 ? ix[idx] : "", s);
}
static void mask(char* b, uint32_t m) {
    int n = 0;
    b[n++] = '.';
    for (int i = 0; i < 4; i++) if (m & (8 >> i)) b[n++] = "xyzw"[i];
    b[n] = 0;
}

static void disasm(const uint8_t* shbin) {
    auto u32 = [&](size_t o) { uint32_t x; memcpy(&x, shbin + o, 4); return x; };
    size_t dvlp = 12, dvle = u32(8);
    int ncode = (int)u32(dvlp + 12);
    const uint8_t* code = shbin + dvlp + u32(dvlp + 8);
    size_t opdOff = dvlp + u32(dvlp + 16);
    std::printf("; %d instructions, %u operand descriptors\n", ncode, u32(dvlp + 20));
    for (int i = 0; i < ncode; i++) {
        uint32_t w;
        memcpy(&w, code + 4 * i, 4);
        uint32_t op = w >> 26;
        char d[16], a[32], b[32], c[32], m[8];
        if ((w >> 29) >= 6) {
            bool madi = (w >> 29) == 6;
            uint32_t desc = u32(opdOff + 8 * (w & 0x1F));
            int idx = (w >> 22) & 3;
            reg(d, (w >> 24) & 0x1F, true);
            mask(m, desc);
            opnd(a, (w >> 17) & 0x1F, (uint8_t)(desc >> 5), (desc >> 4) & 1, 0);
            if (madi) { opnd(b, (w >> 12) & 0x1F, (uint8_t)(desc >> 14), (desc >> 13) & 1, 0); opnd(c, (w >> 5) & 0x7F, (uint8_t)(desc >> 23), (desc >> 22) & 1, idx); }
            else { opnd(b, (w >> 10) & 0x7F, (uint8_t)(desc >> 14), (desc >> 13) & 1, idx); opnd(c, (w >> 5) & 0x1F, (uint8_t)(desc >> 23), (desc >> 22) & 1, 0); }
            std::printf("%4d  %-5s %s%s, %s, %s, %s\n", i, madi ? "madi" : "mad", d, m, a, b, c);
            continue;
        }
        if (op == OP_END || op == OP_NOP) { std::printf("%4d  %s\n", i, opName(op)); continue; }
        uint32_t desc = u32(opdOff + 8 * (w & 0x7F));
        int idx = (w >> 19) & 3;
        bool inv = op == OP_DPHI || op == OP_SGEI || op == OP_SLTI;
        reg(d, (w >> 21) & 0x1F, true);
        mask(m, desc);
        if (inv) { opnd(a, (w >> 14) & 0x1F, (uint8_t)(desc >> 5), (desc >> 4) & 1, 0); opnd(b, (w >> 7) & 0x7F, (uint8_t)(desc >> 14), (desc >> 13) & 1, idx); }
        else { opnd(a, (w >> 12) & 0x7F, (uint8_t)(desc >> 5), (desc >> 4) & 1, idx); opnd(b, (w >> 7) & 0x1F, (uint8_t)(desc >> 14), (desc >> 13) & 1, 0); }
        bool one = op == OP_MOV || op == OP_MOVA || op == OP_FLR || op == OP_RCP || op == OP_RSQ || op == OP_EX2 || op == OP_LG2;
        if (op == OP_MOVA) strcpy(d, "a0");
        if (one) std::printf("%4d  %-5s %s%s, %s\n", i, opName(op), d, m, a);
        else std::printf("%4d  %-5s %s%s, %s, %s\n", i, opName(op), d, m, a, b);
    }
    size_t co = dvle + u32(dvle + 0x18);
    for (uint32_t i = 0; i < u32(dvle + 0x1C); i++) {
        size_t e = co + 20 * i;
        uint16_t r;
        memcpy(&r, shbin + e + 2, 2);
        std::printf("  const c%d = (%g, %g, %g, %g)\n", r, fromFloat24(u32(e + 4)), fromFloat24(u32(e + 8)), fromFloat24(u32(e + 12)), fromFloat24(u32(e + 16)));
    }
    size_t oo = dvle + u32(dvle + 0x28);
    static const char* tn[] = {"position", "normalquat", "color", "texcoord0", "texcoord0w", "texcoord1", "texcoord2", "?", "view"};
    for (uint32_t i = 0; i < u32(dvle + 0x2C); i++) {
        uint16_t t, r;
        memcpy(&t, shbin + oo + 8 * i, 2);
        memcpy(&r, shbin + oo + 8 * i + 2, 2);
        std::printf("  out o%d %s (mask 0x%x)\n", r, t < 9 ? tn[t] : "?", shbin[oo + 8 * i + 4]);
    }
}

static void dumpContainer(const uint8_t* c) {
    const CtrHeader* h = (const CtrHeader*)c;
    disasm(c + h->shbinOff);
    const char* str = (const char*)c + h->strOff;
    const CtrUniform* U = (const CtrUniform*)(c + h->unifOff);
    for (uint32_t i = 0; i < h->unifCount; i++)
        std::printf("  uniform %-20s base %d %dx%d count %d vs c%d (stride %d) fs slot %d\n", str + U[i].name, U[i].base, U[i].rows, U[i].cols,
                    U[i].count, U[i].vsReg, U[i].regStride, U[i].fsSlot);
    const CtrAttrib* At = (const CtrAttrib*)(c + h->attrOff);
    for (uint32_t i = 0; i < h->attrCount; i++) std::printf("  attribute %-18s v%d (%d regs)\n", str + At[i].name, At[i].reg, At[i].regs);
    std::printf("  clip fix uniform c%d\n", h->clipFixReg);
    if (!(h->fs.flags & FS_PRESENT)) return;
    static const char* fn[] = {"REPLACE", "MODULATE", "ADD", "ADD_SIGNED", "INTERPOLATE", "SUBTRACT", "DOT3_RGB", "DOT3_RGBA", "MULT_ADD", "ADD_MULT"};
    for (uint32_t s = 0; s < h->fs.nstages; s++) {
        const CtrStage& st = h->fs.st[s];
        std::printf("  stage %u: rgb %s(src %03x op %03x)x%d  alpha %s(src %03x op %03x)x%d  const %08x nodes %d %d %d %d%s%s\n", s,
                    fn[st.funcRgb % 10], st.srcRgb, st.opRgb, 1 << st.scaleRgb, fn[st.funcAlpha % 10], st.srcAlpha, st.opAlpha, 1 << st.scaleAlpha,
                    st.color, st.constNode[0], st.constNode[1], st.constNode[2], st.constNode[3], (h->fs.bufRgb >> s) & 1 ? " buf-rgb" : "",
                    (h->fs.bufAlpha >> s) & 1 ? " buf-a" : "");
    }
    for (int u = 0; u < 4; u++)
        if (h->fs.units[u].kind) std::printf("  unit %d: %s kind %d coords %d\n", u, str + U[h->fs.units[u].uniform].name, h->fs.units[u].kind, h->fs.units[u].coord);
    std::printf("  buffer color %08x nodes %d %d %d %d\n", (unsigned)h->fs.bufColor, h->fs.bufNode[0], h->fs.bufNode[1], h->fs.bufNode[2], h->fs.bufNode[3]);
    if (h->fs.alphaTest) std::printf("  alpha test func %d ref %g node %d\n", h->fs.alphaFunc, h->fs.alphaRef, h->fs.alphaRefNode);
    if (h->fs.flags & FS_LIGHTING) std::printf("  uses fragment lighting\n");
}

static void usage() {
    std::fprintf(stderr, "usage: glsl2pica [-o out.g3ps] [-b name=index] [-Dname[=value]] [--dump] [--shbin out.shbin] <vs> [<fs>]\n"
                         "       a single .glsl file is compiled twice with VERTEX / FRAGMENT defined\n");
}

// --bake out.c a.vert a.frag [b.vert b.frag ...]: a C file registering the compiled programs
// (gl3dsRegisterBakedPrograms, from a constructor) keyed by the FNV-1a hashes of the exact source
// texts, plus `const char <name>_vert[]` / `<name>_frag[]` holding those texts (and out.h).
static uint32_t fnv(const char* s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h;
}
static void cString(FILE* f, const char* s, size_t n) {
    std::fputc('"', f);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n') std::fputs("\\n\"\n    \"", f);
        else if (c == '"' || c == '\\') std::fprintf(f, "\\%c", c);
        else if (c < 32 || c > 126) std::fprintf(f, "\\%03o", c);
        else std::fputc(c, f);
    }
    std::fputc('"', f);
}
static int bake(const char* out, int n, char** files) {
    if (n < 2 || (n & 1)) { std::fprintf(stderr, "glsl2pica --bake: give vertex / fragment file pairs\n"); return 2; }
    FILE* f = fopen(out, "wb");
    if (!f) { std::fprintf(stderr, "%s: cannot write\n", out); return 1; }
    std::string hdr;
    std::fprintf(f, "/* generated by glsl2pica --bake: GLSL programs compiled at build time */\n#include <gl3ds.h>\n\n");
    int count = n / 2, failed = 0;
    for (int i = 0; i < count; i++) {
        size_t vn = 0, fn = 0;
        char* vs = readFile(files[2 * i], &vn);
        char* fs = readFile(files[2 * i + 1], &fn);
        if (!vs || !fs) { std::fprintf(stderr, "%s: cannot read\n", vs ? files[2 * i + 1] : files[2 * i]); fclose(f); return 1; }
        size_t size = 0;
        char* log = nullptr;
        uint8_t* ctr = buildProgram(vs, vn, fs, fn, nullptr, 0, &size, &log, files[2 * i], files[2 * i + 1]);
        if (log && log[0]) std::fprintf(stderr, "%s", log);
        free(log);
        if (!ctr) { failed = 1; free(vs); free(fs); continue; }
        // symbol name from the vertex file name
        const char* b = strrchr(files[2 * i], '/');
        const char* b2 = strrchr(files[2 * i], '\\');
        if (b2 && (!b || b2 > b)) b = b2;
        b = b ? b + 1 : files[2 * i];
        std::string name;
        for (const char* p = b; *p && *p != '.'; p++) name += (char)((isalnum((unsigned char)*p)) ? *p : '_');
        std::fprintf(f, "const char %s_vert[] = ", name.c_str());
        cString(f, vs, vn);
        std::fprintf(f, ";\nconst char %s_frag[] = ", name.c_str());
        cString(f, fs, fn);
        std::fprintf(f, ";\nstatic const unsigned char %s_g3ps[%u] __attribute__((aligned(8))) = {", name.c_str(), (unsigned)size);
        for (size_t k = 0; k < size; k++) std::fprintf(f, "%s%u,", k % 24 ? "" : "\n    ", ctr[k]);
        std::fprintf(f, "\n};\n\n");
        hdr += "extern const char " + name + "_vert[];\nextern const char " + name + "_frag[];\n";
        char line[256];
        snprintf(line, sizeof(line), "    {0x%08xu, 0x%08xu, %s_g3ps, %uu},\n", fnv(vs, vn), fnv(fs, fn), name.c_str(), (unsigned)size);
        hdr += std::string("/* ") + line + " */\n";
        free(ctr);
        free(vs);
        free(fs);
    }
    if (failed) { fclose(f); remove(out); return 1; }
    std::fprintf(f, "static const gl3dsBakedProgram s_baked[] = {\n");
    // table lines were kept in the header comments; write them again from there
    size_t pos = 0;
    while ((pos = hdr.find("/*     {", pos)) != std::string::npos) {
        size_t e = hdr.find("\n */", pos);
        std::fprintf(f, "%s\n", hdr.substr(pos + 3, e - pos - 3).c_str());
        pos = e;
    }
    std::fprintf(f, "};\n\n__attribute__((constructor)) static void gl3ds_register_baked(void) {\n"
                    "    gl3dsRegisterBakedPrograms(s_baked, (int)(sizeof(s_baked) / sizeof(s_baked[0])));\n}\n");
    fclose(f);
    // header: the source texts
    std::string h = out;
    size_t dot = h.rfind('.');
    if (dot != std::string::npos) h = h.substr(0, dot);
    h += ".h";
    FILE* fh = fopen(h.c_str(), "wb");
    if (fh) {
        std::fprintf(fh, "/* generated by glsl2pica --bake */\n#pragma once\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n");
        size_t p2 = 0;
        while (p2 < hdr.size()) {
            size_t e = hdr.find('\n', p2);
            std::string l = hdr.substr(p2, e - p2);
            if (l.rfind("extern", 0) == 0) std::fprintf(fh, "%s\n", l.c_str());
            p2 = e + 1;
        }
        std::fprintf(fh, "#ifdef __cplusplus\n}\n#endif\n");
        fclose(fh);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 3 && !strcmp(argv[1], "--bake")) return bake(argv[2], argc - 3, argv + 3);
    const char* out = nullptr;
    const char* shbinOut = nullptr;
    const char* files[2] = {nullptr, nullptr};
    int nfiles = 0;
    bool dump = false;
    AttribBinding binds[16];
    int nb = 0;
    char defines[4096] = "";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--shbin") && i + 1 < argc) shbinOut = argv[++i];
        else if (!strcmp(argv[i], "--dump")) dump = true;
        else if (!strcmp(argv[i], "-b") && i + 1 < argc && nb < 16) {
            char* s = argv[++i];
            char* eq = strchr(s, '=');
            if (!eq) { usage(); return 2; }
            *eq = 0;
            binds[nb].name = s;
            binds[nb].index = atoi(eq + 1);
            nb++;
        } else if (!strncmp(argv[i], "-D", 2)) {
            char* s = argv[i] + 2;
            char* eq = strchr(s, '=');
            char line[256];
            if (eq) snprintf(line, sizeof(line), "#define %.*s %s\n", (int)(eq - s), s, eq + 1);
            else snprintf(line, sizeof(line), "#define %s 1\n", s);
            strncat(defines, line, sizeof(defines) - strlen(defines) - 1);
        } else if (argv[i][0] == '-') { usage(); return 2; }
        else if (nfiles < 2) files[nfiles++] = argv[i];
        else { usage(); return 2; }
    }
    if (!nfiles) { usage(); return 2; }
    size_t n0 = 0, n1 = 0;
    char* src0 = readFile(files[0], &n0);
    if (!src0) { std::fprintf(stderr, "%s: cannot read\n", files[0]); return 1; }
    char* src1 = nullptr;
    if (nfiles == 2) {
        src1 = readFile(files[1], &n1);
        if (!src1) { std::fprintf(stderr, "%s: cannot read\n", files[1]); return 1; }
    }
    // assemble sources: [#version line] + defines (+ stage define) + body; #line keeps numbers
    auto build = [&](const char* body, const char* stage) {
        size_t dl = strlen(defines), bl = strlen(body);
        char* s = (char*)malloc(dl + bl + 128);
        // keep a leading #version first
        const char* p = body;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        size_t vlen = 0;
        if (!strncmp(p, "#version", 8)) { const char* e = strchr(p, '\n'); vlen = e ? (size_t)(e - body + 1) : bl; }
        memcpy(s, body, vlen);
        size_t o = vlen;
        // defines go on the version line's neighbour lines: shift line numbers back with #line
        int extra = 0;
        for (const char* q = defines; *q; q++) extra += *q == '\n';
        o += (size_t)sprintf(s + o, "%s", defines);
        if (stage) { o += (size_t)sprintf(s + o, "#define %s 1\n", stage); extra++; }
        int vl = 1;
        for (size_t q = 0; q < vlen; q++) vl += body[q] == '\n';
        o += (size_t)sprintf(s + o, "#line %d\n", vl);
        memcpy(s + o, body + vlen, bl - vlen);
        o += bl - vlen;
        s[o] = 0;
        (void)extra;
        return s;
    };
    char *vs, *fs = nullptr;
    const char *vsName = files[0], *fsName = nfiles == 2 ? files[1] : files[0];
    if (nfiles == 2) {
        vs = build(src0, nullptr);
        fs = build(src1, nullptr);
    } else {
        vs = build(src0, "VERTEX");
        fs = strstr(src0, "FRAGMENT") ? build(src0, "FRAGMENT") : nullptr;
    }
    size_t size = 0;
    char* log = nullptr;
    uint8_t* ctr = buildProgram(vs, strlen(vs), fs, fs ? strlen(fs) : 0, binds, nb, &size, &log, vsName, fsName);
    if (log && log[0]) std::fprintf(stderr, "%s", log);
    free(log);
    if (!ctr) return 1;
    if (dump) dumpContainer(ctr);
    if (out) {
        FILE* f = fopen(out, "wb");
        if (!f || fwrite(ctr, 1, size, f) != size) { std::fprintf(stderr, "%s: cannot write\n", out); return 1; }
        fclose(f);
    }
    if (shbinOut) {
        const CtrHeader* h = (const CtrHeader*)ctr;
        FILE* f = fopen(shbinOut, "wb");
        if (!f || fwrite(ctr + h->shbinOff, 1, h->shbinSize, f) != h->shbinSize) { std::fprintf(stderr, "%s: cannot write\n", shbinOut); return 1; }
        fclose(f);
    }
    free(ctr);
    free(vs);
    free(fs);
    free(src0);
    free(src1);
    return 0;
}
