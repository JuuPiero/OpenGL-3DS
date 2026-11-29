// Shadow maps with PICA shadow textures.
// Pass 1: the scene from a directional light (orthographic) into a GL_DEPTH_COMPONENT texture
// attached as GL_DEPTH_ATTACHMENT (the PICA shadow mode keeps the nearest depth per texel).
// Top screen: fixed pipeline, GL_EYE_LINEAR texgen (world coordinates) + texture matrix
// bias * light projection * light view, GL_TEXTURE_COMPARE_MODE on unit 0, lighting.
// Bottom screen: the same scene through a GLSL program (sampler2DShadow / shadow2D).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <string.h>
#include "shadow_g3ps.h"

static const float cubeV[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
static const int cubeF[6][4] = {{4, 5, 6, 7}, {1, 0, 3, 2}, {5, 1, 2, 6}, {0, 4, 7, 3}, {7, 6, 2, 3}, {0, 1, 5, 4}};
static const float cubeN[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
// 36 vertices of a cube + 6 of the ground: pos, normal, color
typedef struct { float p[3], n[3]; unsigned char c[4]; } V;
static V cube[36], ground[6];

static void lookAtM(float* m, const float* e, const float* c, const float* up) {
    float f[3] = {c[0] - e[0], c[1] - e[1], c[2] - e[2]};
    float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) f[i] /= fl;
    float s[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]};
    float sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    for (int i = 0; i < 3; i++) s[i] /= sl;
    float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
    float r[16] = {s[0], u[0], -f[0], 0, s[1], u[1], -f[1], 0, s[2], u[2], -f[2], 0,
                   -(s[0] * e[0] + s[1] * e[1] + s[2] * e[2]), -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]),
                   f[0] * e[0] + f[1] * e[1] + f[2] * e[2], 1};
    memcpy(m, r, sizeof(r));
}

static void drawArrays(const V* v, int n, float x, float y, float z, float angle, float scale) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(angle, 0, 1, 0);
    glScalef(scale, scale, scale);
    glVertexPointer(3, GL_FLOAT, sizeof(V), v->p);
    glNormalPointer(GL_FLOAT, sizeof(V), v->n);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(V), v->c);
    glDrawArrays(GL_TRIANGLES, 0, n);
    glPopMatrix();
}

static float t;
static void scene(void) {
    drawArrays(ground, 6, 0, 0, 0, 0, 1);
    drawArrays(cube, 36, 0, 0.55f, 0, t * 30, 0.5f);
    drawArrays(cube, 36, 1.2f * cosf(t), 0.3f, 1.2f * sinf(t), 0, 0.25f);
}

