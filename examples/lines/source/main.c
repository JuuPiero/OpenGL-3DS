// Points, lines and the other rasterizer features the PICA200 lacks, in the fixed pipeline.
// Top screen: a lit wireframe cube (glPolygonMode GL_LINE) next to a flat-shaded filled cube
// (GL_FLAT), a decal on a tilted plane with a slope polygon offset (left half: offset on, right
// half: off -> z-fighting), line widths 1..6, a stippled sine strip, a line loop.
// Bottom screen: point sizes 1..12, point sprites (GL_COORD_REPLACE) with a disc texture,
// smooth vs flat triangles, glPolygonMode(GL_POINT).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <string.h>

static const float cubeV[8][3] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
static const int cubeF[6][4] = {{4, 5, 6, 7}, {1, 0, 3, 2}, {5, 1, 2, 6}, {0, 4, 7, 3}, {7, 6, 2, 3}, {0, 1, 5, 4}};
static const float cubeN[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
static const float faceCol[6][3] = {{1, 0.3f, 0.3f}, {0.3f, 1, 0.3f}, {0.3f, 0.3f, 1}, {1, 1, 0.3f}, {1, 0.3f, 1}, {0.3f, 1, 1}};

static void cube(int colorPerVertex) {
    glBegin(GL_QUADS);
    for (int f = 0; f < 6; f++) {
        glNormal3fv(cubeN[f]);
        for (int k = 0; k < 4; k++) {
            if (colorPerVertex) glColor3f(faceCol[(f + k) % 6][0], faceCol[(f + k) % 6][1], faceCol[(f + k) % 6][2]);
            else glColor3fv(faceCol[f]);
            glVertex3fv(cubeV[cubeF[f][k]]);
        }
    }
    glEnd();
}

static void ortho2D(float w, float h) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

int main(void) {
    gl3dsInit();
    // disc texture for the point sprites
    static unsigned char disc[32 * 32 * 4];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float dx = (x - 15.5f) / 16, dy = (y - 15.5f) / 16, d = sqrtf(dx * dx + dy * dy);
            unsigned char* p = &disc[(y * 32 + x) * 4];
            p[0] = 255; p[1] = (unsigned char)(255 - 200 * d); p[2] = (unsigned char)(80 + 100 * d);
            p[3] = d < 1 ? 255 : 0;
        }
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, disc);

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ================================================================ top screen
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.08f, 0.09f, 0.12f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f * 400 / 240, 0.1f * 400 / 240, -0.1f, 0.1f, 0.2f, 30);
        glMatrixMode(GL_MODELVIEW);

        // lit wireframe cube
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_COLOR_MATERIAL);
        float lp[4] = {0.5f, 1, 1, 0};
        glLoadIdentity();
        glLightfv(GL_LIGHT0, GL_POSITION, lp);
        glTranslatef(-1.7f, 0.55f, -5);
        glRotatef(t * 40, 0.3f, 1, 0.2f);
        glScalef(0.6f, 0.6f, 0.6f);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        glLineWidth(2);
        cube(0);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        // flat-shaded cube (per-vertex colors: GL_FLAT takes the last vertex of each quad)
        glLoadIdentity();
        glTranslatef(0, 0.55f, -5);
        glRotatef(t * 30, 1, 0.4f, 0);
        glScalef(0.6f, 0.6f, 0.6f);
        glShadeModel(GL_FLAT);
        glEnable(GL_CULL_FACE);
        cube(1);
        glDisable(GL_CULL_FACE);
        glShadeModel(GL_SMOOTH);
        glDisable(GL_LIGHTING);
        glDisable(GL_COLOR_MATERIAL);

        // tilted plane + decal (left: slope offset, right: none)
        glLoadIdentity();
        glTranslatef(1.6f, 0.4f, -5);
        glRotatef(-70, 1, 0, 0);
        glRotatef(25, 0, 0, 1);
        glColor3f(0.25f, 0.45f, 0.75f);
        glBegin(GL_QUADS);
        glVertex3f(-1, -1, 0); glVertex3f(1, -1, 0); glVertex3f(1, 1, 0); glVertex3f(-1, 1, 0);
        glEnd();
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -1.0f);
        glColor3f(1, 0.85f, 0.2f);
        glBegin(GL_QUADS);
        glVertex3f(-0.8f, -0.5f, 0); glVertex3f(-0.05f, -0.5f, 0); glVertex3f(-0.05f, 0.5f, 0); glVertex3f(-0.8f, 0.5f, 0);
        glEnd();
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBegin(GL_QUADS);
        glVertex3f(0.05f, -0.5f, 0); glVertex3f(0.8f, -0.5f, 0); glVertex3f(0.8f, 0.5f, 0); glVertex3f(0.05f, 0.5f, 0);
        glEnd();

        // 2D lines
        glDisable(GL_DEPTH_TEST);
        ortho2D(400, 240);
        for (int i = 0; i < 6; i++) {
            glLineWidth((float)(i + 1));
            glColor3f(0.4f + i * 0.1f, 1 - i * 0.12f, 0.5f);
            glBegin(GL_LINES);
            glVertex2f(10, 10 + i * 14.0f);
            glVertex2f(120, 20 + i * 14.0f);
            glEnd();
        }
        glLineWidth(2);
        glEnable(GL_LINE_STIPPLE);
        glLineStipple(2, 0x0F0F);
        glColor3f(1, 1, 1);
        glBegin(GL_LINE_STRIP);
        for (int i = 0; i <= 40; i++) glVertex2f(140 + i * 3.0f, 45 + 25 * sinf(i * 0.3f + t * 3));
        glEnd();
        glDisable(GL_LINE_STIPPLE);
        glLineWidth(3);
        glColor3f(1, 0.4f, 0.2f);
        glBegin(GL_LINE_LOOP);
        for (int i = 0; i < 7; i++) glVertex2f(330 + 40 * cosf(i * 6.2831f / 7 + t), 45 + 35 * sinf(i * 6.2831f / 7 + t));
        glEnd();

        // ================================================================ bottom screen
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.12f, 0.12f, 0.14f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        ortho2D(320, 240);
        // point sizes
        glBegin(GL_POINTS);
        glEnd();
        for (int i = 0; i < 8; i++) {
            glPointSize((float)(1 + i * 1.5f));
            glColor3f(1, 0.3f + i * 0.09f, 0.2f);
            glBegin(GL_POINTS);
            glVertex2f(20 + i * 35.0f, 215);
            glEnd();
        }
        // point sprites
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_POINT_SPRITE);
        glTexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_TRUE);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.5f);
        glPointSize(28);
        glColor3f(1, 1, 1);
        glBegin(GL_POINTS);
        for (int i = 0; i < 6; i++) glVertex2f(30 + i * 52.0f, 165 + 12 * sinf(t * 2 + i));
        glEnd();
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_POINT_SPRITE);
        glDisable(GL_TEXTURE_2D);
        // smooth vs flat
        for (int k = 0; k < 2; k++) {
            glShadeModel(k ? GL_FLAT : GL_SMOOTH);
            float x0 = 20 + k * 100.0f;
            glBegin(GL_TRIANGLES);
            glColor3f(1, 0, 0); glVertex2f(x0, 20);
            glColor3f(0, 1, 0); glVertex2f(x0 + 80, 20);
            glColor3f(0, 0, 1); glVertex2f(x0 + 40, 110);
            glEnd();
        }
        glShadeModel(GL_SMOOTH);
        // polygon mode points
        glPolygonMode(GL_FRONT_AND_BACK, GL_POINT);
        glPointSize(5);
        glColor3f(0.9f, 0.9f, 0.3f);
        glBegin(GL_TRIANGLE_FAN);
        glVertex2f(265, 65);
        for (int i = 0; i <= 8; i++) glVertex2f(265 + 40 * cosf(i * 0.785f + t), 65 + 40 * sinf(i * 0.785f + t));
        glEnd();
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
