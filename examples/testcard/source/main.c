// Test card: one cell per feature, to check results against GL semantics in a screenshot.
// The top screen uses GL3DS_INIT_ANTIALIAS (2x2 supersampling).
//
// The base 16x16 texture has four quadrants (t = 0 is the bottom row, as in GL):
//   bottom-left red (a 1), bottom-right green (a 1), top-left blue (a 0.5), top-right white (a 0)
// Cells are drawn over dark gray with SRC_ALPHA / ONE_MINUS_SRC_ALPHA blending, texture
// coordinate (0, 0) at the bottom-left of each cell.
//
// Top row 1 (formats, GL_REPLACE): RGBA8, RGB8, RGB565 (packed), RGBA4 (packed),
//   RGB5_A1 (packed), LUMINANCE_ALPHA, LUMINANCE, ALPHA
// Top row 2 (formats): LUMINANCE4_ALPHA4, LUMINANCE4, ALPHA4, ETC1 (OES), 2x2 texture
//   (padded to 8x8 by replication), RGBA4 converted from RGBA data, NPOT accepted (green cell
//   = no error: stored resampled), glGetError after all the setup (green = no error)
// Top row 3 (texture environment, vertex color yellow): REPLACE, MODULATE, DECAL,
//   BLEND (env color magenta), ADD, COMBINE INTERPOLATE(texture, cyan, primary alpha),
//   COMBINE SUBTRACT (texture - primary), COMBINE DOT3_RGB(texture, constant)
// Top row 4 (multitexture / matrices): unit0 x unit1 stripes, 3 units (unit 2 adds a blue
//   tint), texture matrix rotate 90 (texcoords turned counter-clockwise: the image turns
//   clockwise), texture matrix scale 2 (REPEAT), lit + 2 texture units (GL_COLOR_MATERIAL
//   orange; unit 1 = COMBINE REPLACE(GL_PRIMARY_COLOR): plain orange, no stripes),
//   glDrawElements GL_TRIANGLE_STRIP, GL_UNSIGNED_INT indices, GL_TRIANGLE_FAN
// Bottom row 1 (sampling): REPEAT, MIRRORED_REPEAT, CLAMP_TO_EDGE, CLAMP_TO_BORDER (cyan),
//   NEAREST, LINEAR, mip level colors (1/4 size quad: level 2 = blue), generated mipmaps
// Bottom row 2 (depth / masks): GL_LESS (red behind green: green wins), GL_GREATER after a
//   glClearDepth(0) clear (red wins),
//   polygon offset (green coplanar on red, pushed back: red wins), color-masked clear
//   (red only: the cell turns red over the gray), depth mask off (second quad not
//   occluding: both visible), alpha test GL_LEQUAL 0.5, stencil INCR (overlap = 2 -> white),
//   scissor + clear inside a cell (yellow square)
#include <3ds.h>
#include <gl3ds.h>
#include <math.h>
#include <string.h>

static unsigned char rgba[16 * 16 * 4];
static GLuint tex[24];
static int errorsAfterSetup;
static int npotRejected;

static void quadrant(int x, int y, unsigned char* p) {
    int right = x >= 8, top = y >= 8;
    static const unsigned char c[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 128}, {255, 255, 255, 0}};
    memcpy(p, c[top * 2 + right], 4);
}

static GLuint makeTex(GLint internal, GLenum format, GLenum type, const void* data, int w, int h) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, data);
    return t;
}

// ETC1 block (big-endian 64 bits): individual mode, both halves the same 4-bit color,
// codeword 0, every pixel index 0 (modifier +2)
static void etc1Solid(unsigned char* b, int r, int g, int bl) {
    b[0] = (unsigned char)(r << 4 | r);
    b[1] = (unsigned char)(g << 4 | g);
    b[2] = (unsigned char)(bl << 4 | bl);
    b[3] = 0;
    b[4] = b[5] = b[6] = b[7] = 0;
}

