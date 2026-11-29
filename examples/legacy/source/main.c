// GL 1.x features emulated on the PICA200: display lists and the accumulation buffer.
// Top screen: a lit, colored cube recorded once in a display list (glBegin / glNormal / glColor
// / glVertex, a material) and drawn three times with glCallList; a second list recorded from a
// glDrawArrays star (vertex data captured at compile time) and a third list calling the first
// one nested inside a matrix push / pop.
// Bottom screen: motion blur with the accumulation buffer: the spinning cube rendered at four
// sub-frame times, glAccum(GL_ACCUM, 0.25) after each, then glAccum(GL_RETURN, 1).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

static const float cubeV[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
static const int cubeF[6][4] = {{4, 5, 6, 7}, {1, 0, 3, 2}, {5, 1, 2, 6}, {0, 4, 7, 3}, {7, 6, 2, 3}, {0, 1, 5, 4}};
static const float cubeN[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
static const float faceCol[6][3] = {{1, 0.3f, 0.3f}, {0.3f, 1, 0.3f}, {0.3f, 0.4f, 1}, {1, 1, 0.3f}, {1, 0.3f, 1}, {0.3f, 1, 1}};

static void projection(float w) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustumf(-0.1f * w / 240, 0.1f * w / 240, -0.1f, 0.1f, 0.2f, 30);
    glMatrixMode(GL_MODELVIEW);
}

int main(void) {
    gl3dsInit();
    GLuint lists = glGenLists(3);
    // list 0: the cube
    glNewList(lists, GL_COMPILE);
    float spec[4] = {0.6f, 0.6f, 0.6f, 1};
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 20);
    glBegin(GL_QUADS);
    for (int f = 0; f < 6; f++) {
        glNormal3fv(cubeN[f]);
        glColor3fv(faceCol[f]);
        for (int k = 0; k < 4; k++) glVertex3fv(cubeV[cubeF[f][k]]);
    }
    glEnd();
    glEndList();
    // list 1: a star from client arrays (captured now)
    float star[12][3];
    unsigned char starCol[12][4];
    star[0][0] = star[0][1] = star[0][2] = 0;
    for (int i = 1; i < 12; i++) {
        float a = (i - 1) * 6.28318f / 10, r = (i & 1) ? 1.0f : 0.45f;
        star[i][0] = r * cosf(a); star[i][1] = r * sinf(a); star[i][2] = 0;
    }
    for (int i = 0; i < 12; i++) { starCol[i][0] = 255; starCol[i][1] = (unsigned char)(i ? 200 : 255); starCol[i][2] = (unsigned char)(i ? 40 : 200); starCol[i][3] = 255; }
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, star);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, starCol);
    glNewList(lists + 1, GL_COMPILE);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 12);
    glEndList();
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    // list 2: nested call inside push / pop
    glNewList(lists + 2, GL_COMPILE);
    glPushMatrix();
    glScalef(0.5f, 0.5f, 0.5f);
    glCallList(lists);
    glPopMatrix();
    glEndList();

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        // ---- top
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.1f, 0.1f, 0.13f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        projection(400);
        glLoadIdentity();
        float lp[4] = {0.4f, 0.8f, 1, 0};
        glLightfv(GL_LIGHT0, GL_POSITION, lp);
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_COLOR_MATERIAL);
        for (int i = 0; i < 3; i++) {
            glLoadIdentity();
            glTranslatef(-1.6f + i * 1.6f, 0.45f, -5);
            glRotatef(t * (30 + i * 15), 0.3f, 1, 0.2f);
            glScalef(0.5f, 0.5f, 0.5f);
            glCallList(lists);
        }
        glDisable(GL_LIGHTING);
        glDisable(GL_CULL_FACE);
        glLoadIdentity();
        glTranslatef(-1, -0.9f, -5);
        glRotatef(t * 60, 0, 0, 1);
        glScalef(0.6f, 0.6f, 0.6f);
        glCallList(lists + 1);
        glEnable(GL_LIGHTING);
        glEnable(GL_CULL_FACE);
        glLoadIdentity();
        glTranslatef(1, -0.9f, -5);
        glRotatef(t * 40, 1, 1, 0);
        glCallList(lists + 2);

        // ---- bottom: accumulation motion blur
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        projection(320);
        glClearAccum(0, 0, 0, 0);
        glClear(GL_ACCUM_BUFFER_BIT);
        for (int s = 0; s < 4; s++) {
            float ts = t + s * 0.02f;
            glClearColor(0.1f, 0.1f, 0.13f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glLoadIdentity();
            glTranslatef(1.6f * sinf(ts * 2), 0, -4);
            glRotatef(ts * 400, 0.2f, 1, 0.1f);
            glScalef(0.6f, 0.6f, 0.6f);
            glCallList(lists);
            glAccum(GL_ACCUM, 0.25f);
        }
        glAccum(GL_RETURN, 1.0f);
        glDisable(GL_COLOR_MATERIAL);
        glDisable(GL_LIGHTING);

        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
