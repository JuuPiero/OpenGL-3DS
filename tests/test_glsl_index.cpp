#include "test.h"
void checkVSdbg(const char* vs, const char* name);
TEST(glsl_vs_indexing) {
    checkVSdbg("attribute vec4 p; uniform mat4 bones[3]; void main() { gl_Position = bones[1] * p; }", "const idx");
    checkVSdbg("attribute vec4 p; uniform mat4 bones[3]; attribute vec4 idx; void main() { gl_Position = bones[int(idx.x * 2.99)] * p; }", "dyn idx");
    checkVSdbg("attribute vec4 p; attribute vec4 idx; varying vec4 v_color; void main() { v_color = vec4(float(int(idx.x * 2.99))); gl_Position = p; }", "int()");
    checkVSdbg("attribute vec4 p; uniform vec4 u[3]; attribute vec4 idx; void main() { gl_Position = u[int(idx.x * 2.99)] + p; }", "dyn vec4");
    checkVSdbg("attribute vec4 p; struct L { vec3 dir; float k; }; uniform L lt; void main() { gl_Position = vec4(lt.dir, lt.k) * 0.0 + p; }", "struct");
}
