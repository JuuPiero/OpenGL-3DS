// Stress: tiny vertex ring (16 KB) and command buffer (32 KB) force mid-frame GPU flushes;
// a texture is rewritten between two draws of the same frame (copy-on-write).
#include <3ds.h>
#include <gl3ds.h>
#include <stdio.h>
int main(void) {
    gl3dsConfig cfg = {GL3DS_INIT_NO_BOTTOM, 32 * 1024, 16 * 1024};
    gl3dsInitEx(&cfg);
    consoleInit(GFX_BOTTOM, NULL);
    static unsigned char red[8 * 8 * 4], blue[8 * 8 * 4];
    for (int i = 0; i < 64; i++) { red[i*4] = 255; red[i*4+3] = 255; blue[i*4+2] = 255; blue[i*4+3] = 255; }
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, red);
    static float quads[40 * 30][8];
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        glViewport(0, 0, 400, 240);
        glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrthof(0, 400, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        // 1200 client-array draws (each copies its vertices into the ring)
        glEnableClientState(GL_VERTEX_ARRAY);
        for (int y = 0; y < 30; y++)
            for (int x = 0; x < 40; x++) {
                float* q = quads[y * 40 + x];
                float x0 = x * 10.0f, y0 = 60 + y * 6.0f;
                q[0] = x0; q[1] = y0; q[2] = x0 + 9; q[3] = y0; q[4] = x0 + 9; q[5] = y0 + 5; q[6] = x0; q[7] = y0 + 5;
                glColor3f(x / 40.0f, y / 30.0f, 0.5f);
                glVertexPointer(2, GL_FLOAT, 0, q);
                glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
            }
        glDisableClientState(GL_VERTEX_ARRAY);
        // texture rewritten between two draws of the same frame: left red, right blue
        glEnable(GL_TEXTURE_2D);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, red);
        glColor3f(1, 1, 1);
        glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(20,5); glTexCoord2f(1,0); glVertex2f(180,5); glTexCoord2f(1,1); glVertex2f(180,50); glTexCoord2f(0,1); glVertex2f(20,50); glEnd();
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, blue);
        glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(220,5); glTexCoord2f(1,0); glVertex2f(380,5); glTexCoord2f(1,1); glVertex2f(380,50); glTexCoord2f(0,1); glVertex2f(220,50); glEnd();
        glDisable(GL_TEXTURE_2D);
        gl3dsSwapBuffers();
        gl3dsStats st; gl3dsGetStats(&st);
        printf("\x1b[1;1Hframe %u draws %u\nmid-frame flushes %u\nring %u cmd %u\nerror 0x%x\n", st.frame, st.drawCalls, st.midFrameFlushes, st.ringBytes, st.commandBytes, glGetError());
    }
    gl3dsExit();
    return 0;
}
