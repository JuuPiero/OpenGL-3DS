#include "tev.h"
#include "pica.h"

namespace gl3ds {
using namespace pica;

void tevStageInit(TevStage* s) {
    s->srcRgb = s->srcAlpha = tevTriple(SRC_PREVIOUS, SRC_PRIMARY_COLOR, SRC_PRIMARY_COLOR);
    s->opRgb = tevTriple(OPC_SRC_COLOR, OPC_SRC_COLOR, OPC_SRC_COLOR);
    s->opAlpha = tevTriple(OPA_SRC_ALPHA, OPA_SRC_ALPHA, OPA_SRC_ALPHA);
    s->funcRgb = s->funcAlpha = FN_REPLACE;
    s->color = 0xFFFFFFFF;
    s->scaleRgb = s->scaleAlpha = SCALE_1;
}

int mapTevOperandRgb(GLenum op) {
    switch (op) {
        case GL_SRC_COLOR: return OPC_SRC_COLOR;
        case GL_ONE_MINUS_SRC_COLOR: return OPC_ONE_MINUS_SRC_COLOR;
        case GL_SRC_ALPHA: return OPC_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return OPC_ONE_MINUS_SRC_ALPHA;
        case GL_SRC_R_3DS: return OPC_SRC_R;
        case GL_ONE_MINUS_SRC_R_3DS: return OPC_ONE_MINUS_SRC_R;
        case GL_SRC_G_3DS: return OPC_SRC_G;
        case GL_ONE_MINUS_SRC_G_3DS: return OPC_ONE_MINUS_SRC_G;
        case GL_SRC_B_3DS: return OPC_SRC_B;
        case GL_ONE_MINUS_SRC_B_3DS: return OPC_ONE_MINUS_SRC_B;
        default: return -1;
    }
}

int mapTevOperandAlpha(GLenum op) {
    switch (op) {
        case GL_SRC_ALPHA: return OPA_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return OPA_ONE_MINUS_SRC_ALPHA;
        case GL_SRC_R_3DS: return OPA_SRC_R;
        case GL_ONE_MINUS_SRC_R_3DS: return OPA_ONE_MINUS_SRC_R;
        case GL_SRC_G_3DS: return OPA_SRC_G;
        case GL_ONE_MINUS_SRC_G_3DS: return OPA_ONE_MINUS_SRC_G;
        case GL_SRC_B_3DS: return OPA_SRC_B;
        case GL_ONE_MINUS_SRC_B_3DS: return OPA_ONE_MINUS_SRC_B;
        default: return -1;
    }
}

int mapTevFunc(GLenum func, bool alpha) {
    switch (func) {
        case GL_REPLACE: return FN_REPLACE;
        case GL_MODULATE: return FN_MODULATE;
        case GL_ADD: return FN_ADD;
        case GL_ADD_SIGNED: return FN_ADD_SIGNED;
        case GL_INTERPOLATE: return FN_INTERPOLATE;
        case GL_SUBTRACT: return FN_SUBTRACT;
        case GL_DOT3_RGB: return alpha ? -1 : FN_DOT3_RGB;
        case GL_DOT3_RGBA: return FN_DOT3_RGBA;
        case GL_MULTIPLY_ADD_3DS: return FN_MULTIPLY_ADD;
        case GL_ADD_MULTIPLY_3DS: return FN_ADD_MULTIPLY;
        default: return -1;
    }
}

int mapTevScale(float s) {
    if (s == 1.0f) return SCALE_1;
    if (s == 2.0f) return SCALE_2;
    if (s == 4.0f) return SCALE_4;
    return -1;
}

int mapTevSource(GLenum src) {
    switch (src) {
        case GL_PRIMARY_COLOR: return SRC_PRIMARY_COLOR;
        case GL_TEXTURE0: return SRC_TEXTURE0;
        case GL_TEXTURE1: return SRC_TEXTURE1;
        case GL_TEXTURE2: return SRC_TEXTURE2;
        case GL_TEXTURE3: return SRC_TEXTURE3;
        case GL_CONSTANT: return SRC_CONSTANT;
        case GL_PREVIOUS: return SRC_PREVIOUS;
        case GL_FRAGMENT_PRIMARY_COLOR_3DS: return SRC_FRAGMENT_PRIMARY;
        case GL_FRAGMENT_SECONDARY_COLOR_3DS: return SRC_FRAGMENT_SECONDARY;
        case GL_PREVIOUS_BUFFER_3DS: return SRC_PREVIOUS_BUFFER;
        default: return -1;
    }
}

// Lighting: PICA fragment lighting gives the primary (emission + ambient + diffuse) and the
// secondary (specular) color. GL adds them before texturing (single color model) or, with
// GL_SEPARATE_SPECULAR_COLOR, adds the specular after the texture units (buildTev).
// Color material: the light env runs with a white / zero material for the tracked terms and the
// combiners multiply by the vertex color; ambient terms the env cannot separate from the
// diffuse ones come as a constant computed on the CPU (TevInput::ambient).
// Light colors above 1: the env colors are divided by lightScale and the last lighting stage
// multiplies by it (x2 / x4).
static int lightingPlan(const TevInput& in, TevStage* st) {
    const bool sep = in.separateSpecular;
    int n = 0;
    auto stage = [&]() -> TevStage& { TevStage& s = st[n++]; tevStageInit(&s); return s; };
    auto alphaMaterial = [&](TevStage& s) {
        s.srcAlpha = tevTriple(SRC_CONSTANT, SRC_PRIMARY_COLOR, SRC_PRIMARY_COLOR);
        s.color = (s.color & 0x00FFFFFFu) | ((uint32_t)in.diffuseAlpha << 24);
    };
    auto alphaVertex = [&](TevStage& s) { s.srcAlpha = tevTriple(SRC_PRIMARY_COLOR, SRC_PRIMARY_COLOR, SRC_PRIMARY_COLOR); };
    auto addSpecular = [&]() {
        if (sep) return;
        TevStage& s = stage();
        s.srcRgb = tevTriple(SRC_PREVIOUS, SRC_FRAGMENT_SECONDARY, SRC_PRIMARY_COLOR);
        s.funcRgb = FN_ADD;
    };
    switch (in.colorMaterial) {
        case CM_NONE: {
            TevStage& s = stage();
            if (sep) { s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, 0, 0); s.funcRgb = FN_REPLACE; }
            else { s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_FRAGMENT_SECONDARY, SRC_PRIMARY_COLOR); s.funcRgb = FN_ADD; }
            alphaMaterial(s);
            break;
        }
        case CM_AMBIENT_AND_DIFFUSE: {
            // (scene ambient + light ambient + diffuse) * vertex color [+ emission] [+ specular]
            TevStage& s = stage();
            alphaVertex(s);
            if (!in.emissionNonZero && !sep) {
                s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_PRIMARY_COLOR, SRC_FRAGMENT_SECONDARY);
                s.funcRgb = FN_MULTIPLY_ADD;
            } else if (!in.emissionNonZero) {
                s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_PRIMARY_COLOR, 0);
                s.funcRgb = FN_MODULATE;
            } else {
                s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_PRIMARY_COLOR, SRC_CONSTANT);
                s.funcRgb = FN_MULTIPLY_ADD;
                s.color = in.emission & 0x00FFFFFFu;
                addSpecular();
            }
            break;
        }
        case CM_DIFFUSE: {
            // diffuse * vertex color + (emission + ambient terms, constant) [+ specular]
            TevStage& s = stage();
            alphaVertex(s);
            s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_PRIMARY_COLOR, SRC_CONSTANT);
            s.funcRgb = FN_MULTIPLY_ADD;
            s.color = in.ambient & 0x00FFFFFFu;
            addSpecular();
            break;
        }
        case CM_AMBIENT: {
            // vertex color * (scene + light ambient, constant) + diffuse [+ emission] [+ specular]
            TevStage& s = stage();
            alphaMaterial(s);
            s.srcRgb = tevTriple(SRC_PRIMARY_COLOR, SRC_CONSTANT, SRC_FRAGMENT_PRIMARY);
            s.funcRgb = FN_MULTIPLY_ADD;
            s.color = (in.ambient & 0x00FFFFFFu) | ((uint32_t)in.diffuseAlpha << 24);
            if (in.emissionNonZero) {
                TevStage& e = stage();
                e.srcRgb = tevTriple(SRC_PREVIOUS, SRC_CONSTANT, SRC_PRIMARY_COLOR);
                e.funcRgb = FN_ADD;
                e.color = in.emission & 0x00FFFFFFu;
            }
            addSpecular();
            break;
        }
        case CM_EMISSION: {
            // emission = vertex color (the env's emission is zero)
            TevStage& s = stage();
            s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, SRC_PRIMARY_COLOR, SRC_PRIMARY_COLOR);
            s.funcRgb = FN_ADD;
            alphaMaterial(s);
            addSpecular();
            break;
        }
        case CM_SPECULAR: {
            TevStage& s = stage();
            if (sep) { s.srcRgb = tevTriple(SRC_FRAGMENT_PRIMARY, 0, 0); s.funcRgb = FN_REPLACE; }
            else { s.srcRgb = tevTriple(SRC_FRAGMENT_SECONDARY, SRC_PRIMARY_COLOR, SRC_FRAGMENT_PRIMARY); s.funcRgb = FN_MULTIPLY_ADD; }
            alphaMaterial(s);
            break;
        }
    }
    if (in.lightScale == 2) st[n - 1].scaleRgb = SCALE_2;
    else if (in.lightScale >= 4) st[n - 1].scaleRgb = SCALE_4;
    return n;
}

