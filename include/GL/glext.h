/*
 * Opengl3DS - extension header (included by <GL/gl.h>).
 *
 * - OpenGL ES 2.0-shaped programmable path, with precompiled PICA200 shader binaries
 *   (picasso .shbin) instead of GLSL: GL_3DS_shader_binary.
 * - Framebuffer objects (render to texture): GL 3.0 / ARB_framebuffer_object subset.
 * - Compressed textures: GL_OES_compressed_ETC1_RGB8_texture + native PICA ETC1 / ETC1A4.
 * - PICA texture combiners for the programmable path: GL_3DS_texture_combiners.
 * - GL_OES_element_index_uint, GL_OES_mapbuffer (declared in gl.h).
 */
#ifndef __glext_h_
#define __glext_h_ 1

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------------------------ */
/* Programmable path (GL ES 2.0 shaped)                                                       */
/* ------------------------------------------------------------------------------------------ */
#define GL_FRAGMENT_SHADER                0x8B30
#define GL_VERTEX_SHADER                  0x8B31
#define GL_GEOMETRY_SHADER                0x8DD9
#define GL_MAX_VERTEX_ATTRIBS             0x8869
#define GL_MAX_VERTEX_UNIFORM_VECTORS     0x8DFB
#define GL_SHADER_TYPE                    0x8B4F
#define GL_DELETE_STATUS                  0x8B80
#define GL_COMPILE_STATUS                 0x8B81
#define GL_LINK_STATUS                    0x8B82
#define GL_VALIDATE_STATUS                0x8B83
#define GL_INFO_LOG_LENGTH                0x8B84
#define GL_ATTACHED_SHADERS               0x8B85
#define GL_ACTIVE_UNIFORMS                0x8B86
#define GL_ACTIVE_ATTRIBUTES              0x8B89
#define GL_SHADER_SOURCE_LENGTH           0x8B88
#define GL_CURRENT_PROGRAM                0x8B8D
#define GL_SHADER_COMPILER                0x8DFA
#define GL_SHADER_BINARY_FORMATS          0x8DF8
#define GL_NUM_SHADER_BINARY_FORMATS      0x8DF9
#define GL_VERTEX_ATTRIB_ARRAY_ENABLED    0x8622
#define GL_VERTEX_ATTRIB_ARRAY_SIZE       0x8623
#define GL_VERTEX_ATTRIB_ARRAY_STRIDE     0x8624
#define GL_VERTEX_ATTRIB_ARRAY_TYPE       0x8625
#define GL_CURRENT_VERTEX_ATTRIB          0x8626
#define GL_VERTEX_ATTRIB_ARRAY_NORMALIZED 0x886A
#define GL_VERTEX_ATTRIB_ARRAY_POINTER    0x8645
#define GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING 0x889F

/* GL_3DS_shader_binary: a picasso .shbin (DVLB) given to glShaderBinary. The binary may hold
 * several entry points (DVLEs, one per .v.pica of a .shlist); glShaderBinary picks the first,
 * gl3dsShaderEntry(shader, index) picks another. Geometry shaders use GL_GEOMETRY_SHADER. */
#define GL_SHADER_BINARY_PICA_3DS         0x9A30

/* GL_3DS_glsl: GLSL ES 1.00 / 3.00 compiled for the PICA200.
 * - Offline (primary path): tools/glsl2pica compiles a vertex + fragment pair into one program
 *   container (.g3ps: PICA vertex code + texture combiner plan + uniform / attribute names).
 *   Load it with glShaderBinary(2, {vs, fs}, GL_SHADER_BINARY_GLSL_PICA_3DS, data, size)
 *   (or one shader object) then glLinkProgram, or directly with glProgramBinary.
 * - At run time (optional, absent from a library built with GL3DS_NO_GLSL_COMPILER):
 *   glShaderSource + glCompileShader + glLinkProgram build the same container on the device.
 * The vertex shader writes gl_Position in GL clip space: the PICA clip fix is applied by the
 * compiler (hidden uniform), do not use gl3dsFixProjection with GLSL. Fragment shaders are
 * lowered onto the 6 texture combiner stages (see README for the accepted subset). */
