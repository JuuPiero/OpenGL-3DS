// Internal state of the GL implementation on top of citro3d.
//
// Conventions:
//  - One global Context `G` in static storage: citro3d keeps pointers into it (light env,
//    lights, LUTs, framebuffers), so nothing in it may move.
//  - Entry points record GL state and set dirty bits; draw calls run validate(), which uploads
//    only dirty state to citro3d (which has its own dirty tracking for the GPU registers).
//  - "Stamps" track GPU work: G.stamp is the generation being recorded, G.completed the last
//    one known finished. An object whose useStamp > G.completed may still be read by the GPU:
//    modifying it copies it first (buffers, textures) and freeing it is deferred.
#pragma once
#include <3ds.h>
#include <citro3d.h>
#include <GL/gl.h>
#include <gl3ds.h>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <new>
#include "core/mat4.h"
#include "core/tev.h"
#include "core/glmap.h"
#include "core/luts.h"
#include "glsl/container.h"

namespace gl3ds {

// ---------------------------------------------------------------------------------------------
// Dirty bits
enum : uint32_t {
    D_FRAMEBUFFER = 1u << 0,   // render target selection
    D_VIEWPORT    = 1u << 1,   // viewport + scissor
    D_DEPTHTEST   = 1u << 2,   // depth test / func / write mask / color mask
    D_DEPTHMAP    = 1u << 3,   // depth range, polygon offset, Z/W buffer
    D_BLEND       = 1u << 4,   // blend / logic op
    D_ALPHATEST   = 1u << 5,
    D_STENCIL     = 1u << 6,
    D_CULL        = 1u << 7,
    D_PROGRAM     = 1u << 8,   // shader program selection (fixed-function variant / user)
    D_MATRICES    = 1u << 9,   // fixed-function transform uniforms
    D_TEXTURES    = 1u << 10,  // texture unit bindings / parameters
    D_TEXENV      = 1u << 11,  // combiner stages
    D_LIGHTING    = 1u << 12,  // light env parameters
    D_FOG         = 1u << 13,
    D_UNIFORMS    = 1u << 14,  // user program uniforms
    D_ALL         = 0xFFFFFFFFu,
};

// ---------------------------------------------------------------------------------------------
// Objects

template <class T>
struct NameTable {
    T** items = nullptr;
    uint32_t cap = 0;
    T* get(GLuint name) const { return name < cap ? items[name] : nullptr; }
    bool set(GLuint name, T* obj);   // grows the table (allocation only when names grow)
    GLuint freeName(GLuint from = 1) const;
};

struct BufferObj {
    GLuint name = 0;
    uint8_t* data = nullptr;  // linear memory
    uint32_t size = 0;
    GLenum usage = GL_STATIC_DRAW;
    bool mapped = false;
    uint32_t mapOffset = 0, mapLength = 0;  // glMapBufferRange
    GLbitfield mapAccess = 0;
    uint32_t useStamp = 0;
};

struct TextureObj {
    GLuint name = 0;
    GLenum target = 0;          // GL_TEXTURE_2D once bound
    C3D_Tex tex;                // tex.data == nullptr while no storage
    int levels = 0;             // allocated mip levels beyond level 0 (C3D maxLevel)
    int glWidth = 0, glHeight = 0;  // GL level-0 size (before padding to 8)
    int repX = 1, repY = 1;     // replication factor of images smaller than 8x8
    pica::TexFmt fmt = pica::TF_NONE;
    GLenum baseFormat = GL_RGBA;
    GLint internalFormat = GL_RGBA;
    uint32_t definedLevels = 0; // bit n: level n was specified
    // parameters
    GLenum minFilter = GL_NEAREST_MIPMAP_LINEAR, magFilter = GL_LINEAR;
    GLenum wrapS = GL_REPEAT, wrapT = GL_REPEAT;
    float border[4] = {0, 0, 0, 0};
    float lodBias = 0.0f;
    int maxLevelParam = 1000;
    uint32_t useStamp = 0;
    int fboRefs = 0;
    // cube maps (PICA texture unit 0 only): six faces, tex.cube points at cubeData
    C3D_TexCube cubeData;
    // GL_TEXTURE_MIN_LOD / MAX_LOD (integer levels on the PICA)
    float minLod = -1000.0f, maxLod = 1000.0f;
    // depth textures / shadow comparison
    GLenum compareMode = GL_NONE, compareFunc = GL_LEQUAL;
    float shadowBias = 0.0f;        // GL_TEXTURE_SHADOW_BIAS_3DS
    // (the 1-byte fields last, together: no padding)
    bool vram = false;
    bool generateMipmap = false;
    bool isCube = false;
    uint8_t facesDefined = 0;
    bool depthTex = false;
    bool shadowPerspective = false; // GL_TEXTURE_SHADOW_PERSPECTIVE_3DS
    bool npot = false;              // stored resampled to a power of two
};

struct ShaderObj {
    GLuint name = 0;
    GLenum type = 0;
    uint32_t* code = nullptr;   // persistent copy of the shbin (DVLB points into it)
    DVLB_s* dvlb = nullptr;
    int entry = 0;
    int refs = 0;
    const char* log = "";
    char* source = nullptr;     // glShaderSource (malloc'd, NUL-terminated)
    uint32_t sourceLen = 0;
    uint8_t* ctr = nullptr;     // GL_SHADER_BINARY_GLSL_PICA_3DS program container (malloc'd)
    uint32_t ctrSize = 0;
    // (the 1-byte fields last, together: no padding)
    bool compiled = false;
    bool deletePending = false;
    bool logOwned = false;      // log is malloc'd
};

struct ProgramObj {
    GLuint name = 0;
    ShaderObj* vs = nullptr;
    ShaderObj* gs = nullptr;
    ShaderObj* fs = nullptr;    // GLSL fragment shader (source or program container)
    shaderProgram_s prog;
    bool progInit = false;
    bool linked = false;
    bool deletePending = false;
    const char* log = "";
    int gsStride = 0;
    // uniform shadow (per stage): float regs, int regs, bools
    C3D_FVec fv[2][96];
    C3D_IVec iv[2][4];
    uint16_t bools[2];
    uint32_t fvDirty[2][3];     // 96 bits
    uint8_t ivDirty[2];
    bool boolDirty[2];
    uint16_t inputMask = 0;     // input registers declared by the vertex shader (if known)
    // GLSL programs (program container: baked by glsl2pica or built by the runtime compiler)
    bool glsl = false;
    bool logOwned = false;
    uint8_t* ctr = nullptr;               // owned copy (malloc: 8-aligned)
    uint32_t ctrSize = 0;
    const glsl::CtrHeader* hdr = nullptr;
    uint32_t* shcode = nullptr;           // private copy of the .shbin (the DVLB points into it)
    DVLB_s* dvlb = nullptr;
    float* fsSlots = nullptr;             // fragment uniform values, hdr->fsSlots float4
    int8_t* samplerUnit = nullptr;        // per uniform entry: GL texture unit (samplers)
    bool fsDirty = true;
    int clipState = -1;                   // orientation of the clip fix last written (0 FBO, 1 screen)
    char* bindName[16];                   // glBindAttribLocation (runtime compiler)
};

struct RenderbufferObj {
    GLuint name = 0;
    GLenum format = 0;
    int width = 0, height = 0;
    void* buf = nullptr;        // VRAM
    GPU_DEPTHBUF depthFmt = GPU_RB_DEPTH24_STENCIL8;
    bool color = false;          // color renderbuffer (GL_RGBA4 / RGB5_A1 / RGB565 / RGBA8 / RGB8)
    GPU_COLORBUF colorFmt = GPU_RB_RGBA8;
    uint32_t useStamp = 0;
};

struct FramebufferObj {
    GLuint name = 0;
    TextureObj* color = nullptr;
    int colorLevel = 0;
    RenderbufferObj* depth = nullptr;
    RenderbufferObj* colorRb = nullptr;   // color renderbuffer attachment (instead of a texture)
    TextureObj* depthTex = nullptr;   // depth texture (shadow map) attachment
    C3D_FrameBuf fb;
    bool fbValid = false;
};

// ---------------------------------------------------------------------------------------------
// Vertex arrays

struct ArrayState {
    bool enabled = false;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    GLsizei stride = 0;          // as given (0 = packed)
    const uint8_t* pointer = nullptr;
    BufferObj* buffer = nullptr; // bound GL_ARRAY_BUFFER at *Pointer time (pointer = offset)
    GLboolean normalized = GL_FALSE;
};

enum { ATTR_POS = 0, ATTR_COLOR = 1, ATTR_NORMAL = 2, ATTR_TC0 = 3, ATTR_TC1 = 4, ATTR_TC2 = 5 };

// ---------------------------------------------------------------------------------------------
// Lighting / fog / texture environment

struct LightState {
    float ambient[4] = {0, 0, 0, 1};
    float diffuse[4] = {0, 0, 0, 1};
    float specular[4] = {0, 0, 0, 1};
    float position[4] = {0, 0, 1, 0};   // eye space
    float spotDir[3] = {0, 0, -1};      // eye space
    float spotExponent = 0.0f, spotCutoff = 180.0f;
    float att[3] = {1, 0, 0};
    // GL_3DS_lighting_luts: custom tables (256 samples) replacing the GL parameters
    bool customSpot = false, customDA = false;
    uint32_t spotVersion = 0, daVersion = 0;
    float daStart = 0, daEnd = 1;
    float spotTable[256];
    float daTable[256];
};

struct MaterialState {
    float ambient[4] = {0.2f, 0.2f, 0.2f, 1.0f};
    float diffuse[4] = {0.8f, 0.8f, 0.8f, 1.0f};
    float specular[4] = {0, 0, 0, 1};
    float emission[4] = {0, 0, 0, 1};
    float shininess = 0.0f;
    bool customLut = false;     // glMaterialLut3DS
    GLenum lutInput = 0;
    uint32_t lutVersion = 0;
    float lutTable[256];
};

// Persistent citro3d lighting objects (never move).
struct PicaLights {
    C3D_LightEnv env;
    C3D_Light lights[8];
    C3D_LightLut specLut;
    C3D_LightLut spotLut[8];
    C3D_LightLutDA daLut[8];
    float specShininess = -1.0f;
    float spotKey[8][2];
    float daKey[8][3];
    uint32_t spotCustomKey[8];  // version + 1 of the custom table uploaded (0 = GL parameters)
    uint32_t daCustomKey[8];
    uint32_t specCustomKey = 0;
    int clampHighlights = -1;
    int bumpKey = -1, shadowKey = -1;
};

// GL_3DS_procedural_texture (proctex.cpp)
struct ProcTexState {
    bool enabled = false, initialized = false, bound = false, dirty = true;
    int coord = 0, width = 256;
    C3D_ProcTex pt;
    C3D_ProcTexLut lut[3];
    C3D_ProcTexColorLut colorLut;
};

struct CombinerState {
    int stages = 1;
    TevStage st[6];
    uint8_t bufWriteRgb = 0, bufWriteAlpha = 0;
    uint32_t bufColor = 0xFFFFFFFF;
};

// ---------------------------------------------------------------------------------------------
// Immediate mode

struct ImmediateState {
    bool inside = false;     // between glBegin / glEnd
    GLenum mode = 0;
    uint8_t* base = nullptr; // first vertex of the current batch in the ring
    uint32_t count = 0;      // vertices in the batch (including earlier merged glBegin/glEnd)
    uint32_t primStart = 0;  // first vertex of the current glBegin
    uint16_t stride = 0;
    uint8_t layout = 0;      // bit 0 normal, bits 1..3 texcoord units
    bool pending = false;    // a batch waits to be drawn (can be merged with the next glBegin)
    float color[4] = {1, 1, 1, 1};
    float normal[3] = {0, 0, 1};
    float tc[3][4] = {{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}};
};

// ---------------------------------------------------------------------------------------------
// Fixed-function shader variants

enum { FF_UNLIT = 0, FF_LIT = 1, FF_TEXGEN = 2, FF_COUNT = 3 };

struct FFProgram {
    shaderProgram_s prog;
    int8_t uMvp = -1, uProj = -1, uMv = -1, uNrm = -1, uTex[3] = {-1, -1, -1}, uScale = -1;
    int8_t uTgPlane = -1, uTgWeight = -1, uClip = -1;   // FF_TEXGEN (GLSL-built variant)
    int8_t uViewSel = -1;
    bool glsl = false;   // projection given unfixed, clip fix uniform
};

struct DeferredFree {
    void* ptr;
    uint32_t stamp;
    uint8_t kind;  // 0 linear, 1 vram
};

// ---------------------------------------------------------------------------------------------

struct Context {
    bool initialized = false;
    bool inFrame = false;
    uint32_t flags = 0;
    uint32_t cmdBufBytes = 0;
    GLenum error = GL_NO_ERROR;
    uint32_t dirty = D_ALL;