static void setup(void) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) quadrant(x, y, &rgba[(y * 16 + x) * 4]);
    static unsigned char rgb[16 * 16 * 3], la[16 * 16 * 2], l[256], a[256];
    static unsigned short p565[256], p4444[256], p5551[256];
    for (int i = 0; i < 256; i++) {
        const unsigned char* p = &rgba[i * 4];
        rgb[i * 3 + 0] = p[0]; rgb[i * 3 + 1] = p[1]; rgb[i * 3 + 2] = p[2];
        unsigned char lum = (unsigned char)((p[0] + p[1] + p[2]) / 3);
        la[i * 2] = lum; la[i * 2 + 1] = p[3];
        l[i] = lum; a[i] = p[3];
        p565[i] = (unsigned short)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
        p4444[i] = (unsigned short)(((p[0] >> 4) << 12) | ((p[1] >> 4) << 8) | ((p[2] >> 4) << 4) | (p[3] >> 4));
        p5551[i] = (unsigned short)(((p[0] >> 3) << 11) | ((p[1] >> 3) << 6) | ((p[2] >> 3) << 1) | (p[3] >> 7));
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    tex[0] = makeTex(GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, rgba, 16, 16);
    tex[1] = makeTex(GL_RGB, GL_RGB, GL_UNSIGNED_BYTE, rgb, 16, 16);
    tex[2] = makeTex(GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, p565, 16, 16);
    tex[3] = makeTex(GL_RGBA, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, p4444, 16, 16);
    tex[4] = makeTex(GL_RGBA, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, p5551, 16, 16);
    tex[5] = makeTex(GL_LUMINANCE_ALPHA, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, la, 16, 16);
    tex[6] = makeTex(GL_LUMINANCE, GL_LUMINANCE, GL_UNSIGNED_BYTE, l, 16, 16);
    tex[7] = makeTex(GL_ALPHA, GL_ALPHA, GL_UNSIGNED_BYTE, a, 16, 16);
    tex[8] = makeTex(GL_LUMINANCE4_ALPHA4, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, la, 16, 16);
    tex[9] = makeTex(GL_LUMINANCE4, GL_LUMINANCE, GL_UNSIGNED_BYTE, l, 16, 16);
    tex[10] = makeTex(GL_ALPHA4, GL_ALPHA, GL_UNSIGNED_BYTE, a, 16, 16);
    // ETC1 8x8: blocks in raster order from t = 0: red, green / blue, white
    static unsigned char etc[4 * 8];
    etc1Solid(etc + 0, 15, 0, 0);
    etc1Solid(etc + 8, 0, 15, 0);
    etc1Solid(etc + 16, 0, 0, 15);
    etc1Solid(etc + 24, 15, 15, 15);
    glGenTextures(1, &tex[11]);
    glBindTexture(GL_TEXTURE_2D, tex[11]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_ETC1_RGB8_OES, 8, 8, 0, sizeof(etc), etc);
    static const unsigned char tiny[2 * 2 * 4] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 128, 255, 255, 255, 0};
    tex[12] = makeTex(GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, tiny, 2, 2);
    tex[13] = makeTex(GL_RGBA4, GL_RGBA, GL_UNSIGNED_BYTE, rgba, 16, 16);
    // stripes (luminance) for multitexture
    static unsigned char stripes[16 * 16];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) stripes[y * 16 + x] = (unsigned char)(((x >> 2) & 1) ? 255 : 90);
    tex[14] = makeTex(GL_LUMINANCE, GL_LUMINANCE, GL_UNSIGNED_BYTE, stripes, 16, 16);
    static const unsigned char blueTint[8 * 8 * 3] = {0};
    static unsigned char bt[8 * 8 * 3];
    (void)blueTint;
    for (int i = 0; i < 64; i++) { bt[i * 3] = 0; bt[i * 3 + 1] = 0; bt[i * 3 + 2] = 160; }
    tex[15] = makeTex(GL_RGB, GL_RGB, GL_UNSIGNED_BYTE, bt, 8, 8);
    // explicit mip levels with distinct colors: 32 red, 16 green, 8 blue
    glGenTextures(1, &tex[16]);
    glBindTexture(GL_TEXTURE_2D, tex[16]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    static unsigned char lv[32 * 32 * 3];
    static const unsigned char lc[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255}};
    for (int level = 0, s = 32; s >= 1; level++, s >>= 1) {
        for (int i = 0; i < s * s; i++) memcpy(&lv[i * 3], lc[level], 3);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGB, s, s, 0, GL_RGB, GL_UNSIGNED_BYTE, lv);
    }
    // generated mipmaps of the quadrant texture (32x32 copy)
    static unsigned char big[32 * 32 * 4];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) quadrant(x / 2, y / 2, &big[(y * 32 + x) * 4]);
    glGenTextures(1, &tex[17]);
    glBindTexture(GL_TEXTURE_2D, tex[17]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, big);
    errorsAfterSetup = glGetError();
    // NPOT (12x12) is accepted (stored resampled to 16x16)
    glGenTextures(1, &tex[18]);
    glBindTexture(GL_TEXTURE_2D, tex[18]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 12, 12, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    npotRejected = glGetError() == GL_NO_ERROR;  /* green = accepted */
}

