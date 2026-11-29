// 4x4 matrices in OpenGL's column-major layout (m[col*4 + row]); pure math, no 3DS headers.
#pragma once

namespace gl3ds {

struct Mat4 {
    float m[16];

    static Mat4 identity();
    float& at(int row, int col) { return m[col * 4 + row]; }
    float at(int row, int col) const { return m[col * 4 + row]; }
    bool isIdentity() const;
};

// r = a * b (r may alias a or b)
void mat4Mul(Mat4& r, const Mat4& a, const Mat4& b);
Mat4 mat4Translate(float x, float y, float z);
Mat4 mat4Scale(float x, float y, float z);
// angle in degrees, like glRotatef; the axis is normalized (a zero axis gives identity)
Mat4 mat4Rotate(float angleDeg, float x, float y, float z);
Mat4 mat4Ortho(float l, float r, float b, float t, float n, float f);
Mat4 mat4Frustum(float l, float r, float b, float t, float n, float f);
Mat4 mat4Transpose(const Mat4& a);
// Inverse-transpose of the upper 3x3 (normal matrix), returned as 3 rows of 4 floats (w = 0).
// Returns false (and the plain upper 3x3) when the matrix is singular.
bool mat4NormalMatrix(const Mat4& mv, float rows[3][4]);
// out = M * (x, y, z, w)
void mat4MulVec4(const Mat4& a, const float in[4], float out[4]);
// Direction transform by the upper 3x3.
void mat4MulDir3(const Mat4& a, const float in[3], float out[3]);
bool mat4Invert(const Mat4& a, Mat4& out);

// Clip-space fix applied after the GL projection for the PICA200:
//   z' = 0.5 z - 0.5 w  (GL clip z in [-w, w] -> PICA's [-w, 0], near = -w),
//   and for the sideways 3DS screens a quarter turn: x' = y, y' = -x.
Mat4 picaClipFix(bool rotateScreen);

// Projection analysis used for the W-buffer and the fog table.
struct ProjInfo {
    bool perspective;  // row 3 is (0, 0, -1, 0)
    float zNear, zFar; // eye distances of the near / far planes (perspective or ortho)
    float A, B;        // the z row: z_clip = A z_eye + B (+ w term for ortho = B)
};
ProjInfo analyzeProjection(const Mat4& p);

}  // namespace gl3ds
