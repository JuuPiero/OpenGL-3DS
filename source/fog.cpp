// GL fog (linear / exp / exp2) -> PICA fog unit. The fog table is indexed by depth: it is
// rebuilt from the projection, the depth range and the Z/W-buffer mode, so GL's eye-distance
// fog equations are followed for perspective and orthographic projections.
#include "gl_internal.h"

namespace gl3ds {

static float g_fogKey[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
static float g_fogProj[16];

void uploadFog() {
    if (!G.fog) {
        C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
        return;
    }
    // zFlip: the table input is 1 - PICA depth = GL window depth
    C3D_FogGasMode(GPU_FOG, GPU_PLAIN_DENSITY, true);
    C3D_FogColor(packBGR8(G.fogColor));
    const Mat4& p = G.projStack[G.projDepth];
    float key[8] = {(float)G.fogMode, G.fogDensity, G.fogStart, G.fogEnd, G.depthNear, G.depthFar,
                    G.wBufferActive ? 1.0f : 0.0f, 0.0f};
    if (memcmp(key, g_fogKey, sizeof(key)) == 0 && memcmp(p.m, g_fogProj, 64) == 0) {
        C3D_FogLutBind(&G.fogLut);
        return;
    }
    DepthMapping m;
    m.wBuffer = G.wBufferActive;
    m.proj = analyzeProjection(p);
    m.rangeNear = G.depthNear;
    m.rangeFar = G.depthFar;
    float data[256];
    fogTable(data, G.fogMode, G.fogDensity, G.fogStart, G.fogEnd, m);
    FogLut_FromArray(&G.fogLut, data);
    C3D_FogLutBind(&G.fogLut);
    memcpy(g_fogKey, key, sizeof(key));
    memcpy(g_fogProj, p.m, 64);
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glFogfv(GLenum pname, const GLfloat* p) {
    flushPending();
    switch (pname) {
        case GL_FOG_MODE: {
            GLenum m = (GLenum)p[0];
            if (m != GL_LINEAR && m != GL_EXP && m != GL_EXP2) { GL3DS_ERR(GL_INVALID_ENUM); return; }
            G.fogMode = m;
            break;
        }
        case GL_FOG_DENSITY:
            if (p[0] < 0.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            G.fogDensity = p[0];
            break;
        case GL_FOG_START: G.fogStart = p[0]; break;
        case GL_FOG_END: G.fogEnd = p[0]; break;
        case GL_FOG_COLOR: memcpy(G.fogColor, p, 16); break;
        case GL_FOG_HINT: return;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    markDirty(D_FOG);
}

void glFogf(GLenum pname, GLfloat param) {
    if (pname == GL_FOG_COLOR) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    glFogfv(pname, &param);
}

void glFogi(GLenum pname, GLint param) { glFogf(pname, (float)param); }

void glFogiv(GLenum pname, const GLint* params) {
    if (pname == GL_FOG_COLOR) {
        float f[4];
        for (int i = 0; i < 4; i++) f[i] = params[i] / 2147483647.0f;
        glFogfv(pname, f);
    } else {
        glFogf(pname, (float)params[0]);
    }
}

}  // extern "C"
