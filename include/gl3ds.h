/*
 * Opengl3DS - platform layer: context creation, screens, stereo, buffer swap, statistics.
 *
 * Typical frame:
 *     gl3dsInit();
 *     while (aptMainLoop()) {
 *         gl3dsSelectScreen(GL3DS_SCREEN_TOP);
 *         glViewport(0, 0, 400, 240);
 *         glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
 *         ... draw ...
 *         gl3dsSwapBuffers();
 *     }
 *     gl3dsExit();
 *
 * Window coordinates follow GL: origin at the bottom-left of the screen as the player sees it
 * (top screen 400x240, bottom screen 320x240); the library handles the sideways framebuffers.
 */
#ifndef GL3DS_H
#define GL3DS_H

#include <GL/gl.h>

#ifdef __cplusplus
extern "C" {
#endif

/* gl3dsConfig.flags */
#define GL3DS_INIT_STEREO       0x0001u  /* allocate the right-eye target of the top screen */
#define GL3DS_INIT_ANTIALIAS    0x0002u  /* top screen rendered at 2x2 and downscaled (SSAA) */
#define GL3DS_INIT_NO_GFX       0x0004u  /* the app called gfxInit* itself (and will gfxExit) */
#define GL3DS_INIT_NO_BOTTOM    0x0008u  /* no render target for the bottom screen (console) */
#define GL3DS_INIT_VSYNC_OFF    0x0010u  /* gl3dsSwapBuffers does not wait for the vertical blank */

typedef struct gl3dsConfig {
    unsigned flags;
    unsigned commandBufferSize;  /* bytes, GPU command list per frame (default 512 KB) */
    unsigned vertexRingSize;     /* bytes, linear-memory ring for client arrays / immediate mode
                                    per frame (default 1 MB, two of them are allocated) */
} gl3dsConfig;

/* Screens / eyes */
#define GL3DS_SCREEN_TOP        0
#define GL3DS_SCREEN_BOTTOM     1
#define GL3DS_EYE_LEFT          0
#define GL3DS_EYE_RIGHT         1

/* Depth buffer mode (gl3dsDepthMode) */
#define GL3DS_DEPTH_AUTO        0  /* W-buffer for perspective projections, Z-buffer otherwise */
#define GL3DS_DEPTH_Z           1  /* always the GL Z-buffer (window depth = z/w) */
#define GL3DS_DEPTH_W           2  /* W-buffer when the projection is a perspective one */

/* Returns 1 on success, 0 on failure (out of memory, citro3d already initialized...). */
int  gl3dsInit(void);
int  gl3dsInitEx(const gl3dsConfig* config);
void gl3dsExit(void);

/* Ends the frame: submits every queued draw, transfers the drawn screens and waits for the
 * vertical blank (unless GL3DS_INIT_VSYNC_OFF). The next GL draw starts a new frame. */
void gl3dsSwapBuffers(void);

/* Default framebuffer selection (framebuffer object 0). Changing the screen or eye does not
 * change glViewport: set it for the screen you draw on. */
void gl3dsSelectScreen(int screen);
void gl3dsSelectEye(int eye);
int  gl3dsGetScreenSize(int screen, int* width, int* height);
/* 3D slider position 0..1 (0 when the stereo target was not requested). */
float gl3dsGet3DSlider(void);

/* Multiplies the current matrix by an off-axis (asymmetric) frustum for one eye, like
 * glFrustumf with the frustum shifted so that both eyes converge on the plane at
 * `screenDistance`: eye = -1 (left) / +1 (right) / 0 (mono), `iod` = interocular distance
 * in eye units (scale it with gl3dsGet3DSlider()). Also translates the eye sideways. */
void gl3dsStereoFrustumf(GLfloat left, GLfloat right, GLfloat bottom, GLfloat top,
                         GLfloat zNear, GLfloat zFar, GLfloat eye, GLfloat iod, GLfloat screenDistance);

void gl3dsDepthMode(int mode);

/* Picks the entry point (DVLE index) of a shader given with glShaderBinary. */
void gl3dsShaderEntry(GLuint shader, GLint index);

typedef struct gl3dsStats {
    unsigned frame;            /* frames swapped so far */
    unsigned drawCalls;        /* draws submitted during the last frame */
    unsigned vertices;         /* vertices submitted during the last frame */
    unsigned midFrameFlushes;  /* times the GPU had to be flushed mid-frame (ring / command
                                  buffer full) during the last frame */
    unsigned ringBytes;        /* ring bytes used during the last frame */
    unsigned commandBytes;     /* command buffer bytes used during the last frame */
    float    cpuMs, gpuMs;     /* citro3d processing / drawing time of the last frame */
} gl3dsStats;

void gl3dsGetStats(gl3dsStats* stats);

#ifdef __cplusplus
}
#endif

#endif /* GL3DS_H */
