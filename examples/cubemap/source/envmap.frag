precision mediump float;
uniform samplerCube u_env;
varying vec3 v_dir;
void main() { gl_FragColor = textureCube(u_env, v_dir); }
