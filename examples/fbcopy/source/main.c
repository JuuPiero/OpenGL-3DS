// Framebuffer read-back and copies.
// Top screen: four colored corners (bottom-left red, bottom-right green, top-left blue,
// top-right white) read back with glReadPixels (results in the log), then glCopyTexSubImage2D
// copies the top screen's left part into a texture shown on the bottom screen (left square).
// Bottom screen (from the left): the copied texture; an FBO texture whose checker content was
// kept when it was attached, a triangle rendered over it and a patch uploaded with
// glTexSubImage2D into the render target; the same texture minified with mipmaps from
// glGenerateMipmap on the render target (4 sizes); a color renderbuffer FBO copied with
// glCopyTexImage2D (yellow disc on purple).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void logs(const char* s) { svcOutputDebugString(s, (int)strlen(s)); }

static void ortho(float w, float h) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void rect(float x0, float y0, float x1, float y1) {
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x0, y0);
    glTexCoord2f(1, 0); glVertex2f(x1, y0);
    glTexCoord2f(1, 1); glVertex2f(x1, y1);
    glTexCoord2f(0, 1); glVertex2f(x0, y1);
    glEnd();
}

static void disc(float cx, float cy, float r) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int i = 0; i <= 24; i++) glVertex2f(cx + r * cosf(i * 6.2831f / 24), cy + r * sinf(i * 6.2831f / 24));
    glEnd();
}

int main(void) {
    gl3dsInit();
    GLuint tex[4], fbo[2], rb;
    glGenTextures(4, tex);
    glGenFramebuffers(2, fbo);
    glGenRenderbuffers(1, &rb);
    // tex[0]: destination of glCopyTexSubImage2D (128 x 128)
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    // tex[1]: checker (CPU) then render target
    static unsigned char checker[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            unsigned char* p = &checker[(y * 64 + x) * 4];
            int on = ((x / 8) + (y / 8)) & 1;
            p[0] = on ? 230 : 60; p[1] = on ? 230 : 60; p[2] = on ? 230 : 60; p[3] = 255;
        }
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, checker);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[1], 0);
    // color renderbuffer FBO
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 64);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    int frame = 0;
    char line[512];
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- top: corners
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.2f, 0.2f, 0.2f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        ortho(400, 240);
        glDisable(GL_TEXTURE_2D);
        glColor3f(1, 0, 0); rect(0, 0, 60, 60);
        glColor3f(0, 1, 0); rect(340, 0, 400, 60);
        glColor3f(0, 0, 1); rect(0, 180, 60, 240);
        glColor3f(1, 1, 1); rect(340, 180, 400, 240);
        glColor3f(1, 0.6f, 0); disc(64, 64, 20);
        if (frame == 30) {
            unsigned char px[4][4];
            glReadPixels(10, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[0]);
            glReadPixels(390, 10, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[1]);
            glReadPixels(10, 230, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[2]);
            glReadPixels(390, 230, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px[3]);
            int ok = px[0][0] > 200 && px[0][1] < 50 && px[1][1] > 200 && px[1][0] < 50 && px[2][2] > 200 && px[2][0] < 50 &&
                     px[3][0] > 200 && px[3][1] > 200 && px[3][2] > 200;
            snprintf(line, sizeof(line), "fbcopy: readpixels %s BL %d,%d,%d BR %d,%d,%d TL %d,%d,%d TR %d,%d,%d; renderbuffer FBO status 0x%x",
                     ok ? "OK" : "WRONG", px[0][0], px[0][1], px[0][2], px[1][0], px[1][1], px[1][2], px[2][0], px[2][1], px[2][2], px[3][0],
                     px[3][1], px[3][2], st);
            logs(line);
        }
        // copy the screen's lower-left 128 x 128 into tex[0]
        glBindTexture(GL_TEXTURE_2D, tex[0]);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 128, 128);

        // ---- render into the FBO over the kept checker (once), patch with glTexSubImage2D
        if (frame == 0) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
            glViewport(0, 0, 64, 64);
            ortho(64, 64);
            glColor3f(1, 0.2f, 0.2f);
            glBegin(GL_TRIANGLES);
            glVertex2f(8, 8); glVertex2f(56, 8); glVertex2f(32, 50);
            glEnd();
            static unsigned char patch[16 * 16 * 4];
            for (int i = 0; i < 16 * 16; i++) { patch[i * 4] = 40; patch[i * 4 + 1] = 120; patch[i * 4 + 2] = 255; patch[i * 4 + 3] = 255; }
            glBindTexture(GL_TEXTURE_2D, tex[1]);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 44, 44, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, patch);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glGenerateMipmap(GL_TEXTURE_2D);
            // renderbuffer FBO: yellow disc on purple, copied into tex[2]
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
            glViewport(0, 0, 64, 64);
            glClearColor(0.4f, 0.1f, 0.5f, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ortho(64, 64);
            glColor3f(1, 0.9f, 0.1f);
            disc(32, 32, 22);
            glBindTexture(GL_TEXTURE_2D, tex[2]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 64, 64, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        // ---- bottom: results
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.15f, 0.15f, 0.18f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        ortho(320, 240);
        glEnable(GL_TEXTURE_2D);
        glColor3f(1, 1, 1);
        glBindTexture(GL_TEXTURE_2D, tex[0]);
        rect(8, 120, 108, 220);
        glBindTexture(GL_TEXTURE_2D, tex[1]);
        rect(116, 120, 216, 220);
        float x = 224;
        for (int s = 64; s >= 8; s /= 2) { rect(x, 160, x + s * 0.6f, 160 + s * 0.6f); x += s * 0.6f + 4; }
        glBindTexture(GL_TEXTURE_2D, tex[2]);
        rect(116, 10, 216, 110);
        glDisable(GL_TEXTURE_2D);

        gl3dsSwapBuffers();
        frame++;
    }
    gl3dsExit();
    return 0;
}
