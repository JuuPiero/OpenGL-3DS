// Cube maps (PICA texture unit 0).
// Bottom screen: the six faces viewed head-on (texcoords = positions), each camera oriented so
// that GL's face convention puts the image's first row at the top and its first column at the
// left: every face must show its big marker top-left and its small marker top-right
// (+X red, -X dark red, +Y green, -Y dark green, +Z blue, -Z dark blue).
// Top screen: a GLSL program (baked) with a reflection vector -> textureCube on a sphere, and a
// fixed-function cube with explicit 3D texture coordinates.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <string.h>
#include "envmap_g3ps.h"

static const float faceColor[6][3] = {{1, 0.2f, 0.2f}, {0.5f, 0.05f, 0.05f}, {0.2f, 1, 0.2f}, {0.05f, 0.5f, 0.05f}, {0.3f, 0.4f, 1}, {0.05f, 0.05f, 0.5f}};

static void makeFace(int f, unsigned char* img) {
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            unsigned char* p = &img[(y * 64 + x) * 3];
            float k = 0.6f + 0.4f * (float)((x / 8 + y / 8) & 1);
            int big = x < 20 && y < 20, small = x >= 52 && y < 12;
            for (int c = 0; c < 3; c++) p[c] = (unsigned char)(255 * faceColor[f][c] * k);
            if (big || small) p[0] = p[1] = p[2] = 255;
        }
}

static void lookAt(float ex, float ey, float ez, float ux, float uy, float uz) {
    // camera at e looking at the origin
    float f[3] = {-ex, -ey, -ez};
    float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) f[i] /= fl;
    float s[3] = {f[1] * uz - f[2] * uy, f[2] * ux - f[0] * uz, f[0] * uy - f[1] * ux};
    float sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    for (int i = 0; i < 3; i++) s[i] /= sl;
    float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
    float m[16] = {s[0], u[0], -f[0], 0, s[1], u[1], -f[1], 0, s[2], u[2], -f[2], 0, 0, 0, 0, 1};
    glLoadMatrixf(m);
    glTranslatef(-ex, -ey, -ez);
}

static const float cubeV[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
static const unsigned short cubeQ[24] = {4, 5, 6, 7, 1, 0, 3, 2, 5, 1, 2, 6, 0, 4, 7, 3, 7, 6, 2, 3, 0, 1, 5, 4};

#define SEG 24
static float sphereV[(SEG + 1) * (SEG + 1)][6];
static unsigned short sphereI[SEG * SEG * 6];

int main(void) {
    gl3dsInit();
    static unsigned char img[64 * 64 * 3];
    GLuint cube;
    glGenTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    for (int f = 0; f < 6; f++) {
        makeFace(f, img);
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
    }
    for (int i = 0, v = 0; i <= SEG; i++)
        for (int j = 0; j <= SEG; j++, v++) {
            float th = i * 3.14159f / SEG, ph = j * 6.28318f / SEG;
            float x = sinf(th) * cosf(ph), y = cosf(th), z = sinf(th) * sinf(ph);
            sphereV[v][0] = x; sphereV[v][1] = y; sphereV[v][2] = z;
            sphereV[v][3] = x; sphereV[v][4] = y; sphereV[v][5] = z;
        }
    for (int i = 0, k = 0; i < SEG; i++)
        for (int j = 0; j < SEG; j++) {
            unsigned short a = i * (SEG + 1) + j, b = a + SEG + 1;
            sphereI[k++] = a; sphereI[k++] = a + 1; sphereI[k++] = b;
            sphereI[k++] = b; sphereI[k++] = a + 1; sphereI[k++] = b + 1;
        }
    GLuint shaders[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
    glShaderBinary(2, shaders, GL_SHADER_BINARY_GLSL_PICA_3DS, envmap_g3ps, (GLsizei)envmap_g3ps_size);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, shaders[0]);
    glAttachShader(prog, shaders[1]);
    glLinkProgram(prog);
    GLint uProj = glGetUniformLocation(prog, "u_proj"), uMv = glGetUniformLocation(prog, "u_mv");
    GLint aPos = glGetAttribLocation(prog, "a_pos"), aNrm = glGetAttribLocation(prog, "a_normal");

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- top: GLSL reflective sphere + fixed-function cube with 3D texcoords
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.1f, 0.1f, 0.12f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f * 400 / 240, 0.1f * 400 / 240, -0.1f, 0.1f, 0.2f, 30);
        float proj[16], mv[16];
        glGetFloatv(GL_PROJECTION_MATRIX, proj);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(-1.2f, 0, -4);
        glRotatef(t * 20, 0, 1, 0);
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        glUseProgram(prog);
        glUniformMatrix4fv(uProj, 1, GL_FALSE, proj);
        glUniformMatrix4fv(uMv, 1, GL_FALSE, mv);
        glEnableVertexAttribArray((GLuint)aPos);
        glVertexAttribPointer((GLuint)aPos, 3, GL_FLOAT, GL_FALSE, 24, &sphereV[0][0]);
        glEnableVertexAttribArray((GLuint)aNrm);
        glVertexAttribPointer((GLuint)aNrm, 3, GL_FLOAT, GL_FALSE, 24, &sphereV[0][3]);
        glDrawElements(GL_TRIANGLES, SEG * SEG * 6, GL_UNSIGNED_SHORT, sphereI);
        glDisableVertexAttribArray((GLuint)aPos);
        glDisableVertexAttribArray((GLuint)aNrm);
        glUseProgram(0);

        glLoadIdentity();
        glTranslatef(1.3f, 0, -4.5f);
        glRotatef(t * 30, 0.4f, 1, 0.2f);
        glScalef(0.8f, 0.8f, 0.8f);
        glEnable(GL_TEXTURE_CUBE_MAP);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, cubeV);
        glTexCoordPointer(3, GL_FLOAT, 0, cubeV);
        glColor3f(1, 1, 1);
        glDrawElements(GL_QUADS, 24, GL_UNSIGNED_SHORT, cubeQ);

        // ---- bottom: the six faces head-on
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.2f, 0.2f, 0.2f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_CULL_FACE);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f, 0.1f, -0.1f, 0.1f, 0.2f, 10);
        glMatrixMode(GL_MODELVIEW);
        static const float cam[6][6] = {
            {3, 0, 0, 0, 1, 0}, {-3, 0, 0, 0, 1, 0}, {0, 3, 0, 0, 0, -1}, {0, -3, 0, 0, 0, 1}, {0, 0, 3, 0, 1, 0}, {0, 0, -3, 0, 1, 0},
        };
        for (int f = 0; f < 6; f++) {
            glViewport(10 + (f % 3) * 103, 125 - (f / 3) * 115, 95, 95);
            lookAt(cam[f][0], cam[f][1], cam[f][2], cam[f][3], cam[f][4], cam[f][5]);
            glDrawElements(GL_QUADS, 24, GL_UNSIGNED_SHORT, cubeQ);
        }
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisable(GL_TEXTURE_CUBE_MAP);

        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
