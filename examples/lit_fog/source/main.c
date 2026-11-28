// Lighting + fog with the fixed-function pipeline (PICA fragment lighting).
// Top screen: a row of spheres on a lit floor receding into linear fog; light 0 is a white
// directional light, light 1 an orbiting red point light with attenuation, light 2 a blue
// spotlight. The third sphere uses GL_COLOR_MATERIAL with per-vertex colors.
// Bottom screen: the same scene with GL_EXP2 fog and a textured, lit cube in front.
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <stdlib.h>

#define ST 16
#define SL 24
static float spherePos[(ST + 1) * (SL + 1) * 3];
static unsigned char sphereCol[(ST + 1) * (SL + 1) * 4];
static unsigned short sphereIdx[ST * SL * 6];

#define GRID 24
static float floorPos[(GRID + 1) * (GRID + 1) * 3];
static float floorNrm[(GRID + 1) * (GRID + 1) * 3];
static unsigned short floorIdx[GRID * GRID * 6];

static const float cubePos[] = {
    -1,-1, 1,  1,-1, 1,  1, 1, 1, -1, 1, 1,   1,-1,-1, -1,-1,-1, -1, 1,-1,  1, 1,-1,
     1,-1, 1,  1,-1,-1,  1, 1,-1,  1, 1, 1,  -1,-1,-1, -1,-1, 1, -1, 1, 1, -1, 1,-1,
    -1, 1, 1,  1, 1, 1,  1, 1,-1, -1, 1,-1,  -1,-1,-1,  1,-1,-1,  1,-1, 1, -1,-1, 1,
};
static const float cubeNrm[] = {
    0,0,1, 0,0,1, 0,0,1, 0,0,1,  0,0,-1, 0,0,-1, 0,0,-1, 0,0,-1,
    1,0,0, 1,0,0, 1,0,0, 1,0,0,  -1,0,0, -1,0,0, -1,0,0, -1,0,0,
    0,1,0, 0,1,0, 0,1,0, 0,1,0,  0,-1,0, 0,-1,0, 0,-1,0, 0,-1,0,
};
static float cubeUV[24 * 2];
static unsigned char texels[32 * 32 * 3];

static void buildMeshes(void) {
    int v = 0;
    for (int i = 0; i <= ST; i++) {
        float phi = (float)M_PI * i / ST;
        for (int j = 0; j <= SL; j++, v++) {
            float th = 2.0f * (float)M_PI * j / SL;
            spherePos[v * 3 + 0] = sinf(phi) * cosf(th);
            spherePos[v * 3 + 1] = cosf(phi);
            spherePos[v * 3 + 2] = sinf(phi) * sinf(th);
            sphereCol[v * 4 + 0] = (unsigned char)(128 + 127 * cosf(th));
            sphereCol[v * 4 + 1] = (unsigned char)(128 + 127 * sinf(th));
            sphereCol[v * 4 + 2] = (unsigned char)(255 * i / ST);
            sphereCol[v * 4 + 3] = 255;
        }
    }
    int k = 0;
    for (int i = 0; i < ST; i++)
        for (int j = 0; j < SL; j++) {
            unsigned short a = i * (SL + 1) + j, b = a + SL + 1;
            sphereIdx[k++] = a; sphereIdx[k++] = a + 1; sphereIdx[k++] = b;
            sphereIdx[k++] = b; sphereIdx[k++] = a + 1; sphereIdx[k++] = b + 1;
        }
    v = 0;
    for (int z = 0; z <= GRID; z++)
        for (int x = 0; x <= GRID; x++, v++) {
            floorPos[v * 3 + 0] = (x - GRID / 2) * 1.5f;
            floorPos[v * 3 + 1] = -1.0f;
            floorPos[v * 3 + 2] = -(float)z * 1.5f + 4.0f;
            floorNrm[v * 3 + 0] = 0; floorNrm[v * 3 + 1] = 1; floorNrm[v * 3 + 2] = 0;
        }
    k = 0;
    for (int z = 0; z < GRID; z++)
        for (int x = 0; x < GRID; x++) {
            unsigned short a = z * (GRID + 1) + x, b = a + GRID + 1;
            // counter-clockwise seen from above (+Y): x right, -z forward
            floorIdx[k++] = a; floorIdx[k++] = a + 1; floorIdx[k++] = b;
            floorIdx[k++] = b; floorIdx[k++] = a + 1; floorIdx[k++] = b + 1;
        }
    static const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    for (int f = 0; f < 6; f++)
        for (int i = 0; i < 8; i++) cubeUV[f * 8 + i] = uv[i];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            unsigned char* p = &texels[(y * 32 + x) * 3];
            int c = ((x >> 2) ^ (y >> 2)) & 1;
            p[0] = c ? 240 : 40; p[1] = c ? 200 : 40; p[2] = c ? 60 : 40;
        }
}

static void material(float r, float g, float b, float spec, float shin) {
    float d[4] = {r, g, b, 1}, a[4] = {r * 0.3f, g * 0.3f, b * 0.3f, 1}, s[4] = {spec, spec, spec, 1};
    glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, d);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, a);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, s);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, shin);
}

static void drawSphere(void) {
    glVertexPointer(3, GL_FLOAT, 0, spherePos);
    glNormalPointer(GL_FLOAT, 0, spherePos);
    glDrawElements(GL_TRIANGLES, ST * SL * 6, GL_UNSIGNED_SHORT, sphereIdx);
}

