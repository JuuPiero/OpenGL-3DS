#include "mat4.h"
#include <cmath>
#include <cstring>

namespace gl3ds {

Mat4 Mat4::identity() {
    Mat4 r;
    std::memset(r.m, 0, sizeof(r.m));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

bool Mat4::isIdentity() const {
    for (int i = 0; i < 16; i++) {
        float e = (i % 5 == 0) ? 1.0f : 0.0f;
        if (m[i] != e) return false;
    }
    return true;
}

void mat4Mul(Mat4& r, const Mat4& a, const Mat4& b) {
    float t[16];
    for (int c = 0; c < 4; c++) {
        const float b0 = b.m[c * 4 + 0], b1 = b.m[c * 4 + 1], b2 = b.m[c * 4 + 2], b3 = b.m[c * 4 + 3];
        for (int row = 0; row < 4; row++)
            t[c * 4 + row] = a.m[row] * b0 + a.m[4 + row] * b1 + a.m[8 + row] * b2 + a.m[12 + row] * b3;
    }
    std::memcpy(r.m, t, sizeof(t));
}

Mat4 mat4Translate(float x, float y, float z) {
    Mat4 r = Mat4::identity();
    r.m[12] = x; r.m[13] = y; r.m[14] = z;
    return r;
}

Mat4 mat4Scale(float x, float y, float z) {
    Mat4 r = Mat4::identity();
    r.m[0] = x; r.m[5] = y; r.m[10] = z;
    return r;
}

Mat4 mat4Rotate(float angleDeg, float x, float y, float z) {
    Mat4 r = Mat4::identity();
    float len = std::sqrt(x * x + y * y + z * z);
    if (len == 0.0f) return r;
    x /= len; y /= len; z /= len;
    float a = angleDeg * (3.14159265358979323846f / 180.0f);
    float c = std::cos(a), s = std::sin(a), ic = 1.0f - c;
    r.at(0, 0) = x * x * ic + c;     r.at(0, 1) = x * y * ic - z * s; r.at(0, 2) = x * z * ic + y * s;
    r.at(1, 0) = y * x * ic + z * s; r.at(1, 1) = y * y * ic + c;     r.at(1, 2) = y * z * ic - x * s;
    r.at(2, 0) = x * z * ic - y * s; r.at(2, 1) = y * z * ic + x * s; r.at(2, 2) = z * z * ic + c;
    return r;
}

Mat4 mat4Ortho(float l, float r, float b, float t, float n, float f) {
    Mat4 o = Mat4::identity();
    o.at(0, 0) = 2.0f / (r - l);
    o.at(1, 1) = 2.0f / (t - b);
    o.at(2, 2) = -2.0f / (f - n);
    o.at(0, 3) = -(r + l) / (r - l);
    o.at(1, 3) = -(t + b) / (t - b);
    o.at(2, 3) = -(f + n) / (f - n);
    return o;
}

Mat4 mat4Frustum(float l, float r, float b, float t, float n, float f) {
    Mat4 o;
    std::memset(o.m, 0, sizeof(o.m));
    o.at(0, 0) = 2.0f * n / (r - l);
    o.at(1, 1) = 2.0f * n / (t - b);
    o.at(0, 2) = (r + l) / (r - l);
    o.at(1, 2) = (t + b) / (t - b);
    o.at(2, 2) = -(f + n) / (f - n);
    o.at(2, 3) = -2.0f * f * n / (f - n);
    o.at(3, 2) = -1.0f;
    return o;
}

Mat4 mat4Transpose(const Mat4& a) {
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) r.m[i * 4 + j] = a.m[j * 4 + i];
    return r;
}

bool mat4NormalMatrix(const Mat4& mv, float rows[3][4]) {
    // upper 3x3: a[row][col]
    float a[3][3];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) a[r][c] = mv.at(r, c);
    float c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    float c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    float c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    float det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    if (std::fabs(det) < 1e-20f) {
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) rows[r][c] = a[r][c];
            rows[r][3] = 0.0f;
        }
        return false;
    }
    float id = 1.0f / det;
    // inverse = adj / det; inverse-transpose = cofactor matrix / det
    float cof[3][3];
    cof[0][0] = c00; cof[0][1] = c01; cof[0][2] = c02;
    cof[1][0] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    cof[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    cof[1][2] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    cof[2][0] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    cof[2][1] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    cof[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) rows[r][c] = cof[r][c] * id;
        rows[r][3] = 0.0f;
    }
    return true;
}

void mat4MulVec4(const Mat4& a, const float in[4], float out[4]) {
    float t[4];
    for (int r = 0; r < 4; r++)
        t[r] = a.m[r] * in[0] + a.m[4 + r] * in[1] + a.m[8 + r] * in[2] + a.m[12 + r] * in[3];
    out[0] = t[0]; out[1] = t[1]; out[2] = t[2]; out[3] = t[3];
}

void mat4MulDir3(const Mat4& a, const float in[3], float out[3]) {
    float t[3];
    for (int r = 0; r < 3; r++) t[r] = a.m[r] * in[0] + a.m[4 + r] * in[1] + a.m[8 + r] * in[2];
    out[0] = t[0]; out[1] = t[1]; out[2] = t[2];
}

Mat4 picaClipFix(bool rotateScreen) {
    Mat4 depth = Mat4::identity();
    depth.at(2, 2) = 0.5f;
    depth.at(2, 3) = -0.5f;
    if (!rotateScreen) return depth;
    Mat4 rot;
    std::memset(rot.m, 0, sizeof(rot.m));
    rot.at(0, 1) = 1.0f;   // x' = y
    rot.at(1, 0) = -1.0f;  // y' = -x
    rot.at(2, 2) = 1.0f;
    rot.at(3, 3) = 1.0f;
    Mat4 r;
    mat4Mul(r, rot, depth);
    return r;
}

ProjInfo analyzeProjection(const Mat4& p) {
    ProjInfo info;
    info.A = p.at(2, 2);
    info.B = p.at(2, 3);
    info.perspective = p.at(3, 0) == 0.0f && p.at(3, 1) == 0.0f && p.at(3, 2) == -1.0f && p.at(3, 3) == 0.0f;
    if (info.perspective) {
        // z_ndc = (A z + B) / -z: near (ndc -1) at z = -B/(A-1), far (ndc +1) at -B/(A+1)
        info.zNear = (info.A != 1.0f) ? info.B / (info.A - 1.0f) : 0.0f;
        info.zFar = (info.A != -1.0f) ? info.B / (info.A + 1.0f) : 0.0f;
        if (!(info.zNear > 0.0f) || !(info.zFar > info.zNear)) info.perspective = false;
    }
    if (!info.perspective) {
        // ortho-like: z_ndc = A z + B -> near (ndc -1): z = (-1 - B)/A, distance = -z
        if (info.A != 0.0f) {
            info.zNear = (1.0f + info.B) / info.A;
            info.zFar = (info.B - 1.0f) / info.A;
        } else {
            info.zNear = 0.0f;
            info.zFar = 1.0f;
        }
    }
    return info;
}

}  // namespace gl3ds

namespace gl3ds {
// General 4x4 inverse (cofactors); false when singular.
bool mat4Invert(const Mat4& a, Mat4& out) {
    const float* m = a.m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0.0f) return false;
    float id = 1.0f / det;
    for (int i = 0; i < 16; i++) out.m[i] = inv[i] * id;
    return true;
}
}  // namespace gl3ds
