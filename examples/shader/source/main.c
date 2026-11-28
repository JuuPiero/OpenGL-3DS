// Programmable path: precompiled PICA shaders (picasso) through GL ES 2.0-shaped calls.
// Top screen: a grid in a VBO deformed by wave.v.pica (uniforms set with glUniform*,
// attributes with glVertexAttribPointer), textured and colored by the texture combiners
// (GL_3DS_texture_combiners); then the fixed-function path draws a HUD bar (glUseProgram(0)).
// Bottom screen: GL_POINTS expanded to textured quads by a geometry shader (sprite.g.pica),
// additive blending.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <stdlib.h>
#include "wave_shbin.h"
#include "sprite_shbin.h"

#define N 40
typedef struct { float pos[3]; float uv[2]; } GridVertex;
static GridVertex grid[(N + 1) * (N + 1)];
static unsigned short gridIdx[N * N * 6];

#define P 200
typedef struct { float pos[3]; unsigned char col[4]; } Particle;
static Particle parts[P];

static GLuint loadProgram(const void* bin, unsigned size, int withGeometry) {
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    glShaderBinary(1, &vs, GL_SHADER_BINARY_PICA_3DS, bin, (GLsizei)size);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    if (withGeometry) {
        GLuint gs = glCreateShader(GL_GEOMETRY_SHADER);
        glShaderBinary(1, &gs, GL_SHADER_BINARY_PICA_3DS, bin, (GLsizei)size);
        gl3dsShaderEntry(gs, 1);  // DVLE 1 of the .shbin = sprite.g.pica
        glAttachShader(prog, gs);
        glDeleteShader(gs);
    }
    glLinkProgram(prog);
    glDeleteShader(vs);
    return prog;
}

static void perspective(float* m, float fovy, float aspect, float n, float f) {
    float t = n * tanf(fovy * 0.5f), r = t * aspect;
    for (int i = 0; i < 16; i++) m[i] = 0;
    m[0] = n / r; m[5] = n / t; m[10] = -(f + n) / (f - n); m[11] = -1; m[14] = -2 * f * n / (f - n);
}