int main(void) {
    gl3dsInit();
    static const unsigned char cols[6][3] = {{230, 80, 60}, {60, 200, 90}, {80, 120, 230}, {230, 210, 60}, {200, 90, 220}, {80, 210, 220}};
    for (int f = 0, k = 0; f < 6; f++) {
        static const int tri[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; i++, k++) {
            memcpy(cube[k].p, cubeV[cubeF[f][tri[i]]], 12);
            memcpy(cube[k].n, cubeN[f], 12);
            cube[k].c[0] = cols[f][0]; cube[k].c[1] = cols[f][1]; cube[k].c[2] = cols[f][2]; cube[k].c[3] = 255;
        }
    }
    static const float gp[6][3] = {{-2, 0, -2}, {-2, 0, 2}, {2, 0, 2}, {-2, 0, -2}, {2, 0, 2}, {2, 0, -2}};
    for (int i = 0; i < 6; i++) {
        memcpy(ground[i].p, gp[i], 12);
        ground[i].n[0] = 0; ground[i].n[1] = 1; ground[i].n[2] = 0;
        ground[i].c[0] = 220; ground[i].c[1] = 220; ground[i].c[2] = 210; ground[i].c[3] = 255;
    }
    // shadow map
    GLuint shadowTex, fbo;
    glGenTextures(1, &shadowTex);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, 256, 256, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    GLuint sh[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
    glShaderBinary(2, sh, GL_SHADER_BINARY_GLSL_PICA_3DS, shadow_g3ps, (GLsizei)shadow_g3ps_size);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, sh[0]);
    glAttachShader(prog, sh[1]);
    glLinkProgram(prog);
    GLint uVP = glGetUniformLocation(prog, "u_viewProj"), uModel = glGetUniformLocation(prog, "u_model");
    GLint uShadow = glGetUniformLocation(prog, "u_shadowMat"), uLight = glGetUniformLocation(prog, "u_lightDir");
    GLint aPos = glGetAttribLocation(prog, "a_pos"), aNrm = glGetAttribLocation(prog, "a_normal"), aCol = glGetAttribLocation(prog, "a_color");

    static const float lightPos[3] = {2.0f, 4.0f, 1.5f}, origin[3] = {0, 0, 0}, up[3] = {0, 1, 0};
    float lightView[16];
    lookAtM(lightView, lightPos, origin, up);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- pass 1: shadow map from the light
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, 256, 256);
        glClear(GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(-3, 3, -3, 3, 1, 9);
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(lightView);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2, 600);
        scene();
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        float camEye[3] = {4.5f * cosf(t * 0.2f), 3.0f, 4.5f * sinf(t * 0.2f)}, camView[16];
        lookAtM(camView, camEye, origin, up);
        for (int screen = 0; screen < 2; screen++) {
            gl3dsSelectScreen(screen ? GL3DS_SCREEN_BOTTOM : GL3DS_SCREEN_TOP);
            float w = screen ? 320.0f : 400.0f;
            glViewport(0, 0, (GLsizei)w, 240);
            glClearColor(0.15f, 0.17f, 0.22f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glFrustumf(-0.1f * w / 240, 0.1f * w / 240, -0.1f, 0.1f, 0.2f, 30);
            float proj[16];
            glGetFloatv(GL_PROJECTION_MATRIX, proj);
            // shadow texture matrix: bias * light ortho * light view (world -> shadow map)
            glMatrixMode(GL_TEXTURE);
            glLoadIdentity();
            glTranslatef(0.5f, 0.5f, 0.5f);
            glScalef(0.5f, 0.5f, 0.5f);
            glOrthof(-3, 3, -3, 3, 1, 9);
            glMultMatrixf(lightView);
            float shadowMat[16];
            glGetFloatv(GL_TEXTURE_MATRIX, shadowMat);
            glMatrixMode(GL_MODELVIEW);
            glLoadMatrixf(camView);
            glBindTexture(GL_TEXTURE_2D, shadowTex);
            if (!screen) {
                // fixed pipeline: eye-linear texgen with identity planes given under the camera
                // view = world coordinates; the texture matrix maps them into the shadow map
                static const float sP[4] = {1, 0, 0, 0}, tP[4] = {0, 1, 0, 0}, rP[4] = {0, 0, 1, 0}, qP[4] = {0, 0, 0, 1};
                glTexGenfv(GL_S, GL_EYE_PLANE, sP);
                glTexGenfv(GL_T, GL_EYE_PLANE, tP);
                glTexGenfv(GL_R, GL_EYE_PLANE, rP);
                glTexGenfv(GL_Q, GL_EYE_PLANE, qP);
                for (GLenum c = GL_S; c <= GL_Q; c++) glTexGeni(c, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
                glEnable(GL_TEXTURE_GEN_S); glEnable(GL_TEXTURE_GEN_T); glEnable(GL_TEXTURE_GEN_R); glEnable(GL_TEXTURE_GEN_Q);
                glEnable(GL_TEXTURE_2D);
                glEnable(GL_LIGHTING);
                glEnable(GL_LIGHT0);
                glEnable(GL_COLOR_MATERIAL);
                float lp[4] = {lightPos[0], lightPos[1], lightPos[2], 0};
                glLightfv(GL_LIGHT0, GL_POSITION, lp);
                float amb[4] = {0.35f, 0.35f, 0.35f, 1};
                glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
                glEnableClientState(GL_NORMAL_ARRAY);
                glEnableClientState(GL_COLOR_ARRAY);
                scene();
                glDisableClientState(GL_COLOR_ARRAY);
                glDisableClientState(GL_NORMAL_ARRAY);
                glDisable(GL_LIGHTING);
                glDisable(GL_COLOR_MATERIAL);
                glDisable(GL_TEXTURE_2D);
                glDisable(GL_TEXTURE_GEN_S); glDisable(GL_TEXTURE_GEN_T); glDisable(GL_TEXTURE_GEN_R); glDisable(GL_TEXTURE_GEN_Q);
            } else {
                float vp[16];
                glMatrixMode(GL_PROJECTION);
                glMultMatrixf(camView);
                glGetFloatv(GL_PROJECTION_MATRIX, vp);
                glMatrixMode(GL_MODELVIEW);
                glUseProgram(prog);
                glUniformMatrix4fv(uVP, 1, GL_FALSE, vp);
                glUniformMatrix4fv(uShadow, 1, GL_FALSE, shadowMat);
                float l = sqrtf(lightPos[0] * lightPos[0] + lightPos[1] * lightPos[1] + lightPos[2] * lightPos[2]);
                glUniform3f(uLight, lightPos[0] / l, lightPos[1] / l, lightPos[2] / l);
                const struct { const V* v; int n; float x, y, z, a, s; } objs[3] = {
                    {ground, 6, 0, 0, 0, 0, 1}, {cube, 36, 0, 0.55f, 0, t * 30, 0.5f}, {cube, 36, 1.2f * cosf(t), 0.3f, 1.2f * sinf(t), 0, 0.25f}};
                for (int i = 0; i < 3; i++) {
                    glLoadIdentity();
                    glTranslatef(objs[i].x, objs[i].y, objs[i].z);
                    glRotatef(objs[i].a, 0, 1, 0);
                    glScalef(objs[i].s, objs[i].s, objs[i].s);
                    float model[16];
                    glGetFloatv(GL_MODELVIEW_MATRIX, model);
                    glUniformMatrix4fv(uModel, 1, GL_FALSE, model);
                    glEnableVertexAttribArray((GLuint)aPos);
                    glEnableVertexAttribArray((GLuint)aNrm);
                    glEnableVertexAttribArray((GLuint)aCol);
                    glVertexAttribPointer((GLuint)aPos, 3, GL_FLOAT, GL_FALSE, sizeof(V), objs[i].v->p);
                    glVertexAttribPointer((GLuint)aNrm, 3, GL_FLOAT, GL_FALSE, sizeof(V), objs[i].v->n);
                    glVertexAttribPointer((GLuint)aCol, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(V), objs[i].v->c);
                    glDrawArrays(GL_TRIANGLES, 0, objs[i].n);
                }
                glDisableVertexAttribArray((GLuint)aPos);
                glDisableVertexAttribArray((GLuint)aNrm);
                glDisableVertexAttribArray((GLuint)aCol);
                glUseProgram(0);
            }
            glMatrixMode(GL_TEXTURE);
            glLoadIdentity();
            glMatrixMode(GL_MODELVIEW);
        }
        glDisableClientState(GL_VERTEX_ARRAY);
        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