int tevLightingStages(const TevInput& in) {
    if (!in.lighting) return 0;
    TevStage tmp[6];
    return lightingPlan(in, tmp);
}

static int buildLighting(const TevInput& in, TevStage* st) { return lightingPlan(in, st); }

// GL_REPLACE / MODULATE / DECAL / BLEND / ADD for a texture base format (GL ES 1.1 tables
// 3.15 / 3.16). `prev` is where Cp / Ap come from, `tex` the unit's texture.
static void buildClassic(GLenum mode, GLenum base, int prev, int tex, uint32_t envColor, TevStage& s) {
    const bool hasColor = base != GL_ALPHA;
    const bool hasAlpha = base == GL_ALPHA || base == GL_LUMINANCE_ALPHA || base == GL_RGBA;
    auto rgbReplace = [&](int src) { s.srcRgb = tevTriple(src, 0, 0); s.funcRgb = FN_REPLACE; };
    auto alphaReplace = [&](int src) { s.srcAlpha = tevTriple(src, 0, 0); s.funcAlpha = FN_REPLACE; };
    auto alphaModulate = [&]() { s.srcAlpha = tevTriple(prev, tex, 0); s.funcAlpha = FN_MODULATE; };
    switch (mode) {
        case GL_REPLACE:
            rgbReplace(hasColor ? tex : prev);
            alphaReplace(hasAlpha ? tex : prev);
            break;
        case GL_MODULATE:
            if (hasColor) { s.srcRgb = tevTriple(prev, tex, 0); s.funcRgb = FN_MODULATE; }
            else rgbReplace(prev);
            if (hasAlpha) alphaModulate(); else alphaReplace(prev);
            break;
        case GL_DECAL:
            if (base == GL_RGBA) {
                // Cp (1 - As) + Cs As = interpolate(Cs, Cp, As)
                s.srcRgb = tevTriple(tex, prev, tex);
                s.opRgb = tevTriple(OPC_SRC_COLOR, OPC_SRC_COLOR, OPC_SRC_ALPHA);
                s.funcRgb = FN_INTERPOLATE;
            } else if (base == GL_RGB) {
                rgbReplace(tex);
            } else {
                rgbReplace(prev);  // undefined in GL: keep the fragment
            }
            alphaReplace(prev);
            break;
        case GL_BLEND:
            if (hasColor) {
                // Cp (1 - Cs) + Cc Cs = interpolate(Cc, Cp, Cs)
                s.srcRgb = tevTriple(SRC_CONSTANT, prev, tex);
                s.opRgb = tevTriple(OPC_SRC_COLOR, OPC_SRC_COLOR, OPC_SRC_COLOR);
                s.funcRgb = FN_INTERPOLATE;
                s.color = envColor;
            } else {
                rgbReplace(prev);
            }
            if (hasAlpha) alphaModulate(); else alphaReplace(prev);
            break;
        case GL_ADD:
            if (hasColor) { s.srcRgb = tevTriple(prev, tex, 0); s.funcRgb = FN_ADD; }
            else rgbReplace(prev);
            if (hasAlpha) alphaModulate(); else alphaReplace(prev);
            break;
        default:
            rgbReplace(prev);
            alphaReplace(prev);
            break;
    }
}

