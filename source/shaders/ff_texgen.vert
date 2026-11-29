#version 300 es
#extension GL_3DS_fragment_lighting : enable
// Opengl3DS fixed-function vertex shader with texture coordinate generation, written in GLSL
// and baked into the library by tools/glsl2pica (used instead of ff_unlit / ff_lit while a
// GL_TEXTURE_GEN_* is enabled). Per unit and coordinate a weight vector picks the source:
// the texcoord attribute, object-linear, eye-linear, sphere map, reflection map or normal map.
layout(location = 0) in vec4 inpos;
layout(location = 1) in vec4 inclr;
layout(location = 2) in vec3 innrm;
layout(location = 3) in vec4 intc0;
layout(location = 4) in vec4 intc1;
layout(location = 5) in vec4 intc2;

uniform mat4 proj;            // GL projection (the compiler applies the PICA clip fix)
uniform mat4 mv;
uniform mat3 nrm;             // normal matrix
uniform vec4 attrscale;       // x: color scale (1/255 for ubyte colors)
uniform vec4 viewsel;         // view = eye * viewsel.x + viewsel.yzw (local / infinite viewer)
uniform mat4 texmtx0;
uniform mat4 texmtx1;
uniform mat4 texmtx2;
uniform vec4 tgPlane[24];     // per unit: object planes s, t, r, q then eye planes s, t, r, q
uniform vec4 tgWeight[18];    // per unit: attribute, object, eye, sphere, reflection, normal

out vec4 v_color;
out vec3 v_tc0;
out vec2 v_tc1;
out vec2 v_tc2;

vec4 gen(int u, vec4 tc, vec4 obj, vec4 eye, vec4 sph, vec4 refl, vec4 n) {
    vec4 o = vec4(dot(tgPlane[8 * u], obj), dot(tgPlane[8 * u + 1], obj), dot(tgPlane[8 * u + 2], obj), dot(tgPlane[8 * u + 3], obj));
    vec4 e = vec4(dot(tgPlane[8 * u + 4], eye), dot(tgPlane[8 * u + 5], eye), dot(tgPlane[8 * u + 6], eye), dot(tgPlane[8 * u + 7], eye));
    return tc * tgWeight[6 * u] + o * tgWeight[6 * u + 1] + e * tgWeight[6 * u + 2] + sph * tgWeight[6 * u + 3] +
           refl * tgWeight[6 * u + 4] + n * tgWeight[6 * u + 5];
}

void main() {
    vec4 eye = mv * inpos;
    vec3 n = normalize(nrm * innrm);
    vec3 r = reflect(normalize(eye.xyz), n);
    float m = 2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0));
    vec4 sph = vec4(r.x / m + 0.5, r.y / m + 0.5, 0.0, 1.0);
    vec4 refl = vec4(r, 1.0);
    vec4 nn = vec4(n, 1.0);
    v_tc0 = (texmtx0 * gen(0, intc0, inpos, eye, sph, refl, nn)).xyz;
    v_tc1 = (texmtx1 * gen(1, intc1, inpos, eye, sph, refl, nn)).xy;
    v_tc2 = (texmtx2 * gen(2, intc2, inpos, eye, sph, refl, nn)).xy;
    v_color = inclr * attrscale.x;
    gl3ds_EyeNormal = n;
    gl3ds_EyePosition = -(eye.xyz * viewsel.x + viewsel.yzw);   // the PICA view vector is -EyePosition
    gl_Position = proj * eye;
}