static void drawScene(float t, int bottom, GLuint tex) {
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(12.0f, 1, 0, 0);
    glTranslatef(0.0f, -1.5f, -3.0f);

    // lights are given after the camera transform: stored in eye space (GL semantics)
    float sun[4] = {-0.4f, 1.0f, 0.6f, 0.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, sun);
    float lp[4] = {3.0f * cosf(t), 0.5f, -6.0f + 3.0f * sinf(t), 1.0f};
    glLightfv(GL_LIGHT1, GL_POSITION, lp);
    float sp[4] = {-2.5f, 4.0f, -10.0f, 1.0f}, sd[3] = {0.0f, -1.0f, 0.0f};
    glLightfv(GL_LIGHT2, GL_POSITION, sp);
    glLightfv(GL_LIGHT2, GL_SPOT_DIRECTION, sd);

    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);

    material(0.7f, 0.7f, 0.75f, 0.2f, 8.0f);
    glVertexPointer(3, GL_FLOAT, 0, floorPos);
    glNormalPointer(GL_FLOAT, 0, floorNrm);
    glDrawElements(GL_TRIANGLES, GRID * GRID * 6, GL_UNSIGNED_SHORT, floorIdx);

    for (int i = 0; i < 6; i++) {
        glPushMatrix();
        float x = (i & 1) ? 1.8f : -1.8f;
        glTranslatef(x, 0.0f, -3.0f * i);
        if (i == 2) {
            glEnable(GL_COLOR_MATERIAL);
            glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
            glEnableClientState(GL_COLOR_ARRAY);
            glColorPointer(4, GL_UNSIGNED_BYTE, 0, sphereCol);
            material(1, 1, 1, 0.8f, 32.0f);
            drawSphere();
            glDisableClientState(GL_COLOR_ARRAY);
            glDisable(GL_COLOR_MATERIAL);
        } else {
            static const float cols[6][3] = {{0.9f, 0.3f, 0.2f}, {0.2f, 0.8f, 0.3f}, {1, 1, 1},
                                             {0.3f, 0.4f, 1.0f}, {0.9f, 0.8f, 0.2f}, {0.8f, 0.3f, 0.9f}};
            material(cols[i][0], cols[i][1], cols[i][2], 0.9f, 48.0f);
            drawSphere();
        }
        glPopMatrix();
    }

    if (bottom) {
        glPushMatrix();
        glTranslatef(0.0f, 0.3f, 0.5f);
        glRotatef(t * 40.0f, 0, 1, 0);
        glRotatef(25.0f, 1, 0, 0);
        glScalef(0.6f, 0.6f, 0.6f);
        material(1, 1, 1, 0.5f, 16.0f);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, 0, cubeUV);
        glVertexPointer(3, GL_FLOAT, 0, cubePos);
        glNormalPointer(GL_FLOAT, 0, cubeNrm);
        glDrawArrays(GL_QUADS, 0, 24);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisable(GL_TEXTURE_2D);
        glPopMatrix();
    }
    glDisableClientState(GL_NORMAL_ARRAY);
}

int main(void) {
    gl3dsInit();
    buildMeshes();

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 32, 32, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);
    glEnable(GL_LIGHT2);
    float white[4] = {0.8f, 0.8f, 0.75f, 1}, amb[4] = {0.15f, 0.15f, 0.2f, 1};
    glLightfv(GL_LIGHT0, GL_DIFFUSE, white);
    glLightfv(GL_LIGHT0, GL_SPECULAR, white);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    float red[4] = {1.0f, 0.2f, 0.1f, 1};
    glLightfv(GL_LIGHT1, GL_DIFFUSE, red);
    glLightfv(GL_LIGHT1, GL_SPECULAR, red);
    glLightf(GL_LIGHT1, GL_CONSTANT_ATTENUATION, 0.5f);
    glLightf(GL_LIGHT1, GL_QUADRATIC_ATTENUATION, 0.15f);
    float blue[4] = {0.3f, 0.5f, 1.0f, 1};
    glLightfv(GL_LIGHT2, GL_DIFFUSE, blue);
    glLightfv(GL_LIGHT2, GL_SPECULAR, blue);
    glLightf(GL_LIGHT2, GL_SPOT_CUTOFF, 30.0f);
    glLightf(GL_LIGHT2, GL_SPOT_EXPONENT, 4.0f);

    float fogc[4] = {0.45f, 0.5f, 0.6f, 1};
    glEnable(GL_FOG);
    glFogfv(GL_FOG_COLOR, fogc);

    float t = 0.0f;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;

        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);
        glClearColor(fogc[0], fogc[1], fogc[2], 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f * 400 / 240, 0.1f * 400 / 240, -0.1f, 0.1f, 0.2f, 60.0f);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 4.0f);
        glFogf(GL_FOG_END, 22.0f);
        drawScene(t, 0, tex);

        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustumf(-0.1f * 320 / 240, 0.1f * 320 / 240, -0.1f, 0.1f, 0.2f, 60.0f);
        glFogi(GL_FOG_MODE, GL_EXP2);
        glFogf(GL_FOG_DENSITY, 0.09f);
        drawScene(t, 1, tex);

        gl3dsSwapBuffers();
        t += 0.02f;
    }
    gl3dsExit();
    return 0;
}