// GL_COMBINE source -> PICA source for one unit's stage.
static int combineSource(GLenum src, int tex, int prev, int primary) {
    switch (src) {
        case GL_TEXTURE: return tex;
        case GL_CONSTANT: return SRC_CONSTANT;
        case GL_PRIMARY_COLOR: return primary;
        case GL_PREVIOUS: return prev;
        case GL_TEXTURE0: return SRC_TEXTURE0;
        case GL_TEXTURE1: return SRC_TEXTURE1;
        case GL_TEXTURE2: return SRC_TEXTURE2;
        default: return prev;
    }
}

static void buildCombine(const TexEnvState& e, int prev, int primary, int tex, TevStage& s) {
    int a[3], b[3], oa[3], ob[3];
    for (int i = 0; i < 3; i++) {
        a[i] = combineSource(e.srcRgb[i], tex, prev, primary);
        b[i] = combineSource(e.srcAlpha[i], tex, prev, primary);
        oa[i] = mapTevOperandRgb(e.opRgb[i]);
        ob[i] = mapTevOperandAlpha(e.opAlpha[i]);
        if (oa[i] < 0) oa[i] = OPC_SRC_COLOR;
        if (ob[i] < 0) ob[i] = OPA_SRC_ALPHA;
    }
    s.srcRgb = tevTriple(a[0], a[1], a[2]);
    s.srcAlpha = tevTriple(b[0], b[1], b[2]);
    s.opRgb = tevTriple(oa[0], oa[1], oa[2]);
    s.opAlpha = tevTriple(ob[0], ob[1], ob[2]);
    int fr = mapTevFunc(e.combineRgb, false), fa = mapTevFunc(e.combineAlpha, true);
    s.funcRgb = (uint16_t)(fr < 0 ? FN_REPLACE : fr);
    s.funcAlpha = (uint16_t)(fa < 0 ? FN_REPLACE : fa);
    int sr = mapTevScale(e.rgbScale), sa = mapTevScale(e.alphaScale);
    s.scaleRgb = (uint16_t)(sr < 0 ? SCALE_1 : sr);
    s.scaleAlpha = (uint16_t)(sa < 0 ? SCALE_1 : sa);
    s.color = e.envColor;
}