    // GPU work tracking
    uint32_t stamp = 1, completed = 0;
    uint32_t queueEntries = 0;       // gx queue entries added during this frame
    DeferredFree* frees = nullptr;
    uint32_t freeCount = 0, freeCap = 0;

    // linear ring for client arrays / immediate mode
    uint8_t* ring = nullptr;
    uint32_t ringSize = 0, ringUsed = 0, ringPeak = 0;

    // render targets
    C3D_RenderTarget* screens[3] = {nullptr, nullptr, nullptr};  // top left, top right, bottom
    int screen = GL3DS_SCREEN_TOP, eye = GL3DS_EYE_LEFT;
    int ssaa = 1;                        // 2 with GL3DS_INIT_ANTIALIAS (top screen)
    int fbScale = 1;                     // supersampling factor of the current target
    bool stereo = false;
    FramebufferObj* drawFbo = nullptr;   // null = default (screen)
    C3D_FrameBuf* curFb = nullptr;       // framebuffer drawn on (valid in a frame)
    bool curRotated = true;
    int fbW = 240, fbH = 400;            // GPU framebuffer size
    int winW = 400, winH = 240;          // GL window size

    // fixed-function programs
    FFProgram ff[FF_COUNT];
    DVLB_s* ffDvlb = nullptr;
    DVLB_s* ffTexgenDvlb = nullptr;
    int boundFF = -1;                    // FF variant bound in citro3d (-1 = none / user)
    ProgramObj* boundUser = nullptr;
    C3D_Tex dummyTex;                    // 8x8 white, bound to unused units