#define GL_SHADER_BINARY_GLSL_PICA_3DS    0x9A3E
#define GL_PROGRAM_BINARY_GLSL_PICA_3DS   0x9A3F
#define GL_PROGRAM_BINARY_LENGTH          0x8741
#define GL_NUM_PROGRAM_BINARY_FORMATS     0x87FE
#define GL_PROGRAM_BINARY_FORMATS         0x87FF
#define GL_NUM_SHADER_BINARY_FORMATS      0x8DF9
#define GL_SHADER_BINARY_FORMATS          0x8DF8
#define GL_SHADER_COMPILER                0x8DFA
GLAPI void GLAPIENTRY glProgramBinary(GLuint program, GLenum binaryFormat, const void* binary, GLsizei length);
GLAPI void GLAPIENTRY glGetProgramBinary(GLuint program, GLsizei bufSize, GLsizei* length, GLenum* binaryFormat, void* binary);
GLAPI void GLAPIENTRY glGetShaderSource(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* source);


GLAPI GLuint GLAPIENTRY glCreateShader(GLenum type);
GLAPI void GLAPIENTRY glDeleteShader(GLuint shader);
GLAPI GLboolean GLAPIENTRY glIsShader(GLuint shader);
GLAPI void GLAPIENTRY glShaderBinary(GLsizei count, const GLuint* shaders, GLenum binaryformat, const void* binary, GLsizei length);
GLAPI void GLAPIENTRY glShaderSource(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length);
GLAPI void GLAPIENTRY glCompileShader(GLuint shader);
GLAPI void GLAPIENTRY glGetShaderiv(GLuint shader, GLenum pname, GLint* params);
GLAPI void GLAPIENTRY glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
GLAPI void GLAPIENTRY glReleaseShaderCompiler(void);
GLAPI GLuint GLAPIENTRY glCreateProgram(void);
GLAPI void GLAPIENTRY glDeleteProgram(GLuint program);
GLAPI GLboolean GLAPIENTRY glIsProgram(GLuint program);
GLAPI void GLAPIENTRY glAttachShader(GLuint program, GLuint shader);
GLAPI void GLAPIENTRY glDetachShader(GLuint program, GLuint shader);
GLAPI void GLAPIENTRY glLinkProgram(GLuint program);
GLAPI void GLAPIENTRY glUseProgram(GLuint program);
GLAPI void GLAPIENTRY glValidateProgram(GLuint program);
GLAPI void GLAPIENTRY glGetProgramiv(GLuint program, GLenum pname, GLint* params);
GLAPI void GLAPIENTRY glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
GLAPI GLint GLAPIENTRY glGetUniformLocation(GLuint program, const GLchar* name);
GLAPI GLint GLAPIENTRY glGetAttribLocation(GLuint program, const GLchar* name);
GLAPI void GLAPIENTRY glBindAttribLocation(GLuint program, GLuint index, const GLchar* name);
GLAPI void GLAPIENTRY glUniform1f(GLint location, GLfloat v0);
GLAPI void GLAPIENTRY glUniform2f(GLint location, GLfloat v0, GLfloat v1);
GLAPI void GLAPIENTRY glUniform3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
GLAPI void GLAPIENTRY glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
GLAPI void GLAPIENTRY glUniform1fv(GLint location, GLsizei count, const GLfloat* value);
GLAPI void GLAPIENTRY glUniform2fv(GLint location, GLsizei count, const GLfloat* value);
GLAPI void GLAPIENTRY glUniform3fv(GLint location, GLsizei count, const GLfloat* value);
GLAPI void GLAPIENTRY glUniform4fv(GLint location, GLsizei count, const GLfloat* value);
GLAPI void GLAPIENTRY glUniform1i(GLint location, GLint v0);
GLAPI void GLAPIENTRY glUniform2i(GLint location, GLint v0, GLint v1);
GLAPI void GLAPIENTRY glUniform3i(GLint location, GLint v0, GLint v1, GLint v2);
GLAPI void GLAPIENTRY glUniform4i(GLint location, GLint v0, GLint v1, GLint v2, GLint v3);
GLAPI void GLAPIENTRY glUniform1iv(GLint location, GLsizei count, const GLint* value);
GLAPI void GLAPIENTRY glUniform4iv(GLint location, GLsizei count, const GLint* value);
GLAPI void GLAPIENTRY glUniformMatrix2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
GLAPI void GLAPIENTRY glUniformMatrix3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
GLAPI void GLAPIENTRY glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
GLAPI void GLAPIENTRY glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
GLAPI void GLAPIENTRY glEnableVertexAttribArray(GLuint index);
GLAPI void GLAPIENTRY glDisableVertexAttribArray(GLuint index);
GLAPI void GLAPIENTRY glVertexAttrib1f(GLuint index, GLfloat x);
GLAPI void GLAPIENTRY glVertexAttrib2f(GLuint index, GLfloat x, GLfloat y);
GLAPI void GLAPIENTRY glVertexAttrib3f(GLuint index, GLfloat x, GLfloat y, GLfloat z);
GLAPI void GLAPIENTRY glVertexAttrib4f(GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w);
GLAPI void GLAPIENTRY glVertexAttrib4fv(GLuint index, const GLfloat* v);
GLAPI void GLAPIENTRY glGetVertexAttribiv(GLuint index, GLenum pname, GLint* params);