void buildTev(const TevInput& in, TevProgram* out) {
    for (int i = 0; i < 6; i++) tevStageInit(&out->stages[i]);
    out->bufferWriteRgb = out->bufferWriteAlpha = 0;
    int n = 0;
    int primary = SRC_PRIMARY_COLOR;  // GL "primary color" for GL_COMBINE
    if (in.lighting) {
        n = buildLighting(in, out->stages);
        // The lit color stays reachable as GL_PRIMARY_COLOR through the combiner buffer.
        if (in.unitCount > 1) {
            out->bufferWriteRgb = out->bufferWriteAlpha = (uint8_t)(1u << (n - 1));
            primary = SRC_PREVIOUS_BUFFER;
        } else {
            primary = SRC_PREVIOUS;  // only the first texture stage follows: previous == lit
        }
    }
    for (int u = 0; u < in.unitCount && n < 6; u++) {
        const TevUnitInput& ui = in.units[u];
        const int tex = SRC_TEXTURE0 + ui.unit;
        const int prev = n == 0 ? SRC_PRIMARY_COLOR : SRC_PREVIOUS;
        // the first stage after lighting may read GL_PRIMARY_COLOR as the previous stage
        int prim = primary;
        if (in.lighting && n == tevLightingStages(in)) prim = SRC_PREVIOUS;
        TevStage& s = out->stages[n];
        tevStageInit(&s);
        if (ui.env->mode == GL_COMBINE) buildCombine(*ui.env, prev, prim, tex, s);
        else buildClassic(ui.env->mode, ui.baseFormat, prev, tex, ui.env->envColor, s);
        n++;
    }
    if (in.lighting && in.separateSpecular && n < 6) {
        // GL_SEPARATE_SPECULAR_COLOR: the specular is added to the textured color
        TevStage& s = out->stages[n++];
        tevStageInit(&s);
        if (in.colorMaterial == CM_SPECULAR) {
            s.srcRgb = tevTriple(SRC_FRAGMENT_SECONDARY, SRC_PRIMARY_COLOR, SRC_PREVIOUS);
            s.funcRgb = FN_MULTIPLY_ADD;
        } else {
            s.srcRgb = tevTriple(SRC_PREVIOUS, SRC_FRAGMENT_SECONDARY, SRC_PREVIOUS);
            s.funcRgb = FN_ADD;
        }
    }
    if (n == 0) {
        // no lighting, no texture: the vertex color
        TevStage& s = out->stages[0];
        s.srcRgb = s.srcAlpha = tevTriple(SRC_PRIMARY_COLOR, 0, 0);
        n = 1;
    }
    out->count = n;
}

}  // namespace gl3ds
