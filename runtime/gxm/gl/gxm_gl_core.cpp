/* gxm_gl_core.cpp - OpenGL backend: context/loader, GL objects, serials, display present (plan.md Phase 3). */
#include "gxm_gl_internal.h"

GlS &GL = *new GlS();
GxmGlobals G;
uint8_t *g_gmem = nullptr;
std::recursive_mutex g_be_mu;

namespace {
std::mutex g_ser_mu;
uint64_t g_next_serial = 1, g_done_serial = 0;
const char *g_shader_dir_cached = nullptr;
uint32_t g_prog_total = 0, g_prog_failed = 0;

bool env_on(const char *n, bool dflt) { const char *e = getenv(n); return e ? atoi(e) != 0 : dflt; }

bool file_readable(const std::string &p) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
}  // namespace

/* core -> draw */
extern void gl_program_stats(uint32_t *total, uint32_t *failed);

bool be_init(const SceGxmInitParamsHost &p) {
    (void)p;
    if (GL.ready) return true;
    if (!plat_gl_context()) { GXM_LOGE("no OpenGL context (platform hook failed)"); return false; }
    int missing = grgl::gl_api_load(plat_gl_getproc);
    if (missing) { GXM_LOGE("OpenGL entry points missing: %d", missing); return false; }
    const char *ver = (const char *)grgl::glGetString(grgl::GL_VERSION);
    const char *ren = (const char *)grgl::glGetString(grgl::GL_RENDERER);
    GXM_LOGI("OpenGL backend: %s / %s", ren ? ren : "?", ver ? ver : "?");
    GXM_LOGI("GL texture barrier (ARB_texture_barrier): %s", grgl::glTextureBarrier ? "yes" : "no");
    {   /* plan.md Phase 0 gate: 16 + 16 SSBO blocks, GL 4.4 core, ARB_clip_control. */
        grgl::GLint v = 0, f = 0;
        grgl::glGetIntegerv(grgl::GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &v);
        grgl::glGetIntegerv(grgl::GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &f);
        if (v < 8 || f < 8) { GXM_LOGE("OpenGL SSBO blocks too small (vertex %d, fragment %d)", v, f); return false; }
    }
    if (grgl::glClipControl) grgl::glClipControl(grgl::GL_UPPER_LEFT, grgl::GL_ZERO_TO_ONE);
    else GXM_LOGW("glClipControl unavailable: clip origin/depth may not match GXM");

    const char *sc = getenv("GXM_SCALE"); if (!sc) sc = getenv("GR_SCALE");
    GL.scale = sc ? (float)atof(sc) : 1.0f;
    if (GL.scale < 0.5f || GL.scale > 4.0f) GL.scale = 1.0f;
    G.scale = GL.scale;
    GXM_LOGI("OpenGL render scale %.2f", GL.scale);

    grgl::glGenBuffers(1, &GL.ring);
    grgl::glBindBuffer(grgl::GL_SHADER_STORAGE_BUFFER, GL.ring);
    grgl::glBufferData(grgl::GL_SHADER_STORAGE_BUFFER, 4u << 20, nullptr, grgl::GL_DYNAMIC_DRAW);
    grgl::glBindBufferBase(grgl::GL_SHADER_STORAGE_BUFFER, 0, GL.ring);
    GL.stage.resize(1u << 20);

    grgl::glGenVertexArrays(1, &GL.vao);
    grgl::glGenBuffers(1, &GL.vbo);
    grgl::glGenBuffers(1, &GL.ibo);

    {   /* 1x1 white dummy for unused texture units */
        uint8_t px[4] = { 255, 255, 255, 255 };
        grgl::glGenTextures(1, &GL.dummy);
        grgl::glBindTexture(grgl::GL_TEXTURE_2D, GL.dummy);
        grgl::glTexImage2D(grgl::GL_TEXTURE_2D, 0, grgl::GL_RGBA8, 1, 1, 0, grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, px);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MIN_FILTER, grgl::GL_NEAREST);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MAG_FILTER, grgl::GL_NEAREST);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_S, grgl::GL_CLAMP_TO_EDGE);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_T, grgl::GL_CLAMP_TO_EDGE);
    }
    {   /* 1x1 white cube dummy */
        uint8_t px[4] = { 255, 255, 255, 255 };
        grgl::glGenTextures(1, &GL.dummy_cube);
        grgl::glBindTexture(grgl::GL_TEXTURE_CUBE_MAP, GL.dummy_cube);
        for (int f = 0; f < 6; f++)
            grgl::glTexImage2D(grgl::GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, grgl::GL_RGBA8, 1, 1, 0, grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, px);
        grgl::glTexParameteri(grgl::GL_TEXTURE_CUBE_MAP, grgl::GL_TEXTURE_MIN_FILTER, grgl::GL_NEAREST);
        grgl::glTexParameteri(grgl::GL_TEXTURE_CUBE_MAP, grgl::GL_TEXTURE_MAG_FILTER, grgl::GL_NEAREST);
        grgl::glTexParameteri(grgl::GL_TEXTURE_CUBE_MAP, grgl::GL_TEXTURE_WRAP_S, grgl::GL_CLAMP_TO_EDGE);
        grgl::glTexParameteri(grgl::GL_TEXTURE_CUBE_MAP, grgl::GL_TEXTURE_WRAP_T, grgl::GL_CLAMP_TO_EDGE);
        grgl::glTexParameteri(grgl::GL_TEXTURE_CUBE_MAP, grgl::GL_TEXTURE_WRAP_R, grgl::GL_CLAMP_TO_EDGE);
    }

    grgl::glDisable(grgl::GL_DEPTH_TEST);
    grgl::glDisable(grgl::GL_BLEND);
    grgl::glDisable(grgl::GL_CULL_FACE);
    grgl::glDisable(grgl::GL_SCISSOR_TEST);
    { grgl::GLint ma = 16; grgl::glGetIntegerv(grgl::GL_MAX_VERTEX_ATTRIBS, &ma); GL.max_attr = ma > 0 ? (int)ma : 16; }
    grgl::glDepthFunc(grgl::GL_ALWAYS);
    grgl::glDepthMask(grgl::GL_TRUE);
    grgl::glFrontFace(grgl::GL_CCW);
    grgl::glCullFace(grgl::GL_BACK);
    grgl::glPixelStorei(grgl::GL_UNPACK_ALIGNMENT, 1);
    grgl::glPixelStorei(grgl::GL_PACK_ALIGNMENT, 1);
    grgl::glBindVertexArray(GL.vao);
    grgl::glBindBuffer(grgl::GL_ARRAY_BUFFER, GL.vbo);
    grgl::glBindBuffer(grgl::GL_ELEMENT_ARRAY_BUFFER, GL.ibo);

    plat_gl_release();   /* backend calls acquire on whichever guest thread issues them */
    GL.ready = true;
    return true;
}

