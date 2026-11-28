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

typedef GLuint (GLAPIENTRY *PFNGLCREATESHADERPROC)(GLenum type);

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
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X    0x8515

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

/* GL_OES_element_index_uint: GL_UNSIGNED_INT indices are accepted (converted to 16 bits;
 * every index must be < 65536). */
#define GL_OES_element_index_uint 1
#define GL_OES_compressed_ETC1_RGB8_texture 1
#define GL_OES_mapbuffer 1

/* ------------------------------------------------------------------------------------------ */
/* GL_3DS_texture_combiners: direct access to the six PICA texture combiner (TEV) stages.      */
/* Used when a program is current (programmable path), or for the fixed-function path when   */
/* glEnable(GL_TEXTURE_COMBINERS_3DS) is set. Texture units are sampled when a combiner source */
/* names them (GL_TEXTURE0..2, or GL_TEXTURE3_3DS = procedural texture, not implemented).      */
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

#ifdef __cplusplus
}
#endif

#endif /* __glext_h_ */