/* ------------------------------------------------------------------------------------------ */
/* Framebuffer objects                                                                        */
/* ------------------------------------------------------------------------------------------ */
#define GL_FRAMEBUFFER                    0x8D40
#define GL_RENDERBUFFER                   0x8D41
#define GL_FRAMEBUFFER_BINDING            0x8CA6
#define GL_RENDERBUFFER_BINDING           0x8CA7
#define GL_COLOR_ATTACHMENT0              0x8CE0
#define GL_DEPTH_ATTACHMENT               0x8D00
#define GL_STENCIL_ATTACHMENT             0x8D20
#define GL_DEPTH_STENCIL_ATTACHMENT       0x821A
#define GL_DEPTH_COMPONENT16              0x81A5
#define GL_DEPTH_COMPONENT24              0x81A6
#define GL_DEPTH24_STENCIL8               0x88F0
#define GL_DEPTH_STENCIL                  0x84F9
#define GL_STENCIL_INDEX8                 0x8D48
#define GL_RENDERBUFFER_WIDTH             0x8D42
#define GL_RENDERBUFFER_HEIGHT            0x8D43
#define GL_RENDERBUFFER_INTERNAL_FORMAT   0x8D44
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE 0x8CD0
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME 0x8CD1
#define GL_FRAMEBUFFER_COMPLETE           0x8CD5
#define GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT 0x8CD6
#define GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT 0x8CD7
#define GL_FRAMEBUFFER_INCOMPLETE_DIMENSIONS 0x8CD9
#define GL_FRAMEBUFFER_UNSUPPORTED        0x8CDD
#define GL_MAX_RENDERBUFFER_SIZE          0x84E8
#define GL_TEXTURE_CUBE_MAP               0x8513
#define GL_TEXTURE_BINDING_CUBE_MAP       0x8514
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X    0x8515
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_X    0x8516
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Y    0x8517
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Y    0x8518
#define GL_TEXTURE_CUBE_MAP_POSITIVE_Z    0x8519
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Z    0x851A
#define GL_MAX_CUBE_MAP_TEXTURE_SIZE      0x851C
#define GL_TEXTURE_WRAP_R                 0x8072
/* texture coordinate generation (GL 1.x, OES_texture_cube_map) */
#define GL_S                              0x2000
#define GL_T                              0x2001
#define GL_R                              0x2002
#define GL_Q                              0x2003
#define GL_TEXTURE_GEN_MODE               0x2500
#define GL_OBJECT_PLANE                   0x2501
#define GL_EYE_PLANE                      0x2502
#define GL_EYE_LINEAR                     0x2400
#define GL_OBJECT_LINEAR                  0x2401
#define GL_SPHERE_MAP                     0x2402
#define GL_NORMAL_MAP                     0x8511
#define GL_REFLECTION_MAP                 0x8512
#define GL_TEXTURE_GEN_S                  0x0C60
#define GL_TEXTURE_GEN_T                  0x0C61
#define GL_TEXTURE_GEN_R                  0x0C62
#define GL_TEXTURE_GEN_Q                  0x0C63
#define GL_TEXTURE_GEN_STR_OES            0x8D60
#define GL_TEXTURE_GEN_MODE_OES           GL_TEXTURE_GEN_MODE
#define GL_NORMAL_MAP_OES                 GL_NORMAL_MAP
#define GL_REFLECTION_MAP_OES             GL_REFLECTION_MAP
/* 1D textures (stored as N x 8 PICA textures) */
#define GL_TEXTURE_1D                     0x0DE0
#define GL_TEXTURE_BINDING_1D             0x8068
/* depth textures and shadow comparison (ARB_depth_texture / ARB_shadow) */
#define GL_TEXTURE_COMPARE_MODE           0x884C
#define GL_TEXTURE_COMPARE_FUNC           0x884D
#define GL_COMPARE_R_TO_TEXTURE           0x884E
#define GL_COMPARE_REF_TO_TEXTURE         0x884E
#define GL_DEPTH_TEXTURE_MODE             0x884B

