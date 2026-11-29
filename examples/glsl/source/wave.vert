// Vertex wave + per-vertex Blinn-Phong lighting in GLSL (baked by glsl2pica at build time).
attribute vec3 a_position;
attribute vec2 a_texcoord;

uniform mat4 u_projection;
uniform mat4 u_modelView;
uniform float u_time;
uniform vec3 u_lightDir;     // eye space, normalized

varying vec4 v_color;
varying vec2 v_uv;
varying vec2 v_uv2;

const float AMP = 0.15;

float height(vec2 p) { return AMP * sin(p.x * 3.0 + u_time) * cos(p.y * 2.0 + u_time * 0.7); }

void main() {
    vec3 p = a_position;
    p.y += height(p.xz);
    // analytic normal of the height field
    float sx = sin(p.x * 3.0 + u_time), cx = cos(p.x * 3.0 + u_time);
    float sz = sin(p.z * 2.0 + u_time * 0.7), cz = cos(p.z * 2.0 + u_time * 0.7);
    vec3 n = normalize(vec3(-AMP * 3.0 * cx * cz, 1.0, AMP * 2.0 * sx * sz));

    vec4 eye = u_modelView * vec4(p, 1.0);
    vec3 en = normalize(mat3(u_modelView) * n);
    float diff = max(dot(en, u_lightDir), 0.0);
    vec3 h = normalize(u_lightDir - normalize(eye.xyz));
    float spec = pow(max(dot(en, h), 0.0), 24.0);
    v_color = vec4(vec3(0.2 + 0.8 * diff) + vec3(0.7, 0.6, 0.4) * spec, 1.0);

    v_uv = a_texcoord * 2.0;
    v_uv2 = a_texcoord + vec2(u_time * 0.05, 0.0);
    gl_Position = u_projection * eye;
}
