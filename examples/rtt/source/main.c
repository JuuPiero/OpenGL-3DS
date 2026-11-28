// Render to texture: a framebuffer object with a 128x128 RGBA8 color texture and a 24-bit
// depth renderbuffer. Each frame a spinning cube is drawn into the texture (with a red marker
// in the FBO's bottom-left corner and a green one in its top-right corner), then the texture
// is used on a cube on the top screen and on a flat quad on the bottom screen (texture
// coordinate (0,0) at the quad's bottom-left: the red marker must show there).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <stdio.h>

static const float cubePos[] = {
    -1,-1, 1,  1,-1, 1,  1, 1, 1, -1, 1, 1,   1,-1,-1, -1,-1,-1, -1, 1,-1,  1, 1,-1,
     1,-1, 1,  1,-1,-1,  1, 1,-1,  1, 1, 1,  -1,-1,-1, -1,-1, 1, -1, 1, 1, -1, 1,-1,
    -1, 1, 1,  1, 1, 1,  1, 1,-1, -1, 1,-1,  -1,-1,-1,  1,-1,-1,  1,-1, 1, -1,-1, 1,
};
static unsigned char cubeCol[24 * 4];
static float cubeUV[24 * 2];

static void square(float x, float y, float s) {
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + s, y); glVertex2f(x + s, y + s); glVertex2f(x, y + s);
    glEnd();
}

int main(void) {
    gl3dsInit();
    static const unsigned char faceCol[6][3] = {{230, 60, 60}, {60, 200, 60}, {60, 90, 230}, {230, 200, 50}, {200, 60, 200}, {60, 200, 200}};
    static const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    for (int f = 0; f < 6; f++)
        for (int v = 0; v < 4; v++) {
            for (int c = 0; c < 3; c++) cubeCol[(f * 4 + v) * 4 + c] = faceCol[f][c];
            cubeCol[(f * 4 + v) * 4 + 3] = 255;
            cubeUV[(f * 4 + v) * 2 + 0] = uv[v * 2];
            cubeUV[(f * 4 + v) * 2 + 1] = uv[v * 2 + 1];
        }

    GLuint tex, fbo, depth;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 128, 128);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- pass 1: into the texture
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, 128, 128);
        glClearColor(0.15f, 0.15f, 0.2f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glDisable(GL_TEXTURE_2D);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f, 0.1f, -0.1f, 0.1f, 0.2f, 20.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, 0, -4.0f);
        glRotatef(t * 60, 1, 1, 0);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, cubePos);
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, cubeCol);
        glDrawArrays(GL_QUADS, 0, 24);
        glDisableClientState(GL_COLOR_ARRAY);
        // orientation markers in window coordinates of the FBO
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 128, 0, 128, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor3f(1, 0, 0); square(0, 0, 24);
        glColor3f(0, 1, 0); square(104, 104, 24);

        // ---- pass 2: top screen, textured cube
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.3f, 0.3f, 0.35f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f * 400 / 240, 0.1f * 400 / 240, -0.1f, 0.1f, 0.2f, 20.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, 0, -4.5f);
        glRotatef(-t * 25, 0, 1, 0);
        glRotatef(20, 1, 0, 0);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, 0, cubeUV);
        glDrawArrays(GL_QUADS, 0, 24);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);

        // ---- bottom screen: the texture on a flat quad, (0,0) at its bottom-left
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.1f, 0.1f, 0.1f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 320, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(60, 20);
        glTexCoord2f(1, 0); glVertex2f(260, 20);
        glTexCoord2f(1, 1); glVertex2f(260, 220);
        glTexCoord2f(0, 1); glVertex2f(60, 220);
        glEnd();
        glDisable(GL_TEXTURE_2D);
        // status: a green square when the FBO was complete, red otherwise
        if (status == GL_FRAMEBUFFER_COMPLETE) glColor3f(0, 1, 0); else glColor3f(1, 0, 0);
        square(4, 4, 12);

        gl3dsSwapBuffers();
        t += 0.02f;
    }
    glDeleteFramebuffers(1, &fbo);
    glDeleteRenderbuffers(1, &depth);
    glDeleteTextures(1, &tex);
    gl3dsExit();
    return 0;
}
