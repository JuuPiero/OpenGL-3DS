// Environment mapping: eye-space reflection vector, rotated back to world space by the inverse
// of the (orthonormal) view rotation, for textureCube in the fragment shader.
attribute vec3 a_pos;
attribute vec3 a_normal;
uniform mat4 u_proj;
uniform mat4 u_mv;
varying vec3 v_dir;
void main() {
    vec4 eye = u_mv * vec4(a_pos, 1.0);
    vec3 n = normalize(mat3(u_mv) * a_normal);
    vec3 r = reflect(normalize(eye.xyz), n);
    v_dir = r * mat3(u_mv);          // transpose(mat3(u_mv)) * r: back to object space
    gl_Position = u_proj * eye;
}
