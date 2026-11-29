// Immediate mode (glBegin / glEnd), written straight into the vertex ring.
//
// Points / lines / flat shading / polygon modes are expanded by expand.cpp at draw time.
// Layout per vertex: position float4, color ubyte4, [normal float3 when lighting],
// [texcoord float2 per sampled unit]. Consecutive glBegin(GL_TRIANGLES) / glBegin(GL_QUADS)
// blocks with no state change in between are merged into one draw: any state change
// (markDirty) or another draw flushes the pending batch.
#include "gl_internal.h"

namespace gl3ds {

uint8_t usedTextureUnits();
void drawImmediateBatch(uint8_t* base, uint32_t count, uint16_t stride, uint8_t layout, GLenum mode);

static bool mergeable(GLenum m) { return m == GL_TRIANGLES || m == GL_QUADS || m == GL_POINTS || m == GL_LINES; }

void flushImmediate() {
    ImmediateState& im = G.imm;
    if (!im.pending) return;
    im.pending = false;
    uint32_t count = im.count;
    im.count = 0;
    if (count) drawImmediateBatch(im.base, count, im.stride, im.layout, im.mode);
}

static void emitVertex(float x, float y, float z, float w) {
    DL_RECORD(DL_VERTEX4, x, y, z, w);
    ImmediateState& im = G.imm;
    if (!im.inside) return;
    // points / lines are expanded on the CPU when the batch is drawn (expand.cpp)
    uint32_t used = (uint32_t)(im.base - G.ring) + im.count * im.stride;
    if (used + im.stride > G.ringSize) {
        // ring full: wait for the GPU, move this batch to the start of the ring
        uint32_t bytes = im.count * im.stride;
        if (bytes + im.stride > G.ringSize) { GL3DS_ERR(GL_OUT_OF_MEMORY); return; }
        gpuFlushAndWait();
        memmove(G.ring, im.base, bytes);
        im.base = G.ring;
        used = bytes;
    }
    uint8_t* p = im.base + im.count * im.stride;
    float* f = (float*)p;
    f[0] = x; f[1] = y; f[2] = z; f[3] = w;
    p += 16;
    p[0] = clampUnorm8(G.curColor[0]);
    p[1] = clampUnorm8(G.curColor[1]);
    p[2] = clampUnorm8(G.curColor[2]);
    p[3] = clampUnorm8(G.curColor[3]);
    p += 4;
    if (im.layout & 1) {
        memcpy(p, G.curNormal, 12);
        p += 12;
    }
    for (int u = 0; u < 3; u++) {
        if (im.layout & (2 << u)) {
            memcpy(p, G.curTexCoord[u], u == 0 ? 12 : 8);  // unit 0 keeps r (cube maps)
            p += u == 0 ? 12 : 8;
        }
    }
    im.count++;
    G.ringUsed = used + im.stride;
    if (G.ringUsed > G.ringPeak) G.ringPeak = G.ringUsed;
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glBegin(GLenum mode) {
    DL_RECORD(DL_BEGIN, (float)mode);
    ImmediateState& im = G.imm;
    if (im.inside || (G.program && G.program->linked)) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    if (mode > GL_POLYGON) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (!G.initialized) return;
    uint8_t layout = (G.lighting || texGenActive()) ? 1 : 0;
    layout |= (uint8_t)(texcoordUnits() << 1);
    uint16_t stride = 16 + 4 + ((layout & 1) ? 12 : 0);
    for (int u = 0; u < 3; u++)
        if (layout & (2 << u)) stride += u == 0 ? 12 : 8;
    bool merge = im.pending && im.mode == mode && mergeable(mode) && im.layout == layout &&
                 im.base + im.count * im.stride == G.ring + G.ringUsed;
    if (!merge) {
        flushImmediate();
        ensureFrame();  // the ring may still be read by the previous frame until then
        uint32_t off = (G.ringUsed + 7) & ~7u;
        if (off + stride > G.ringSize) {
            gpuFlushAndWait();
            off = 0;
        }
        G.ringUsed = off;
        im.base = G.ring + off;
        im.count = 0;
        im.stride = stride;
        im.layout = layout;
        im.mode = mode;
    }
    im.pending = false;
    im.primStart = im.count;
    im.inside = true;
}

void glEnd(void) {
    DL_RECORD0(DL_END);
    ImmediateState& im = G.imm;
    if (!im.inside) { GL3DS_ERR(GL_INVALID_OPERATION); return; }
    im.inside = false;
    // drop an incomplete trailing primitive
    uint32_t n = im.count - im.primStart;
    uint32_t keep = n;
    if (im.mode == GL_TRIANGLES) keep = n - n % 3;
    else if (im.mode == GL_QUADS) keep = n & ~3u;
    else if (im.mode == GL_POINTS) keep = n;
    else if (im.mode == GL_LINES) keep = n & ~1u;
    else if (im.mode == GL_LINE_STRIP || im.mode == GL_LINE_LOOP) keep = n < 2 ? 0 : n;
    else if (n < 3) keep = 0;
    if (keep != n) {
        im.count = im.primStart + keep;
        G.ringUsed = (uint32_t)(im.base - G.ring) + im.count * im.stride;
    }
    im.pending = im.count > 0;
    if (!mergeable(im.mode)) flushImmediate();
}

void glVertex2f(GLfloat x, GLfloat y) { emitVertex(x, y, 0.0f, 1.0f); }
void glVertex2i(GLint x, GLint y) { emitVertex((float)x, (float)y, 0.0f, 1.0f); }
void glVertex2fv(const GLfloat* v) { emitVertex(v[0], v[1], 0.0f, 1.0f); }
void glVertex3f(GLfloat x, GLfloat y, GLfloat z) { emitVertex(x, y, z, 1.0f); }
void glVertex3i(GLint x, GLint y, GLint z) { emitVertex((float)x, (float)y, (float)z, 1.0f); }
void glVertex3fv(const GLfloat* v) { emitVertex(v[0], v[1], v[2], 1.0f); }
void glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) { emitVertex(x, y, z, w); }
void glVertex4fv(const GLfloat* v) { emitVertex(v[0], v[1], v[2], v[3]); }

void glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    DL_RECORD(DL_COLOR4, r, g, b, a);
    G.curColor[0] = r; G.curColor[1] = g; G.curColor[2] = b; G.curColor[3] = a;
}
void glColor3f(GLfloat r, GLfloat g, GLfloat b) { glColor4f(r, g, b, 1.0f); }
void glColor3fv(const GLfloat* v) { glColor4f(v[0], v[1], v[2], 1.0f); }
void glColor4fv(const GLfloat* v) { glColor4f(v[0], v[1], v[2], v[3]); }
void glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    DL_RECORD(DL_COLOR4, r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
    glColor4f(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}
void glColor3ub(GLubyte r, GLubyte g, GLubyte b) { glColor4ub(r, g, b, 255); }
void glColor3ubv(const GLubyte* v) { glColor4ub(v[0], v[1], v[2], 255); }
void glColor4ubv(const GLubyte* v) { glColor4ub(v[0], v[1], v[2], v[3]); }

void glNormal3f(GLfloat x, GLfloat y, GLfloat z) {
    DL_RECORD(DL_NORMAL3, x, y, z);
    G.curNormal[0] = x; G.curNormal[1] = y; G.curNormal[2] = z;
}
void glNormal3fv(const GLfloat* v) { glNormal3f(v[0], v[1], v[2]); }

void glMultiTexCoord4f(GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q) {
    DL_RECORD(DL_TEXCOORD4, (float)target, s, t, r, q);
    int u = (int)target - GL_TEXTURE0;
    if (u < 0 || u > 2) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    float* tc = G.curTexCoord[u];
    tc[0] = s; tc[1] = t; tc[2] = r; tc[3] = q;
}
void glMultiTexCoord2f(GLenum target, GLfloat s, GLfloat t) { glMultiTexCoord4f(target, s, t, 0.0f, 1.0f); }
void glMultiTexCoord2fv(GLenum target, const GLfloat* v) { glMultiTexCoord4f(target, v[0], v[1], 0.0f, 1.0f); }
void glTexCoord1f(GLfloat s) { glMultiTexCoord4f(GL_TEXTURE0, s, 0.0f, 0.0f, 1.0f); }
void glTexCoord2f(GLfloat s, GLfloat t) { glMultiTexCoord4f(GL_TEXTURE0, s, t, 0.0f, 1.0f); }
void glTexCoord2fv(const GLfloat* v) { glMultiTexCoord4f(GL_TEXTURE0, v[0], v[1], 0.0f, 1.0f); }
void glTexCoord2i(GLint s, GLint t) { glMultiTexCoord4f(GL_TEXTURE0, (float)s, (float)t, 0.0f, 1.0f); }
void glTexCoord4f(GLfloat s, GLfloat t, GLfloat r, GLfloat q) { glMultiTexCoord4f(GL_TEXTURE0, s, t, r, q); }

void glRectf(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2) {
    DL_RECORD(DL_RECT, x1, y1, x2, y2);
    glBegin(GL_QUADS);
    glVertex2f(x1, y1);
    glVertex2f(x2, y1);
    glVertex2f(x2, y2);
    glVertex2f(x1, y2);
    glEnd();
}

}  // extern "C"
