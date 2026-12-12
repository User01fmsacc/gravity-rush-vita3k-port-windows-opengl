/* gl_api.h - minimal OpenGL 4.4+ entry-point loader for the desktop GL backend.
 *
 * The loader does not include any GL header: entry points are resolved through a
 * platform callback (SDL_GL_GetProcAddress) so runtime/gxm itself stays free of
 * SDL and GL dependencies. This is the plan.md D6 replacement for a generated
 * glad loader; only the entry points the backend uses are declared, and this
 * list grows as the backend lands.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace grgl {

typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef signed char    GLbyte;
typedef short          GLshort;
typedef int            GLint;
typedef int            GLsizei;
typedef unsigned char  GLubyte;
typedef unsigned short GLushort;
typedef unsigned int   GLuint;
typedef float          GLfloat;
typedef double         GLdouble;
typedef void           GLvoid;
typedef ptrdiff_t      GLintptr;
typedef ptrdiff_t      GLsizeiptr;
typedef char           GLchar;
typedef int64_t        GLint64;
typedef uint64_t       GLuint64;

#if defined(_WIN32)
#  define GR_GLAPIENTRY __stdcall
#else
#  define GR_GLAPIENTRY
#endif

enum {
    GL_NO_ERROR = 0,
    GL_FALSE = 0,
    GL_TRUE = 1,
    GL_ZERO = 0,
    GL_ONE = 1,

    GL_VENDOR = 0x1F00,
    GL_RENDERER = 0x1F01,
    GL_VERSION = 0x1F02,
    GL_EXTENSIONS = 0x1F03,
    GL_SHADING_LANGUAGE_VERSION = 0x8B8C,
    GL_NUM_EXTENSIONS = 0x821D,
    GL_MAJOR_VERSION = 0x821B,
    GL_MINOR_VERSION = 0x821C,

    GL_MAX_TEXTURE_SIZE = 0x0D33,
    GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS = 0x90D6,
    GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS = 0x90DA,
    GL_MAX_TEXTURE_IMAGE_UNITS = 0x8872,
    GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS = 0x8B4C,
    GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS = 0x8B4D,
    GL_MAX_VERTEX_ATTRIBS = 0x8869,

    GL_VERTEX_SHADER = 0x8B31,
    GL_FRAGMENT_SHADER = 0x8B30,
    GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82,
    GL_INFO_LOG_LENGTH = 0x8B84,

    GL_SHADER_STORAGE_BUFFER = 0x90D2,
    GL_ARRAY_BUFFER = 0x8892,
    GL_ELEMENT_ARRAY_BUFFER = 0x8893,
    GL_STREAM_DRAW = 0x88E0,
    GL_STATIC_DRAW = 0x88E4,
    GL_DYNAMIC_DRAW = 0x88E8,

    GL_TEXTURE_2D = 0x0DE1,
    GL_TEXTURE_2D_ARRAY = 0x8C1A,
    GL_TEXTURE_3D = 0x806F,
    GL_TEXTURE_CUBE_MAP = 0x8513,
    GL_TEXTURE_CUBE_MAP_POSITIVE_X = 0x8515,
    GL_TEXTURE_CUBE_MAP_NEGATIVE_X = 0x8516,
    GL_TEXTURE_CUBE_MAP_POSITIVE_Y = 0x8517,
    GL_TEXTURE_CUBE_MAP_NEGATIVE_Y = 0x8518,
    GL_TEXTURE_CUBE_MAP_POSITIVE_Z = 0x8519,
    GL_TEXTURE_CUBE_MAP_NEGATIVE_Z = 0x851A,
    GL_TEXTURE0 = 0x84C0,
    GL_TEXTURE_BASE_LEVEL = 0x813C,
    GL_TEXTURE_MAX_LEVEL = 0x813D,
    GL_TEXTURE_MIN_FILTER = 0x2801,
    GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803,
    GL_TEXTURE_WRAP_R = 0x8072,
    GL_TEXTURE_LOD_BIAS = 0x8501,
    GL_TEXTURE_BORDER_COLOR = 0x1004,
    GL_TEXTURE_SWIZZLE_R = 0x8E42,
    GL_TEXTURE_SWIZZLE_G = 0x8E43,
    GL_TEXTURE_SWIZZLE_B = 0x8E44,
    GL_TEXTURE_SWIZZLE_A = 0x8E45,
    GL_NEAREST = 0x2600,
    GL_LINEAR = 0x2601,
    GL_NEAREST_MIPMAP_NEAREST = 0x2700,
    GL_LINEAR_MIPMAP_NEAREST = 0x2701,
    GL_NEAREST_MIPMAP_LINEAR = 0x2702,
    GL_LINEAR_MIPMAP_LINEAR = 0x2703,
    GL_REPEAT = 0x2901,
    GL_MIRRORED_REPEAT = 0x8370,
    GL_CLAMP_TO_EDGE = 0x812F,
    GL_CLAMP_TO_BORDER = 0x812D,
    GL_RED = 0x1903,
    GL_GREEN = 0x1904,
    GL_BLUE = 0x1905,
    GL_ALPHA = 0x1906,
    GL_RG = 0x8227,
    GL_RGB = 0x1907,
    GL_RGBA = 0x1908,
    GL_BGRA = 0x80E1,
    GL_R8 = 0x8229,
    GL_RG8 = 0x822B,
    GL_RGB8 = 0x8051,
    GL_RGBA8 = 0x8058,
    GL_SRGB8_ALPHA8 = 0x8C43,
    GL_R8_SNORM = 0x8F94,
    GL_RG8_SNORM = 0x8F95,
    GL_RGB8_SNORM = 0x8F96,
    GL_RGBA8_SNORM = 0x8F97,
    GL_R16 = 0x822A,
    GL_RG16 = 0x822C,
    GL_RGB16 = 0x8054,
    GL_RGBA16 = 0x805B,
    GL_R16_SNORM = 0x8F98,
    GL_RG16_SNORM = 0x8F99,
    GL_RGB16_SNORM = 0x8F9A,
    GL_RGBA16_SNORM = 0x8F9B,
    GL_R11F_G11F_B10F = 0x8C3A,
    GL_UNSIGNED_INT_10F_11F_11F_REV = 0x8C3B,
    GL_RGB9_E5 = 0x8C3D,
    GL_UNSIGNED_INT_5_9_9_9_REV = 0x8C3E,
    GL_RED_INTEGER = 0x8D94,
    GL_RG_INTEGER = 0x8228,
    GL_RGB_INTEGER = 0x8D98,
    GL_RGBA_INTEGER = 0x8D99,
    GL_R16F = 0x822D,
    GL_RG16F = 0x822F,
    GL_RGB16F = 0x881B,
    GL_RGBA16F = 0x881A,
    GL_R32F = 0x822E,
    GL_RG32F = 0x8230,
    GL_RGB32F = 0x8815,
    GL_RGBA32F = 0x8814,
    GL_RGB10_A2 = 0x8059,
    GL_DEPTH_COMPONENT = 0x1902,
    GL_DEPTH_COMPONENT16 = 0x81A5,
    GL_DEPTH_COMPONENT24 = 0x81A6,
    GL_DEPTH_COMPONENT32F = 0x8CAC,
    GL_DEPTH_STENCIL = 0x84F9,
    GL_DEPTH24_STENCIL8 = 0x88F0,
    GL_DEPTH32F_STENCIL8 = 0x8CAD,
    GL_UNSIGNED_BYTE = 0x1401,
    GL_BYTE = 0x1400,
    GL_UNSIGNED_SHORT = 0x1403,
    GL_SHORT = 0x1402,
    GL_UNSIGNED_INT = 0x1405,
    GL_INT = 0x1404,
    GL_FLOAT = 0x1406,
    GL_HALF_FLOAT = 0x140B,
    GL_UNSIGNED_INT_2_10_10_10_REV = 0x8368,
    GL_UNSIGNED_INT_24_8 = 0x84FA,
    GL_FLOAT_32_UNSIGNED_INT_24_8_REV = 0x8DAD,

    GL_FRAMEBUFFER = 0x8D40,
    GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_READ_FRAMEBUFFER = 0x8CA8,
    GL_RENDERBUFFER = 0x8D41,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_DEPTH_ATTACHMENT = 0x8D00,
    GL_STENCIL_ATTACHMENT = 0x8D20,
    GL_DEPTH_STENCIL_ATTACHMENT = 0x821A,
    GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_DEPTH_BUFFER_BIT = 0x0100,
    GL_STENCIL_BUFFER_BIT = 0x0400,
    GL_FRONT = 0x0404,
    GL_BACK = 0x0405,
    GL_FRONT_AND_BACK = 0x0408,
    GL_CW = 0x0900,
    GL_CCW = 0x0901,
    GL_POINTS = 0x0000,
    GL_LINES = 0x0001,
    GL_TRIANGLES = 0x0004,
    GL_TRIANGLE_STRIP = 0x0005,
    GL_TRIANGLE_FAN = 0x0006,
    GL_FILL = 0x1B02,
    GL_LINE = 0x1B01,

    GL_DEPTH_TEST = 0x0B71,
    GL_STENCIL_TEST = 0x0B90,
    GL_CULL_FACE = 0x0B44,
    GL_BLEND = 0x0BE2,
    GL_SCISSOR_TEST = 0x0C11,
    GL_FRAMEBUFFER_SRGB = 0x8DB9,
    GL_NEVER = 0x0200,
    GL_LESS = 0x0201,
    GL_EQUAL = 0x0202,
    GL_LEQUAL = 0x0203,
    GL_GREATER = 0x0204,
    GL_NOTEQUAL = 0x0205,
    GL_GEQUAL = 0x0206,
    GL_ALWAYS = 0x0207,
    GL_KEEP = 0x1E00,
    GL_REPLACE = 0x1E01,
    GL_INCR = 0x1E02,
    GL_DECR = 0x1E03,
    GL_INVERT = 0x150A,
    GL_INCR_WRAP = 0x8507,
    GL_DECR_WRAP = 0x8508,
    GL_FUNC_ADD = 0x8006,
    GL_FUNC_SUBTRACT = 0x800A,
    GL_FUNC_REVERSE_SUBTRACT = 0x800B,
    GL_MIN = 0x8007,
    GL_MAX = 0x8008,
    GL_SRC_COLOR = 0x0300,
    GL_ONE_MINUS_SRC_COLOR = 0x0301,
    GL_SRC_ALPHA = 0x0302,
    GL_ONE_MINUS_SRC_ALPHA = 0x0303,
    GL_DST_ALPHA = 0x0304,
    GL_ONE_MINUS_DST_ALPHA = 0x0305,
    GL_DST_COLOR = 0x0306,
    GL_ONE_MINUS_DST_COLOR = 0x0307,
    GL_SRC_ALPHA_SATURATE = 0x0308,

    GL_PACK_ALIGNMENT = 0x0D05,
    GL_UNPACK_ALIGNMENT = 0x0CF5,
    GL_UNPACK_ROW_LENGTH = 0x0CF2,

    GL_CLIP_ORIGIN = 0x935C,
    GL_LOWER_LEFT = 0x8CA1,
    GL_UPPER_LEFT = 0x8CA2,
    GL_CLIP_DEPTH_MODE = 0x935D,
    GL_NEGATIVE_ONE_TO_ONE = 0x935E,
    GL_ZERO_TO_ONE = 0x935F,
};

/* X(name, return_type, (argtypes), optional) */
#define GR_GL_FUNCS(X) \
    X(glGetError, GLenum, (void), 0) \
    X(glGetString, const GLubyte *, (GLenum), 0) \
    X(glGetStringi, const GLubyte *, (GLenum, GLuint), 0) \
    X(glGetIntegerv, void, (GLenum, GLint *), 0) \
    X(glViewport, void, (GLint, GLint, GLsizei, GLsizei), 0) \
    X(glScissor, void, (GLint, GLint, GLsizei, GLsizei), 0) \
    X(glClearColor, void, (GLfloat, GLfloat, GLfloat, GLfloat), 0) \
    X(glClearDepth, void, (GLdouble), 0) \
    X(glClearStencil, void, (GLint), 0) \
    X(glClear, void, (GLbitfield), 0) \
    X(glEnable, void, (GLenum), 0) \
    X(glDisable, void, (GLenum), 0) \
    X(glDepthFunc, void, (GLenum), 0) \
    X(glDepthMask, void, (GLboolean), 0) \
    X(glStencilFuncSeparate, void, (GLenum, GLenum, GLint, GLuint), 0) \
    X(glStencilOpSeparate, void, (GLenum, GLenum, GLenum, GLenum), 0) \
    X(glStencilMaskSeparate, void, (GLenum, GLuint), 0) \
    X(glBlendFuncSeparate, void, (GLenum, GLenum, GLenum, GLenum), 0) \
    X(glBlendEquationSeparate, void, (GLenum, GLenum), 0) \
    X(glColorMask, void, (GLboolean, GLboolean, GLboolean, GLboolean), 0) \
    X(glCullFace, void, (GLenum), 0) \
    X(glFrontFace, void, (GLenum), 0) \
    X(glPolygonMode, void, (GLenum, GLenum), 0) \
    X(glPolygonOffset, void, (GLfloat, GLfloat), 0) \
    X(glPixelStorei, void, (GLenum, GLint), 0) \
    X(glGenBuffers, void, (GLsizei, GLuint *), 0) \
    X(glDeleteBuffers, void, (GLsizei, const GLuint *), 0) \
    X(glBindBuffer, void, (GLenum, GLuint), 0) \
    X(glBufferData, void, (GLenum, GLsizeiptr, const void *, GLenum), 0) \
    X(glBufferSubData, void, (GLenum, GLintptr, GLsizeiptr, const void *), 0) \
    X(glBindBufferBase, void, (GLenum, GLuint, GLuint), 0) \
    X(glBindBufferRange, void, (GLenum, GLuint, GLuint, GLintptr, GLsizeiptr), 0) \
    X(glGenVertexArrays, void, (GLsizei, GLuint *), 0) \
    X(glDeleteVertexArrays, void, (GLsizei, const GLuint *), 0) \
    X(glBindVertexArray, void, (GLuint), 0) \
    X(glEnableVertexAttribArray, void, (GLuint), 0) \
    X(glDisableVertexAttribArray, void, (GLuint), 0) \
    X(glVertexAttribPointer, void, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *), 0) \
    X(glVertexAttribIPointer, void, (GLuint, GLint, GLenum, GLsizei, const void *), 0) \
    X(glVertexAttribDivisor, void, (GLuint, GLuint), 0) \
    X(glGenTextures, void, (GLsizei, GLuint *), 0) \
    X(glDeleteTextures, void, (GLsizei, const GLuint *), 0) \
    X(glBindTexture, void, (GLenum, GLuint), 0) \
    X(glActiveTexture, void, (GLenum), 0) \
    X(glTexImage2D, void, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *), 0) \
    X(glTexImage3D, void, (GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *), 0) \
    X(glTexSubImage2D, void, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *), 0) \
    X(glTexSubImage3D, void, (GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, const void *), 0) \
    X(glTexParameteri, void, (GLenum, GLenum, GLint), 0) \
    X(glTexParameterfv, void, (GLenum, GLenum, const GLfloat *), 0) \
    X(glTexParameteriv, void, (GLenum, GLenum, const GLint *), 0) \
    X(glGenerateMipmap, void, (GLenum), 0) \
    X(glGenFramebuffers, void, (GLsizei, GLuint *), 0) \
    X(glDeleteFramebuffers, void, (GLsizei, const GLuint *), 0) \
    X(glBindFramebuffer, void, (GLenum, GLuint), 0) \
    X(glFramebufferTexture2D, void, (GLenum, GLenum, GLenum, GLuint, GLint), 0) \
    X(glCheckFramebufferStatus, GLenum, (GLenum), 0) \
    X(glDrawBuffers, void, (GLsizei, const GLenum *), 0) \
    X(glReadBuffer, void, (GLenum), 0) \
    X(glDrawBuffer, void, (GLenum), 0) \
    X(glBlitFramebuffer, void, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum), 0) \
    X(glDrawArrays, void, (GLenum, GLint, GLsizei), 0) \
    X(glDrawElements, void, (GLenum, GLsizei, GLenum, const void *), 0) \
    X(glDrawElementsBaseVertex, void, (GLenum, GLsizei, GLenum, const void *, GLint), 0) \
    X(glReadPixels, void, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *), 0) \
    X(glFinish, void, (void), 0) \
    X(glFlush, void, (void), 0) \
    X(glTextureBarrier, void, (void), 1) \
    X(glCreateShader, GLuint, (GLenum), 0) \
    X(glShaderSource, void, (GLuint, GLsizei, const GLchar *const *, const GLint *), 0) \
    X(glCompileShader, void, (GLuint), 0) \
    X(glGetShaderiv, void, (GLuint, GLenum, GLint *), 0) \
    X(glGetShaderInfoLog, void, (GLuint, GLsizei, GLsizei *, GLchar *), 0) \
    X(glDeleteShader, void, (GLuint), 0) \
    X(glCreateProgram, GLuint, (void), 0) \
    X(glAttachShader, void, (GLuint, GLuint), 0) \
    X(glLinkProgram, void, (GLuint), 0) \
    X(glGetProgramiv, void, (GLuint, GLenum, GLint *), 0) \
    X(glGetProgramInfoLog, void, (GLuint, GLsizei, GLsizei *, GLchar *), 0) \
    X(glDeleteProgram, void, (GLuint), 0) \
    X(glUseProgram, void, (GLuint), 0) \
    X(glGetUniformLocation, GLint, (GLuint, const GLchar *), 0) \
    X(glUniform1i, void, (GLint, GLint), 0) \
    X(glUniform1f, void, (GLint, GLfloat), 0) \
    X(glUniform1fv, void, (GLint, GLsizei, const GLfloat *), 0) \
    X(glUniform1ui, void, (GLint, GLuint), 0) \
    X(glUniform1uiv, void, (GLint, GLsizei, const GLuint *), 0) \
    X(glUniform4f, void, (GLint, GLfloat, GLfloat, GLfloat, GLfloat), 0) \
    X(glUniform4fv, void, (GLint, GLsizei, const GLfloat *), 0) \
    X(glClipControl, void, (GLenum, GLenum), 1)

#define GR_GL_DECL(name, ret, args, opt) extern ret(GR_GLAPIENTRY *name) args;
GR_GL_FUNCS(GR_GL_DECL)
#undef GR_GL_DECL

/* Resolves every entry point through getproc. Returns the number of required
 * entry points that could not be resolved (glClipControl is optional). */
int gl_api_load(void *(*getproc)(const char *));

} /* namespace grgl */