static float cw, ch;  // cell size of the current screen
static float screenH;
static int cols;

static void cellRect(int c, int r, float* x0, float* y0, float* s) {
    *s = (cw < ch ? cw : ch) * 0.8f;
    *x0 = c * cw + (cw - *s) * 0.5f;
    *y0 = screenH - (r + 1) * ch + (ch - *s) * 0.5f;  // row 0 at the top
}

// textured quad in cell (c, r) (r counted from the top row), texcoords scaled by k
static void texCell(int c, int r, float k) {
    float x, y, s;
    cellRect(c, r, &x, &y, &s);
    glBegin(GL_QUADS);
    glMultiTexCoord2f(GL_TEXTURE1, 0, 0); glMultiTexCoord2f(GL_TEXTURE2, 0, 0); glTexCoord2f(0, 0); glVertex2f(x, y);
    glMultiTexCoord2f(GL_TEXTURE1, k, 0); glMultiTexCoord2f(GL_TEXTURE2, 1, 0); glTexCoord2f(k, 0); glVertex2f(x + s, y);
    glMultiTexCoord2f(GL_TEXTURE1, k, k); glMultiTexCoord2f(GL_TEXTURE2, 1, 1); glTexCoord2f(k, k); glVertex2f(x + s, y + s);
    glMultiTexCoord2f(GL_TEXTURE1, 0, k); glMultiTexCoord2f(GL_TEXTURE2, 0, 1); glTexCoord2f(0, k); glVertex2f(x, y + s);
    glEnd();
}

static void colorCell(int c, int r, float inset, float z) {
    float x, y, s;
    cellRect(c, r, &x, &y, &s);
    glBegin(GL_QUADS);
    glVertex3f(x + inset, y + inset, z); glVertex3f(x + s - inset, y + inset, z);
    glVertex3f(x + s - inset, y + s - inset, z); glVertex3f(x + inset, y + s - inset, z);
    glEnd();
}

static void useTex(GLuint t) {
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, t);
}

static void screenSetup(int w, int h, int ncols, int nrows) {
    glViewport(0, 0, w, h);
    glClearColor(0.2f, 0.2f, 0.2f, 1);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    screenH = (float)h;
    cw = (float)w / ncols;
    ch = (float)h / nrows;
    cols = ncols;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1, 1, 1, 1);
}

