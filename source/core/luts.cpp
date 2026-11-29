#include "luts.h"
#include <cmath>
#include <cstring>

namespace gl3ds {

void lightLutTable(float data[512], float (*f)(float x, const void* ctx), const void* ctx, bool negative) {
    // entry e holds f(x_e) and f(x_e + step) - f(x_e); signed tables store x = i/128 for
    // i = 0..127 in entries 0..127 and i = -128..-1 in entries 128..255.
    const float maxv = negative ? 128.0f : 256.0f;
    for (int e = 0; e < 256; e++) {
        int i = (negative && e >= 128) ? e - 256 : e;
        float v0 = f(i / maxv, ctx), v1 = f((i + 1) / maxv, ctx);
        data[e] = v0;
        data[e + 256] = v1 - v0;
    }
}

static float specFn(float x, const void* ctx) {
    float s = *(const float*)ctx;
    if (x <= 0.0f) return 0.0f;
    return std::pow(x, s);
}

void specularTable(float data[512], float shininess) { lightLutTable(data, specFn, &shininess, true); }

struct SpotParams { float exponent, cosCutoff; };

static float spotFn(float x, const void* ctx) {
    const SpotParams* p = (const SpotParams*)ctx;
    if (x < p->cosCutoff || x <= 0.0f) return 0.0f;
    if (p->exponent == 0.0f) return 1.0f;
    return std::pow(x, p->exponent);
}

void spotTable(float data[512], float exponent, float cutoffDeg) {
    SpotParams p;
    p.exponent = exponent;
    p.cosCutoff = std::cos(cutoffDeg * 3.14159265358979323846f / 180.0f);
    lightLutTable(data, spotFn, &p, true);
}

void distanceAttenuationTable(float data[512], float kc, float kl, float kq, float* scale, float* bias) {
    // range: smallest d with kc + kl d + kq d^2 >= 256, clamped to [1, 1024]
    float range = 1024.0f;
    if (kq > 0.0f) {
        float disc = kl * kl - 4.0f * kq * (kc - 256.0f);
        if (disc >= 0.0f) range = (-kl + std::sqrt(disc)) / (2.0f * kq);
    } else if (kl > 0.0f) {
        range = (256.0f - kc) / kl;
    }
    if (!(range >= 1.0f)) range = 1.0f;
    if (range > 65536.0f) range = 65536.0f;   // the LUT input is distance * scale: far ranges just get coarser
    *scale = 1.0f / range;
    *bias = 0.0f;
    std::memset(data, 0, sizeof(float) * 512);
    for (int i = 0; i <= 256; i++) {
        float d = range * i / 256.0f;
        float den = kc + kl * d + kq * d * d;
        float val = den > 0.0f ? 1.0f / den : 1.0f;
        if (val > 1.0f) val = 1.0f;  // the LUT holds [0, 1]; brighter lights are clamped
        if (i < 256) data[i] = val;
        if (i > 0) data[i + 255] = val - data[i - 1];
    }
}

float eyeDistanceAtWindowDepth(const DepthMapping& m, float window) {
    float span = m.rangeFar - m.rangeNear;
    float t = span != 0.0f ? (window - m.rangeNear) / span : 0.0f;  // 0 near .. 1 far
    const ProjInfo& p = m.proj;
    if (m.wBuffer) return p.zNear + t * (p.zFar - p.zNear);
    float ndc = 2.0f * t - 1.0f;
    if (p.perspective) {
        float den = ndc + p.A;
        if (den == 0.0f) return p.zFar;
        return p.B / den;  // -z_eye
    }
    if (p.A == 0.0f) return 0.0f;
    return -(ndc - p.B) / p.A;
}

float fogFactor(GLenum mode, float density, float start, float end, float d) {
    float f;
    switch (mode) {
        case GL_LINEAR: f = end != start ? (end - d) / (end - start) : 1.0f; break;
        case GL_EXP: f = std::exp(-density * d); break;
        case GL_EXP2: { float x = density * d; f = std::exp(-x * x); break; }
        default: f = 1.0f; break;
    }
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

void fogTable(float data[256], GLenum mode, float density, float start, float end, const DepthMapping& m) {
    for (int i = 0; i <= 128; i++) {
        float window = i / 128.0f;
        float val = fogFactor(mode, density, start, end, eyeDistanceAtWindowDepth(m, window));
        if (i < 128) data[i] = val;
        if (i > 0) data[i + 127] = val - data[i - 1];
    }
}

}  // namespace gl3ds

namespace gl3ds {

struct SampledCtx {
    const float* values;
    bool negative;
};

static float sampledFn(float x, const void* ctx) {
    const SampledCtx* c = (const SampledCtx*)ctx;
    // signed tables cover x in [-1, 1], unsigned ones [0, 1]
    float t = c->negative ? (x + 1.0f) * 0.5f : x;
    float f = t * 255.0f;
    if (f <= 0.0f) f = 0.0f;
    if (f >= 255.0f) f = 255.0f;
    int i = (int)f;
    if (i > 254) i = 254;
    float a = f - (float)i;
    float v = c->values[i] + (c->values[i + 1] - c->values[i]) * a;
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void sampledTable(float data[512], const float values[256], bool negative) {
    SampledCtx c{values, negative};
    lightLutTable(data, sampledFn, &c, negative);
}

}  // namespace gl3ds