    // ------------------------------------------------------------------ GL state
    // capabilities
    bool depthTest = false, blend = false, alphaTest = false, stencilTest = false, cullFace = false;
    bool scissorTest = false, lighting = false, colorMaterial = false, fog = false, polygonOffsetFill = false;
    bool colorLogicOp = false, normalize = false, rescaleNormal = false, dither = true;
    bool texCombiners = false;
    bool texture2D[3] = {false, false, false};
    bool lightEnabled[8] = {false};

    GLint viewport[4] = {0, 0, 400, 240};
    float depthNear = 0.0f, depthFar = 1.0f;
    GLint scissor[4] = {0, 0, 400, 240};
    float clearColor[4] = {0, 0, 0, 0};
    float clearDepth = 1.0f;
    GLint clearStencil = 0;
    GLenum depthFunc = GL_LESS;
    bool depthMask = true;
    bool colorMask[4] = {true, true, true, true};
    GLenum blendSrcRgb = GL_ONE, blendDstRgb = GL_ZERO, blendSrcA = GL_ONE, blendDstA = GL_ZERO;
    GLenum blendEqRgb = GL_FUNC_ADD, blendEqA = GL_FUNC_ADD;
    float blendColor[4] = {0, 0, 0, 0};
    GLenum logicOp = GL_COPY;
    GLenum alphaFunc = GL_ALWAYS;
    float alphaRef = 0.0f;
    GLenum stencilFunc = GL_ALWAYS;
    GLint stencilRef = 0;
    GLuint stencilValueMask = 0xFF, stencilWriteMask = 0xFF;
    GLenum stencilFail = GL_KEEP, stencilZFail = GL_KEEP, stencilZPass = GL_KEEP;
    // back-face stencil state (glStencil*Separate): drawn in a second pass when it differs
    GLenum stencilBackFunc = GL_ALWAYS;
    GLint stencilBackRef = 0;
    GLuint stencilBackValueMask = 0xFF, stencilBackWriteMask = 0xFF;
    GLenum stencilBackFail = GL_KEEP, stencilBackZFail = GL_KEEP, stencilBackZPass = GL_KEEP;
    int facePass = 0;                    // 0 both faces, 1 front pass, 2 back pass (two-pass draws)
    bool clipPlaneEnabled[6] = {false, false, false, false, false, false};
    float clipPlane[6][4];               // eye space
    GLenum cullMode = GL_BACK, frontFace = GL_CCW;
    float polyFactor = 0.0f, polyUnits = 0.0f;
    GLenum shadeModel = GL_SMOOTH;
    float lineWidth = 1.0f, pointSize = 1.0f;
    GLenum polygonModeFront = GL_FILL, polygonModeBack = GL_FILL;
    bool lineStipple = false, pointSprite = false, polygonOffsetLine = false, polygonOffsetPoint = false;
    int stippleFactor = 1;
    uint16_t stipplePattern = 0xFFFF;
    bool coordReplace[3] = {false, false, false};
    float pointSizeMin = 0.0f, pointSizeMax = 255.0f;
    float pointAtten[3] = {1.0f, 0.0f, 0.0f};
    bool cpuSlopeOffset = false;          // expand.cpp applies the slope term of the polygon offset
    bool expanding = false;               // inside a CPU expansion (expand.cpp)
    int unpackAlignment = 4, packAlignment = 4;
    int depthMode = GL3DS_DEPTH_AUTO;
    bool everStencil = false;            // stencil test was used: depth-only clears keep stencil

