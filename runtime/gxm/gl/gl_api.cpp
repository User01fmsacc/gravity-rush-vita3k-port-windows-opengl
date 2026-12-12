/* gl_api.cpp - OpenGL 4.4+ entry-point loader (see gl_api.h). */
#include "gl_api.h"

namespace grgl {

#define GR_GL_DEF(name, ret, args, opt) ret(GR_GLAPIENTRY *name) args = nullptr;
GR_GL_FUNCS(GR_GL_DEF)
#undef GR_GL_DEF

int gl_api_load(void *(*getproc)(const char *)) {
    int missing = 0;
#define GR_GL_LOAD(name, ret, args, opt)                          \
    do {                                                          \
        name = (decltype(name))getproc(#name);                    \
        if (!name && !(opt)) ++missing;                           \
    } while (0);
    GR_GL_FUNCS(GR_GL_LOAD)
#undef GR_GL_LOAD
    return missing;
}

} /* namespace grgl */
