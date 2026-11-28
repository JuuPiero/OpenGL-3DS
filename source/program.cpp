// Programmable path: PICA shader binaries (picasso .shbin) through GL ES 2.0-shaped calls, and
// the built-in fixed-function vertex shaders.
//
// Uniform locations are PICA registers: 0..95 float vectors, 96..99 integer vectors (0x60 +
// i), 104..119 booleans (0x68 + b), with 0x1000 added for the geometry shader. Values live in
// a per-program shadow and are uploaded when the program is current (citro3d's uniform storage
// is shared by every program).
#include "gl_internal.h"
#include "ff_shbin.h"
#include <cstdlib>
#include <cstdio>

namespace gl3ds {

static const int kGeomFlag = 0x1000;

void initFFPrograms() {
    G.ffDvlb = DVLB_ParseFile((u32*)ff_shbin, ff_shbin_size);
    for (int v = 0; v < FF_COUNT; v++) {
        FFProgram& p = G.ff[v];
        shaderProgramInit(&p.prog);
        shaderProgramSetVsh(&p.prog, &G.ffDvlb->DVLE[v]);
        shaderInstance_s* si = p.prog.vertexShader;
        p.uMvp = shaderInstanceGetUniformLocation(si, "mvp");
        p.uProj = shaderInstanceGetUniformLocation(si, "proj");
        p.uMv = shaderInstanceGetUniformLocation(si, "mv");
        p.uNrm = shaderInstanceGetUniformLocation(si, "nrm");
        p.uTex[0] = shaderInstanceGetUniformLocation(si, "texmtx0");
        p.uTex[1] = shaderInstanceGetUniformLocation(si, "texmtx1");
        p.uTex[2] = shaderInstanceGetUniformLocation(si, "texmtx2");
        p.uScale = shaderInstanceGetUniformLocation(si, "attrscale");
    }
}

static GLuint allocProgramName() {
    GLuint n = 1;
    for (;;) {
        n = G.shaders.freeName(n);
        if (!G.programs.get(n)) return n;
        n++;
    }
}

static void freeShader(ShaderObj* s) {
    if (s->dvlb) DVLB_Free(s->dvlb);
    free(s->code);
    G.shaders.set(s->name, nullptr);
    freeObj(s);
}

static void releaseShaderRef(ShaderObj* s) {
    if (!s) return;
    s->refs--;
    if (s->refs <= 0 && s->deletePending) freeShader(s);
}

// Input registers named in the DVLE symbol table (picasso's .in), or 0 if none.
static uint16_t inputMaskOf(DVLE_s* dvle) {
    uint16_t m = 0;
    for (u32 i = 0; i < dvle->uniformTableSize; i++) {
        const DVLE_uniformEntry_s& u = dvle->uniformTableData[i];
        if (u.startReg < 0x10)
            for (int r = u.startReg; r <= u.endReg && r < 0x10; r++) m |= 1u << r;
    }
    return m;
}

static ProgramObj* programOf(GLuint name) { return G.programs.get(name); }

static void destroyProgram(ProgramObj* p) {
    if (p->progInit) shaderProgramFree(&p->prog);
    releaseShaderRef(p->vs);
    releaseShaderRef(p->gs);
    G.programs.set(p->name, nullptr);
    freeObj(p);
}

// Uniform lookup by name, with "name[i]" for array elements. Returns -1 if unknown.
static int findUniform(DVLE_s* dvle, const char* name) {
    char base[64];
    int index = 0;
    const char* br = strchr(name, '[');
    size_t len = br ? (size_t)(br - name) : strlen(name);
    if (len >= sizeof(base)) return -1;
    memcpy(base, name, len);
    base[len] = 0;
    if (br) index = atoi(br + 1);
    for (u32 i = 0; i < dvle->uniformTableSize; i++) {
        const DVLE_uniformEntry_s& u = dvle->uniformTableData[i];
        if (u.startReg < 0x10) continue;  // inputs
        if (strcmp(&dvle->symbolTableData[u.symbolOffset], base) != 0) continue;
        int reg = (int)u.startReg + index;
        if (reg > (int)u.endReg) return -1;
        return reg - 0x10;
    }
    return -1;
}

static int findInput(DVLE_s* dvle, const char* name) {
    for (u32 i = 0; i < dvle->uniformTableSize; i++) {
        const DVLE_uniformEntry_s& u = dvle->uniformTableData[i];
        if (u.startReg >= 0x10) continue;
        if (strcmp(&dvle->symbolTableData[u.symbolOffset], name) == 0) return u.startReg;
    }
    return -1;
}

void uploadUserUniforms() {
    ProgramObj* p = G.program;
    if (!p) return;
    for (int s = 0; s < 2; s++) {
        if (s == 1 && !p->gs) break;
        GPU_SHADER_TYPE type = s ? GPU_GEOMETRY_SHADER : GPU_VERTEX_SHADER;
        DVLE_s* dvle = s ? p->gs->dvlb->DVLE + p->gs->entry : p->vs->dvlb->DVLE + p->vs->entry;
        for (u32 i = 0; i < dvle->uniformTableSize; i++) {
            const DVLE_uniformEntry_s& u = dvle->uniformTableData[i];
            if (u.startReg >= 0x10 && u.startReg < 0x70) {
                for (int r = u.startReg - 0x10; r <= u.endReg - 0x10 && r < 96; r++) {
                    if (!(p->fvDirty[s][r >> 5] & (1u << (r & 31)))) continue;
                    *C3D_FVUnifWritePtr(type, r, 1) = p->fv[s][r];
                }
            } else if (u.startReg >= 0x70 && u.startReg < 0x74) {
                for (int r = u.startReg - 0x70; r <= u.endReg - 0x70 && r < 4; r++) {
                    if (!(p->ivDirty[s] & (1u << r))) continue;
                    *C3D_IVUnifWritePtr(type, 0x60 + r) = p->iv[s][r];
                }
            } else if (u.startReg >= 0x78 && u.startReg < 0x88 && p->boolDirty[s]) {
                for (int r = u.startReg - 0x78; r <= u.endReg - 0x78 && r < 16; r++)
                    C3D_BoolUnifSet(type, 0x68 + r, (p->bools[s] >> r) & 1);
            }
        }
        memset(p->fvDirty[s], 0, sizeof(p->fvDirty[s]));
        p->ivDirty[s] = 0;
        p->boolDirty[s] = false;
    }
}

static void markUniform(ProgramObj* p, int s, int reg, int count) {
    for (int r = reg; r < reg + count && r < 96; r++) p->fvDirty[s][r >> 5] |= 1u << (r & 31);
    if (p == G.program) G.dirty |= D_UNIFORMS;
}

// Writes `count` vectors of `comps` floats at location `loc` (float registers only).
static void setFloats(GLint loc, int count, int comps, const float* v) {
    ProgramObj* p = G.program;
    if (loc == -1) return;
    if (!p || !p->linked) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    int s = (loc & kGeomFlag) ? 1 : 0;
    int reg = loc & 0xFFF;
    flushImmediate();
    if (reg < 96) {
        if (reg + count > 96) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
        for (int i = 0; i < count; i++) {
            C3D_FVec& d = p->fv[s][reg + i];
            if (comps > 0) d.x = v[i * comps + 0];
            if (comps > 1) d.y = v[i * comps + 1];
            if (comps > 2) d.z = v[i * comps + 2];
            if (comps > 3) d.w = v[i * comps + 3];
        }
        markUniform(p, s, reg, count);
    } else if (reg >= 0x60 && reg < 0x64) {
        int x = comps > 0 ? (int)v[0] : 0, y = comps > 1 ? (int)v[1] : 0, z = comps > 2 ? (int)v[2] : 0, w = comps > 3 ? (int)v[3] : 0;
        p->iv[s][reg - 0x60] = IVec_Pack(x, y, z, w);
        p->ivDirty[s] |= 1u << (reg - 0x60);
        if (p == G.program) G.dirty |= D_UNIFORMS;
    } else if (reg >= 0x68 && reg < 0x78) {
        for (int i = 0; i < count && reg + i < 0x78; i++) {
            bool b = v[i * comps] != 0.0f;
            uint16_t bit = (uint16_t)(1u << (reg + i - 0x68));
            p->bools[s] = b ? (p->bools[s] | bit) : (p->bools[s] & ~bit);
        }
        p->boolDirty[s] = true;
        if (p == G.program) G.dirty |= D_UNIFORMS;
    } else {
        GL3DS_ERR(GL_INVALID_OPERATION);
    }
}

static void setInts(GLint loc, int count, int comps, const GLint* v) {
    float f[64];
    int n = count * comps;
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) f[i] = (float)v[i];
    // integer registers take the values as integers
    ProgramObj* p = G.program;
    int reg = loc & 0xFFF;
    if (p && p->linked && loc != -1 && reg >= 0x60 && reg < 0x64) {
        int s = (loc & kGeomFlag) ? 1 : 0;
        p->iv[s][reg - 0x60] = IVec_Pack(comps > 0 ? v[0] : 0, comps > 1 ? v[1] : 0, comps > 2 ? v[2] : 0, comps > 3 ? v[3] : 0);
        p->ivDirty[s] |= 1u << (reg - 0x60);
        if (p == G.program) markDirty(D_UNIFORMS);
        return;
    }
    setFloats(loc, n / comps, comps, f);
}

