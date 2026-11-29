// Shadow lookup coordinates computed per vertex (orthographic light: q = 1, exact)
attribute vec3 a_pos;
attribute vec3 a_normal;
attribute vec4 a_color;
uniform mat4 u_viewProj;     // camera
uniform mat4 u_model;
uniform mat4 u_shadowMat;    // bias * light projection * light view
uniform vec3 u_lightDir;     // world space, normalized
varying vec4 v_color;
varying vec3 v_shadow;
void main() {
    vec4 world = u_model * vec4(a_pos, 1.0);
    vec3 n = normalize(mat3(u_model) * a_normal);
    float d = max(dot(n, u_lightDir), 0.0);
    v_color = vec4(a_color.rgb / 255.0 * (0.35 + 0.65 * d), 1.0);   // ubyte attributes arrive as 0..255
    v_shadow = (u_shadowMat * world).xyz;
    gl_Position = u_viewProj * world;
}
