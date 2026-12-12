/* gxm_gl_internal.h - shared state of the OpenGL backend (plan.md Phase 3). */
#pragma once
#include "../gxm_internal.h"
#include "gl_api.h"

struct GlRImg {
    grgl::GLuint tex = 0, fbo = 0;
    uint32_t w = 0, h = 0;          /* host size */
    uint32_t vw = 0, vh = 0;        /* guest size */
    uint32_t vstride = 0;           /* guest row pitch in pixels */
    uint32_t key = 0, gfmt = 0;
    bool valid = false, depth = false, is_display = false;
    uint64_t rendered_frame = 0;
};

struct GlS {
    bool ready = false;
    float scale = 1.0f;
    grgl::GLuint ring = 0, vao = 0, vbo = 0, ibo = 0, dummy = 0, dummy_cube = 0;
    grgl::GLuint raw_tex = 0, raw_fbo = 0;
    uint32_t raw_w = 0, raw_h = 0;
    int max_attr = 16;
    std::vector<uint8_t> stage;
};

extern GlS &GL;
extern std::recursive_mutex g_be_mu;   /* GL backend caches are shared: held during every scene/draw call */

/* Makes the shared WGL context current on this thread for the duration of a backend call.
 * Declare after the g_be_mu lock so release happens before the lock is dropped. */
struct GlCurrent {
    GlCurrent() { plat_gl_acquire(); }
    ~GlCurrent() { plat_gl_release(); }
    GlCurrent(const GlCurrent &) = delete;
    GlCurrent &operator=(const GlCurrent &) = delete;
};

/* draw side (gxm_gl_draw.cpp) */
GlRImg *gl_find_target(uint32_t key);
bool gl_present_fb(const DisplayFB &fb);
bool gl_debug_readback_impl(uint32_t data_addr, std::vector<uint8_t> *rgba, uint32_t *w, uint32_t *h);
void gl_invalidate_range(uint32_t addr, uint32_t size);
void gl_shutdown();
uint64_t be_scene_serial();