static void setMatrix(GLint loc, int count, int n, GLboolean transpose, const float* v) {
    float rows[16 * 4];
    if (count > 4) count = 4;
    // a PICA register per matrix row; GL data is column-major unless transposed
    float tmp[64];
    for (int m = 0; m < count; m++) {
        const float* src = v + m * n * n;
        for (int r = 0; r < n; r++)
            for (int c = 0; c < 4; c++) {
                float val = 0.0f;
                if (c < n) val = transpose ? src[r * n + c] : src[c * n + r];
                tmp[(m * n + r) * 4 + c] = val;
            }
    }
    memcpy(rows, tmp, sizeof(float) * count * n * 4);
    setFloats(loc, count * n, 4, rows);
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

GLuint glCreateShader(GLenum type) {
    if (type != GL_VERTEX_SHADER && type != GL_GEOMETRY_SHADER && type != GL_FRAGMENT_SHADER) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return 0;
    }
    GLuint name = allocProgramName();
    ShaderObj* s = allocObj<ShaderObj>();
    s->name = name;
    s->type = type;
    if (!G.shaders.set(name, s)) { freeObj(s); GL3DS_ERR(GL_OUT_OF_MEMORY); return 0; }
    return name;
}

void glDeleteShader(GLuint name) {
    if (!name) return;
    ShaderObj* s = G.shaders.get(name);
    if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    s->deletePending = true;
    if (s->refs <= 0) freeShader(s);
}

