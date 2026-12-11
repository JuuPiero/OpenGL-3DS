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

/* Programmable path: a PICA vertex shader writes PICA clip space, where z runs from -w (near)
 * to 0 (far) and the default framebuffer is rotated a quarter turn (sideways screens). The
 * fixed-function path applies this automatically; user shaders get it by building their
 * projection matrix with these helpers (for the framebuffer bound at call time):
 *   gl3dsClipFixMatrix(out)  : the fix matrix itself (column-major, like GL)
 *   gl3dsFixProjection(m)    : m = fix * m (m = a GL projection matrix, column-major) */
void gl3dsClipFixMatrix(GLfloat out[16]);
void gl3dsFixProjection(GLfloat m[16]);

/* Picks the entry point (DVLE index) of a shader given with glShaderBinary. */
void gl3dsShaderEntry(GLuint shader, GLint index);

/* Geometry shaders: number of vertex shader output registers a geometry shader invocation
 * receives (picasso "point" mode inputs v0..v(stride-1)). 0 (default) = the vertex shader's
 * output count, i.e. one vertex per invocation (point sprites from GL_POINTS). Use
 * 3 * outputs for triangles. Applied by the next glLinkProgram. With a geometry shader, every
 * GL primitive mode (GL_POINTS and GL_LINES* included) is drawn as GPU_GEOMETRY_PRIM. */
void gl3dsProgramGeometryStride(GLuint program, GLint stride);

typedef struct gl3dsStats {
    unsigned frame;            /* frames swapped so far */
    unsigned drawCalls;        /* draws submitted during the last frame */
    unsigned vertices;         /* vertices submitted during the last frame */
    unsigned midFrameFlushes;  /* times the GPU had to be flushed mid-frame (ring / command
                                  buffer full) during the last frame */
    unsigned ringBytes;        /* ring bytes used during the last frame */
    unsigned commandBytes;     /* command buffer bytes used during the last frame */
    float    cpuMs, gpuMs;     /* citro3d processing / drawing time of the last frame */
    unsigned glslBaked;        /* GLSL programs loaded from baked containers (gl3dsRegisterBakedPrograms) so far */
    unsigned glslCompiled;     /* GLSL programs compiled at run time so far */
    float    waitMs;           /* time the CPU spent waiting during the last frame: the frame start
                                  (previous frame + vblank with vsync) and mid-frame flushes. CPU
                                  work of a frame = wall time between swaps - waitMs */
} gl3dsStats;

void gl3dsGetStats(gl3dsStats* stats);

/* GPU timeline profiling, for real hardware (Citra completes GPU work at once: its times mean nothing).
 * citro3d runs a frame's gx queue (command lists, memory fills, texture copies, the display transfers to the
 * screens) when the frame ends; while profiling, each queue entry is timed by its completion interrupt (GSP event
 * callbacks for PSC0, PSC1, P3D, PPF and DMA are installed: don't use those callbacks meanwhile) and the GPU time
 * of a frame is split into sections named by gl3dsGpuMarker. A frame's record is complete after the next frame
 * started drawing (its C3D_FrameBegin waited for the queue). Profiling costs one extra command list per marker
 * (a few microseconds of GPU time) and a short CPU wait per queue run for the last interrupt. Off by default:
 * gl3dsGpuMarker then returns at once. */
#define GL3DS_GPU_MAX_SECTIONS 16
typedef struct gl3dsGpuSection {
    const char* label;   /* interned (valid until gl3dsExit); "other" = work queued before the first marker */
    float    ms;         /* GPU time of the queue entries added under this label */
    unsigned lists, fills, copies;
} gl3dsGpuSection;
typedef struct gl3dsGpuFrame {
    unsigned frame;      /* gl3dsStats.frame of that frame */
    float    gpuMs;      /* sum over the frame's queue runs of queue start -> last completion */
    float    presentMs;  /* display transfers to the screens (part of gpuMs) */
    float    submitMs;   /* CPU time of C3D_FrameEnd (split + data cache flush of the linear heap + queue start) */
    unsigned runs;       /* queue runs: 1 + mid-frame flushes / synchronous read-backs */
    unsigned complete;   /* 0 = an interrupt was missed or too many entries: times are partial */
    unsigned sectionCount;
    gl3dsGpuSection sections[GL3DS_GPU_MAX_SECTIONS];
} gl3dsGpuFrame;

void gl3dsGpuProfile(int enable);
int gl3dsGpuProfiling(void);
/* Names the GPU work queued from now on (the work so far becomes its own command list). Returns the previous
 * label so a library can restore it (gl3dsGpuMarker(prev)); NULL when profiling is off. */
const char* gl3dsGpuMarker(const char* label);
/* 1 = a frame's GPU work completed since the last call: its record is in *out. */
int gl3dsGetGpuFrame(gl3dsGpuFrame* out);
/* Interrupts seen since profiling started: PSC0, PSC1, P3D, PPF, DMA. */
void gl3dsGpuEventCounts(unsigned counts[5]);

/* GLSL programs baked at build time from source files (glsl2pica --bake out.c a.vert a.frag ...):
 * the generated C file registers its table from a constructor. glCompileShader of a registered
 * source does not run the compiler, and glLinkProgram of a registered vertex + fragment pair loads
 * the baked program container: GLSL given as text at run time (three.js style) costs nothing
 * when it was baked, and works with libopengl3ds_noglsl.a. Unbaked sources fall back to the
 * runtime compiler (when linked). Hash: FNV-1a 32 of the exact source bytes. */
typedef struct gl3dsBakedProgram {
    unsigned vsHash, fsHash;    /* gl3dsGlslHash of the vertex / fragment sources */
    const void* data;           /* program container (GL_PROGRAM_BINARY_GLSL_PICA_3DS) */
    unsigned size;
} gl3dsBakedProgram;
void gl3dsRegisterBakedPrograms(const gl3dsBakedProgram* programs, int count);
unsigned gl3dsGlslHash(const char* source, int length);

#ifdef __cplusplus
}
#endif

#endif /* GL3DS_H */
