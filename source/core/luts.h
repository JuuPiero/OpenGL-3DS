// Lookup tables for PICA fragment lighting and fog, computed from GL parameters. Pure code:
// tables are produced in citro3d's float array layout (LightLut_FromArray / FogLut_FromArray).
#pragma once
#include <GL/gl.h>
#include "mat4.h"

namespace gl3ds {

// A light LUT as citro3d's LightLut_FromFunc builds it: data[0..255] values, data[256..511]
// differences. `negative` = signed input in [-1, 1] (entries 128..255 hold negative inputs).
void lightLutTable(float data[512], float (*f)(float x, const void* ctx), const void* ctx, bool negative);
// Specular (N.H)^shininess, zero for negative N.H (signed table).
void specularTable(float data[512], float shininess);
// GL spot factor over -L.D (signed table): cos >= cos(cutoff) ? cos^exponent : 0.
void spotTable(float data[512], float exponent, float cutoffDeg);
// Distance attenuation 1 / (kc + kl d + kq d^2) over [0, range]; returns scale / bias for the
// light's DA input (index = d * scale + bias). The range is where the attenuation falls under
// 1/256 (at most 1024 units).
void distanceAttenuationTable(float data[512], float kc, float kl, float kq, float* scale, float* bias);

// User table (GL_3DS_lighting_luts): 256 samples over [-1, 1] (negative = signed input) or
// [0, 1], linearly interpolated, clamped to [0, 1].
void sampledTable(float data[512], const float values[256], bool negative);

// How window depth relates to eye distance for the current projection / depth mode.
struct DepthMapping {
    bool wBuffer;     // linear depth (perspective projection, W-buffer)
    ProjInfo proj;
    float rangeNear, rangeFar;  // glDepthRange
};
// Eye distance of a fragment with GL window depth `window` (0 = near plane at depth range 0..1).
float eyeDistanceAtWindowDepth(const DepthMapping& m, float window);
// GL fog factor (1 = no fog) at eye distance d.
float fogFactor(GLenum mode, float density, float start, float end, float d);
// Fog LUT input = window depth (the PICA depth is 1 - window; the fog unit flips it):
// fills citro3d's FogLut_FromArray layout (128 values + 128 differences).
void fogTable(float data[256], GLenum mode, float density, float start, float end, const DepthMapping& m);

}  // namespace gl3ds
