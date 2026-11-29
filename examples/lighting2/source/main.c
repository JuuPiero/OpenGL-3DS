// Lighting extras.
// Top row (left to right): GL_SINGLE_COLOR vs GL_SEPARATE_SPECULAR_COLOR on a dark textured
// sphere (separate: the white highlight is added after the texture); GL_COLOR_MATERIAL
// GL_DIFFUSE with red vertex colors and a blue ambient material (the ambient stays blue);
// a light of intensity 2.5 (colors above 1: the combiners scale x4) next to intensity 1.
// Bottom: a sphere cut by GL_CLIP_PLANE0; a rotating open cylinder with two-sided lighting and
// a different GL_BACK material (inside orange, outside green: two passes); stencil written by
// glStencilOpSeparate (front faces 1, back faces 2) shown red / blue.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

#define SEG 20
static float sv[(SEG + 1) * (SEG + 1)][5];
static unsigned short si[SEG * SEG * 6];
static float cyl[(SEG + 1) * 2][6];

static void sphere(int tex) {
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, 20, sv);
    glNormalPointer(GL_FLOAT, 20, sv);
    if (tex) { glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, 20, &sv[0][3]); }
    glDrawElements(GL_TRIANGLES, SEG * SEG * 6, GL_UNSIGNED_SHORT, si);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

static void at(float x, float y, float z, float s) {
    glLoadIdentity();
    glTranslatef(x, y, z);
    glScalef(s, s, s);
}