    // matrices
    GLenum matrixMode = GL_MODELVIEW;
    Mat4 mvStack[32];
    Mat4 projStack[4];
    Mat4 texStack[3][4];
    int mvDepth = 0, projDepth = 0, texDepth[3] = {0, 0, 0};

    // texture units
    int activeTexture = 0, clientActiveTexture = 0;
    TextureObj* bound2D[3] = {nullptr, nullptr, nullptr};
    TextureObj defaultTex[3];            // texture object 0 per unit
    TextureObj* boundCube[3] = {nullptr, nullptr, nullptr};
    TextureObj* bound1D[3] = {nullptr, nullptr, nullptr};
    TextureObj defaultCube[3], default1D[3];
    bool textureCube[3] = {false, false, false}, texture1D[3] = {false, false, false};
    struct TexGen {
        bool enabled[4] = {false, false, false, false};   // s, t, r, q
        GLenum mode[4] = {GL_EYE_LINEAR, GL_EYE_LINEAR, GL_EYE_LINEAR, GL_EYE_LINEAR};
        float objPlane[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
        float eyePlane[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
    } texGen[3];
    TexEnvState texEnv[3];
    CombinerState combiners;
    ProcTexState procTex;

    // arrays / buffers
    ArrayState arrays[6];                // ATTR_POS .. ATTR_TC2 (fixed function)
    ArrayState attribs[16];              // generic attributes (programmable path)
    float attribValue[16][4];
    uint16_t attribSetMask = 0;          // generic attributes given a value with glVertexAttrib
    BufferObj* arrayBuffer = nullptr;
    BufferObj* elementBuffer = nullptr;
    float curColor[4] = {1, 1, 1, 1};
    float curNormal[3] = {0, 0, 1};
    float curTexCoord[3][4] = {{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}};

    // lighting
    LightState lights[8];
    MaterialState material;
    MaterialState backMaterial;          // glMaterial(GL_BACK): used in the back pass of two-sided lighting
    bool backMaterialSet = false;
    float lightModelAmbient[4] = {0.2f, 0.2f, 0.2f, 1.0f};
    bool lightModelTwoSide = false;
    bool lightModelLocalViewer = false;   // GL default: infinite viewer (view direction (0, 0, 1))
    bool separateSpecular = false;        // GL_LIGHT_MODEL_COLOR_CONTROL = GL_SEPARATE_SPECULAR_COLOR
    // GL_3DS_lighting_maps
    GLenum bumpMode = GL_NONE;
    int bumpUnit = 0;
    bool bumpReconstructZ = false;
    GLbitfield shadowFlags = 0;
    int shadowUnit = 0;
    bool lightShadow[8] = {false};
    GLenum colorMaterialMode = GL_AMBIENT_AND_DIFFUSE;
    PicaLights pl;

    // fog
    GLenum fogMode = GL_EXP;
    float fogDensity = 1.0f, fogStart = 0.0f, fogEnd = 1.0f;
    float fogColor[4] = {0, 0, 0, 0};
    C3D_FogLut fogLut;

    // objects
    NameTable<BufferObj> buffers;
    NameTable<TextureObj> textures;
    NameTable<ShaderObj> shaders;     // shaders and programs share a name space
    NameTable<ProgramObj> programs;
    NameTable<RenderbufferObj> renderbuffers;
    NameTable<FramebufferObj> framebuffers;
    RenderbufferObj* boundRenderbuffer = nullptr;
    ProgramObj* program = nullptr;    // glUseProgram

    ImmediateState imm;

    // statistics
    gl3dsStats stats;
    uint32_t frameDraws = 0, frameVerts = 0, frameFlushes = 0;
    uint64_t frameWaitTicks = 0;  // time spent waiting for the GPU / vblank in this frame

    // validate() caches
    C3D_AttrInfo lastAttr;
    C3D_BufInfo lastBuf;        // last C3D_SetBufInfo (same buffers: not set again, citro3d re-emits it otherwise)
    bool lastBufValid = false;
    uint32_t lastFixedSig[12];
    float lastFixed[12][4];
    float lastColorScale = -1.0f;
    // What uploadFFMatrices last wrote into the bound FF program's uniform registers (citro3d's
    // C3D_FVUnif keeps the values; an unchanged write would still be uploaded by C3Di_UpdateContext).
    // Registers are shared by every program: any bind or other writer clears ffUniformsValid.
    struct FFUploaded {
        Mat4 proj;                          // projection with the clip fix
        uint32_t mvVer, projVer, texVer[3]; // matrixVersion values uploaded
        float tgPlane[3][2][4][4];
        GLenum tgMode[3][4];
        bool tgEnabled[3][4];
        bool rotated, localViewer;
    } ffUp;
    // bumped by every change of a stack's top matrix (matrixChanged / direct writes): 0 modelview,
    // 1 projection, 2 + unit texture
    uint32_t matrixVersion[5] = {1, 1, 1, 1, 1};
    bool ffUniformsValid = false;
    bool wBufferActive = false;
    bool frameSawW = false, frameSawZ = false, mixedDepth = false;   // automatic Z-buffer (validate.cpp)
    bool listCompiling = false, listExecute = false;                 // display lists (dlist.cpp)
    bool shadowPass = false;             // drawing into a depth texture (PICA shadow mode)
};

extern Context G;

// ---------------------------------------------------------------------------------------------
// helpers (context.cpp)
void setError(GLenum e);
#define GL3DS_ERR(e) ::gl3ds::setError(e)
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void markDirty(uint32_t bits);         // also flushes a pending immediate-mode batch
void ensureFrame();                    // begins the frame / binds the target if needed
void gpuFlushAndWait();                // submits recorded work and waits (mid-frame)
void gpuBeginSync();                   // ends the recorded work (C3D_Sync* transfers may follow)
void gpuEndSync();                     // resumes the frame after gpuBeginSync
void deferFree(void* p, bool vram);
void processFrees();
uint8_t* ringAlloc(uint32_t bytes, uint32_t align = 8);  // may flush the GPU; null if too big
bool checkCommandSpace(uint32_t words); // flushes mid-frame when the command buffer is full
// GPU timeline profiling (gpuprof.cpp, gl3dsGpuProfile): every gx queue entry is noted while g_profOn
extern bool g_profOn;
void profSplit();                      // C3D_FrameSplit + a fence fill after the list it queued
void profNoteFill();                   // after a C3D_FrameBufClear (one buffer: PSC0)
void profNoteCopy();                   // after a queued GX_TextureCopy
void profBeforeFrameEnd();             // right before C3D_FrameEnd
void profAfterFrameEnd(bool final, unsigned frame);
void profRunFinished();                // after C3D_FrameBegin returned (the submitted run is complete)
void profFrameStart();                 // a new frame records under "other" until its first marker
inline void frameSplit() {
    if (g_profOn) profSplit();
    else C3D_FrameSplit(0);
}
bool objectInUse(uint32_t useStamp);
void* linearAllocTracked(size_t size);

// state upload (validate.cpp)
void validate();
// Right before a C3D_Draw*: citro3d's pending state is written, then only the texture units in `used` stay
// enabled. Opengl3DS binds a dummy texture to unused units (citro3d 1.7 cannot unbind units 1 / 2), and an enabled
// unit the draw does not sample hangs the PICA on hardware (Citra draws it).
void enableOnlyUsedTextureUnits(uint8_t used);
extern bool g_texUnitsPending;
extern bool g_clipOffWritten;   // validate.cpp applyClipPlane  // citro3d will write TEXUNIT_CONFIG in its next update (see enableOnlyUsedTextureUnits)
extern uint8_t g_usedUnits;
// unmaps texcoord0.w from a program's output map (a VS output of texcoord0.w for a 2D / no texture hangs the PICA)
void texcoord0WOff(shaderProgram_s* sp, bool bound);  // bound: sp is the program citro3d has bound now  // texture units the current draw samples (validate.cpp)
void validateClear();
void applyFramebuffer();
void uploadFFMatrices();

// immediate mode (immediate.cpp)
void flushImmediate();

// textures (texture.cpp)
TextureObj* currentTexture(GLenum target);
void textureApplyParams(TextureObj* t);
bool textureComplete(const TextureObj* t);
bool textureMakeVram(TextureObj* t);
void textureMipmapVram(TextureObj* t);   // framebuffer.cpp
void textureInitDefaults(TextureObj* t, GLuint name);

// lighting / fog (lighting.cpp, fog.cpp)
bool lightingActive();
TextureObj* unitTexture(int u);
TextureObj* ffUnitTexture(int u);
bool texGenActive();
void applyProcTex(bool active);
bool procTexActive();
uint8_t texcoordUnits();               // texture coordinate sets the draw must provide
void uploadLighting();
struct LightingParams {
    float sl, sm, s;      // light / material / combined color scales (1, 2, 4)
    uint32_t ambient;     // color-material ambient constant (0xAABBGGRR, / s)
    uint32_t emission;    // emission constant (/ s)
};
void lightingParams(LightingParams* out);
void uploadFog();

// draws (arrays.cpp)
bool needsExpansion(GLenum mode);
void expandArrays(GLenum mode, GLint first, GLsizei count, GLenum itype, const void* indices);
void expandImmediate(uint8_t* base, uint32_t count, uint16_t stride, uint8_t layout, GLenum mode);
void drawInternal(GLenum mode, GLint first, GLsizei count, GLenum indexType, const void* indices,
                  bool rangeKnown, uint32_t rmin, uint32_t rmax);

// programs (program.cpp)
void uploadUserUniforms();
void initFFPrograms();

// framebuffers (framebuffer.cpp)
bool framebufferBind(FramebufferObj* f);
void clearInternal(GLbitfield mask);

// matrices (matrix.cpp)
Mat4& curMatrix();
void matrixChanged();

template <class T>
bool NameTable<T>::set(GLuint name, T* obj) {
    if (name >= cap) {
        uint32_t ncap = cap ? cap : 64;
        while (ncap <= name) ncap *= 2;
        T** n = (T**)realloc(items, ncap * sizeof(T*));
        if (!n) return false;
        memset(n + cap, 0, (ncap - cap) * sizeof(T*));
        items = n;
        cap = ncap;
    }
    items[name] = obj;
    return true;
}

template <class T>
GLuint NameTable<T>::freeName(GLuint from) const {
    GLuint n = from ? from : 1;
    while (n < cap && items[n]) n++;
    return n;
}

}  // namespace gl3ds

namespace gl3ds {
// Objects are allocated with malloc + placement new: the library needs no C++ runtime
// (C programs link it with gcc).
template <class T>
T* allocObj() {
    void* p = malloc(sizeof(T));
    if (!p) { setError(GL_OUT_OF_MEMORY); return nullptr; }
    return new (p) T();
}
template <class T>
void freeObj(T* p) {
    if (!p) return;
    p->~T();
    free(p);
}
}  // namespace gl3ds

namespace gl3ds {
// State setters call this first: a pending immediate-mode batch must be drawn with the state it
// was specified under.
inline void flushPending() {
    if (G.imm.pending) flushImmediate();
}
}  // namespace gl3ds

namespace gl3ds {
// Display lists (dlist.cpp): ops recorded by the listable entry points.
enum DlOp {
    DL_BEGIN = 1, DL_END, DL_VERTEX4, DL_COLOR4, DL_NORMAL3, DL_TEXCOORD4, DL_MATRIXMODE, DL_LOADIDENTITY,
    DL_LOADMATRIX, DL_MULTMATRIX, DL_PUSHMATRIX, DL_POPMATRIX, DL_TRANSLATE, DL_ROTATE, DL_SCALE, DL_ORTHO,
    DL_FRUSTUM, DL_ENABLE, DL_DISABLE, DL_BINDTEXTURE, DL_TEXENVF, DL_TEXENVFV, DL_LIGHTFV, DL_LIGHTMODELFV,
    DL_MATERIALFV, DL_COLORMATERIAL, DL_SHADEMODEL, DL_LINEWIDTH, DL_POINTSIZE, DL_CULLFACE, DL_FRONTFACE,
    DL_BLENDFUNC, DL_DEPTHFUNC, DL_DEPTHMASK, DL_ALPHAFUNC, DL_CALLLIST, DL_RECT,
};
void dlRecord(int op, const float* a, int n);
void accumClear();   // accum.cpp
void dlRecordArrays(GLenum mode, GLint first, GLsizei count, GLenum itype, const void* indices);
}  // namespace gl3ds
// In a listable entry point: record the call while a list is compiled (and return unless
// GL_COMPILE_AND_EXECUTE).
#define DL_RECORD(op, ...)                                                                   \
    do {                                                                                     \
        if (::gl3ds::G.listCompiling) {                                                      \
            const float _dl[] = {__VA_ARGS__};                                               \
            ::gl3ds::dlRecord(op, _dl, (int)(sizeof(_dl) / sizeof(float)));                  \
            if (!::gl3ds::G.listExecute) return;                                             \
        }                                                                                    \
    } while (0)
#define DL_RECORD0(op)                                                                       \
    do {                                                                                     \
        if (::gl3ds::G.listCompiling) {                                                      \
            ::gl3ds::dlRecord(op, nullptr, 0);                                               \
            if (!::gl3ds::G.listExecute) return;                                             \
        }                                                                                    \
    } while (0)
#define DL_RECORDV(op, ptr, n)                                                               \
    do {                                                                                     \
        if (::gl3ds::G.listCompiling) {                                                      \
            ::gl3ds::dlRecord(op, ptr, n);                                                   \
            if (!::gl3ds::G.listExecute) return;                                             \
        }                                                                                    \
    } while (0)