GLAPI void GLAPIENTRY glTexImage1D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const GLvoid* pixels);
GLAPI void GLAPIENTRY glTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const GLvoid* pixels);
GLAPI void GLAPIENTRY glTexGeni(GLenum coord, GLenum pname, GLint param);
GLAPI void GLAPIENTRY glTexGenf(GLenum coord, GLenum pname, GLfloat param);
GLAPI void GLAPIENTRY glTexGenfv(GLenum coord, GLenum pname, const GLfloat* params);
GLAPI void GLAPIENTRY glTexGeniv(GLenum coord, GLenum pname, const GLint* params);
GLAPI void GLAPIENTRY glTexGeniOES(GLenum coord, GLenum pname, GLint param);
GLAPI void GLAPIENTRY glTexGenfvOES(GLenum coord, GLenum pname, const GLfloat* params);

GLAPI void GLAPIENTRY glGenFramebuffers(GLsizei n, GLuint* framebuffers);
GLAPI void GLAPIENTRY glDeleteFramebuffers(GLsizei n, const GLuint* framebuffers);
GLAPI void GLAPIENTRY glBindFramebuffer(GLenum target, GLuint framebuffer);
GLAPI GLboolean GLAPIENTRY glIsFramebuffer(GLuint framebuffer);
GLAPI GLenum GLAPIENTRY glCheckFramebufferStatus(GLenum target);
GLAPI void GLAPIENTRY glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
GLAPI void GLAPIENTRY glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
GLAPI void GLAPIENTRY glGenRenderbuffers(GLsizei n, GLuint* renderbuffers);
GLAPI void GLAPIENTRY glDeleteRenderbuffers(GLsizei n, const GLuint* renderbuffers);
GLAPI void GLAPIENTRY glBindRenderbuffer(GLenum target, GLuint renderbuffer);
GLAPI GLboolean GLAPIENTRY glIsRenderbuffer(GLuint renderbuffer);
GLAPI void GLAPIENTRY glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
GLAPI void GLAPIENTRY glGetRenderbufferParameteriv(GLenum target, GLenum pname, GLint* params);
GLAPI void GLAPIENTRY glGenerateMipmap(GLenum target);

/* ------------------------------------------------------------------------------------------ */
/* Compressed textures                                                                        */
/* ------------------------------------------------------------------------------------------ */
/* GL_OES_compressed_ETC1_RGB8_texture: standard ETC1 (big-endian blocks in raster order, the
 * first block row is t = 0 like every GL image); rearranged into the PICA layout on upload. */
#define GL_ETC1_RGB8_OES                  0x8D64
/* GL_3DS_compressed_texture_native: data already in the PICA layout (tex3ds / GoatEngine
 * output): 8x8 tiles of 4 Z-ordered 4x4 blocks, little-endian blocks; ETC1A4 = a 64-bit
 * 4-bit alpha block before each color block. Uploaded as is. */