GLboolean glIsShader(GLuint name) { return G.shaders.get(name) != nullptr; }

void glShaderBinary(GLsizei count, const GLuint* shaders, GLenum binaryformat, const void* binary, GLsizei length) {
    if (binaryformat != GL_SHADER_BINARY_PICA_3DS) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (count < 1 || length <= 0 || !binary) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    for (GLsizei i = 0; i < count; i++) {
        ShaderObj* s = G.shaders.get(shaders[i]);
        if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
        if (s->type == GL_FRAGMENT_SHADER) {
            s->compiled = false;
            s->log = "the PICA200 has no fragment shaders: use the GL_3DS_texture_combiners stages";
            GL3DS_ERR(GL_INVALID_OPERATION);
            return;
        }
        // DVLB_ParseFile keeps pointers into the data: keep a private, aligned copy
        uint32_t* code = (uint32_t*)malloc(((size_t)length + 3) & ~3u);
        if (!code) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        memcpy(code, binary, (size_t)length);
        DVLB_s* dvlb = DVLB_ParseFile(code, (u32)length);
        if (!dvlb || dvlb->numDVLE == 0) {
            if (dvlb) DVLB_Free(dvlb);
            free(code);
            s->compiled = false;
            s->log = "not a valid PICA shader binary";
            continue;
        }
        if (s->dvlb) DVLB_Free(s->dvlb);
        free(s->code);
        s->code = code;
        s->dvlb = dvlb;
        s->entry = 0;
        s->compiled = true;
        s->log = "";
    }
}