static void topScreen(void) {
    gl3dsSelectScreen(GL3DS_SCREEN_TOP);
    screenSetup(400, 240, 8, 4);
    // row 1: formats
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    for (int i = 0; i < 8; i++) { useTex(tex[i]); texCell(i, 0, 1); }
    // row 2
    for (int i = 0; i < 6; i++) { useTex(tex[8 + i]); texCell(i, 1, 1); }
    glDisable(GL_TEXTURE_2D);
    glColor3f(npotRejected ? 0 : 1, npotRejected ? 1 : 0, 0); colorCell(6, 1, 6, 0);
    glColor3f(errorsAfterSetup ? 1 : 0, errorsAfterSetup ? 0 : 1, 0); colorCell(7, 1, 6, 0);
    // row 3: texture environment, vertex color yellow
    useTex(tex[0]);
    static const GLenum modes[5] = {GL_REPLACE, GL_MODULATE, GL_DECAL, GL_BLEND, GL_ADD};
    float magenta[4] = {1, 0, 1, 1}, cyan[4] = {0, 1, 1, 1};
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, magenta);
    for (int i = 0; i < 5; i++) {
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, modes[i]);
        glColor4f(1, 1, 0, 1);
        texCell(i, 2, 1);
    }
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, cyan);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC2_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
    glColor4f(1, 1, 0, 0.5f);  // primary alpha 0.5: half texture, half cyan
    texCell(5, 2, 1);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_SUBTRACT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_COLOR);
    glColor4f(0.5f, 0.0f, 0.0f, 1);  // texture - (0.5, 0, 0)
    texCell(6, 2, 1);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_DOT3_RGB);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_CONSTANT);
    float dotc[4] = {1.0f, 0.5f, 0.5f, 1};  // (1,.5,.5) -> (1,0,0) as a vector: dot = red channel
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, dotc);
    glColor4f(1, 1, 1, 1);
    texCell(7, 2, 1);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    // row 4: multitexture: unit 0 quadrants x unit 1 stripes
    glColor4f(1, 1, 1, 1);
    glActiveTexture(GL_TEXTURE1);
    useTex(tex[14]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glActiveTexture(GL_TEXTURE0);
    useTex(tex[1]);
    texCell(0, 3, 1);
    // + unit 2: ADD a blue tint
    glActiveTexture(GL_TEXTURE2);
    useTex(tex[15]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    glActiveTexture(GL_TEXTURE0);
    texCell(1, 3, 1);
    glActiveTexture(GL_TEXTURE2); glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE1); glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    // texture matrix: rotate 90 degrees around the center
    glMatrixMode(GL_TEXTURE);
    glTranslatef(0.5f, 0.5f, 0); glRotatef(90, 0, 0, 1); glTranslatef(-0.5f, -0.5f, 0);
    useTex(tex[1]);
    texCell(2, 3, 1);
    glLoadIdentity();
    glScalef(2, 2, 1);
    texCell(3, 3, 1);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glDisable(GL_TEXTURE_2D);
    // lit quad with color material (normal towards the viewer), unit 0 stripes x lit color,
    // unit 1 GL_COMBINE REPLACE(GL_PRIMARY_COLOR): the lit color reaches unit 1 through the
    // combiner buffer -> plain lit orange, no stripes
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_COLOR_MATERIAL);
    float lp[4] = {0, 0, 1, 0};
    glLightfv(GL_LIGHT0, GL_POSITION, lp);
    glNormal3f(0, 0, 1);
    glColor4f(1.0f, 0.5f, 0.0f, 1);  // lit orange (ambient 0.2 + diffuse 1)
    useTex(tex[14]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glActiveTexture(GL_TEXTURE1);
    useTex(tex[1]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
    glActiveTexture(GL_TEXTURE0);
    texCell(4, 3, 1);
    glActiveTexture(GL_TEXTURE1);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_LIGHTING);
    // indexed triangle strip / 32-bit indices / fan
    float x, y, s;
    cellRect(5, 3, &x, &y, &s);
    float strip[8] = {x, y, x + s, y, x, y + s, x + s, y + s};
    unsigned short sidx[4] = {0, 1, 2, 3};
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(2, GL_FLOAT, 0, strip);
    glColor3f(0.3f, 0.6f, 1.0f);
    glDrawElements(GL_TRIANGLE_STRIP, 4, GL_UNSIGNED_SHORT, sidx);
    cellRect(6, 3, &x, &y, &s);
    float tri[8] = {x, y, x + s, y, x + s, y + s, x, y + s};
    unsigned int uidx[6] = {0, 1, 2, 0, 2, 3};
    glVertexPointer(2, GL_FLOAT, 0, tri);
    glColor3f(1.0f, 0.4f, 0.7f);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, uidx);
    cellRect(7, 3, &x, &y, &s);
    float fan[2 * 10];
    fan[0] = x + s / 2; fan[1] = y + s / 2;
    for (int i = 0; i <= 8; i++) {
        float a = i * 6.2831853f / 8;
        fan[2 + i * 2] = x + s / 2 + s / 2 * cosf(a);
        fan[3 + i * 2] = y + s / 2 + s / 2 * sinf(a);
    }
    glVertexPointer(2, GL_FLOAT, 0, fan);
    glColor3f(0.9f, 0.9f, 0.3f);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 10);
    glDisableClientState(GL_VERTEX_ARRAY);
}