#define GL_ETC1_RGB8_NATIVE_3DS           0x9A31
#define GL_ETC1_ALPHA4_NATIVE_3DS         0x9A32
/* Uncompressed PICA formats in the native tiled layout (tex3ds / t3x data, rows stored the way
 * the PICA samples them), uploaded as is with glCompressedTexImage2D. imageSize = width * height
 * * bytes per texel (half a byte for L4 / A4). */
#define GL_RGBA8_NATIVE_3DS               0x9A33
#define GL_RGB8_NATIVE_3DS                0x9A34
#define GL_RGB5_A1_NATIVE_3DS             0x9A35
#define GL_RGB565_NATIVE_3DS              0x9A36
#define GL_RGBA4_NATIVE_3DS               0x9A37
#define GL_LUMINANCE8_ALPHA8_NATIVE_3DS   0x9A38
#define GL_LUMINANCE8_NATIVE_3DS          0x9A39
#define GL_ALPHA8_NATIVE_3DS              0x9A3A
#define GL_LUMINANCE4_ALPHA4_NATIVE_3DS   0x9A3B
#define GL_LUMINANCE4_NATIVE_3DS          0x9A3C
#define GL_ALPHA4_NATIVE_3DS              0x9A3D

/* GL_OES_element_index_uint: GL_UNSIGNED_INT indices are accepted (converted to 16 bits;
 * every index must be < 65536). */
#define GL_OES_element_index_uint 1
#define GL_OES_compressed_ETC1_RGB8_texture 1
#define GL_OES_mapbuffer 1

/* GL_EXT_map_buffer_range (the GL ES 3.0 glMapBufferRange) + GL_EXT_buffer_storage's persistent
 * bit. Buffer memory is linear memory read by the GPU in place:
 *   GL_MAP_INVALIDATE_BUFFER_BIT  new storage if the GPU may still read the buffer (orphaning,
 *                                 contents undefined), no copy
 *   GL_MAP_UNSYNCHRONIZED_BIT     no copy-on-write: the application promises not to overwrite
 *                                 data a recorded draw still needs (streaming ring buffers)
 *   otherwise                     copy-on-write when the GPU may still read the buffer (like
 *                                 glBufferSubData)
 *   GL_MAP_PERSISTENT_BIT_EXT     draws may read the buffer while it stays mapped
 * glFlushMappedBufferRange is a no-op (the data cache is flushed when a frame is submitted). */
#define GL_EXT_map_buffer_range 1
#define GL_MAP_READ_BIT                   0x0001
#define GL_MAP_WRITE_BIT                  0x0002
#define GL_MAP_INVALIDATE_RANGE_BIT       0x0004
#define GL_MAP_INVALIDATE_BUFFER_BIT      0x0008
#define GL_MAP_FLUSH_EXPLICIT_BIT         0x0010
#define GL_MAP_UNSYNCHRONIZED_BIT         0x0020
#define GL_MAP_PERSISTENT_BIT_EXT         0x0040
#define GL_MAP_COHERENT_BIT_EXT           0x0080
#define GL_BUFFER_ACCESS_FLAGS            0x911F
#define GL_BUFFER_MAP_OFFSET              0x9121
#define GL_BUFFER_MAP_LENGTH              0x9120
GLAPI void* GLAPIENTRY glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access);
GLAPI void GLAPIENTRY glFlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length);

/* ------------------------------------------------------------------------------------------ */
/* GL_3DS_texture_combiners: direct access to the six PICA texture combiner (TEV) stages.      */
/* Used when a program is current (programmable path), or for the fixed-function path when   */
/* glEnable(GL_TEXTURE_COMBINERS_3DS) is set. Texture units are sampled when a combiner source */
/* names them (GL_TEXTURE0..2, or GL_TEXTURE3 = the procedural texture unit, GL_3DS_procedural_texture). */
/* ------------------------------------------------------------------------------------------ */
#define GL_TEXTURE_COMBINERS_3DS          0x9A40  /* glEnable cap */
/* channel argument */
/*      GL_RGB, GL_ALPHA, or GL_RGBA (both) */
/* sources: GL_PRIMARY_COLOR (vertex shader color output), GL_TEXTURE0..GL_TEXTURE2,
 * GL_CONSTANT (the stage's color), GL_PREVIOUS (previous stage), plus: */
