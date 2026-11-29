// Display lists (glNewList / glEndList / glCallList): the GL calls of a list are recorded as an
// op stream (opcode + float arguments) and replayed through the same entry points.
// glDrawArrays / glDrawElements inside a list record the dereferenced vertices (GL semantics:
// client arrays are read at compile time). Recorded calls: immediate mode (glBegin / glEnd,
// glVertex*, glColor*, glNormal*, glTexCoord*, glMultiTexCoord*, glRect*), the matrix stack,
// glEnable / glDisable, glBindTexture, glTexEnv, lights, materials, glColorMaterial, the
// raster state (shade model, line width, point size, cull face, front face, blend func, depth
// func / mask, alpha func) and nested glCallList. Anything else executes immediately (as GL
// does for non-listable commands).
#include "gl_internal.h"

namespace gl3ds {

struct DList {
    float* data = nullptr;
    uint32_t n = 0, cap = 0;
};

static NameTable<DList> g_lists;
static DList* g_compiling = nullptr;
static GLuint g_compilingName = 0;
static GLuint g_listBase = 0;
static int g_callDepth = 0;

void dlRecord(int op, const float* a, int n) {
    DList* l = g_compiling;
    if (!l) return;
    uint32_t need = l->n + 2 + (uint32_t)n;
    if (need > l->cap) {
        uint32_t nc = l->cap ? l->cap * 2 : 256;
        while (nc < need) nc *= 2;
        float* d = (float*)realloc(l->data, nc * sizeof(float));
        if (!d) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        l->data = d;
        l->cap = nc;
    }
    l->data[l->n++] = (float)op;
    l->data[l->n++] = (float)n;
    for (int i = 0; i < n; i++) l->data[l->n++] = a[i];
}

bool readArrayAttr(const ArrayState& a, uint32_t i, float out[4], bool norm);   // expand.cpp

// glDrawArrays / glDrawElements while compiling: the vertices as immediate-mode calls.
void dlRecordArrays(GLenum mode, GLint first, GLsizei count, GLenum itype, const void* indices) {
    if (!G.arrays[ATTR_POS].enabled || count <= 0) return;
    const uint8_t* idx = nullptr;
    if (itype) {
        idx = G.elementBuffer ? G.elementBuffer->data + (uintptr_t)indices : (const uint8_t*)indices;
        if (!idx) return;
    }
    float m = (float)mode;
    dlRecord(DL_BEGIN, &m, 1);
    for (GLsizei k = 0; k < count; k++) {
        uint32_t i;
        if (!idx) i = (uint32_t)(first + k);
        else if (itype == GL_UNSIGNED_BYTE) i = idx[k];
        else if (itype == GL_UNSIGNED_SHORT) { uint16_t v; memcpy(&v, idx + 2 * k, 2); i = v; }
        else { uint32_t v; memcpy(&v, idx + 4 * k, 4); i = v; }
        float v[5];
        if (G.arrays[ATTR_COLOR].enabled) {
            v[0] = 0; v[1] = 0; v[2] = 0; v[3] = 1;
            readArrayAttr(G.arrays[ATTR_COLOR], i, v, true);
            dlRecord(DL_COLOR4, v, 4);
        }
        if (G.arrays[ATTR_NORMAL].enabled) {
            v[0] = 0; v[1] = 0; v[2] = 1;
            readArrayAttr(G.arrays[ATTR_NORMAL], i, v, G.arrays[ATTR_NORMAL].type != GL_FLOAT);
            dlRecord(DL_NORMAL3, v, 3);
        }
        for (int u = 0; u < 3; u++) {
            if (!G.arrays[ATTR_TC0 + u].enabled) continue;
            v[0] = (float)(GL_TEXTURE0 + u);
            v[1] = 0; v[2] = 0; v[3] = 0; v[4] = 1;
            readArrayAttr(G.arrays[ATTR_TC0 + u], i, v + 1, false);
            dlRecord(DL_TEXCOORD4, v, 5);
        }
        v[0] = 0; v[1] = 0; v[2] = 0; v[3] = 1;
        readArrayAttr(G.arrays[ATTR_POS], i, v, false);
        dlRecord(DL_VERTEX4, v, 4);
    }
    dlRecord(DL_END, nullptr, 0);
}

static void execute(const DList* l) {
    const float* p = l->data;
    const float* end = p + l->n;
    while (p < end) {
        int op = (int)p[0], n = (int)p[1];
        const float* a = p + 2;
        p += 2 + n;
        switch (op) {
            case DL_BEGIN: glBegin((GLenum)a[0]); break;
            case DL_END: glEnd(); break;
            case DL_VERTEX4: glVertex4f(a[0], a[1], a[2], a[3]); break;
            case DL_COLOR4: glColor4f(a[0], a[1], a[2], a[3]); break;
            case DL_NORMAL3: glNormal3f(a[0], a[1], a[2]); break;
            case DL_TEXCOORD4: glMultiTexCoord4f((GLenum)a[0], a[1], a[2], a[3], a[4]); break;
            case DL_MATRIXMODE: glMatrixMode((GLenum)a[0]); break;
            case DL_LOADIDENTITY: glLoadIdentity(); break;
            case DL_LOADMATRIX: glLoadMatrixf(a); break;
            case DL_MULTMATRIX: glMultMatrixf(a); break;
            case DL_PUSHMATRIX: glPushMatrix(); break;
            case DL_POPMATRIX: glPopMatrix(); break;
            case DL_TRANSLATE: glTranslatef(a[0], a[1], a[2]); break;
            case DL_ROTATE: glRotatef(a[0], a[1], a[2], a[3]); break;
            case DL_SCALE: glScalef(a[0], a[1], a[2]); break;
            case DL_ORTHO: glOrthof(a[0], a[1], a[2], a[3], a[4], a[5]); break;
            case DL_FRUSTUM: glFrustumf(a[0], a[1], a[2], a[3], a[4], a[5]); break;
            case DL_ENABLE: glEnable((GLenum)a[0]); break;
            case DL_DISABLE: glDisable((GLenum)a[0]); break;
            case DL_BINDTEXTURE: glBindTexture((GLenum)a[0], (GLuint)a[1]); break;
            case DL_TEXENVF: glTexEnvf((GLenum)a[0], (GLenum)a[1], a[2]); break;
            case DL_TEXENVFV: glTexEnvfv((GLenum)a[0], (GLenum)a[1], a + 2); break;
            case DL_LIGHTFV: glLightfv((GLenum)a[0], (GLenum)a[1], a + 2); break;
            case DL_LIGHTMODELFV: glLightModelfv((GLenum)a[0], a + 1); break;
            case DL_MATERIALFV: glMaterialfv((GLenum)a[0], (GLenum)a[1], a + 2); break;
            case DL_COLORMATERIAL: glColorMaterial((GLenum)a[0], (GLenum)a[1]); break;
            case DL_SHADEMODEL: glShadeModel((GLenum)a[0]); break;
            case DL_LINEWIDTH: glLineWidth(a[0]); break;
            case DL_POINTSIZE: glPointSize(a[0]); break;
            case DL_CULLFACE: glCullFace((GLenum)a[0]); break;
            case DL_FRONTFACE: glFrontFace((GLenum)a[0]); break;
            case DL_BLENDFUNC: glBlendFuncSeparate((GLenum)a[0], (GLenum)a[1], (GLenum)a[2], (GLenum)a[3]); break;
            case DL_DEPTHFUNC: glDepthFunc((GLenum)a[0]); break;
            case DL_DEPTHMASK: glDepthMask(a[0] != 0); break;
            case DL_ALPHAFUNC: glAlphaFunc((GLenum)a[0], a[1]); break;
            case DL_CALLLIST: glCallList((GLuint)a[0]); break;
            case DL_RECT: glRectf(a[0], a[1], a[2], a[3]); break;
        }
    }
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

GLuint glGenLists(GLsizei range) {
    if (range < 0) { GL3DS_ERR(GL_INVALID_VALUE); return 0; }
    if (range == 0) return 0;
    // first run of `range` free names
    GLuint start = 1;
    for (;;) {
        GLsizei k = 0;
        while (k < range && !g_lists.get(start + (GLuint)k)) k++;
        if (k == range) break;
        start += (GLuint)k + 1;
    }
    for (GLsizei k = 0; k < range; k++) {
        DList* l = allocObj<DList>();
        if (!l || !g_lists.set(start + (GLuint)k, l)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return 0; }
    }
    return start;
}

GLboolean glIsList(GLuint list) { return g_lists.get(list) != nullptr; }

void glDeleteLists(GLuint list, GLsizei range) {
    if (range < 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    for (GLsizei k = 0; k < range; k++) {
        DList* l = g_lists.get(list + (GLuint)k);
        if (!l || l == g_compiling) continue;
        free(l->data);
        g_lists.set(list + (GLuint)k, nullptr);
        freeObj(l);
    }
}

void glNewList(GLuint list, GLenum mode) {
    if (list == 0) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    if (mode != GL_COMPILE && mode != GL_COMPILE_AND_EXECUTE) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (g_compiling || G.imm.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    flushPending();
    DList* l = g_lists.get(list);
    if (!l) {
        l = allocObj<DList>();
        if (!l || !g_lists.set(list, l)) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
    }
    // the old content stays callable until glEndList: record into a fresh list
    DList* rec = allocObj<DList>();
    if (!rec) return;
    g_compiling = rec;
    g_compilingName = list;
    G.listCompiling = true;
    G.listExecute = mode == GL_COMPILE_AND_EXECUTE;
}

void glEndList(void) {
    if (!g_compiling) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    DList* old = g_lists.get(g_compilingName);
    if (old) { free(old->data); freeObj(old); }
    g_lists.set(g_compilingName, g_compiling);
    g_compiling = nullptr;
    G.listCompiling = false;
    G.listExecute = false;
}

void glCallList(GLuint list) {
    if (G.listCompiling) {
        float a = (float)list;
        dlRecord(DL_CALLLIST, &a, 1);
        if (!G.listExecute) return;
    }
    DList* l = g_lists.get(list);
    if (!l || g_callDepth >= 64) return;
    // replayed calls must not be recorded (a list being compiled only records the call)
    bool comp = G.listCompiling;
    G.listCompiling = false;
    g_callDepth++;
    execute(l);
    g_callDepth--;
    G.listCompiling = comp;
}

void glCallLists(GLsizei n, GLenum type, const GLvoid* lists) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint v;
        switch (type) {
            case GL_UNSIGNED_BYTE: v = ((const GLubyte*)lists)[i]; break;
            case GL_BYTE: v = (GLuint)((const GLbyte*)lists)[i]; break;
            case GL_UNSIGNED_SHORT: v = ((const GLushort*)lists)[i]; break;
            case GL_SHORT: v = (GLuint)((const GLshort*)lists)[i]; break;
            case GL_UNSIGNED_INT: case GL_INT: v = ((const GLuint*)lists)[i]; break;
            case GL_FLOAT: v = (GLuint)((const GLfloat*)lists)[i]; break;
            default: GL3DS_ERR(GL_INVALID_ENUM); return;
        }
        glCallList(g_listBase + v);
    }
}

void glListBase(GLuint base) { g_listBase = base; }

}  // extern "C"