int main(void) {
    gl3dsInit();
    for (int z = 0, v = 0; z <= N; z++)
        for (int x = 0; x <= N; x++, v++) {
            grid[v].pos[0] = (x - N / 2) * 0.15f;
            grid[v].pos[1] = 0;
            grid[v].pos[2] = (z - N / 2) * 0.15f;
            grid[v].uv[0] = x / 8.0f;
            grid[v].uv[1] = z / 8.0f;
        }
    for (int z = 0, k = 0; z < N; z++)
        for (int x = 0; x < N; x++) {
            unsigned short a = z * (N + 1) + x, b = a + N + 1;
            gridIdx[k++] = a; gridIdx[k++] = b; gridIdx[k++] = a + 1;
            gridIdx[k++] = b; gridIdx[k++] = b + 1; gridIdx[k++] = a + 1;
        }
    srand(7);
    for (int i = 0; i < P; i++) {
        float a = (float)rand() / RAND_MAX * 6.2831f, r = 0.3f + (float)rand() / RAND_MAX * 1.6f;
        parts[i].pos[0] = r * cosf(a);
        parts[i].pos[1] = ((float)rand() / RAND_MAX - 0.5f) * 1.2f;
        parts[i].pos[2] = r * sinf(a);
        parts[i].col[0] = (unsigned char)(rand() % 200 + 55);
        parts[i].col[1] = (unsigned char)(rand() % 120 + 40);
        parts[i].col[2] = (unsigned char)(rand() % 200 + 55);
        parts[i].col[3] = 255;
    }

    // textures: stripes for the grid, a soft disc (alpha) for the sprites
    static unsigned char stripes[16 * 16 * 3], disc[32 * 32 * 2];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            unsigned char* p = &stripes[(y * 16 + x) * 3];
            int on = ((x / 4) + (y / 4)) & 1;
            p[0] = p[1] = p[2] = on ? 255 : 150;
        }
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            float dx = (x - 15.5f) / 16, dy = (y - 15.5f) / 16, d = 1.0f - sqrtf(dx * dx + dy * dy);
            disc[(y * 32 + x) * 2 + 0] = 255;
            disc[(y * 32 + x) * 2 + 1] = (unsigned char)(d > 0 ? 255 * d * d : 0);
        }
    GLuint tex[2];
    glGenTextures(2, tex);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 16, 16, 0, GL_RGB, GL_UNSIGNED_BYTE, stripes);
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, 32, 32, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, disc);

    GLuint vbo[3];
    glGenBuffers(3, vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(grid), grid, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vbo[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(gridIdx), gridIdx, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, vbo[2]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(parts), parts, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    GLuint wave = loadProgram(wave_shbin, wave_shbin_size, 0);
    GLuint sprite = loadProgram(sprite_shbin, sprite_shbin_size, 1);
    GLint wProj = glGetUniformLocation(wave, "projection");
    GLint wMv = glGetUniformLocation(wave, "modelView");
    GLint wParams = glGetUniformLocation(wave, "params");
    GLint aPos = glGetAttribLocation(wave, "inpos");
    GLint aTex = glGetAttribLocation(wave, "intex");
    GLint sMv = glGetUniformLocation(sprite, "modelView");
    GLint sProj = glGetUniformLocation(sprite, "projection");  // in the geometry shader
    GLint sSprite = glGetUniformLocation(sprite, "sprite");
    GLint linked = 0;
    glGetProgramiv(sprite, GL_LINK_STATUS, &linked);

    float t = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- top: wave grid
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.02f, 0.03f, 0.08f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        glUseProgram(wave);
        float proj[16], mv[16];
        perspective(proj, 0.9f, 400.0f / 240.0f, 0.1f, 50.0f);
        gl3dsFixProjection(proj);  // PICA clip space for the current (rotated) screen
        glMatrixMode(GL_MODELVIEW);  // build the modelview with the GL matrix stack
        glLoadIdentity();
        glTranslatef(0, -0.6f, -4.5f);
        glRotatef(28, 1, 0, 0);
        glRotatef(t * 10, 0, 1, 0);
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        glUniformMatrix4fv(wProj, 1, GL_FALSE, proj);
        glUniformMatrix4fv(wMv, 1, GL_FALSE, mv);
        glUniform4f(wParams, t * 2.5f, 0.35f, 0, 0);

        // combiners: stage 0 = texture * vertex color, stage 1 = + a constant purple glow
        glCombinerStages3DS(2);
        glCombinerSrc3DS(0, GL_RGBA, GL_TEXTURE0, GL_PRIMARY_COLOR, GL_PRIMARY_COLOR);
        glCombinerOp3DS(0, GL_RGB, GL_SRC_COLOR, GL_SRC_COLOR, GL_SRC_COLOR);
        glCombinerOp3DS(0, GL_ALPHA, GL_SRC_ALPHA, GL_SRC_ALPHA, GL_SRC_ALPHA);
        glCombinerFunc3DS(0, GL_RGBA, GL_MODULATE);
        glCombinerSrc3DS(1, GL_RGBA, GL_PREVIOUS, GL_CONSTANT, GL_CONSTANT);
        glCombinerFunc3DS(1, GL_RGB, GL_ADD);
        glCombinerFunc3DS(1, GL_ALPHA, GL_REPLACE);
        glCombinerColor3DS(1, 0.10f, 0.0f, 0.15f, 1.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex[0]);

        glBindBuffer(GL_ARRAY_BUFFER, vbo[0]);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vbo[1]);
        glVertexAttribPointer(aPos, 3, GL_FLOAT, GL_FALSE, sizeof(GridVertex), (void*)0);
        glVertexAttribPointer(aTex, 2, GL_FLOAT, GL_FALSE, sizeof(GridVertex), (void*)12);
        glEnableVertexAttribArray(aPos);
        glEnableVertexAttribArray(aTex);
        glDrawElements(GL_TRIANGLES, N * N * 6, GL_UNSIGNED_SHORT, (void*)0);
        glDisableVertexAttribArray(aTex);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        // fixed-function again: a HUD bar
        glUseProgram(0);
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 400, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBegin(GL_QUADS);
        glColor4f(1, 1, 1, 0.25f);
        glVertex2f(10, 214); glVertex2f(390, 214); glVertex2f(390, 230); glVertex2f(10, 230);
        glColor4f(0.2f, 1, 0.4f, 0.9f);
        float w = 10 + 380 * (0.5f + 0.5f * sinf(t));
        glVertex2f(12, 216); glVertex2f(w, 216); glVertex2f(w, 228); glVertex2f(12, 228);
        glEnd();
        glDisable(GL_BLEND);

        // ---- bottom: point sprites through the geometry shader
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (linked) {
            glUseProgram(sprite);
            perspective(proj, 0.9f, 320.0f / 240.0f, 0.1f, 50.0f);
            gl3dsFixProjection(proj);
            glLoadIdentity();
            glTranslatef(0, 0, -3.2f);
            glRotatef(25, 1, 0, 0);
            glRotatef(t * 30, 0, 1, 0);
            glGetFloatv(GL_MODELVIEW_MATRIX, mv);
            glUniformMatrix4fv(sMv, 1, GL_FALSE, mv);
            glUniformMatrix4fv(sProj, 1, GL_FALSE, proj);
            glUniform4f(sSprite, 0.12f, 0.5f, 0, 0);
            glCombinerStages3DS(1);
            glCombinerSrc3DS(0, GL_RGB, GL_PRIMARY_COLOR, GL_PRIMARY_COLOR, GL_PRIMARY_COLOR);
            glCombinerFunc3DS(0, GL_RGB, GL_REPLACE);
            glCombinerSrc3DS(0, GL_ALPHA, GL_PRIMARY_COLOR, GL_TEXTURE0, GL_PRIMARY_COLOR);
            glCombinerFunc3DS(0, GL_ALPHA, GL_MODULATE);
            glBindTexture(GL_TEXTURE_2D, tex[1]);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            glBindBuffer(GL_ARRAY_BUFFER, vbo[2]);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Particle), (void*)0);
            glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Particle), (void*)12);
            glEnableVertexAttribArray(0);
            glEnableVertexAttribArray(1);
            glDrawArrays(GL_POINTS, 0, P);
            glDisableVertexAttribArray(1);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glDisable(GL_BLEND);
            glUseProgram(0);
        }

        gl3dsSwapBuffers();
        t += 0.02f;
    }
    gl3dsExit();
    return 0;
}