void gl3dsShaderEntry(GLuint shader, GLint index) {
    ShaderObj* s = G.shaders.get(shader);
    if (!s || !s->dvlb || index < 0 || (u32)index >= s->dvlb->numDVLE) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    s->entry = index;
}

void glShaderSource(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) {
    (void)count; (void)string; (void)length;
    ShaderObj* s = G.shaders.get(shader);
    if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    s->log = "GLSL is not supported: give a picasso shader binary to glShaderBinary (GL_SHADER_BINARY_PICA_3DS)";
}

void glCompileShader(GLuint shader) {
    ShaderObj* s = G.shaders.get(shader);
    if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    // GLSL compilation is not available; a binary shader is already "compiled"
}

void glReleaseShaderCompiler(void) {}

void glGetShaderiv(GLuint shader, GLenum pname, GLint* params) {
    ShaderObj* s = G.shaders.get(shader);
    if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    switch (pname) {
        case GL_SHADER_TYPE: *params = (GLint)s->type; break;
        case GL_DELETE_STATUS: *params = s->deletePending; break;
        case GL_COMPILE_STATUS: *params = s->compiled; break;
        case GL_INFO_LOG_LENGTH: *params = s->log[0] ? (GLint)strlen(s->log) + 1 : 0; break;
        case GL_SHADER_SOURCE_LENGTH: *params = 0; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    ShaderObj* s = G.shaders.get(shader);
    if (!s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLsizei n = (GLsizei)strlen(s->log);
    if (bufSize <= 0) { if (length) *length = 0; return; }
    if (n > bufSize - 1) n = bufSize - 1;
    memcpy(infoLog, s->log, (size_t)n);
    infoLog[n] = 0;
    if (length) *length = n;
}

GLuint glCreateProgram(void) {
    GLuint name = allocProgramName();
    ProgramObj* p = allocObj<ProgramObj>();
    p->name = name;
    memset(p->fv, 0, sizeof(p->fv));
    memset(p->iv, 0, sizeof(p->iv));
    p->bools[0] = p->bools[1] = 0;
    if (!G.programs.set(name, p)) { freeObj(p); GL3DS_ERR(GL_OUT_OF_MEMORY); return 0; }
    return name;
}

void glDeleteProgram(GLuint name) {
    if (!name) return;
    ProgramObj* p = programOf(name);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (G.program == p) { p->deletePending = true; return; }
    if (G.boundUser == p) {
        // citro3d still points at it: wait until the GPU has finished with it
        flushImmediate();
        gpuFlushAndWait();
        G.boundUser = nullptr;
        G.dirty |= D_PROGRAM;
    }
    destroyProgram(p);
}

GLboolean glIsProgram(GLuint name) { return programOf(name) != nullptr; }

void glAttachShader(GLuint program, GLuint shader) {
    ProgramObj* p = programOf(program);
    ShaderObj* s = G.shaders.get(shader);
    if (!p || !s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    ShaderObj** slot = s->type == GL_GEOMETRY_SHADER ? &p->gs : s->type == GL_VERTEX_SHADER ? &p->vs : nullptr;
    if (!slot) return;  // fragment shader objects are accepted and ignored
    if (*slot) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    *slot = s;
    s->refs++;
}

void glDetachShader(GLuint program, GLuint shader) {
    ProgramObj* p = programOf(program);
    ShaderObj* s = G.shaders.get(shader);
    if (!p || !s) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (p->vs == s) p->vs = nullptr;
    else if (p->gs == s) p->gs = nullptr;
    else { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    releaseShaderRef(s);
}

void glLinkProgram(GLuint program) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    flushImmediate();
    if (G.boundUser == p) {
        gpuFlushAndWait();
        G.boundUser = nullptr;
    }
    if (p->progInit) {
        shaderProgramFree(&p->prog);
        p->progInit = false;
    }
    p->linked = false;
    if (!p->vs || !p->vs->compiled) { p->log = "no compiled vertex shader attached"; return; }
    if (p->gs && !p->gs->compiled) { p->log = "the geometry shader is not compiled"; return; }
    shaderProgramInit(&p->prog);
    p->progInit = true;
    DVLE_s* vs = &p->vs->dvlb->DVLE[p->vs->entry];
    if (shaderProgramSetVsh(&p->prog, vs) < 0) { p->log = "invalid vertex shader"; return; }
    if (p->gs) {
        DVLE_s* gs = &p->gs->dvlb->DVLE[p->gs->entry];
        if (gs->type != GEOMETRY_SHDR || shaderProgramSetGsh(&p->prog, gs, (u8)p->gsStride) < 0) {
            p->log = "invalid geometry shader";
            return;
        }
    }
    p->inputMask = inputMaskOf(vs);
    p->linked = true;
    p->log = "";
    for (int s = 0; s < 2; s++) {
        memset(p->fvDirty[s], 0xFF, sizeof(p->fvDirty[s]));
        p->ivDirty[s] = 0xF;
        p->boolDirty[s] = true;
    }
    if (G.program == p) markDirty(D_PROGRAM | D_UNIFORMS);
}

void glUseProgram(GLuint program) {
    flushPending();
    ProgramObj* p = nullptr;
    if (program) {
        p = programOf(program);
        if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
        if (!p->linked) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    }
    if (G.program == p) return;
    ProgramObj* old = G.program;
    G.program = p;
    markDirty(D_PROGRAM | D_UNIFORMS | D_MATRICES | D_TEXENV | D_TEXTURES | D_DEPTHMAP);
    if (old && old->deletePending) {
        if (G.boundUser == old) {
            gpuFlushAndWait();
            G.boundUser = nullptr;
        }
        destroyProgram(old);
    }
}

void glValidateProgram(GLuint program) {
    if (!programOf(program)) GL3DS_ERR(GL_INVALID_VALUE);
}

void glGetProgramiv(GLuint program, GLenum pname, GLint* params) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    switch (pname) {
        case GL_DELETE_STATUS: *params = p->deletePending; break;
        case GL_LINK_STATUS: *params = p->linked; break;
        case GL_VALIDATE_STATUS: *params = p->linked; break;
        case GL_INFO_LOG_LENGTH: *params = p->log[0] ? (GLint)strlen(p->log) + 1 : 0; break;
        case GL_ATTACHED_SHADERS: *params = (p->vs ? 1 : 0) + (p->gs ? 1 : 0); break;
        case GL_ACTIVE_UNIFORMS: *params = p->vs && p->vs->dvlb ? (GLint)p->vs->dvlb->DVLE[p->vs->entry].uniformTableSize : 0; break;
        case GL_ACTIVE_ATTRIBUTES: {
            int n = 0;
            for (int i = 0; i < 16; i++) n += (p->inputMask >> i) & 1;
            *params = n;
            break;
        }
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    GLsizei n = (GLsizei)strlen(p->log);
    if (bufSize <= 0) { if (length) *length = 0; return; }
    if (n > bufSize - 1) n = bufSize - 1;
    memcpy(infoLog, p->log, (size_t)n);
    infoLog[n] = 0;
    if (length) *length = n;
}

GLint glGetUniformLocation(GLuint program, const GLchar* name) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return -1; }
    if (!p->linked) { GL3DS_ERR(GL_INVALID_OPERATION); return -1; }
    int r = findUniform(&p->vs->dvlb->DVLE[p->vs->entry], name);
    if (r >= 0) return r;
    if (p->gs) {
        r = findUniform(&p->gs->dvlb->DVLE[p->gs->entry], name);
        if (r >= 0) return r | kGeomFlag;
    }
    return -1;
}

GLint glGetAttribLocation(GLuint program, const GLchar* name) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return -1; }
    if (!p->linked) { GL3DS_ERR(GL_INVALID_OPERATION); return -1; }
    return findInput(&p->vs->dvlb->DVLE[p->vs->entry], name);
}

