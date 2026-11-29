// Buffer objects: an interleaved VBO (position, normal, color in one 28-byte vertex) with a
// 16-bit index buffer, a heightfield whose vertices are rewritten every frame with
// glBufferSubData (and glMapBufferRange + GL_MAP_INVALIDATE_BUFFER_BIT for its colors), a cube
// drawn from 8-bit indices in an index buffer, and a ring of 8 small cubes streamed through a
// persistently mapped, unsynchronized buffer (GL_EXT_map_buffer_range: one buffer per frame,
// written at increasing offsets, drawn while mapped). 25 small tori are drawn as separate draw
// calls. The bottom screen is a libctru console (GL3DS_INIT_NO_BOTTOM) printing gl3dsGetStats().
#include <3ds.h>
#include <gl3ds.h>
#include <GL/glext.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    float pos[3];
    float nrm[3];
    unsigned char col[4];
} Vertex;  // 28 bytes

#define TR 32
#define TS 16
static Vertex torus[(TR + 1) * (TS + 1)];
static unsigned short torusIdx[TR * TS * 6];

#define HN 32
static float heightPos[(HN + 1) * (HN + 1) * 3];
static float heightNrm[(HN + 1) * (HN + 1) * 3];
static unsigned short heightIdx[HN * HN * 6];

static const float cube8[] = {-1,-1,-1, 1,-1,-1, 1,1,-1, -1,1,-1, -1,-1,1, 1,-1,1, 1,1,1, -1,1,1};
static const unsigned char cubeIdx8[] = {
    4,5,6, 4,6,7,  1,0,3, 1,3,2,  5,1,2, 5,2,6,  0,4,7, 0,7,3,  7,6,2, 7,2,3,  0,1,5, 0,5,4,
};
static const unsigned char cubeCol8[] = {
    255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,0,255, 255,0,255,255, 0,255,255,255, 255,255,255,255, 40,40,40,255,
};

static void buildTorus(void) {
    int v = 0;
    for (int i = 0; i <= TR; i++) {
        float u = 2.0f * (float)M_PI * i / TR;
        for (int j = 0; j <= TS; j++, v++) {
            float w = 2.0f * (float)M_PI * j / TS;
            float cx = cosf(u), cz = sinf(u);
            Vertex* p = &torus[v];
            p->nrm[0] = cosf(w) * cx; p->nrm[1] = sinf(w); p->nrm[2] = cosf(w) * cz;
            p->pos[0] = cx + 0.35f * p->nrm[0];
            p->pos[1] = 0.35f * p->nrm[1];
            p->pos[2] = cz + 0.35f * p->nrm[2];
            p->col[0] = (unsigned char)(128 + 127 * cosf(u));
            p->col[1] = (unsigned char)(128 + 127 * sinf(u * 2));
            p->col[2] = (unsigned char)(128 + 127 * sinf(w));
            p->col[3] = 255;
        }
    }
    int k = 0;
    for (int i = 0; i < TR; i++)
        for (int j = 0; j < TS; j++) {
            unsigned short a = i * (TS + 1) + j, b = a + TS + 1;
            torusIdx[k++] = a; torusIdx[k++] = a + 1; torusIdx[k++] = b;
            torusIdx[k++] = b; torusIdx[k++] = a + 1; torusIdx[k++] = b + 1;
        }
    k = 0;
    for (int z = 0; z < HN; z++)
        for (int x = 0; x < HN; x++) {
            unsigned short a = z * (HN + 1) + x, b = a + HN + 1;
            heightIdx[k++] = a; heightIdx[k++] = b; heightIdx[k++] = a + 1;
            heightIdx[k++] = b; heightIdx[k++] = b + 1; heightIdx[k++] = a + 1;
        }
}

static void updateHeights(float t) {
    int v = 0;
    for (int z = 0; z <= HN; z++)
        for (int x = 0; x <= HN; x++, v++) {
            float fx = (x - HN / 2) / 4.0f, fz = (z - HN / 2) / 4.0f;
            float h = 0.3f * sinf(fx * 1.5f + t) * cosf(fz * 1.5f + t * 0.7f);
            heightPos[v * 3 + 0] = fx;
            heightPos[v * 3 + 1] = h;
            heightPos[v * 3 + 2] = fz;
            float dx = 0.45f * cosf(fx * 1.5f + t) * cosf(fz * 1.5f + t * 0.7f);
            float dz = -0.45f * sinf(fx * 1.5f + t) * sinf(fz * 1.5f + t * 0.7f);
            float n[3] = {-dx, 1.0f, -dz}, l = sqrtf(n[0] * n[0] + 1.0f + n[2] * n[2]);
            heightNrm[v * 3 + 0] = n[0] / l; heightNrm[v * 3 + 1] = n[1] / l; heightNrm[v * 3 + 2] = n[2] / l;
        }
}