#define GL_FRAGMENT_PRIMARY_COLOR_3DS     0x9A41  /* fragment lighting diffuse + ambient */
#define GL_FRAGMENT_SECONDARY_COLOR_3DS   0x9A42  /* fragment lighting specular */
#define GL_PREVIOUS_BUFFER_3DS            0x9A43  /* combiner buffer (see BufferWrite) */
/* operands: GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, plus: */
#define GL_SRC_R_3DS                      0x9A44
#define GL_ONE_MINUS_SRC_R_3DS            0x9A45
#define GL_SRC_G_3DS                      0x9A46
#define GL_ONE_MINUS_SRC_G_3DS            0x9A47
#define GL_SRC_B_3DS                      0x9A48
#define GL_ONE_MINUS_SRC_B_3DS            0x9A49
/* functions: GL_REPLACE, GL_MODULATE, GL_ADD, GL_ADD_SIGNED, GL_INTERPOLATE, GL_SUBTRACT,
 * GL_DOT3_RGB, GL_DOT3_RGBA, plus: */
#define GL_MULTIPLY_ADD_3DS               0x9A4A  /* s0 * s1 + s2 */
#define GL_ADD_MULTIPLY_3DS               0x9A4B  /* min(s0 + s1, 1) * s2 */
#define GL_MAX_COMBINER_STAGES_3DS        0x9A4C  /* glGetIntegerv: 6 */

/* Number of stages used (1..6); the others pass the previous color through. */
GLAPI void GLAPIENTRY glCombinerStages3DS(GLint count);
GLAPI void GLAPIENTRY glCombinerSrc3DS(GLuint stage, GLenum channel, GLenum src0, GLenum src1, GLenum src2);
GLAPI void GLAPIENTRY glCombinerOp3DS(GLuint stage, GLenum channel, GLenum op0, GLenum op1, GLenum op2);
GLAPI void GLAPIENTRY glCombinerFunc3DS(GLuint stage, GLenum channel, GLenum func);
GLAPI void GLAPIENTRY glCombinerScale3DS(GLuint stage, GLenum channel, GLfloat scale);
GLAPI void GLAPIENTRY glCombinerColor3DS(GLuint stage, GLfloat r, GLfloat g, GLfloat b, GLfloat a);
/* The combiner buffer: stages 0..3 may write their result into it (seen by later stages as
 * GL_PREVIOUS_BUFFER_3DS); its initial value is the buffer color. */
GLAPI void GLAPIENTRY glCombinerBufferWrite3DS(GLuint stage, GLenum channel, GLboolean write);
GLAPI void GLAPIENTRY glCombinerBufferColor3DS(GLfloat r, GLfloat g, GLfloat b, GLfloat a);

/* ------------------------------------------------------------------------------------------ */
/* GL_3DS_lighting_luts: custom lookup tables for PICA fragment lighting (spot cone, distance   */
/* attenuation per light; the material specular table). Tables are 256 samples spread evenly   */
/* over the input range (linear interpolation in between), values clamped to [0, 1].            */
/* ------------------------------------------------------------------------------------------ */
#define GL_SPOT_LUT_3DS                   0x9A50  /* input: cos(angle) between the spot direction and
                                                     the light-to-fragment vector, -1 .. 1 */
#define GL_DISTANCE_ATTENUATION_LUT_3DS   0x9A51  /* input: eye-space distance, rangeStart .. rangeEnd */
/* inputs of the material table (glMaterialLut3DS), all over -1 .. 1 */
#define GL_LUT_INPUT_NH_3DS               0x9A52  /* N.H (GL specular) */
#define GL_LUT_INPUT_VH_3DS               0x9A53
#define GL_LUT_INPUT_NV_3DS               0x9A54
#define GL_LUT_INPUT_LN_3DS               0x9A55  /* L.N (toon ramps) */