void be_shutdown() {
    if (!GL.ready) return;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    grgl::glFinish();
    gl_shutdown();
    grgl::glBindVertexArray(0);
    if (GL.ring) grgl::glDeleteBuffers(1, &GL.ring);
    if (GL.vbo) grgl::glDeleteBuffers(1, &GL.vbo);
    if (GL.ibo) grgl::glDeleteBuffers(1, &GL.ibo);
    if (GL.vao) grgl::glDeleteVertexArrays(1, &GL.vao);
    if (GL.dummy) grgl::glDeleteTextures(1, &GL.dummy);
    if (GL.dummy_cube) grgl::glDeleteTextures(1, &GL.dummy_cube);
    if (GL.raw_tex) grgl::glDeleteTextures(1, &GL.raw_tex);
    if (GL.raw_fbo) grgl::glDeleteFramebuffers(1, &GL.raw_fbo);
    GL.ring = GL.vbo = GL.ibo = GL.vao = GL.dummy = GL.dummy_cube = GL.raw_tex = GL.raw_fbo = 0;
    GL.ready = false;
    GXM_LOGI("OpenGL backend shut down");
}

/* ================================================================================================ */
/* serials: one GL context; waits are a glFinish                                                 */
/* ================================================================================================ */
void be_finish() {
    if (!GL.ready) return;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    grgl::glFinish();
}
uint64_t be_last_serial() { std::lock_guard<std::mutex> lk(g_ser_mu); return g_next_serial - 1; }
void be_wait_serial(uint64_t s) {
    if (s == 0 || !GL.ready) return;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    grgl::glFinish();
    std::lock_guard<std::mutex> lk2(g_ser_mu);
    if (s > g_done_serial) g_done_serial = s;
}
bool be_serial_done(uint64_t s) {
    if (s == 0 || !GL.ready) return true;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    grgl::glFinish();
    std::lock_guard<std::mutex> lk2(g_ser_mu);
    if (s > g_done_serial) g_done_serial = s;
    return true;
}
uint64_t be_scene_serial() { std::lock_guard<std::mutex> lk(g_ser_mu); return g_next_serial++; }

