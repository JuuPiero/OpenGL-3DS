// Immediate mode (glBegin / glEnd) + blending, alpha test, stencil, logic op.
// Top screen, left to right:
//   - a vertex-colored background (GL_QUADS)
//   - three overlapping translucent triangles (SRC_ALPHA, ONE_MINUS_SRC_ALPHA)
//   - additive discs (GL_ONE, GL_ONE) drawn as GL_TRIANGLE_FAN
//   - a GL_QUAD_STRIP ribbon
//   - an alpha-tested texture (GL_ALPHA texture, GL_GREATER 0.5) on a white quad
//   - a stencil star: stripes drawn only inside it
// Bottom screen: blend equations (GL_FUNC_ADD / SUBTRACT / REVERSE_SUBTRACT / MIN / MAX) on
// a gray background, a constant-color blend (green) and a GL_XOR logic-op rectangle.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

static void quad(float x, float y, float w, float h) {
    glBegin(GL_QUADS);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}

static void disc(float cx, float cy, float r) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(cx, cy);
    for (int i = 0; i <= 24; i++) {
        float a = 2.0f * (float)M_PI * i / 24;
        glVertex2f(cx + r * cosf(a), cy + r * sinf(a));
    }
    glEnd();
}

static void ortho(float w, float h) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

int main() {
    gl3dsInit();

    // alpha texture: a ring
    static unsigned char ring[32 * 32];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float dx = x - 15.5f, dy = y - 15.5f, d = sqrtf(dx * dx + dy * dy);
            ring[y * 32 + x] = (unsigned char)(d > 8 && d < 14 ? 255 : (d < 5 ? 160 : 40));
        }
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 32, 32, 0, GL_ALPHA, GL_UNSIGNED_BYTE, ring);

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0, 0, 0, 1);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        ortho(400, 240);

        // background gradient
        glBegin(GL_QUADS);
        glColor3f(0.1f, 0.1f, 0.3f); glVertex2f(0, 0);
        glColor3f(0.1f, 0.3f, 0.3f); glVertex2f(400, 0);
        glColor3f(0.3f, 0.1f, 0.3f); glVertex2f(400, 240);
        glColor3f(0.3f, 0.3f, 0.1f); glVertex2f(0, 240);
        glEnd();

        // translucent triangles
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        static const float tc[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int i = 0; i < 3; i++) {
            glColor4f(tc[i][0], tc[i][1], tc[i][2], 0.6f);
            float ox = 20 + i * 25.0f, oy = 130 + i * 15.0f;
            glBegin(GL_TRIANGLES);
            glVertex2f(ox, oy); glVertex2f(ox + 80, oy); glVertex2f(ox + 40, oy + 70);
            glEnd();
        }

        // additive discs
        glBlendFunc(GL_ONE, GL_ONE);
        glColor4f(0.6f, 0.1f, 0.1f, 1); disc(200, 185, 30);
        glColor4f(0.1f, 0.6f, 0.1f, 1); disc(225, 185, 30);
        glColor4f(0.1f, 0.1f, 0.6f, 1); disc(212, 162, 30);
        glDisable(GL_BLEND);

        // quad strip ribbon
        glBegin(GL_QUAD_STRIP);
        for (int i = 0; i <= 16; i++) {
            float x = 280 + i * 7.0f, y = 170 + 15 * sinf(t + i * 0.5f);
            glColor3f(i / 16.0f, 1.0f - i / 16.0f, 0.5f);
            glVertex2f(x, y);
            glVertex2f(x, y + 25);
        }
        glEnd();

        // alpha test: GL_ALPHA texture, GL_MODULATE keeps the white color, alpha = texture
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GREATER, 0.5f);
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(20, 20);
        glTexCoord2f(1, 0); glVertex2f(120, 20);
        glTexCoord2f(1, 1); glVertex2f(120, 120);
        glTexCoord2f(0, 1); glVertex2f(20, 120);
        glEnd();
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_TEXTURE_2D);

        // stencil: write a star (color writes off), then stripes where stencil == 1
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 1, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glBegin(GL_TRIANGLE_FAN);
        glVertex2f(250, 70);
        for (int i = 0; i <= 10; i++) {
            float a = (float)M_PI / 2 + i * (float)M_PI / 5 + t * 0.3f, r = (i & 1) ? 22.0f : 55.0f;
            glVertex2f(250 + r * cosf(a), 70 + r * sinf(a));
        }
        glEnd();
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glStencilFunc(GL_EQUAL, 1, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        for (int i = 0; i < 12; i++) {
            glColor3f((i & 1) ? 1.0f : 0.2f, 0.8f, (i & 1) ? 0.2f : 1.0f);
            quad(190 + i * 10.0f, 10, 10, 120);
        }
        glDisable(GL_STENCIL_TEST);

        // ---- bottom screen: blend equations
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.5f, 0.5f, 0.5f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ortho(320, 240);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        static const GLenum eqs[5] = {GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
        for (int i = 0; i < 5; i++) {
            glBlendEquation(eqs[i]);
            glColor4f(0.4f, 0.2f, 0.0f, 1.0f);  // src (r 0.4, g 0.2) vs dst 0.5 gray
            quad(10 + i * 62.0f, 140, 52, 80);
        }
        glBlendEquation(GL_FUNC_ADD);
        // constant color blending: dst * constant (green tint)
        glBlendColor(0.2f, 1.0f, 0.2f, 1.0f);
        glBlendFunc(GL_ZERO, GL_CONSTANT_COLOR);
        quad(10, 20, 140, 100);
        glDisable(GL_BLEND);
        // logic op XOR with 0.5 gray: the gray background becomes black, the green rect magenta
        glEnable(GL_COLOR_LOGIC_OP);
        glLogicOp(GL_XOR);
        glColor3f(0.5f, 0.5f, 0.5f);
        quad(110, 40, 160, 70);
        glDisable(GL_COLOR_LOGIC_OP);

        gl3dsSwapBuffers();
        t += 0.05f;
    }
    gl3dsExit();
    return 0;
}
