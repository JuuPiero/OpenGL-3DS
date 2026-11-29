// GL lighting -> PICA fragment lighting (per-pixel). Light positions / directions are stored in
// eye space when given (GL semantics); the vertex shader outputs eye-space view vectors and
// normal quaternions. Specular uses the D0 LUT ((N.H)^shininess), spot cones the per-light SP
// LUT, attenuation the per-light DA LUT.
#include "gl_internal.h"

namespace gl3ds {

static inline float c01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

static ColorMaterialMode cmMode() {
    if (!G.colorMaterial) return CM_NONE;
    switch (G.colorMaterialMode) {
        case GL_AMBIENT_AND_DIFFUSE: return CM_AMBIENT_AND_DIFFUSE;
        case GL_DIFFUSE: return CM_DIFFUSE;
        case GL_AMBIENT: return CM_AMBIENT;
        case GL_EMISSION: return CM_EMISSION;
        case GL_SPECULAR: return CM_SPECULAR;
        default: return CM_NONE;
    }
}

static void setBGR(float out[3], const float c[4], float scale = 1.0f) {
    out[0] = c01(c[2] * scale);
    out[1] = c01(c[1] * scale);
    out[2] = c01(c[0] * scale);
}

void uploadLighting() {
    PicaLights& pl = G.pl;
    if (!lightingActive()) {
        C3D_LightEnvBind(nullptr);
        return;
    }
    C3D_LightEnvBind(&pl.env);
    const ColorMaterialMode cm = cmMode();
    static const float white[4] = {1, 1, 1, 1};
    static const float black[4] = {0, 0, 0, 1};
    C3D_Material m;
    const MaterialState& ms = G.material;
    const bool trackAmbient = cm == CM_AMBIENT_AND_DIFFUSE || cm == CM_AMBIENT || cm == CM_DIFFUSE;
    const bool trackDiffuse = cm == CM_AMBIENT_AND_DIFFUSE || cm == CM_DIFFUSE || cm == CM_AMBIENT;
    setBGR(m.ambient, trackAmbient && cm != CM_DIFFUSE ? white : ms.ambient);
    setBGR(m.diffuse, trackDiffuse && cm != CM_AMBIENT ? white : ms.diffuse);
    setBGR(m.specular0, cm == CM_SPECULAR ? white : ms.specular);
    setBGR(m.specular1, black);
    // with color material the emission is added by the combiners (it must not be multiplied
    // by the vertex color)
    setBGR(m.emission, (trackAmbient || cm == CM_EMISSION) ? black : ms.emission);
    C3D_LightEnvMaterial(&pl.env, &m);
    C3D_LightEnvAmbient(&pl.env, c01(G.lightModelAmbient[0]), c01(G.lightModelAmbient[1]), c01(G.lightModelAmbient[2]));

    if (ms.customLut) {
        if (pl.specCustomKey != ms.lutVersion + 1) {
            float data[512];
            sampledTable(data, ms.lutTable, true);
            LightLut_FromArray(&pl.specLut, data);
            GPU_LIGHTLUTINPUT in = GPU_LUTINPUT_NH;
            if (ms.lutInput == GL_LUT_INPUT_VH_3DS) in = GPU_LUTINPUT_VH;
            else if (ms.lutInput == GL_LUT_INPUT_NV_3DS) in = GPU_LUTINPUT_NV;
            else if (ms.lutInput == GL_LUT_INPUT_LN_3DS) in = GPU_LUTINPUT_LN;
            C3D_LightEnvLut(&pl.env, GPU_LUT_D0, in, true, &pl.specLut);
            pl.specCustomKey = ms.lutVersion + 1;
            pl.specShininess = -1.0f;
        }
    } else {
        float shin = ms.shininess;
        if (shin != pl.specShininess) {
            float data[512];
            specularTable(data, shin);
            LightLut_FromArray(&pl.specLut, data);
            C3D_LightEnvLut(&pl.env, GPU_LUT_D0, GPU_LUTINPUT_NH, true, &pl.specLut);
            pl.specShininess = shin;
            pl.specCustomKey = 0;
        }
    }
    // GL: no specular on the unlit side (N.L <= 0); custom tables (toon ramps) are not clamped
    int clamp = ms.customLut ? 0 : 1;
    if (clamp != pl.clampHighlights) {
        C3D_LightEnvClampHighlights(&pl.env, clamp != 0);
        pl.clampHighlights = clamp;
    }

    int enabled = 0;
    for (int i = 0; i < 8; i++) {
        C3D_Light* L = &pl.lights[i];
        const LightState& s = G.lights[i];
        bool on = G.lightEnabled[i];
        if (!on) {
            C3D_LightEnable(L, false);
            continue;
        }
        enabled++;
        C3D_LightEnable(L, true);
        const bool positional = s.position[3] != 0.0f;
        const bool attenuated = positional && !s.customDA && (s.att[1] != 0.0f || s.att[2] != 0.0f);
        // a constant attenuation alone scales the colors
        float k = 1.0f;
        if (positional && !attenuated && !s.customDA && s.att[0] > 0.0f) k = 1.0f / s.att[0];
        C3D_LightAmbient(L, c01(s.ambient[0] * k), c01(s.ambient[1] * k), c01(s.ambient[2] * k));
        C3D_LightDiffuse(L, c01(s.diffuse[0] * k), c01(s.diffuse[1] * k), c01(s.diffuse[2] * k));
        C3D_LightSpecular0(L, c01(s.specular[0] * k), c01(s.specular[1] * k), c01(s.specular[2] * k));
        C3D_LightSpecular1(L, 0.0f, 0.0f, 0.0f);
        C3D_FVec pos;
        if (positional) pos = FVec4_New(s.position[0] / s.position[3], s.position[1] / s.position[3], s.position[2] / s.position[3], 1.0f);
        else pos = FVec4_New(s.position[0], s.position[1], s.position[2], 0.0f);
        C3D_LightPosition(L, &pos);
        C3D_LightTwoSideDiffuse(L, G.lightModelTwoSide);
        if (positional && s.customSpot) {
            if (pl.spotCustomKey[i] != s.spotVersion + 1) {
                float data[512];
                sampledTable(data, s.spotTable, true);
                LightLut_FromArray(&pl.spotLut[i], data);
                pl.spotCustomKey[i] = s.spotVersion + 1;
                pl.spotKey[i][0] = pl.spotKey[i][1] = -1.0f;
            }
            C3D_LightSpotLut(L, &pl.spotLut[i]);
            C3D_LightSpotDir(L, s.spotDir[0], s.spotDir[1], s.spotDir[2]);
        } else if (positional && s.spotCutoff != 180.0f) {
            pl.spotCustomKey[i] = 0;
            if (pl.spotKey[i][0] != s.spotExponent || pl.spotKey[i][1] != s.spotCutoff) {
                float data[512];
                spotTable(data, s.spotExponent, s.spotCutoff);
                LightLut_FromArray(&pl.spotLut[i], data);
                pl.spotKey[i][0] = s.spotExponent;
                pl.spotKey[i][1] = s.spotCutoff;
            }
            C3D_LightSpotLut(L, &pl.spotLut[i]);
            C3D_LightSpotDir(L, s.spotDir[0], s.spotDir[1], s.spotDir[2]);
        } else {
            C3D_LightSpotLut(L, nullptr);
            C3D_LightSpotEnable(L, false);
        }
        if (positional && s.customDA) {
            if (pl.daCustomKey[i] != s.daVersion + 1) {
                float data[512];
                sampledTable(data, s.daTable, false);
                LightLut_FromArray(&pl.daLut[i].lut, data);
                float range = s.daEnd - s.daStart;
                pl.daLut[i].scale = range > 0.0f ? 1.0f / range : 1.0f;
                pl.daLut[i].bias = range > 0.0f ? -s.daStart / range : 0.0f;
                pl.daCustomKey[i] = s.daVersion + 1;
                pl.daKey[i][0] = pl.daKey[i][1] = pl.daKey[i][2] = -1.0f;
            }
            C3D_LightDistAttn(L, &pl.daLut[i]);
        } else if (attenuated) {
            pl.daCustomKey[i] = 0;
            if (pl.daKey[i][0] != s.att[0] || pl.daKey[i][1] != s.att[1] || pl.daKey[i][2] != s.att[2]) {
                float data[512];
                float scale, bias;
                distanceAttenuationTable(data, s.att[0], s.att[1], s.att[2], &scale, &bias);
                LightLut_FromArray(&pl.daLut[i].lut, data);
                pl.daLut[i].scale = scale;
                pl.daLut[i].bias = bias;
                pl.daKey[i][0] = s.att[0];
                pl.daKey[i][1] = s.att[1];
                pl.daKey[i][2] = s.att[2];
            }
            C3D_LightDistAttn(L, &pl.daLut[i]);
        } else {
            C3D_LightDistAttnEnable(L, false);
        }
    }
    if (enabled == 0) {
        // the PICA needs at least one light: a black one leaves emission + scene ambient
        C3D_Light* L = &pl.lights[0];
        C3D_LightEnable(L, true);
        C3D_LightAmbient(L, 0, 0, 0);
        C3D_LightDiffuse(L, 0, 0, 0);
        C3D_LightSpecular0(L, 0, 0, 0);
        C3D_LightSpecular1(L, 0, 0, 0);
        C3D_LightSpotLut(L, nullptr);
        C3D_LightSpotEnable(L, false);
        C3D_LightDistAttnEnable(L, false);
    }
}

static int lightIndex(GLenum light) {
    int i = (int)light - GL_LIGHT0;
    return (i >= 0 && i < 8) ? i : -1;
}

}  // namespace gl3ds