/* Replaces the table GL derives from GL_SPOT_* / GL_*_ATTENUATION for `light` (GL_LIGHTi).
 * values = NULL goes back to the GL parameters. A spot table enables the spot test of a
 * positional light; a distance table enables distance attenuation. */
GLAPI void GLAPIENTRY glLightLut3DS(GLenum light, GLenum lut, const GLfloat* values, GLfloat rangeStart, GLfloat rangeEnd);
/* Replaces the material specular table (N.H)^shininess: specular = table(input) * material
 * specular * light specular (summed over the lights, before texturing like GL's specular).
 * With a custom table the specular term is not clamped to the lit side (N.L > 0), which allows
 * toon ramps over L.N. values = NULL goes back to GL_SHININESS. */
GLAPI void GLAPIENTRY glMaterialLut3DS(GLenum input, const GLfloat* values);

/* ------------------------------------------------------------------------------------------ */
/* GL_3DS_lighting_maps: bump / normal mapping and shadow attenuation in PICA fragment lighting. */
/* ------------------------------------------------------------------------------------------ */
/* glLightingBumpMap3DS(mode, unit, reconstructZ): the lighting normal comes from texture unit  */
/* `unit` (0..2): mode GL_NORMAL_MAP (tangent-space normal, rgb * 2 - 1, rotated into eye space */
/* by the vertex shader's normal quaternion), GL_TANGENT_MAP_3DS (the texture perturbs the      */
/* tangent instead) or GL_NONE. reconstructZ = GL_TRUE: z = sqrt(1 - x^2 - y^2) instead of the  */
/* blue channel. The fixed-function vertex shaders build the quaternion from the normal alone   */
/* (rotation of +Z onto it, arbitrary tangent): tangent-space maps need a vertex shader that    */
/* outputs a full tangent frame. The unit is sampled even when no combiner stage names it.     */
#define GL_TANGENT_MAP_3DS                0x9A80
GLAPI void GLAPIENTRY glLightingBumpMap3DS(GLenum mode, GLint unit, GLboolean reconstructZ);
/* glLightingShadow3DS(flags, unit): the lighting of every light enabled with glLightShadow3DS is */
/* multiplied by the texture of `unit` (a shadow map compared on unit 0: 1 lit, 0 in shadow).    */
/* flags: GL_SHADOW_PRIMARY_3DS (diffuse), GL_SHADOW_SECONDARY_3DS (specular), GL_SHADOW_ALPHA_3DS */
/* (use the texture alpha), GL_SHADOW_INVERT_3DS; 0 disables. Ambient light is not attenuated.  */
#define GL_SHADOW_PRIMARY_3DS             0x0001
#define GL_SHADOW_SECONDARY_3DS           0x0002
#define GL_SHADOW_INVERT_3DS              0x0004
#define GL_SHADOW_ALPHA_3DS               0x0008
GLAPI void GLAPIENTRY glLightingShadow3DS(GLbitfield flags, GLint unit);
GLAPI void GLAPIENTRY glLightShadow3DS(GLenum light, GLboolean enable);
/* Shadow map lookups (depth textures with GL_TEXTURE_COMPARE_MODE on unit 0):
 *  GL_TEXTURE_SHADOW_PERSPECTIVE_3DS (glTexParameteri, default GL_FALSE): s and t are divided by
 *    texcoord0w (the reference depth) per pixel -- for a perspective light (spot) store
 *    k * w_clip in r (k = 1 / zFar of the light) and k * (0.5 x + 0.5 w), k * (0.5 y + 0.5 w) in
 *    s, t; the shadow pass of a perspective projection then stores the same linear depth
 *    w / zFar (instead of the window depth of orthographic projections).
 *  GL_TEXTURE_SHADOW_BIAS_3DS (glTexParameterf, default 0): subtracted from the reference depth. */
#define GL_TEXTURE_SHADOW_PERSPECTIVE_3DS 0x9A81
#define GL_TEXTURE_SHADOW_BIAS_3DS        0x9A82