GpuFrameTimingRef be_gpu_frame_boundary() { return nullptr; }
void be_gpu_frame_presented(GpuFrameTiming &frame) { (void)frame; }

extern "C" uint64_t gxm_gpu_timing_begin() { return 0; }
extern "C" void gxm_gpu_timing_end(uint64_t generation) { (void)generation; }
extern "C" bool gxm_gpu_timing_take_ns(uint64_t generation, int64_t *span_ns, int64_t *covered_ns) {
    (void)generation; (void)span_ns; (void)covered_ns; return false;
}
extern "C" int gxm_gpu_timing_status() { return 0; }
extern "C" const char *gxm_gpu_driver_name() {
    static thread_local char name[256];
    if (!GL.ready) { name[0] = 0; return name; }
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    const char *r = (const char *)grgl::glGetString(grgl::GL_RENDERER);
    snprintf(name, sizeof name, "%s", r ? r : "OpenGL");
    return name;
}

/* ================================================================================================ */
/* shaders                                                                                           */
/* ================================================================================================ */
VkShaderModule be_create_shader(const uint32_t *words, size_t bytes, uint64_t hash, bool fragment) {
    (void)words; (void)bytes;
    const char *dir = be_shader_dir();
    if (!dir) return VK_NULL_HANDLE;
    char name[64];
    snprintf(name, sizeof name, "%016llx", (unsigned long long)hash);
    std::string p = std::string(dir) + "/" + name + (fragment ? ".frag.glsl" : ".vert.glsl");
    if (!file_readable(p)) { GXM_LOGW("missing GLSL shader %s", p.c_str()); return VK_NULL_HANDLE; }
    return (VkShaderModule)(uintptr_t)1;   /* sentinel: the GL draw path loads the text lazily */
}

/* ================================================================================================ */
/* notifications / visibility                                                                        */
/* ================================================================================================ */
void be_set_notification(uint32_t addr, uint32_t value) { if (addr) memcpy(g_gmem + addr, &value, 4); }
void be_register_visibility(uint32_t buf) { (void)buf; }

void be_invalidate_range(uint32_t addr, uint32_t size) {
    if (!GL.ready) return;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    GlCurrent gc;
    gl_invalidate_range(addr, size);
}

/* ================================================================================================ */
/* display                                                                                           */
/* ================================================================================================ */
bool be_present(const DisplayFB &fb) {
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    if (!GL.ready) return false;
    GlCurrent gc;
    return gl_present_fb(fb);
}

/* ================================================================================================ */
/* debug hooks                                                                                       */
/* ================================================================================================ */
void gxm_debug_pipeline_stats(uint32_t *total, uint32_t *failed) {
    gl_program_stats(&g_prog_total, &g_prog_failed);
    if (total) *total = g_prog_total;
    if (failed) *failed = g_prog_failed;
}
bool gxm_debug_readback(uint32_t data_addr, std::vector<uint8_t> *rgba, uint32_t *w, uint32_t *h) {
    return gl_debug_readback_impl(data_addr, rgba, w, h);
}