int main(void) {
    gl3dsInit();
    for (int i = 0, v = 0; i <= SEG; i++)
        for (int j = 0; j <= SEG; j++, v++) {
            float th = i * 3.14159f / SEG, ph = j * 6.28318f / SEG;
            sv[v][0] = sinf(th) * cosf(ph); sv[v][1] = cosf(th); sv[v][2] = sinf(th) * sinf(ph);
            sv[v][3] = j * 4.0f / SEG; sv[v][4] = i * 2.0f / SEG;
        }
    for (int i = 0, k = 0; i < SEG; i++)
        for (int j = 0; j < SEG; j++) {
            unsigned short a = i * (SEG + 1) + j, b = a + SEG + 1;
            si[k++] = a; si[k++] = a + 1; si[k++] = b;
            si[k++] = b; si[k++] = a + 1; si[k++] = b + 1;
        }
    for (int j = 0; j <= SEG; j++) {
        float a = j * 6.28318f / SEG, c = cosf(a), s = sinf(a);
        float v0[6] = {c, -1, s, c, 0, s}, v1[6] = {c, 1, s, c, 0, s};
        for (int k = 0; k < 6; k++) { cyl[j * 2][k] = v0[k]; cyl[j * 2 + 1][k] = v1[k]; }
    }
    static unsigned char tex[16 * 16 * 3];
    for (int i = 0; i < 16 * 16; i++) {
        int on = ((i % 16) / 4 + (i / 16) / 4) & 1;
        tex[i * 3] = on ? 140 : 40; tex[i * 3 + 1] = on ? 40 : 20; tex[i * 3 + 2] = on ? 40 : 90;
    }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 16, 16, 0, GL_RGB, GL_UNSIGNED_BYTE, tex);

    float time = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        for (int screen = 0; screen < 2; screen++) {
            gl3dsSelectScreen(screen ? GL3DS_SCREEN_BOTTOM : GL3DS_SCREEN_TOP);
            float w = screen ? 320.0f : 400.0f;
            glViewport(0, 0, (GLsizei)w, 240);
            glClearColor(0.1f, 0.1f, 0.13f, 1);
            glClearStencil(0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glFrustumf(-0.1f * w / 240, 0.1f * w / 240, -0.1f, 0.1f, 0.2f, 30);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            float lp[4] = {0.5f, 0.6f, 1, 0};
            float white[4] = {1, 1, 1, 1}, spec[4] = {1, 1, 1, 1};
            glLightfv(GL_LIGHT0, GL_POSITION, lp);
            glLightfv(GL_LIGHT0, GL_DIFFUSE, white);
            glLightfv(GL_LIGHT0, GL_SPECULAR, white);
            glEnable(GL_LIGHTING);
            glEnable(GL_LIGHT0);
            glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spec);
            glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 24);
            float dif[4] = {0.8f, 0.8f, 0.8f, 1};
            glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
            if (!screen) {
                glEnable(GL_CULL_FACE);
                glEnable(GL_TEXTURE_2D);
                for (int k = 0; k < 2; k++) {
                    glLightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, k ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
                    at(-2.0f + k * 0.95f, 0.45f, -4.2f, 0.42f);
                    glRotatef(time * 30, 0, 1, 0);
                    sphere(1);
                }
                glLightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
                glDisable(GL_TEXTURE_2D);
                // color material diffuse: red vertex color, blue ambient material, strong ambient light
                float amb[4] = {0, 0, 0.9f, 1}, lamb[4] = {0.7f, 0.7f, 0.7f, 1}, noSpec[4] = {0, 0, 0, 1};
                glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, amb);
                glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, noSpec);
                glLightfv(GL_LIGHT0, GL_AMBIENT, lamb);
                glEnable(GL_COLOR_MATERIAL);
                glColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
                glColor3f(1, 0, 0);
                at(0.15f, 0.45f, -4.2f, 0.42f);
                sphere(0);
                glDisable(GL_COLOR_MATERIAL);
                float zero[4] = {0, 0, 0, 1}, defAmb[4] = {0.2f, 0.2f, 0.2f, 1};
                glLightfv(GL_LIGHT0, GL_AMBIENT, zero);
                glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, defAmb);
                // intensity 2.5 vs 1
                for (int k = 0; k < 2; k++) {
                    float bright[4] = {2.5f, 2.5f, 2.5f, 1};
                    glLightfv(GL_LIGHT0, GL_DIFFUSE, k ? bright : white);
                    float d2[4] = {0.35f, 0.3f, 0.25f, 1};
                    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, d2);
                    at(1.2f + k * 0.95f, 0.45f, -4.2f, 0.42f);
                    sphere(0);
                }
                glLightfv(GL_LIGHT0, GL_DIFFUSE, white);
                glDisable(GL_CULL_FACE);
            } else {
                // clip plane: keep y < 0.3 x (plane given in object space at the sphere)
                at(-1.25f, 0.4f, -3.6f, 0.6f);
                glRotatef(time * 40, 0, 1, 0);
                double eq[4] = {0.3, -1, 0, 0};
                glClipPlane(GL_CLIP_PLANE0, eq);
                glEnable(GL_CLIP_PLANE0);
                glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
                sphere(0);
                glDisable(GL_CLIP_PLANE0);
                // two-sided cylinder with a back material
                float green[4] = {0.2f, 0.85f, 0.3f, 1}, orange[4] = {1, 0.5f, 0.1f, 1};
                glMaterialfv(GL_FRONT, GL_DIFFUSE, green);
                glMaterialfv(GL_BACK, GL_DIFFUSE, orange);
                glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);
                at(0.3f, 0.4f, -3.6f, 0.5f);
                glRotatef(60 + 30 * sinf(time), 1, 0, 0);
                glRotatef(time * 30, 0, 1, 0);
                glEnableClientState(GL_VERTEX_ARRAY);
                glEnableClientState(GL_NORMAL_ARRAY);
                glVertexPointer(3, GL_FLOAT, 24, cyl);
                glNormalPointer(GL_FLOAT, 24, &cyl[0][3]);
                glFrontFace(GL_CW);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, (SEG + 1) * 2);
                glFrontFace(GL_CCW);
                glDisableClientState(GL_NORMAL_ARRAY);
                glDisableClientState(GL_VERTEX_ARRAY);
                glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_FALSE);
                glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, dif);
                glDisable(GL_LIGHTING);
                // separate stencil: front faces write 1, back faces 2
                glEnable(GL_STENCIL_TEST);
                glStencilFuncSeparate(GL_FRONT_AND_BACK, GL_ALWAYS, 0, 0xFF);
                glStencilOpSeparate(GL_FRONT, GL_KEEP, GL_KEEP, GL_REPLACE);
                glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, GL_INCR);
                glStencilFuncSeparate(GL_FRONT, GL_ALWAYS, 1, 0xFF);
                glStencilFuncSeparate(GL_BACK, GL_ALWAYS, 2, 0xFF);
                glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, GL_REPLACE);
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                glDisable(GL_DEPTH_TEST);
                at(1.6f, 0.4f, -3.6f, 0.6f);
                glRotatef(time * 50, 0, 1, 0);
                glBegin(GL_QUADS);
                glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(1, 1); glVertex2f(-1, 1);
                glEnd();
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
                glMatrixMode(GL_PROJECTION);
                glLoadIdentity();
                glMatrixMode(GL_MODELVIEW);
                glLoadIdentity();
                glStencilFunc(GL_EQUAL, 1, 0xFF);
                glColor3f(1, 0.2f, 0.2f);
                glRectf(-1, -1, 1, 1);
                glStencilFunc(GL_EQUAL, 2, 0xFF);
                glColor3f(0.2f, 0.4f, 1);
                glRectf(-1, -1, 1, 1);
                glDisable(GL_STENCIL_TEST);
            }
        }
        gl3dsSwapBuffers();
        time += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
