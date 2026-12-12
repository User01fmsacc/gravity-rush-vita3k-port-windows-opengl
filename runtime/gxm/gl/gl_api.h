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

#if defined(_WIN32)
#  define GR_GLAPIENTRY __stdcall
#else
#  define GR_GLAPIENTRY
#endif

enum {
    GL_NO_ERROR = 0,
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

    GL_VERTEX_SHADER = 0x8B31,
    GL_FRAGMENT_SHADER = 0x8B30,
    GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82,
    GL_INFO_LOG_LENGTH = 0x8B84,

    GL_SHADER_STORAGE_BUFFER = 0x90D2,
    GL_STATIC_DRAW = 0x88E4,
    GL_ARRAY_BUFFER = 0x8892,

    GL_TEXTURE_2D = 0x0DE1,
    GL_TEXTURE0 = 0x84C0,
    GL_TEXTURE_MIN_FILTER = 0x2801,
    GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_NEAREST = 0x2600,
    GL_LINEAR = 0x2601,
    GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803,
    GL_CLAMP_TO_EDGE = 0x812F,

    GL_RGBA8 = 0x8058,
    GL_RGBA = 0x1908,
    GL_UNSIGNED_BYTE = 0x1401,
    GL_FLOAT = 0x1406,

    GL_FRAMEBUFFER = 0x8D40,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_FRAMEBUFFER_COMPLETE = 0x8CD5,

    GL_PACK_ALIGNMENT = 0x0D05,
    GL_TRIANGLES = 0x0004,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_DEPTH_TEST = 0x0B71,
    GL_CULL_FACE = 0x0B44,
    GL_BLEND = 0x0BE2,
    GL_SCISSOR_TEST = 0x0C11,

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
    X(glClear, void, (GLbitfield), 0) \
    X(glEnable, void, (GLenum), 0) \
    X(glDisable, void, (GLenum), 0) \
    X(glDepthFunc, void, (GLenum), 0) \
    X(glPixelStorei, void, (GLenum, GLint), 0) \
    X(glGenBuffers, void, (GLsizei, GLuint *), 0) \
    X(glBindBuffer, void, (GLenum, GLuint), 0) \
    X(glBufferData, void, (GLenum, GLsizeiptr, const void *, GLenum), 0) \
    X(glBufferSubData, void, (GLenum, GLintptr, GLsizeiptr, const void *), 0) \
    X(glBindBufferBase, void, (GLenum, GLuint, GLuint), 0) \
    X(glGenVertexArrays, void, (GLsizei, GLuint *), 0) \
    X(glBindVertexArray, void, (GLuint), 0) \
    X(glGenTextures, void, (GLsizei, GLuint *), 0) \
    X(glBindTexture, void, (GLenum, GLuint), 0) \
    X(glActiveTexture, void, (GLenum), 0) \
    X(glTexImage2D, void, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *), 0) \
    X(glTexParameteri, void, (GLenum, GLenum, GLint), 0) \
    X(glGenFramebuffers, void, (GLsizei, GLuint *), 0) \
    X(glBindFramebuffer, void, (GLenum, GLuint), 0) \
    X(glFramebufferTexture2D, void, (GLenum, GLenum, GLenum, GLuint, GLint), 0) \
    X(glCheckFramebufferStatus, GLenum, (GLenum), 0) \
    X(glReadBuffer, void, (GLenum), 0) \
    X(glDrawArrays, void, (GLenum, GLint, GLsizei), 0) \
    X(glReadPixels, void, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *), 0) \
    X(glFinish, void, (void), 0) \
    X(glFlush, void, (void), 0) \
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
    X(glUniform1ui, void, (GLint, GLuint), 0) \
    X(glUniform1uiv, void, (GLint, GLsizei, const GLuint *), 0) \
    X(glUniform4fv, void, (GLint, GLsizei, const GLfloat *), 0) \
    X(glClipControl, void, (GLenum, GLenum), 1)

#define GR_GL_DECL(name, ret, args, opt) extern ret(GR_GLAPIENTRY *name) args;
GR_GL_FUNCS(GR_GL_DECL)
#undef GR_GL_DECL

/* Resolves every entry point through getproc. Returns the number of required
 * entry points that could not be resolved (glClipControl is optional). */
int gl_api_load(void *(*getproc)(const char *));

} /* namespace grgl */
