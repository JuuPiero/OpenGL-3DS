// Texture coordinate generation in the fixed pipeline (glTexGen).
// Top: left sphere GL_SPHERE_MAP with a "studio" sphere-map texture, right sphere
// GL_REFLECTION_MAP + a cube map (OES_texture_cube_map style, GL_TEXTURE_GEN_STR_OES), both lit.
// Bottom: left GL_OBJECT_LINEAR stripes (s = y: contour lines that turn with the object),
// right GL_EYE_LINEAR stripes (s = eye y: horizontal bands fixed on the screen), and a
// GL_NORMAL_MAP lookup in the middle.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

#define SEG 24
static float sv[(SEG + 1) * (SEG + 1)][3];
static unsigned short si[SEG * SEG * 6];

static void sphere(void) {
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, sv);
    glNormalPointer(GL_FLOAT, 0, sv);
    glDrawElements(GL_TRIANGLES, SEG * SEG * 6, GL_UNSIGNED_SHORT, si);
    glDisableClientState(GL_NORMAL_ARRAY);
}

int main(void) {
    gl3dsInit();
    for (int i = 0, v = 0; i <= SEG; i++)
        for (int j = 0; j <= SEG; j++, v++) {
            float th = i * 3.14159f / SEG, ph = j * 6.28318f / SEG;
            sv[v][0] = sinf(th) * cosf(ph); sv[v][1] = cosf(th); sv[v][2] = sinf(th) * sinf(ph);
        }
    for (int i = 0, k = 0; i < SEG; i++)
        for (int j = 0; j < SEG; j++) {
            unsigned short a = i * (SEG + 1) + j, b = a + SEG + 1;
            si[k++] = a; si[k++] = a + 1; si[k++] = b;      // counter-clockwise seen from outside
            si[k++] = b; si[k++] = a + 1; si[k++] = b + 1;
        }
    // sphere-map texture: a bright window + horizon on a dark ball
    static unsigned char sm[64 * 64 * 3], stripes[8 * 32 * 3], cubeImg[32 * 32 * 3];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 32, dy = (y - 31.5f) / 32;
            unsigned char* p = &sm[(y * 64 + x) * 3];
            int win = dx > -0.6f && dx < -0.1f && dy > 0.1f && dy < 0.6f;
            float horizon = dy < 0 ? 0.25f : 0.55f;
            p[0] = win ? 255 : (unsigned char)(255 * horizon * 0.8f);
            p[1] = win ? 250 : (unsigned char)(255 * horizon * 0.9f);
            p[2] = win ? 220 : (unsigned char)(255 * horizon);
        }
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 32; x++) {
            unsigned char* p = &stripes[(y * 32 + x) * 3];
            int on = (x / 4) & 1;
            p[0] = on ? 250 : 40; p[1] = on ? 200 : 40; p[2] = on ? 60 : 90;
        }
    GLuint tex[3];
    glGenTextures(3, tex);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, sm);
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 32, 8, 0, GL_RGB, GL_UNSIGNED_BYTE, stripes);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex[2]);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    static const unsigned char faceCol[6][3] = {{230, 80, 60}, {120, 30, 20}, {120, 200, 255}, {60, 50, 40}, {80, 120, 230}, {30, 40, 110}};
    for (int f = 0; f < 6; f++) {
        for (int i = 0; i < 32 * 32; i++) {
            int x = i % 32, y = i / 32, chk = ((x / 8) + (y / 8)) & 1;
            for (int c = 0; c < 3; c++) cubeImg[i * 3 + c] = (unsigned char)(faceCol[f][c] * (chk ? 1.0f : 0.7f));
        }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGB, 32, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, cubeImg);
    }

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        for (int screen = 0; screen < 2; screen++) {
            gl3dsSelectScreen(screen ? GL3DS_SCREEN_BOTTOM : GL3DS_SCREEN_TOP);
            float w = screen ? 320.0f : 400.0f;
            glViewport(0, 0, (GLsizei)w, 240);
            glClearColor(0.12f, 0.12f, 0.15f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_CULL_FACE);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glFrustumf(-0.1f * w / 240, 0.1f * w / 240, -0.1f, 0.1f, 0.2f, 30);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            float lp[4] = {0.4f, 1, 1, 0};
            glLightfv(GL_LIGHT0, GL_POSITION, lp);
            glColor3f(1, 1, 1);
            if (!screen) {
                glEnable(GL_LIGHTING);
                glEnable(GL_LIGHT0);
                // sphere map
                glLoadIdentity();
                glTranslatef(-1.15f, 0, -3.6f);
                glRotatef(t * 25, 0, 1, 0);
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, tex[0]);
                glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
                glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_SPHERE_MAP);
                glEnable(GL_TEXTURE_GEN_S);
                glEnable(GL_TEXTURE_GEN_T);
                sphere();
                glDisable(GL_TEXTURE_GEN_S);
                glDisable(GL_TEXTURE_GEN_T);
                glDisable(GL_TEXTURE_2D);
                // reflection map + cube map
                glLoadIdentity();
                glTranslatef(1.15f, 0, -3.6f);
                glRotatef(t * 25, 0, 1, 0);
                glEnable(GL_TEXTURE_CUBE_MAP);
                glTexGeniOES(GL_TEXTURE_GEN_STR_OES, GL_TEXTURE_GEN_MODE_OES, GL_REFLECTION_MAP_OES);
                glEnable(GL_TEXTURE_GEN_STR_OES);
                sphere();
                glDisable(GL_TEXTURE_GEN_STR_OES);
                glDisable(GL_TEXTURE_CUBE_MAP);
                glDisable(GL_LIGHTING);
            } else {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, tex[1]);
                // object-linear: s = 0.6 y (stripes follow the object)
                float objPlane[4] = {0, 0.6f, 0, 0};
                glLoadIdentity();
                glTranslatef(-1.2f, 0, -4.2f);
                glRotatef(t * 40, 0, 0, 1);
                glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
                glTexGenfv(GL_S, GL_OBJECT_PLANE, objPlane);
                glEnable(GL_TEXTURE_GEN_S);
                sphere();
                // eye-linear: plane given with an identity modelview: bands fixed in eye space
                glLoadIdentity();
                float eyePlane[4] = {0, 0.6f, 0, 0};
                glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
                glTexGenfv(GL_S, GL_EYE_PLANE, eyePlane);
                glTranslatef(1.2f, 0, -4.2f);
                glRotatef(t * 40, 0, 0, 1);
                sphere();
                glDisable(GL_TEXTURE_GEN_S);
                glDisable(GL_TEXTURE_2D);
                // normal map lookup (cube map indexed by the eye-space normal)
                glLoadIdentity();
                glTranslatef(0, 0.9f, -4.2f);
                glScalef(0.5f, 0.5f, 0.5f);
                glEnable(GL_TEXTURE_CUBE_MAP);
                glTexGeniOES(GL_TEXTURE_GEN_STR_OES, GL_TEXTURE_GEN_MODE_OES, GL_NORMAL_MAP_OES);
                glEnable(GL_TEXTURE_GEN_STR_OES);
                sphere();
                glDisable(GL_TEXTURE_GEN_STR_OES);
                glDisable(GL_TEXTURE_CUBE_MAP);
            }
            glDisableClientState(GL_VERTEX_ARRAY);
        }
        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