static void bottomScreen(void) {
    gl3dsSelectScreen(GL3DS_SCREEN_BOTTOM);
    screenSetup(320, 240, 8, 2);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    // row 1: wrap modes over texcoords -0.5..1.5
    static const GLenum wraps[4] = {GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER};
    float border[4] = {0, 1, 1, 1};
    useTex(tex[1]);
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glMatrixMode(GL_TEXTURE);
    glTranslatef(-0.5f, -0.5f, 0);
    glScalef(2, 2, 1);
    glMatrixMode(GL_MODELVIEW);
    for (int i = 0; i < 4; i++) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wraps[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wraps[i]);
        texCell(i, 0, 1);
    }
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    // NEAREST / LINEAR magnification of the 2x2 corner: texcoords 0.25..0.75
    glMatrixMode(GL_TEXTURE);
    glTranslatef(0.25f, 0.25f, 0);
    glScalef(0.5f, 0.5f, 1);
    glMatrixMode(GL_MODELVIEW);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    texCell(4, 0, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    texCell(5, 0, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    // mip levels: a 8x8 quad of the 32x32 texture samples level 2 (blue)
    useTex(tex[16]);
    float x, y, s;
    cellRect(6, 0, &x, &y, &s);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y);
    glTexCoord2f(1, 0); glVertex2f(x + 8, y);
    glTexCoord2f(1, 1); glVertex2f(x + 8, y + 8);
    glTexCoord2f(0, 1); glVertex2f(x, y + 8);
    glEnd();
    // the full-size quad samples level 0 (red)
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x + 10, y + 10);
    glTexCoord2f(1, 0); glVertex2f(x + s, y + 10);
    glTexCoord2f(1, 1); glVertex2f(x + s, y + s);
    glTexCoord2f(0, 1); glVertex2f(x + 10, y + s);
    glEnd();
    // generated mipmaps, minified 2x: quadrants still visible
    useTex(tex[17]);
    cellRect(7, 0, &x, &y, &s);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y);
    glTexCoord2f(1, 0); glVertex2f(x + 16, y);
    glTexCoord2f(1, 1); glVertex2f(x + 16, y + 16);
    glTexCoord2f(0, 1); glVertex2f(x, y + 16);
    glEnd();
    glDisable(GL_TEXTURE_2D);

    // row 2: depth tests (z = +0.5 is nearer than -0.5 in this ortho: eye z = -z)
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glColor3f(0, 0.8f, 0); colorCell(0, 1, 6, 0.5f);   // near green first
    glColor3f(0.9f, 0, 0); colorCell(0, 1, 0, -0.5f);  // far red: only its border shows
    glClearDepth(0.0f);  // GL_GREATER needs a depth buffer cleared to the near value
    glClear(GL_DEPTH_BUFFER_BIT);
    glClearDepth(1.0f);
    glDepthFunc(GL_GREATER);
    glColor3f(0, 0.8f, 0); colorCell(1, 1, 6, 0.5f);
    glColor3f(0.9f, 0, 0); colorCell(1, 1, 0, -0.5f);  // farther: passes GREATER, covers all
    glDepthFunc(GL_LEQUAL);
    glClear(GL_DEPTH_BUFFER_BIT);
    // polygon offset: red first, then a coplanar green pushed back -> red stays
    glColor3f(0.9f, 0, 0); colorCell(2, 1, 0, 0);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0, 64);
    glColor3f(0, 0.8f, 0); colorCell(2, 1, 6, 0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_TEST);
    // color-masked clear: only red is cleared to 1 inside the cell (gray 0.2 -> (1, .2, .2))
    cellRect(3, 1, &x, &y, &s);
    glEnable(GL_SCISSOR_TEST);
    glScissor((int)x, (int)y, (int)s, (int)s);
    glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE);
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
    // depth mask off: the first quad does not write depth, the second (farther) still draws
    glEnable(GL_DEPTH_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDepthMask(GL_FALSE);
    glColor3f(0, 0.8f, 0); colorCell(4, 1, 0, 0.5f);
    glDepthMask(GL_TRUE);
    glColor3f(0.9f, 0, 0); colorCell(4, 1, 8, -0.5f);
    glDisable(GL_DEPTH_TEST);
    // alpha test LEQUAL 0.5 on the quadrant texture: keeps blue (0.5) and white (0) halves
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_LEQUAL, 0.5f);
    useTex(tex[0]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    texCell(5, 1, 1);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_ALPHA_TEST);
    // stencil INCR: two overlapping quads, then white where stencil == 2
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 0, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    cellRect(6, 1, &x, &y, &s);
    glColor3f(0.3f, 0.3f, 0.8f);
    glRectf(x, y, x + s * 0.65f, y + s * 0.65f);
    glRectf(x + s * 0.35f, y + s * 0.35f, x + s, y + s);
    glStencilFunc(GL_EQUAL, 2, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glColor3f(1, 1, 1);
    glRectf(x, y, x + s, y + s);
    glDisable(GL_STENCIL_TEST);
    // scissored clear (quad path not needed: a fill would cover all, so it is a quad)
    cellRect(7, 1, &x, &y, &s);
    glEnable(GL_SCISSOR_TEST);
    glScissor((int)(x + s / 4), (int)(y + s / 4), (int)(s / 2), (int)(s / 2));
    glClearColor(1, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

int main(void) {
    gl3dsConfig cfg = {GL3DS_INIT_ANTIALIAS, 0, 0};
    gl3dsInitEx(&cfg);
    setup();
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        topScreen();
        bottomScreen();
        gl3dsSwapBuffers();
    }
    gl3dsExit();
    return 0;
}