void glBindAttribLocation(GLuint program, GLuint index, const GLchar* name) {
    // input registers are fixed by the shader binary (v0..v15): binding is a no-op
    (void)name;
    if (!programOf(program)) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (index >= 16) GL3DS_ERR(GL_INVALID_VALUE);
}

void glUniform1f(GLint l, GLfloat a) { float v[1] = {a}; setFloats(l, 1, 1, v); }
void glUniform2f(GLint l, GLfloat a, GLfloat b) { float v[2] = {a, b}; setFloats(l, 1, 2, v); }
void glUniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c) { float v[3] = {a, b, c}; setFloats(l, 1, 3, v); }
void glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { float v[4] = {a, b, c, d}; setFloats(l, 1, 4, v); }
void glUniform1fv(GLint l, GLsizei n, const GLfloat* v) { setFloats(l, n, 1, v); }
void glUniform2fv(GLint l, GLsizei n, const GLfloat* v) { setFloats(l, n, 2, v); }
void glUniform3fv(GLint l, GLsizei n, const GLfloat* v) { setFloats(l, n, 3, v); }
void glUniform4fv(GLint l, GLsizei n, const GLfloat* v) { setFloats(l, n, 4, v); }
void glUniform1i(GLint l, GLint a) { GLint v[1] = {a}; setInts(l, 1, 1, v); }
void glUniform2i(GLint l, GLint a, GLint b) { GLint v[2] = {a, b}; setInts(l, 1, 2, v); }
void glUniform3i(GLint l, GLint a, GLint b, GLint c) { GLint v[3] = {a, b, c}; setInts(l, 1, 3, v); }
void glUniform4i(GLint l, GLint a, GLint b, GLint c, GLint d) { GLint v[4] = {a, b, c, d}; setInts(l, 1, 4, v); }
void glUniform1iv(GLint l, GLsizei n, const GLint* v) { setInts(l, n, 1, v); }
void glUniform4iv(GLint l, GLsizei n, const GLint* v) { setInts(l, n, 4, v); }
void glUniformMatrix2fv(GLint l, GLsizei n, GLboolean t, const GLfloat* v) { setMatrix(l, n, 2, t, v); }
void glUniformMatrix3fv(GLint l, GLsizei n, GLboolean t, const GLfloat* v) { setMatrix(l, n, 3, t, v); }
void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean t, const GLfloat* v) { setMatrix(l, n, 4, t, v); }