/* ------------------------------------------------------------------------------------------ */
/* GL_3DS_procedural_texture: the PICA's procedural texture unit (texture unit 3). A texel is    */
/* color_lut( rgb_map( F(u', v') ) ) where u', v' are the texture coordinates of set N after  */
/* noise, shift and clamp, F a map function and the maps 128-entry tables. The fixed pipeline  */
/* modulates the result after the texture units while GL_PROCEDURAL_TEXTURE_3DS is enabled;   */
/* custom combiners name it GL_TEXTURE3.                                                       */
/* ------------------------------------------------------------------------------------------ */
#define GL_PROCEDURAL_TEXTURE_3DS         0x9A60  /* glEnable cap */
#define GL_PROCTEX_COORD_3DS              0x9A61  /* texcoord set 0..2 (default 0) */
#define GL_PROCTEX_CLAMP_U_3DS            0x9A62  /* GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT, */
#define GL_PROCTEX_CLAMP_V_3DS            0x9A63  /*   GL_CLAMP_TO_ZERO_3DS, GL_PULSE_3DS */
#define GL_PROCTEX_RGB_FUNC_3DS           0x9A64  /* map function (GL_PROCTEX_U_3DS...) */
#define GL_PROCTEX_ALPHA_FUNC_3DS         0x9A65  /* used when GL_PROCTEX_ALPHA_SEPARATE_3DS */
#define GL_PROCTEX_ALPHA_SEPARATE_3DS     0x9A66
#define GL_PROCTEX_SHIFT_U_3DS            0x9A67  /* GL_NONE, GL_PROCTEX_ODD_3DS, GL_PROCTEX_EVEN_3DS */
#define GL_PROCTEX_SHIFT_V_3DS            0x9A68
#define GL_PROCTEX_FILTER_3DS             0x9A69  /* GL_NEAREST, GL_LINEAR (color table) */
#define GL_CLAMP_TO_ZERO_3DS              0x9A6A
#define GL_PULSE_3DS                      0x9A6B
#define GL_PROCTEX_ODD_3DS                0x9A6C
#define GL_PROCTEX_EVEN_3DS               0x9A6D
/* map functions */
#define GL_PROCTEX_U_3DS                  0x9A70
#define GL_PROCTEX_U2_3DS                 0x9A71
#define GL_PROCTEX_V_3DS                  0x9A72
#define GL_PROCTEX_V2_3DS                 0x9A73
#define GL_PROCTEX_ADD_3DS                0x9A74  /* (u + v) / 2 */
#define GL_PROCTEX_ADD2_3DS               0x9A75  /* (u^2 + v^2) / 2 */
#define GL_PROCTEX_SQRT2_3DS              0x9A76  /* sqrt(u^2 + v^2) */
#define GL_PROCTEX_MIN_3DS                0x9A77
#define GL_PROCTEX_MAX_3DS                0x9A78
#define GL_PROCTEX_RMAX_3DS               0x9A79
/* tables (glProcTexLut3DS) */
#define GL_PROCTEX_NOISE_LUT_3DS          0x9A7A
#define GL_PROCTEX_RGB_MAP_LUT_3DS        0x9A7B
#define GL_PROCTEX_ALPHA_MAP_LUT_3DS      0x9A7C
GLAPI void GLAPIENTRY glProcTexParameteri3DS(GLenum pname, GLint param);
/* coord: GL_S, GL_T or GL_PROCTEX_COORD_3DS (both); amplitude 0 disables the noise of a coordinate */
GLAPI void GLAPIENTRY glProcTexNoise3DS(GLenum coord, GLfloat amplitude, GLfloat frequency, GLfloat phase);
/* 129 values in 0..1 (f(0), f(1/128) .. f(1)) */
GLAPI void GLAPIENTRY glProcTexLut3DS(GLenum lut, const GLfloat* values);
/* n RGBA colors (n <= 256, floats 0..1): the color table indexed by the RGB map */
GLAPI void GLAPIENTRY glProcTexColorTable3DS(GLsizei n, const GLfloat* rgba);

#ifdef __cplusplus
}
#endif

#endif /* __glext_h_ */