using namespace gl3ds;

extern "C" {

void glLightfv(GLenum light, GLenum pname, const GLfloat* p) {
    flushPending();
    int i = lightIndex(light);
    if (i < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    LightState& s = G.lights[i];
    const Mat4& mv = G.mvStack[G.mvDepth];
    switch (pname) {
        case GL_AMBIENT: memcpy(s.ambient, p, 16); break;
        case GL_DIFFUSE: memcpy(s.diffuse, p, 16); break;
        case GL_SPECULAR: memcpy(s.specular, p, 16); break;
        case GL_POSITION: mat4MulVec4(mv, p, s.position); break;
        case GL_SPOT_DIRECTION: mat4MulDir3(mv, p, s.spotDir); break;
        case GL_SPOT_EXPONENT:
            if (p[0] < 0.0f || p[0] > 128.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            s.spotExponent = p[0];
            break;
        case GL_SPOT_CUTOFF:
            if ((p[0] < 0.0f || p[0] > 90.0f) && p[0] != 180.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            s.spotCutoff = p[0];
            break;
        case GL_CONSTANT_ATTENUATION:
        case GL_LINEAR_ATTENUATION:
        case GL_QUADRATIC_ATTENUATION:
            if (p[0] < 0.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            s.att[pname - GL_CONSTANT_ATTENUATION] = p[0];
            break;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    markDirty(D_LIGHTING);
}

void glLightf(GLenum light, GLenum pname, GLfloat param) {
    if (pname != GL_SPOT_EXPONENT && pname != GL_SPOT_CUTOFF && pname != GL_CONSTANT_ATTENUATION &&
        pname != GL_LINEAR_ATTENUATION && pname != GL_QUADRATIC_ATTENUATION) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    glLightfv(light, pname, &param);
}

void glGetLightfv(GLenum light, GLenum pname, GLfloat* p) {
    int i = lightIndex(light);
    if (i < 0) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    const LightState& s = G.lights[i];
    switch (pname) {
        case GL_AMBIENT: memcpy(p, s.ambient, 16); break;
        case GL_DIFFUSE: memcpy(p, s.diffuse, 16); break;
        case GL_SPECULAR: memcpy(p, s.specular, 16); break;
        case GL_POSITION: memcpy(p, s.position, 16); break;
        case GL_SPOT_DIRECTION: memcpy(p, s.spotDir, 12); break;
        case GL_SPOT_EXPONENT: p[0] = s.spotExponent; break;
        case GL_SPOT_CUTOFF: p[0] = s.spotCutoff; break;
        case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION: case GL_QUADRATIC_ATTENUATION:
            p[0] = s.att[pname - GL_CONSTANT_ATTENUATION];
            break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glLightModelfv(GLenum pname, const GLfloat* p) {
    flushPending();
    switch (pname) {
        case GL_LIGHT_MODEL_AMBIENT: memcpy(G.lightModelAmbient, p, 16); break;
        case GL_LIGHT_MODEL_TWO_SIDE: G.lightModelTwoSide = p[0] != 0.0f; break;
        case GL_LIGHT_MODEL_LOCAL_VIEWER: return;      // the PICA always uses a local viewer
        case GL_LIGHT_MODEL_COLOR_CONTROL: return;     // single color (specular added before texturing)
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    markDirty(D_LIGHTING);
}

void glLightModelf(GLenum pname, GLfloat param) {
    if (pname == GL_LIGHT_MODEL_AMBIENT) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    glLightModelfv(pname, &param);
}

void glLightModeli(GLenum pname, GLint param) { glLightModelf(pname, (float)param); }

void glMaterialfv(GLenum face, GLenum pname, const GLfloat* p) {
    flushPending();
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (face == GL_BACK) return;  // one material on the PICA: back-only settings are ignored
    MaterialState& m = G.material;
    switch (pname) {
        case GL_AMBIENT: memcpy(m.ambient, p, 16); break;
        case GL_DIFFUSE: memcpy(m.diffuse, p, 16); markDirty(D_TEXENV); break;  // alpha feeds the combiners
        case GL_SPECULAR: memcpy(m.specular, p, 16); break;
        case GL_EMISSION: memcpy(m.emission, p, 16); markDirty(D_TEXENV); break;
        case GL_SHININESS:
            if (p[0] < 0.0f || p[0] > 128.0f) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            m.shininess = p[0];
            break;
        case GL_AMBIENT_AND_DIFFUSE:
            memcpy(m.ambient, p, 16);
            memcpy(m.diffuse, p, 16);
            markDirty(D_TEXENV);
            break;
        default: GL3DS_ERR(GL_INVALID_ENUM); return;
    }
    markDirty(D_LIGHTING);
}

void glMaterialf(GLenum face, GLenum pname, GLfloat param) {
    if (pname != GL_SHININESS) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    glMaterialfv(face, pname, &param);
}

void glGetMaterialfv(GLenum face, GLenum pname, GLfloat* p) {
    (void)face;
    const MaterialState& m = G.material;
    switch (pname) {
        case GL_AMBIENT: memcpy(p, m.ambient, 16); break;
        case GL_DIFFUSE: memcpy(p, m.diffuse, 16); break;
        case GL_SPECULAR: memcpy(p, m.specular, 16); break;
        case GL_EMISSION: memcpy(p, m.emission, 16); break;
        case GL_SHININESS: p[0] = m.shininess; break;
        default: GL3DS_ERR(GL_INVALID_ENUM);
    }
}

void glColorMaterial(GLenum face, GLenum mode) {
    flushPending();
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    if (mode != GL_AMBIENT && mode != GL_DIFFUSE && mode != GL_SPECULAR && mode != GL_EMISSION &&
        mode != GL_AMBIENT_AND_DIFFUSE) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    G.colorMaterialMode = mode;
    markDirty(D_LIGHTING | D_TEXENV);
}

}  // extern "C"

// ---------------------------------------------------------------------- GL_3DS_lighting_luts

extern "C" {

void glLightLut3DS(GLenum light, GLenum lut, const GLfloat* values, GLfloat rangeStart, GLfloat rangeEnd) {
    int i = lightIndex(light);
    if (i < 0 || (lut != GL_SPOT_LUT_3DS && lut != GL_DISTANCE_ATTENUATION_LUT_3DS)) { GL3DS_ERR(GL_INVALID_ENUM); return; }
    LightState& s = G.lights[i];
    if (lut == GL_SPOT_LUT_3DS) {
        if (!values) {
            if (!s.customSpot) return;
            flushPending();
            s.customSpot = false;
        } else {
            // unchanged tables cost a compare, not a LUT rebuild
            if (s.customSpot && memcmp(s.spotTable, values, sizeof(s.spotTable)) == 0) return;
            flushPending();
            memcpy(s.spotTable, values, sizeof(s.spotTable));
            s.customSpot = true;
            s.spotVersion++;
        }
    } else {
        if (!values) {
            if (!s.customDA) return;
            flushPending();
            s.customDA = false;
        } else {
            if (rangeEnd <= rangeStart) { GL3DS_ERR(GL_INVALID_VALUE); return; }
            if (s.customDA && s.daStart == rangeStart && s.daEnd == rangeEnd && memcmp(s.daTable, values, sizeof(s.daTable)) == 0) return;
            flushPending();
            memcpy(s.daTable, values, sizeof(s.daTable));
            s.daStart = rangeStart;
            s.daEnd = rangeEnd;
            s.customDA = true;
            s.daVersion++;
        }
    }
    markDirty(D_LIGHTING);
}

void glMaterialLut3DS(GLenum input, const GLfloat* values) {
    MaterialState& m = G.material;
    if (!values) {
        if (!m.customLut) return;
        flushPending();
        m.customLut = false;
        markDirty(D_LIGHTING);
        return;
    }
    if (input != GL_LUT_INPUT_NH_3DS && input != GL_LUT_INPUT_VH_3DS && input != GL_LUT_INPUT_NV_3DS && input != GL_LUT_INPUT_LN_3DS) {
        GL3DS_ERR(GL_INVALID_ENUM);
        return;
    }
    if (m.customLut && m.lutInput == input && memcmp(m.lutTable, values, sizeof(m.lutTable)) == 0) return;
    flushPending();
    memcpy(m.lutTable, values, sizeof(m.lutTable));
    m.lutInput = input;
    m.customLut = true;
    m.lutVersion++;
    markDirty(D_LIGHTING);
}

}  // extern "C"
