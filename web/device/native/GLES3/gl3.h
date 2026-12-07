// Written by make-gl-stub.py: OpenGL ES as the device of the browser port names it, for the Windows engine on WebGPU.
// Nothing here draws: see that script.
#pragma once
#include <cstddef>
#include <cstdint>

typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef void GLvoid;
typedef signed char GLbyte;
typedef unsigned char GLubyte;
typedef short GLshort;
typedef unsigned short GLushort;
typedef int GLint;
typedef unsigned int GLuint;
typedef int GLsizei;
typedef float GLfloat;
typedef float GLclampf;
typedef char GLchar;
typedef intptr_t GLintptr;
typedef ptrdiff_t GLsizeiptr;
typedef int64_t GLint64;
typedef uint64_t GLuint64;
typedef struct __GLsync* GLsync;

#define GL_ALPHA 0x1906
#define GL_ALWAYS 0x0207
#define GL_ARRAY_BUFFER 0x8892
#define GL_BACK 0x0405
#define GL_BLEND 0x0BE2
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_COMPILE_STATUS 0x8B81
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#define GL_CULL_FACE 0x0B44
#define GL_DECR 0x1E03
#define GL_DECR_WRAP 0x8508
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_DEPTH_TEST 0x0B71
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_DST_ALPHA 0x0304
#define GL_DST_COLOR 0x0306
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_EQUAL 0x0202
#define GL_FALSE 0
#define GL_FLOAT 0x1406
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_FRAMEBUFFER 0x8D40
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_FRONT 0x0404
#define GL_FUNC_ADD 0x8006
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_FUNC_SUBTRACT 0x800A
#define GL_GEQUAL 0x0206
#define GL_GPU_DISJOINT_EXT 0x8FBB
#define GL_GREATER 0x0204
#define GL_INCR 0x1E02
#define GL_INCR_WRAP 0x8507
#define GL_INVERT 0x150A
#define GL_KEEP 0x1E00
#define GL_LEQUAL 0x0203
#define GL_LESS 0x0201
#define GL_LINEAR 0x2601
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_LINES 0x0001
#define GL_LINE_STRIP 0x0003
#define GL_LINK_STATUS 0x8B82
#define GL_LUMINANCE 0x1909
#define GL_LUMINANCE_ALPHA 0x190A
#define GL_MAX 0x8008
#define GL_MIN 0x8007
#define GL_MIRRORED_REPEAT 0x8370
#define GL_NEAREST 0x2600
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_NEVER 0x0200
#define GL_NOTEQUAL 0x0205
#define GL_ONE 1
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_POINTS 0x0000
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_QUERY_RESULT 0x8866
#define GL_QUERY_RESULT_AVAILABLE 0x8867
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_RENDERBUFFER 0x8D41
#define GL_REPEAT 0x2901
#define GL_REPLACE 0x1E01
#define GL_RGB 0x1907
#define GL_RGB565 0x8D62
#define GL_RGB5_A1 0x8057
#define GL_RGBA 0x1908
#define GL_RGBA32F 0x8814
#define GL_RGBA4 0x8056
#define GL_RGBA8 0x8058
#define GL_SCISSOR_TEST 0x0C11
#define GL_SRC_ALPHA 0x0302
#define GL_SRC_ALPHA_SATURATE 0x0308
#define GL_SRC_COLOR 0x0300
#define GL_STATIC_DRAW 0x88E4
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_STENCIL_TEST 0x0B90
#define GL_STREAM_DRAW 0x88E0
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_BASE_LEVEL 0x813C
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_TEXTURE_MAX_LEVEL 0x813D
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_TIME_ELAPSED_EXT 0x88BF
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_FAN 0x0006
#define GL_TRIANGLE_STRIP 0x0005
#define GL_TRUE 1
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_INT 0x1405
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_VERTEX_SHADER 0x8B31
#define GL_ZERO 0

