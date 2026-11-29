// GLSL on the PICA200.
// Top screen: wave.vert + wave.frag baked at build time by tools/glsl2pica (common.mk rule) and
// loaded with glShaderBinary(GL_SHADER_BINARY_GLSL_PICA_3DS): a waving grid lit per vertex in
// GLSL, two textures mixed by a uniform in the fragment shader (lowered to texture combiners).
// Bottom screen: a program compiled on the device from GLSL source (glShaderSource +
// glCompileShader + glLinkProgram), timed; its fragment shader uses `discard` (alpha test).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "wave_g3ps.h"

#define N 32
typedef struct { float pos[3]; float uv[2]; } GridVertex;
static GridVertex grid[(N + 1) * (N + 1)];
static unsigned short gridIdx[N * N * 6];

static const char* cutVS =
    "attribute vec2 a_pos;\n"
    "attribute vec4 a_color;\n"
    "uniform float u_angle;\n"
    "uniform vec2 u_scale;\n"
    "varying vec4 v_color;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    float c = cos(u_angle), s = sin(u_angle);\n"
    "    vec2 p = vec2(c * a_pos.x - s * a_pos.y, s * a_pos.x + c * a_pos.y);\n"
    "    v_uv = a_pos * 1.5 + 0.5;\n"
    "    v_color = a_color / 255.0;   // ubyte colors reach the shader as 0..255 on the PICA\n"
    "    gl_Position = vec4(p * u_scale, 0.0, 1.0);\n"
    "}\n";

static const char* cutFS =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "varying vec4 v_color;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 t = texture2D(u_tex, v_uv);\n"
    "    if (t.a < 0.5) discard;\n"
    "    gl_FragColor = vec4(t.rgb * v_color.rgb, 1.0);\n"
    "}\n";

static void logs(const char* s) { svcOutputDebugString(s, (int)strlen(s)); }

static void perspective(float* m, float fovy, float aspect, float n, float f) {
    float t = n * tanf(fovy * 0.5f), r = t * aspect;
    for (int i = 0; i < 16; i++) m[i] = 0;
    m[0] = n / r; m[5] = n / t; m[10] = -(f + n) / (f - n); m[11] = -1; m[14] = -2 * f * n / (f - n);
}

static GLuint compileRuntime(const char* vsSrc, const char* fsSrc, char* msg, int msgSize) {
    GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(vs, 1, &vsSrc, NULL);
    glShaderSource(fs, 1, &fsSrc, NULL);
    glCompileShader(vs);
    glCompileShader(fs);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) glGetProgramInfoLog(prog, msgSize, NULL, msg);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return ok ? prog : 0;
}

