// Stereoscopic 3D: the top screen is drawn twice (gl3dsSelectEye) with off-axis frustums from
// gl3dsStereoFrustumf; the interocular distance follows the 3D slider. Objects in front of
// the convergence plane (z = -4) pop out of the screen, the others go behind it.
// The bottom screen shows the slider position as a bar (orange marker: demo separation used
// because the slider reads 0).
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>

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

static void drawScene(float t) {
    static const float pos[5][3] = {{-1.6f, 0.4f, -2.5f}, {1.4f, -0.5f, -3.0f}, {0, 0, -4.0f}, {-1.2f, -0.6f, -6.5f}, {1.8f, 0.7f, -8.0f}};
    static const float col[5][3] = {{1, 0.3f, 0.3f}, {0.3f, 1, 0.3f}, {1, 1, 1}, {0.3f, 0.5f, 1}, {1, 0.8f, 0.2f}};
    float lp[4] = {0.3f, 0.8f, 1.0f, 0};
    glLightfv(GL_LIGHT0, GL_POSITION, lp);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, cubePos);
    glNormalPointer(GL_FLOAT, 0, cubeNrm);
    for (int i = 0; i < 5; i++) {
        float d[4] = {col[i][0], col[i][1], col[i][2], 1};
        glMaterialfv(GL_FRONT, GL_AMBIENT_AND_DIFFUSE, d);
        glPushMatrix();
        glTranslatef(pos[i][0], pos[i][1], pos[i][2]);
        glRotatef(t * (30 + 10 * i), 0.3f, 1, 0.2f);
        glScalef(0.45f, 0.45f, 0.45f);
        glDrawArrays(GL_QUADS, 0, 24);
        glPopMatrix();
    }
    glDisableClientState(GL_NORMAL_ARRAY);
}

int main(void) {
    gl3dsConfig cfg = {GL3DS_INIT_STEREO, 0, 0};
    gl3dsInitEx(&cfg);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    float spec[4] = {0.5f, 0.5f, 0.5f, 1};
    glMaterialfv(GL_FRONT, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT, GL_SHININESS, 20);

    float t = 0;
    int demo = 1;
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        if (hidKeysDown() & KEY_A) demo = !demo;
        float slider = gl3dsGet3DSlider();
        // with the slider at 0 (or in emulators that do not report it) the demo separation
        // keeps both eyes rendered; press A to switch it off
        float depth = slider > 0.0f ? slider : (demo ? 1.0f : 0.0f);
        float iod = depth * 0.25f;
        int eyes = depth > 0.0f ? 2 : 1;

        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        for (int e = 0; e < eyes; e++) {
            gl3dsSelectEye(e == 0 ? GL3DS_EYE_LEFT : GL3DS_EYE_RIGHT);
            glViewport(0, 0, 400, 240);
            glClearColor(0.12f, 0.12f, 0.16f, 1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            float eye = eyes == 1 ? 0.0f : (e == 0 ? -1.0f : 1.0f);
            gl3dsStereoFrustumf(-0.1f * 400 / 240, 0.1f * 400 / 240, -0.1f, 0.1f, 0.2f, 30.0f, eye, iod, 4.0f);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            glEnable(GL_LIGHTING);
            glEnable(GL_DEPTH_TEST);
            drawScene(t);
        }
        gl3dsSelectEye(GL3DS_EYE_LEFT);

        gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
        glViewport(0, 0, 320, 240);
        glClearColor(0.1f, 0.1f, 0.1f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_LIGHTING);
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0, 320, 0, 240, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glColor3f(0.3f, 0.3f, 0.3f);
        glRectf(20, 100, 300, 140);
        glColor3f(0.2f, 0.8f, 1.0f);
        glRectf(20, 100, 20 + 280 * slider, 140);
        // demo separation in use: an orange marker
        if (slider == 0.0f && demo) { glColor3f(1.0f, 0.5f, 0.1f); glRectf(20, 60, 60, 80); }

        gl3dsSwapBuffers();
        t += 0.02f;
    }
    gl3dsExit();
    return 0;
}