template <class... A> inline void glActiveTexture(A&&...) {}
template <class... A> inline void glAttachShader(A&&...) {}
template <class... A> inline void glBeginQuery(A&&...) {}
template <class... A> inline void glBindBuffer(A&&...) {}
template <class... A> inline void glBindFramebuffer(A&&...) {}
template <class... A> inline void glBindRenderbuffer(A&&...) {}
template <class... A> inline void glBindSampler(A&&...) {}
template <class... A> inline void glBindTexture(A&&...) {}
template <class... A> inline void glBindVertexArray(A&&...) {}
template <class... A> inline void glBlendEquation(A&&...) {}
template <class... A> inline void glBlendFunc(A&&...) {}
template <class... A> inline void glBlitFramebuffer(A&&...) {}
template <class... A> inline void glBufferData(A&&...) {}
template <class... A> inline void glBufferSubData(A&&...) {}
template <class... A> inline GLenum glCheckFramebufferStatus(A&&...) { return GLenum(); }
template <class... A> inline void glClear(A&&...) {}
template <class... A> inline void glClearColor(A&&...) {}
template <class... A> inline void glClearDepthf(A&&...) {}
template <class... A> inline void glClearStencil(A&&...) {}
template <class... A> inline void glColorMask(A&&...) {}
template <class... A> inline void glCompileShader(A&&...) {}
template <class... A> inline void glCompressedTexImage2D(A&&...) {}
template <class... A> inline GLuint glCreateProgram(A&&...) { return GLuint(); }
template <class... A> inline GLuint glCreateShader(A&&...) { return GLuint(); }
template <class... A> inline void glCullFace(A&&...) {}
template <class... A> inline void glDeleteBuffers(A&&...) {}
template <class... A> inline void glDeleteFramebuffers(A&&...) {}
template <class... A> inline void glDeleteProgram(A&&...) {}
template <class... A> inline void glDeleteQueries(A&&...) {}
template <class... A> inline void glDeleteRenderbuffers(A&&...) {}
template <class... A> inline void glDeleteShader(A&&...) {}
template <class... A> inline void glDeleteTextures(A&&...) {}
template <class... A> inline void glDepthFunc(A&&...) {}
template <class... A> inline void glDepthMask(A&&...) {}
template <class... A> inline void glDepthRangef(A&&...) {}
template <class... A> inline void glDisable(A&&...) {}
template <class... A> inline void glDisableVertexAttribArray(A&&...) {}
template <class... A> inline void glDrawArrays(A&&...) {}
template <class... A> inline void glDrawElements(A&&...) {}
template <class... A> inline void glDrawElementsInstanced(A&&...) {}
template <class... A> inline void glEnable(A&&...) {}
template <class... A> inline void glEnableVertexAttribArray(A&&...) {}
template <class... A> inline void glEndQuery(A&&...) {}
template <class... A> inline void glFramebufferRenderbuffer(A&&...) {}
template <class... A> inline void glFramebufferTexture2D(A&&...) {}
template <class... A> inline void glGenBuffers(A&&...) {}
template <class... A> inline void glGenFramebuffers(A&&...) {}
template <class... A> inline void glGenQueries(A&&...) {}
template <class... A> inline void glGenRenderbuffers(A&&...) {}
template <class... A> inline void glGenSamplers(A&&...) {}
template <class... A> inline void glGenTextures(A&&...) {}
template <class... A> inline void glGenVertexArrays(A&&...) {}
template <class... A> inline void glGetIntegerv(A&&...) {}
template <class... A> inline void glGetProgramInfoLog(A&&...) {}
template <class... A> inline void glGetProgramiv(A&&...) {}
template <class... A> inline void glGetQueryObjectuiv(A&&...) {}
template <class... A> inline void glGetShaderInfoLog(A&&...) {}
template <class... A> inline void glGetShaderiv(A&&...) {}
template <class... A> inline GLint glGetUniformLocation(A&&...) { return GLint(); }
template <class... A> inline void glLinkProgram(A&&...) {}
template <class... A> inline void glPixelStorei(A&&...) {}
template <class... A> inline void glPolygonOffset(A&&...) {}
template <class... A> inline void glReadPixels(A&&...) {}
template <class... A> inline void glRenderbufferStorage(A&&...) {}
template <class... A> inline void glSamplerParameterf(A&&...) {}
template <class... A> inline void glSamplerParameteri(A&&...) {}
template <class... A> inline void glScissor(A&&...) {}
template <class... A> inline void glShaderSource(A&&...) {}
template <class... A> inline void glStencilFunc(A&&...) {}
template <class... A> inline void glStencilMask(A&&...) {}
template <class... A> inline void glStencilOp(A&&...) {}
template <class... A> inline void glTexImage2D(A&&...) {}
template <class... A> inline void glTexParameteri(A&&...) {}
template <class... A> inline void glTexSubImage2D(A&&...) {}
template <class... A> inline void glUniform1f(A&&...) {}
template <class... A> inline void glUniform1i(A&&...) {}
template <class... A> inline void glUniform2f(A&&...) {}
template <class... A> inline void glUniform4f(A&&...) {}
template <class... A> inline void glUniform4fv(A&&...) {}
template <class... A> inline void glUniformMatrix4fv(A&&...) {}
template <class... A> inline void glUseProgram(A&&...) {}
template <class... A> inline void glVertexAttribDivisor(A&&...) {}
template <class... A> inline void glVertexAttribPointer(A&&...) {}
template <class... A> inline void glViewport(A&&...) {}