int main(void) {
    gl3dsConfig cfg = {GL3DS_INIT_NO_BOTTOM, 0, 0};
    gl3dsInitEx(&cfg);
    consoleInit(GFX_BOTTOM, NULL);
    buildTorus();
    updateHeights(0);

    GLuint buf[6];
    glGenBuffers(6, buf);
    // streaming: two buffers (frames alternate), 8 cubes x 8 vertices x 3 floats each
    GLuint stream[2];
    glGenBuffers(2, stream);
    for (int i = 0; i < 2; i++) {
        glBindBuffer(GL_ARRAY_BUFFER, stream[i]);
        glBufferData(GL_ARRAY_BUFFER, 8 * sizeof(cube8), NULL, GL_STREAM_DRAW);
    }
    // API checks: read + invalidate is an error, a range past the end too
    glMapBufferRange(GL_ARRAY_BUFFER, 0, 16, GL_MAP_READ_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    GLenum errReadInvalidate = glGetError();
    glMapBufferRange(GL_ARRAY_BUFFER, 0, 8 * sizeof(cube8) + 4, GL_MAP_WRITE_BIT);
    GLenum errRange = glGetError();
    int frameNo = 0;
    // torus: interleaved vertices + 16-bit indices
    glBindBuffer(GL_ARRAY_BUFFER, buf[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(torus), torus, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(torusIdx), torusIdx, GL_STATIC_DRAW);
    // heightfield: positions + normals in one dynamic buffer, colors in another
    glBindBuffer(GL_ARRAY_BUFFER, buf[2]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(heightPos) + sizeof(heightNrm), NULL, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, buf[3]);
    glBufferData(GL_ARRAY_BUFFER, (HN + 1) * (HN + 1) * 4, NULL, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[4]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(heightIdx), heightIdx, GL_STATIC_DRAW);
    // cube: 8-bit indices in an index buffer, vertex data from client arrays
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[5]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(cubeIdx8), cubeIdx8, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_LIGHT0);
    float lpos[4] = {0.3f, 1.0f, 0.8f, 0.0f};
    float spec[4] = {0.6f, 0.6f, 0.6f, 1};
    glMaterialfv(GL_FRONT, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT, GL_SHININESS, 24.0f);
    glColorMaterial(GL_FRONT, GL_AMBIENT_AND_DIFFUSE);

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // per-frame vertex updates (the GPU may still read last frame's data: copy-on-write)
        updateHeights(t);
        glBindBuffer(GL_ARRAY_BUFFER, buf[2]);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(heightPos), heightPos);
        glBufferSubData(GL_ARRAY_BUFFER, sizeof(heightPos), sizeof(heightNrm), heightNrm);
        glBindBuffer(GL_ARRAY_BUFFER, buf[3]);
        // orphan: new storage when the GPU may still read the old colors, no copy
        unsigned char* col = (unsigned char*)glMapBufferRange(GL_ARRAY_BUFFER, 0, (HN + 1) * (HN + 1) * 4,
                                                              GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
        for (int i = 0; i < (HN + 1) * (HN + 1); i++) {
            float h = heightPos[i * 3 + 1];
            col[i * 4 + 0] = (unsigned char)(80 + 400 * (h > 0 ? h : 0));
            col[i * 4 + 1] = (unsigned char)(120 + 200 * h);
            col[i * 4 + 2] = (unsigned char)(200 - 300 * (h > 0 ? h : 0));
            col[i * 4 + 3] = 255;
        }
        glUnmapBuffer(GL_ARRAY_BUFFER);

        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.05f, 0.05f, 0.1f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.08f * 400 / 240, 0.08f * 400 / 240, -0.08f, 0.08f, 0.15f, 50.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, -0.6f, -6.0f);
        glRotatef(20, 1, 0, 0);
        glLightfv(GL_LIGHT0, GL_POSITION, lpos);
        glEnable(GL_LIGHTING);
        glEnable(GL_COLOR_MATERIAL);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_NORMAL_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);

        // heightfield (two vertex buffers + an index buffer)
        glPushMatrix();
        glTranslatef(0, -0.8f, 0);
        glBindBuffer(GL_ARRAY_BUFFER, buf[2]);
        glVertexPointer(3, GL_FLOAT, 0, (void*)0);
        glNormalPointer(GL_FLOAT, 0, (void*)sizeof(heightPos));
        glBindBuffer(GL_ARRAY_BUFFER, buf[3]);
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, (void*)0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[4]);
        glDrawElements(GL_TRIANGLES, HN * HN * 6, GL_UNSIGNED_SHORT, (void*)0);
        glPopMatrix();

        // big torus + 25 small ones from the same interleaved buffer
        glBindBuffer(GL_ARRAY_BUFFER, buf[0]);
        glVertexPointer(3, GL_FLOAT, sizeof(Vertex), (void*)0);
        glNormalPointer(GL_FLOAT, sizeof(Vertex), (void*)12);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vertex), (void*)24);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[1]);
        glPushMatrix();
        glTranslatef(0, 0.9f, 0);
        glRotatef(t * 50, 0, 1, 0);
        glRotatef(60, 1, 0, 0);
        glDrawElements(GL_TRIANGLES, TR * TS * 6, GL_UNSIGNED_SHORT, (void*)0);
        glPopMatrix();
        for (int i = 0; i < 25; i++) {
            glPushMatrix();
            float a = t + i * 2.0f * (float)M_PI / 25;
            glTranslatef(3.2f * cosf(a), 0.9f + 0.4f * sinf(a * 3), 3.2f * sinf(a) - 1.0f);
            glRotatef(t * 90 + i * 20, 1, 1, 0);
            glScalef(0.2f, 0.2f, 0.2f);
            glDrawElements(GL_TRIANGLES, TR * TS * 6, GL_UNSIGNED_SHORT, (void*)0);
            glPopMatrix();
        }

        // cube: client vertex arrays + 8-bit indices from an index buffer, no lighting
        glDisable(GL_LIGHTING);
        glDisableClientState(GL_NORMAL_ARRAY);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glVertexPointer(3, GL_FLOAT, 0, cube8);
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, cubeCol8);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[5]);
        glPushMatrix();
        glTranslatef(-2.4f, 1.6f, 0.5f);
        glRotatef(t * 70, 1, 0.5f, 0);
        glScalef(0.35f, 0.35f, 0.35f);
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_BYTE, (void*)0);
        glPopMatrix();
        // 8 cubes streamed: CPU-rotated positions written at increasing offsets of this frame's
        // buffer (mapped persistent + unsynchronized: the other frame's buffer may be in flight)
        GLuint sb = stream[frameNo & 1];
        glBindBuffer(GL_ARRAY_BUFFER, sb);
        float* sp = (float*)glMapBufferRange(GL_ARRAY_BUFFER, 0, 8 * sizeof(cube8),
                                             GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_PERSISTENT_BIT_EXT);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, cubeCol8);  // client array (no buffer bound)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf[5]);
        for (int k = 0; k < 8 && sp; k++) {
            float a = t * 1.3f + k * 2.0f * (float)M_PI / 8, c = cosf(a * 2), s = sinf(a * 2);
            float* out = sp + k * 24;
            for (int v = 0; v < 8; v++) {
                float x = cube8[v * 3] * 0.18f, y = cube8[v * 3 + 1] * 0.18f, z = cube8[v * 3 + 2] * 0.18f;
                out[v * 3 + 0] = c * x - s * z + 1.6f * cosf(a) + 2.4f;
                out[v * 3 + 1] = y + 1.6f * sinf(a) + 1.0f;
                out[v * 3 + 2] = s * x + c * z + 0.5f;
            }
            glBindBuffer(GL_ARRAY_BUFFER, sb);
            glVertexPointer(3, GL_FLOAT, 0, (void*)(uintptr_t)(k * sizeof(cube8)));
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_BYTE, (void*)0);
        }
        glBindBuffer(GL_ARRAY_BUFFER, sb);
        glUnmapBuffer(GL_ARRAY_BUFFER);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        frameNo++;

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisable(GL_COLOR_MATERIAL);

        gl3dsSwapBuffers();

        gl3dsStats st;
        gl3dsGetStats(&st);
        printf("\x1b[1;1HOpengl3DS - vbo example\n\n");
        printf("frame        %8u\n", st.frame);
        printf("draw calls   %8u\n", st.drawCalls);
        printf("vertices     %8u\n", st.vertices);
        printf("ring bytes   %8u\n", st.ringBytes);
        printf("cmd bytes    %8u\n", st.commandBytes);
        printf("mid flushes  %8u\n", st.midFrameFlushes);
        printf("cpu %6.2f ms  gpu %6.2f ms\n", st.cpuMs, st.gpuMs);
        printf("glGetError   0x%04x\n", glGetError());
        printf("map range checks 0x%04x 0x%04x\n", errReadInvalidate, errRange);  // 0502 0501
        t += 0.02f;
    }
    glDeleteBuffers(6, buf);
    glDeleteBuffers(2, stream);
    gl3dsExit();
    return 0;
}
