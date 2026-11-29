// Fragment: two textures mixed by a uniform, times the lit vertex color (6 combiner stages max).
precision mediump float;
uniform sampler2D u_tex0;
uniform sampler2D u_tex1;
uniform float u_mix;
varying vec4 v_color;
varying vec2 v_uv;
varying vec2 v_uv2;

void main() {
    vec4 a = texture2D(u_tex0, v_uv);
    vec4 b = texture2D(u_tex1, v_uv2);
    gl_FragColor = mix(a, b, u_mix) * v_color;
}