int main(void) {
    gl3dsInit();
    for (int z = 0, v = 0; z <= N; z++)
        for (int x = 0; x <= N; x++, v++) {
            grid[v].pos[0] = (x - N / 2) * 0.18f;
            grid[v].pos[1] = 0;
            grid[v].pos[2] = (z - N / 2) * 0.18f;
            grid[v].uv[0] = x / (float)N;
            grid[v].uv[1] = z / (float)N;
        }
    for (int z = 0, k = 0; z < N; z++)
        for (int x = 0; x < N; x++) {
            unsigned short a = z * (N + 1) + x, b = a + N + 1;
            gridIdx[k++] = a; gridIdx[k++] = b; gridIdx[k++] = a + 1;
            gridIdx[k++] = b; gridIdx[k++] = b + 1; gridIdx[k++] = a + 1;
        }

    // textures: a checker, horizontal color bands, and a cut-out star (alpha) for the bottom
    static unsigned char checker[32 * 32 * 3], bands[32 * 32 * 3], star[64 * 64 * 4];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            unsigned char* p = &checker[(y * 32 + x) * 3];
            int on = ((x / 8) + (y / 8)) & 1;
            p[0] = on ? 240 : 40; p[1] = on ? 220 : 60; p[2] = on ? 120 : 160;
            unsigned char* q = &bands[(y * 32 + x) * 3];
            q[0] = (unsigned char)(128 + 127 * sinf(x * 0.4f));
            q[1] = (unsigned char)(128 + 127 * sinf(x * 0.4f + 2.1f));
            q[2] = (unsigned char)(128 + 127 * sinf(x * 0.4f + 4.2f));
        }
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 32, dy = (y - 31.5f) / 32;
            float r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
            float edge = 0.55f + 0.3f * cosf(a * 5);
            unsigned char* p = &star[(y * 64 + x) * 4];
            p[0] = 255; p[1] = (unsigned char)(200 - 150 * r); p[2] = 60; p[3] = r < edge ? 255 : 0;
        }
    GLuint tex[3];
    glGenTextures(3, tex);
    const void* imgs[3] = {checker, bands, star};
    for (int i = 0; i < 3; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        if (i == 2) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        if (i < 2) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 32, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, imgs[i]);
        else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, imgs[i]);
    }

    GLuint vbo[2];
    glGenBuffers(2, vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(grid), grid, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vbo[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(gridIdx), gridIdx, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // ---- baked program (no compiler work on the device)
    GLuint shaders[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
    glShaderBinary(2, shaders, GL_SHADER_BINARY_GLSL_PICA_3DS, wave_g3ps, (GLsizei)wave_g3ps_size);
    GLuint wave = glCreateProgram();
    glAttachShader(wave, shaders[0]);
    glAttachShader(wave, shaders[1]);
    glLinkProgram(wave);
    GLint waveOk = 0;
    glGetProgramiv(wave, GL_LINK_STATUS, &waveOk);
    GLint uProj = glGetUniformLocation(wave, "u_projection");
    GLint uMv = glGetUniformLocation(wave, "u_modelView");
    GLint uTime = glGetUniformLocation(wave, "u_time");
    GLint uLight = glGetUniformLocation(wave, "u_lightDir");
    GLint uMix = glGetUniformLocation(wave, "u_mix");
    GLint aPos = glGetAttribLocation(wave, "a_position");
    GLint aTex = glGetAttribLocation(wave, "a_texcoord");
    glUseProgram(wave);
    glUniform1i(glGetUniformLocation(wave, "u_tex0"), 0);
    glUniform1i(glGetUniformLocation(wave, "u_tex1"), 1);

    // ---- runtime-compiled program, timed
    char msg[512] = "";
    u64 t0 = svcGetSystemTick();
    GLuint cut = compileRuntime(cutVS, cutFS, msg, sizeof(msg));
    u64 t1 = svcGetSystemTick();
    char line[700];
    snprintf(line, sizeof(line), "glsl: baked program linked %d (%ld bytes); runtime compile+link %s in %.2f ms %s",
             (int)waveOk, (long)wave_g3ps_size, cut ? "ok" : "FAILED", (double)(t1 - t0) / (SYSCLOCK_ARM11 / 1000.0), msg);
    logs(line);
    GLint cAngle = cut ? glGetUniformLocation(cut, "u_angle") : -1;
    GLint cScale = cut ? glGetUniformLocation(cut, "u_scale") : -1;
    GLint cPos = cut ? glGetAttribLocation(cut, "a_pos") : -1;
    GLint cCol = cut ? glGetAttribLocation(cut, "a_color") : -1;

    static const float quad[8] = {-0.5f, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f};
    static const unsigned char qcol[16] = {255, 80, 80, 255, 80, 255, 80, 255, 80, 80, 255, 255, 255, 255, 80, 255};
    static const unsigned short qidx[6] = {0, 1, 2, 0, 2, 3};

    float t = 0;
    int frames = 0;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        // ---- top: baked GLSL wave
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(0.05f, 0.06f, 0.12f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glUseProgram(wave);
        float proj[16], mv[16];
        perspective(proj, 0.9f, 400.0f / 240.0f, 0.1f, 50.0f);  // plain GL projection (no gl3dsFixProjection with GLSL)
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, -0.5f, -4.2f);
        glRotatef(30, 1, 0, 0);
        glRotatef(t * 12, 0, 1, 0);
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        glUniformMatrix4fv(uProj, 1, GL_FALSE, proj);
        glUniformMatrix4fv(uMv, 1, GL_FALSE, mv);
        glUniform1f(uTime, t * 2.0f);
        float l[3] = {0.3f, 0.8f, 0.5f}, ln = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        glUniform3f(uLight, l[0] / ln, l[1] / ln, l[2] / ln);
        glUniform1f(uMix, 0.5f + 0.5f * sinf(t * 0.8f));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex[0]);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tex[1]);
        glActiveTexture(GL_TEXTURE0);
        glBindBuffer(GL_ARRAY_BUFFER, vbo[0]);
        glEnableVertexAttribArray((GLuint)aPos);
        glVertexAttribPointer((GLuint)aPos, 3, GL_FLOAT, GL_FALSE, sizeof(GridVertex), (const void*)0);
        glEnableVertexAttribArray((GLuint)aTex);
        glVertexAttribPointer((GLuint)aTex, 2, GL_FLOAT, GL_FALSE, sizeof(GridVertex), (const void*)12);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vbo[1]);
        glDrawElements(GL_TRIANGLES, N * N * 6, GL_UNSIGNED_SHORT, 0);
        glDisableVertexAttribArray((GLuint)aPos);
        glDisableVertexAttribArray((GLuint)aTex);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

        // ---- bottom: runtime-compiled program, three rotating cut-out stars
        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.15f, 0.15f, 0.18f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        if (cut) {
            glUseProgram(cut);
            glBindTexture(GL_TEXTURE_2D, tex[2]);
            glEnableVertexAttribArray((GLuint)cPos);
            glVertexAttribPointer((GLuint)cPos, 2, GL_FLOAT, GL_FALSE, 0, quad);
            glEnableVertexAttribArray((GLuint)cCol);
            glVertexAttribPointer((GLuint)cCol, 4, GL_UNSIGNED_BYTE, GL_FALSE, 0, qcol);
            for (int i = 0; i < 3; i++) {
                glUniform1f(cAngle, t * (0.5f + i * 0.4f) + i);
                glUniform2f(cScale, (1.4f - i * 0.35f) * 240.0f / 320.0f, 1.4f - i * 0.35f);
                glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, qidx);
            }
            glDisableVertexAttribArray((GLuint)cPos);
            glDisableVertexAttribArray((GLuint)cCol);
        }
        glUseProgram(0);
        gl3dsSwapBuffers();
        t += 1.0f / 60.0f;
        if (++frames == 120) {
            gl3dsStats st;
            gl3dsGetStats(&st);
            snprintf(line, sizeof(line), "glsl: frame 120, draws %u, cpu %.2f ms gpu %.2f ms", (unsigned)st.drawCalls, st.cpuMs, st.gpuMs);
            logs(line);
        }
    }
    gl3dsExit();
    return 0;
}
