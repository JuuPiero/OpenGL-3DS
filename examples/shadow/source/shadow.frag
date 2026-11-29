precision mediump float;
uniform sampler2DShadow u_shadowMap;
varying vec4 v_color;
varying vec3 v_shadow;
void main() {
    float lit = shadow2D(u_shadowMap, v_shadow).r;
    gl_FragColor = v_color * mix(0.4, 1.0, lit);
}
