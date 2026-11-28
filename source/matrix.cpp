// Matrix stacks (GL_MODELVIEW 32 deep, GL_PROJECTION 4, GL_TEXTURE 4 per unit).
#include "gl_internal.h"

namespace gl3ds {

Mat4& curMatrix() {
    flushPending();
    switch (G.matrixMode) {
        case GL_PROJECTION: return G.projStack[G.projDepth];
        case GL_TEXTURE: return G.texStack[G.activeTexture][G.texDepth[G.activeTexture]];
        default: return G.mvStack[G.mvDepth];
    }
}

void matrixChanged() {
    // the projection also drives the depth map (W-buffer) and the fog table
    uint32_t bits = D_MATRICES;
    if (G.matrixMode == GL_PROJECTION) bits |= D_DEPTHMAP | D_FOG;
    markDirty(bits);
}

static void multCurrent(const Mat4& m) {
    Mat4& c = curMatrix();
    mat4Mul(c, c, m);
    matrixChanged();
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glMatrixMode(GLenum mode) {
    if (mode != GL_MODELVIEW && mode != GL_PROJECTION && mode != GL_TEXTURE) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    G.matrixMode = mode;
}

void glLoadIdentity(void) {
    curMatrix() = Mat4::identity();
    matrixChanged();
}

void glLoadMatrixf(const GLfloat* m) {
    memcpy(curMatrix().m, m, 64);
    matrixChanged();
}

void glLoadMatrixd(const GLdouble* m) {
    Mat4& c = curMatrix();
    for (int i = 0; i < 16; i++) c.m[i] = (float)m[i];
    matrixChanged();
}

void glMultMatrixf(const GLfloat* m) {
    Mat4 t;
    memcpy(t.m, m, 64);
    multCurrent(t);
}

void glMultMatrixd(const GLdouble* m) {
    Mat4 t;
    for (int i = 0; i < 16; i++) t.m[i] = (float)m[i];
    multCurrent(t);
}

void glLoadTransposeMatrixf(const GLfloat* m) {
    Mat4 t;
    memcpy(t.m, m, 64);
    curMatrix() = mat4Transpose(t);
    matrixChanged();
}

void glMultTransposeMatrixf(const GLfloat* m) {
    Mat4 t;
    memcpy(t.m, m, 64);
    multCurrent(mat4Transpose(t));
}

void glPushMatrix(void) {
    int* depth;
    int max;
    Mat4* stack;
    switch (G.matrixMode) {
        case GL_PROJECTION: depth = &G.projDepth; max = 4; stack = G.projStack; break;
        case GL_TEXTURE: depth = &G.texDepth[G.activeTexture]; max = 4; stack = G.texStack[G.activeTexture]; break;
        default: depth = &G.mvDepth; max = 32; stack = G.mvStack; break;
    }
    if (*depth + 1 >= max) { GL3DS_ERR(GL_STACK_OVERFLOW); return; }
    stack[*depth + 1] = stack[*depth];
    (*depth)++;
}

void glPopMatrix(void) {
    flushPending();
    int* depth;
    switch (G.matrixMode) {
        case GL_PROJECTION: depth = &G.projDepth; break;
        case GL_TEXTURE: depth = &G.texDepth[G.activeTexture]; break;
        default: depth = &G.mvDepth; break;
    }
    if (*depth == 0) { GL3DS_ERR(GL_STACK_UNDERFLOW); return; }
    (*depth)--;
    matrixChanged();
}

void glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    Mat4& c = curMatrix();
    // column 3 += x*col0 + y*col1 + z*col2 (no full multiply)
    for (int r = 0; r < 4; r++) c.m[12 + r] += c.m[r] * x + c.m[4 + r] * y + c.m[8 + r] * z;
    matrixChanged();
}

void glTranslated(GLdouble x, GLdouble y, GLdouble z) { glTranslatef((float)x, (float)y, (float)z); }

void glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) { multCurrent(mat4Rotate(angle, x, y, z)); }
void glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z) { glRotatef((float)angle, (float)x, (float)y, (float)z); }

void glScalef(GLfloat x, GLfloat y, GLfloat z) {
    Mat4& c = curMatrix();
    for (int r = 0; r < 4; r++) { c.m[r] *= x; c.m[4 + r] *= y; c.m[8 + r] *= z; }
    matrixChanged();
}

void glScaled(GLdouble x, GLdouble y, GLdouble z) { glScalef((float)x, (float)y, (float)z); }

void glOrthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) {
    if (l == r || b == t || n == f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    multCurrent(mat4Ortho(l, r, b, t, n, f));
}

void glOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f) {
    glOrthof((float)l, (float)r, (float)b, (float)t, (float)n, (float)f);
}

void glFrustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) {
    if (n <= 0.0f || f <= 0.0f || l == r || b == t || n == f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
    multCurrent(mat4Frustum(l, r, b, t, n, f));
}

void glFrustum(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f) {
    glFrustumf((float)l, (float)r, (float)b, (float)t, (float)n, (float)f);
}

void gl3dsStereoFrustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f, GLfloat eye,
                         GLfloat iod, GLfloat screenDistance) {
    if (screenDistance <= 0.0f) screenDistance = n;
    // shift the frustum so both eyes see the same window at screenDistance, and move the eye
    float shift = eye * iod * 0.5f;
    float frustumShift = shift * n / screenDistance;
    glFrustumf(l - frustumShift, r - frustumShift, b, t, n, f);
    glTranslatef(-shift, 0.0f, 0.0f);
}

}  // extern "C"

extern "C" {

void gl3dsClipFixMatrix(GLfloat out[16]) {
    Mat4 fix = picaClipFix(G.drawFbo == nullptr);
    memcpy(out, fix.m, 64);
}

void gl3dsFixProjection(GLfloat m[16]) {
    Mat4 p;
    memcpy(p.m, m, 64);
    mat4Mul(p, picaClipFix(G.drawFbo == nullptr), p);
    memcpy(m, p.m, 64);
}

}  // extern "C"
