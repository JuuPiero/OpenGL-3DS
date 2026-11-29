// GL_3DS_procedural_texture: the PICA's procedural texture unit (unit 3), no texture memory.
// Top screen: rings (sqrt(u^2 + v^2), repeat, brown color table), a noisy marble (noise on u,
// sine RGB map, blue-white table) and concentric squares (max function).
// Bottom screen: animated noise (phase changes every frame) through the custom combiners
// (GL_TEXTURE3 as a combiner source mixed with the vertex color).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

static void quad(float x, float y, float w, float h, float s) {
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y);
    glTexCoord2f(s, 0); glVertex2f(x + w, y);
    glTexCoord2f(s, s); glVertex2f(x + w, y + h);
    glTexCoord2f(0, s); glVertex2f(x, y + h);
    glEnd();
}

static void table(float r0, float g0, float b0, float r1, float g1, float b1) {
    float c[64 * 4];
    for (int i = 0; i < 64; i++) {
        float t = i / 63.0f;
        c[i * 4 + 0] = r0 + (r1 - r0) * t;
        c[i * 4 + 1] = g0 + (g1 - g0) * t;
        c[i * 4 + 2] = b0 + (b1 - b0) * t;
        c[i * 4 + 3] = 1;
    }
    glProcTexColorTable3DS(64, c);
}

int main(void) {
    gl3dsInit();
    float sawtooth[129], sine[129], lin[129];
    for (int i = 0; i <= 128; i++) {
        float x = i / 128.0f;
        lin[i] = x;
        sawtooth[i] = fmodf(x * 6.0f, 1.0f);
        sine[i] = 0.5f + 0.5f * sinf(x * 18.0f);
    }
    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.1f, 0.1f, 0.12f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 400, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor3f(1, 1, 1);
        glEnable(GL_PROCEDURAL_TEXTURE_3DS);
        // rings
        glProcTexParameteri3DS(GL_PROCTEX_RGB_FUNC_3DS, GL_PROCTEX_SQRT2_3DS);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_U_3DS, GL_MIRRORED_REPEAT);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_V_3DS, GL_MIRRORED_REPEAT);
        glProcTexNoise3DS(GL_PROCTEX_COORD_3DS, 0, 0, 0);
        glProcTexLut3DS(GL_PROCTEX_RGB_MAP_LUT_3DS, sawtooth);
        table(0.35f, 0.18f, 0.06f, 0.85f, 0.6f, 0.3f);
        quad(10, 60, 120, 120, 2);
        // marble
        glProcTexParameteri3DS(GL_PROCTEX_RGB_FUNC_3DS, GL_PROCTEX_ADD_3DS);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_U_3DS, GL_REPEAT);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_V_3DS, GL_REPEAT);
        glProcTexNoise3DS(GL_PROCTEX_COORD_3DS, 0.25f, 0.6f, 0.0f);
        glProcTexLut3DS(GL_PROCTEX_RGB_MAP_LUT_3DS, sine);
        table(0.15f, 0.2f, 0.45f, 0.95f, 0.95f, 1.0f);
        quad(140, 60, 120, 120, 1);
        // concentric squares: max(u, v), mirrored repeat, sawtooth map
        glProcTexParameteri3DS(GL_PROCTEX_RGB_FUNC_3DS, GL_PROCTEX_MAX_3DS);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_U_3DS, GL_MIRRORED_REPEAT);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_V_3DS, GL_MIRRORED_REPEAT);
        glProcTexNoise3DS(GL_PROCTEX_COORD_3DS, 0, 0, 0);
        glProcTexLut3DS(GL_PROCTEX_RGB_MAP_LUT_3DS, sawtooth);
        table(0.1f, 0.1f, 0.1f, 0.95f, 0.85f, 0.2f);
        quad(270, 60, 120, 120, 1);
        glDisable(GL_PROCEDURAL_TEXTURE_3DS);

        // bottom: animated noise through the custom combiners
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClear(GL_COLOR_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 320, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glProcTexParameteri3DS(GL_PROCTEX_RGB_FUNC_3DS, GL_PROCTEX_ADD2_3DS);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_U_3DS, GL_MIRRORED_REPEAT);
        glProcTexParameteri3DS(GL_PROCTEX_CLAMP_V_3DS, GL_MIRRORED_REPEAT);
        glProcTexNoise3DS(GL_PROCTEX_COORD_3DS, 0.4f, 0.3f, t * 0.5f);
        glProcTexLut3DS(GL_PROCTEX_RGB_MAP_LUT_3DS, lin);
        table(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        glEnable(GL_TEXTURE_COMBINERS_3DS);
        glCombinerStages3DS(1);
        glCombinerSrc3DS(0, GL_RGBA, GL_TEXTURE3, GL_PRIMARY_COLOR, GL_PREVIOUS);
        glCombinerOp3DS(0, GL_RGBA, GL_SRC_COLOR, GL_SRC_COLOR, GL_SRC_COLOR);
        glCombinerFunc3DS(0, GL_RGBA, GL_MODULATE);
        glBegin(GL_QUADS);
        glColor3f(1, 0.4f, 0.1f); glTexCoord2f(0, 0); glVertex2f(20, 20);
        glColor3f(1, 0.9f, 0.2f); glTexCoord2f(1.5f, 0); glVertex2f(300, 20);
        glColor3f(0.3f, 0.6f, 1); glTexCoord2f(1.5f, 1.5f); glVertex2f(300, 220);
        glColor3f(0.8f, 0.3f, 1); glTexCoord2f(0, 1.5f); glVertex2f(20, 220);
        glEnd();
        glDisable(GL_TEXTURE_COMBINERS_3DS);

        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
    }
    gl3dsExit();
    return 0;
}