void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) {
    if (index >= 16 || size < 1 || size > 4 || stride < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (!glTypeSize(type)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    ArrayState& a = G.attribs[index];
    a.size = size;
    a.type = type;
    a.stride = stride;
    a.pointer = (const uint8_t*)pointer;
    a.buffer = G.arrayBuffer;
    a.normalized = normalized;
}

void glEnableVertexAttribArray(GLuint index) {
    if (index >= 16) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.attribs[index].enabled = true;
}

void glDisableVertexAttribArray(GLuint index) {
    if (index >= 16) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    G.attribs[index].enabled = false;
}

void glVertexAttrib4f(GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    if (index >= 16) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    float* v = G.attribValue[index];
    v[0] = x; v[1] = y; v[2] = z; v[3] = w;
    G.attribSetMask |= (uint16_t)(1u << index);
}
void glVertexAttrib1f(GLuint i, GLfloat x) { glVertexAttrib4f(i, x, 0.0f, 0.0f, 1.0f); }
void glVertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { glVertexAttrib4f(i, x, y, 0.0f, 1.0f); }
void glVertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { glVertexAttrib4f(i, x, y, z, 1.0f); }
void glVertexAttrib4fv(GLuint i, const GLfloat* v) { glVertexAttrib4f(i, v[0], v[1], v[2], v[3]); }

void glGetVertexAttribiv(GLuint index, GLenum pname, GLint* params) {
    if (index >= 16) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    const ArrayState& a = G.attribs[index];
    switch (pname) {
        case GL_VERTEX_ATTRIB_ARRAY_ENABLED: *params = a.enabled; break;
        case GL_VERTEX_ATTRIB_ARRAY_SIZE: *params = a.size; break;
        case GL_VERTEX_ATTRIB_ARRAY_STRIDE: *params = a.stride; break;
        case GL_VERTEX_ATTRIB_ARRAY_TYPE: *params = (GLint)a.type; break;
        case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: *params = a.normalized; break;
        case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: *params = a.buffer ? (GLint)a.buffer->name : 0; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

}  // extern "C"

extern "C" void gl3dsProgramGeometryStride(GLuint program, GLint stride) {
    ProgramObj* p = programOf(program);
    if (!p) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (stride < 0 || stride > 16) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    p->gsStride = stride;  // applied by the next glLinkProgram
}
