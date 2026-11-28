// Matrix stack math, PICA clip fix, projection analysis, viewport mapping.
#include "test.h"
#include "core/mat4.h"
#include "core/viewport.h"

using namespace gl3ds;

static void apply(const Mat4& m, float x, float y, float z, float w, float out[4]) {
    float in[4] = {x, y, z, w};
    mat4MulVec4(m, in, out);
}

TEST(mat4_identity_and_mul) {
    Mat4 i = Mat4::identity();
    CHECK(i.isIdentity());
    Mat4 t = mat4Translate(1, 2, 3), s = mat4Scale(2, 2, 2), r;
    mat4Mul(r, t, s);  // scale then translate
    float o[4];
    apply(r, 1, 1, 1, 1, o);
    CHECK_NEAR(o[0], 3, 1e-6); CHECK_NEAR(o[1], 4, 1e-6); CHECK_NEAR(o[2], 5, 1e-6); CHECK_NEAR(o[3], 1, 1e-6);
    // aliasing r = r * x
    mat4Mul(r, r, mat4Translate(1, 0, 0));
    apply(r, 0, 0, 0, 1, o);
    CHECK_NEAR(o[0], 3, 1e-6);
}

TEST(mat4_rotate_like_glRotatef) {
    Mat4 r = mat4Rotate(90, 0, 0, 1);
    float o[4];
    apply(r, 1, 0, 0, 1, o);  // x axis -> y axis (counter-clockwise)
    CHECK_NEAR(o[0], 0, 1e-6); CHECK_NEAR(o[1], 1, 1e-6);
    r = mat4Rotate(90, 0, 2, 0);  // axis normalized
    apply(r, 0, 0, 1, 1, o);      // z -> x
    CHECK_NEAR(o[0], 1, 1e-6); CHECK_NEAR(o[2], 0, 1e-6);
    CHECK(mat4Rotate(45, 0, 0, 0).isIdentity());
}

TEST(mat4_ortho_frustum_match_gl) {
    Mat4 o = mat4Ortho(0, 400, 0, 240, -1, 1);
    float v[4];
    apply(o, 400, 240, 0, 1, v);
    CHECK_NEAR(v[0], 1, 1e-6); CHECK_NEAR(v[1], 1, 1e-6);
    apply(o, 0, 0, 1, 1, v);  // z = 1 is at the far plane of (-1, 1) -> ndc -1 (z_eye = -near)
    CHECK_NEAR(v[2], -1, 1e-6);
    Mat4 f = mat4Frustum(-1, 1, -1, 1, 1, 10);
    apply(f, 0, 0, -1, 1, v);  // near plane -> ndc z -1
    CHECK_NEAR(v[2] / v[3], -1, 1e-5);
    apply(f, 0, 0, -10, 1, v);  // far plane -> +1
    CHECK_NEAR(v[2] / v[3], 1, 1e-5);
}

TEST(mat4_normal_matrix) {
    float rows[3][4];
    Mat4 s = mat4Scale(2, 4, 1);
    CHECK(mat4NormalMatrix(s, rows));
    CHECK_NEAR(rows[0][0], 0.5, 1e-6); CHECK_NEAR(rows[1][1], 0.25, 1e-6); CHECK_NEAR(rows[2][2], 1, 1e-6);
    Mat4 r = mat4Rotate(30, 1, 1, 0);
    mat4NormalMatrix(r, rows);  // rotation: inverse-transpose == itself
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) CHECK_NEAR(rows[i][j], r.at(i, j), 1e-5);
    float zero[16] = {0};
    Mat4 z;
    for (int i = 0; i < 16; i++) z.m[i] = zero[i];
    CHECK(!mat4NormalMatrix(z, rows));
}

TEST(pica_clip_fix_depth_and_rotation) {
    // depth: GL near (z = -w) -> PICA -w, GL far (z = w) -> 0
    Mat4 fix = picaClipFix(false);
    float v[4];
    apply(fix, 0, 0, -1, 1, v);
    CHECK_NEAR(v[2], -1, 1e-6);
    apply(fix, 0, 0, 1, 1, v);
    CHECK_NEAR(v[2], 0, 1e-6);
    // screens: x' = y, y' = -x (a quarter turn keeps the winding)
    Mat4 rot = picaClipFix(true);
    apply(rot, 1, 0, 0, 1, v);
    CHECK_NEAR(v[0], 0, 1e-6); CHECK_NEAR(v[1], -1, 1e-6);
    apply(rot, 0, 1, 0, 1, v);
    CHECK_NEAR(v[0], 1, 1e-6); CHECK_NEAR(v[1], 0, 1e-6);
}

TEST(projection_analysis) {
    ProjInfo p = analyzeProjection(mat4Frustum(-1, 1, -1, 1, 0.5f, 50));
    CHECK(p.perspective);
    CHECK_NEAR(p.zNear, 0.5, 1e-4); CHECK_NEAR(p.zFar, 50, 1e-2);
    p = analyzeProjection(mat4Ortho(0, 1, 0, 1, 2, 20));
    CHECK(!p.perspective);
    CHECK_NEAR(p.zNear, 2, 1e-5); CHECK_NEAR(p.zFar, 20, 1e-4);
    p = analyzeProjection(Mat4::identity());  // ndc z = eye z: near plane at z = -1 (distance 1)
    CHECK(!p.perspective);
    CHECK_NEAR(p.zNear, 1, 1e-6); CHECK_NEAR(p.zFar, -1, 1e-6);
}

TEST(viewport_mapping_screens) {
    FbGeom top = {true, 240, 400, 1};
    GpuRect r = mapWindowRect(top, 0, 0, 400, 240);
    CHECK_EQ(r.x, 0); CHECK_EQ(r.y, 0); CHECK_EQ(r.w, 240); CHECK_EQ(r.h, 400);
    r = mapWindowRect(top, 0, 0, 16, 16);  // bottom-left corner of the screen
    CHECK_EQ(r.x, 0); CHECK_EQ(r.y, 384); CHECK_EQ(r.w, 16); CHECK_EQ(r.h, 16);
    FbGeom bottom = {true, 240, 320, 1};
    r = mapWindowRect(bottom, 240, 0, 80, 60);  // bottom-right
    CHECK_EQ(r.x, 0); CHECK_EQ(r.y, 0); CHECK_EQ(r.w, 60); CHECK_EQ(r.h, 80);
    FbGeom aa = {true, 480, 800, 2};
    r = mapWindowRect(aa, 0, 120, 200, 120);
    CHECK_EQ(r.x, 240); CHECK_EQ(r.y, 400); CHECK_EQ(r.w, 240); CHECK_EQ(r.h, 400);
    FbGeom tex = {false, 128, 64, 1};
    r = mapWindowRect(tex, 8, 4, 16, 32);
    CHECK_EQ(r.x, 8); CHECK_EQ(r.y, 4);
    GpuRect c = {-10, 50, 300, 400};
    CHECK(clampRect(&c, 240, 400));
    CHECK_EQ(c.x, 0); CHECK_EQ(c.w, 240); CHECK_EQ(c.h, 350);
    GpuRect e = {300, 0, 10, 10};
    CHECK(!clampRect(&e, 240, 400));
}
