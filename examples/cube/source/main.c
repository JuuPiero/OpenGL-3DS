// Spinning textured cube with the fixed-function pipeline (client-side vertex arrays,
// glDrawArrays, mipmapped texture, depth test, back-face culling). The bottom screen checks
// window coordinates: a red square at the bottom-left, a green one at the top-right, a blue
// partial viewport in the top-left quarter and a yellow scissored clear at the bottom-right.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

static const float cubePos[] = {
    // +Z
    -1,-1, 1,  1,-1, 1,  1, 1, 1,  -1,-1, 1,  1, 1, 1, -1, 1, 1,
    // -Z
     1,-1,-1, -1,-1,-1, -1, 1,-1,   1,-1,-1, -1, 1,-1,  1, 1,-1,
    // +X
     1,-1, 1,  1,-1,-1,  1, 1,-1,   1,-1, 1,  1, 1,-1,  1, 1, 1,
    // -X
    -1,-1,-1, -1,-1, 1, -1, 1, 1,  -1,-1,-1, -1, 1, 1, -1, 1,-1,
    // +Y
    -1, 1, 1,  1, 1, 1,  1, 1,-1,  -1, 1, 1,  1, 1,-1, -1, 1,-1,
    // -Y
    -1,-1,-1,  1,-1,-1,  1,-1, 1,  -1,-1,-1,  1,-1, 1, -1,-1, 1,
};
static const float faceUV[] = {0,0, 1,0, 1,1, 0,0, 1,1, 0,1};
static float cubeUV[36 * 2];

// 64x64 texture: checkerboard, red grows with s, green with t (t = 0 is the first row).
static unsigned char texels[64 * 64 * 4];

static void makeTexture(void) {
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            unsigned char* p = &texels[(y * 64 + x) * 4];
            int check = ((x >> 3) ^ (y >> 3)) & 1;
            p[0] = (unsigned char)(x * 4);
            p[1] = (unsigned char)(y * 4);
            p[2] = check ? 255 : 64;
            p[3] = 255;
        }
}

static void square(float x, float y, float s) {
    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + s, y);
    glVertex2f(x + s, y + s);
    glVertex2f(x, y + s);
    glEnd();
}

int main(void) {
    gl3dsInit();
    for (int f = 0; f < 6; f++)
        for (int i = 0; i < 12; i++) cubeUV[f * 12 + i] = faceUV[i];
    makeTexture();

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glGenerateMipmap(GL_TEXTURE_2D);

    float angle = 30.0f;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- top screen: the cube
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.1f, 0.15f, 0.3f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.4f * 400.0f / 240.0f, 0.4f * 400.0f / 240.0f, -0.4f, 0.4f, 1.0f, 100.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0.0f, 0.0f, -5.0f);
        glRotatef(angle, 1.0f, 0.0f, 0.0f);
        glRotatef(angle * 0.7f, 0.0f, 1.0f, 0.0f);

        glEnable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, cubePos);
        glTexCoordPointer(2, GL_FLOAT, 0, cubeUV);
        glDrawArrays(GL_TRIANGLES, 0, 36);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisable(GL_TEXTURE_2D);

        // corner markers on the top screen (2D)
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 400, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor3f(1, 0, 0); square(0, 0, 16);
        glColor3f(0, 1, 0); square(384, 224, 16);

        // ---- bottom screen: window-coordinate checks
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.2f, 0.2f, 0.2f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 320, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor3f(1, 0, 0); square(0, 0, 40);
        glColor3f(0, 1, 0); square(280, 200, 40);
        // partial viewport: top-left quarter, filled with a blue full-viewport quad
        glViewport(0, 120, 160, 120);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 1, 0, 1, -1, 1);
        glColor3f(0.2f, 0.4f, 1.0f);
        glBegin(GL_TRIANGLE_FAN);
        glVertex2f(0.05f, 0.05f); glVertex2f(0.95f, 0.05f); glVertex2f(0.95f, 0.95f); glVertex2f(0.05f, 0.95f);
        glEnd();
        // scissored clear: bottom-right 80x60
        glEnable(GL_SCISSOR_TEST);
        glScissor(240, 0, 80, 60);
        glClearColor(1, 1, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);

        gl3dsSwapBuffers();
        angle += 1.0f;
    }
    glDeleteTextures(1, &tex);
    gl3dsExit();
    return 0;
}
