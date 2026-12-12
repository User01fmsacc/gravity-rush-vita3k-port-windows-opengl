/* gl_seam_test.cpp - drive the OpenGL backend through the neutral be_* seam without
 * the game or the Vulkan backend. Proves be_init -> scene -> draw (SSBO uniform
 * buffers, gl_VertexID geometry, index buffer) -> readback works end to end.
 *
 * Build with GR_BUILD_GL_TEST=ON (target gxm_gl_seam_test); run on a machine with
 * an OpenGL 4.4+ core context (the Phase 0 gate machine).
 */
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "gxm_gl_internal.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
/* Opt-in to the discrete GPU on Optimus laptops (plan.md D5). */
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

static SDL_Window *g_win = nullptr;
static SDL_GLContext g_ctx = nullptr;
static std::string g_shader_dir;

/* ---- platform/core stubs the GL backend needs ---- */
const char *be_shader_dir() { return g_shader_dir.c_str(); }
const char *plat_data_root() { return nullptr; }
const char *plat_app_root() { return nullptr; }
void plat_get_drawable_size(int *w, int *h) { *w = 64; *h = 64; }
static thread_local int t_gl_depth;
int plat_gl_acquire() {
    if (t_gl_depth > 0) { t_gl_depth++; return 0; }
    if (!g_ctx) {
        if (!g_win) return -1;
        g_ctx = SDL_GL_CreateContext(g_win);
        if (!g_ctx) return -1;
    }
    if (SDL_GL_MakeCurrent(g_win, g_ctx) != 0) return -1;
    t_gl_depth = 1;
    return 0;
}
void plat_gl_release() {
    if (t_gl_depth > 0 && --t_gl_depth == 0) SDL_GL_MakeCurrent(g_win, nullptr);
}
void *plat_gl_context() { return plat_gl_acquire() == 0 ? g_ctx : nullptr; }
void *plat_gl_getproc(const char *name) { return (void *)SDL_GL_GetProcAddress(name); }
void plat_gl_swap() {}

uint64_t rt_time_us() { return 0; }
void rt_log(int level, const char *fmt, ...) {
    (void)level;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* Textures are not exercised here; the draw path calls these first. */
bool tex_parse(const uint32_t *, TexInfo &) { return false; }
bool tex_decode(const TexInfo &, TexImage &, bool) { return false; }
uint32_t tex_bytes_estimate(const TexInfo &) { return 0; }
uint64_t tex_hash_guest(const TexInfo &) { return 0; }

static bool write_file(const std::string &path, const char *text) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

int main() {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 2; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    g_win = SDL_CreateWindow("gxm_gl_seam_test", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!g_win) { fprintf(stderr, "window: %s\n", SDL_GetError()); SDL_Quit(); return 2; }

    char *tmp = SDL_GetPrefPath("gxm", "gl_seam_test");
    g_shader_dir = tmp ? tmp : ".";
    SDL_free(tmp);

    const uint64_t vh = 0x1111111111111111ull, fh = 0x2222222222222222ull;
    char name[64];
    snprintf(name, sizeof name, "%016llx.vert.glsl", (unsigned long long)vh);
    if (!write_file(g_shader_dir + "/" + name,
        "#version 430 core\n"
        "void main() {\n"
        "  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n")) return 2;
    snprintf(name, sizeof name, "%016llx.frag.glsl", (unsigned long long)fh);
    if (!write_file(g_shader_dir + "/" + name,
        "#version 430 core\n"
        "layout(std430, binding = 0) readonly buffer GxmRing { uvec4 ring[]; };\n"
        "uniform uint ub_base[16];\n"
        "layout(location = 0) out vec4 o;\n"
        "void main() { uvec4 v = ring[ub_base[15]]; o = vec4(uintBitsToFloat(v.x), uintBitsToFloat(v.y), uintBitsToFloat(v.z), 1.0); }\n")) return 2;

    if (!be_init(SceGxmInitParamsHost{})) { fprintf(stderr, "be_init failed\n"); return 2; }

    /* guest memory: indices at 0x100, default fragment UB at 0x400, color at 0x1000 */
    enum { kMem = 1 << 20 };
    g_gmem = (uint8_t *)calloc(1, kMem);
    if (!g_gmem) { fprintf(stderr, "oom\n"); return 2; }
    uint16_t idx[3] = { 0, 1, 2 };
    memcpy(g_gmem + 0x100, idx, sizeof idx);
    float rgba[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    memcpy(g_gmem + 0x400, rgba, sizeof rgba);

    Program vprog, fprog;
    vprog.hash = vh; vprog.fragment = false; vprog.tex_used = 0;
    fprog.hash = fh; fprog.fragment = true; fprog.tex_used = 0; fprog.fb_fetch = false;
    fprog.default_words = 4;

    VertexProgram vp;
    vp.prog = &vprog;
    FragmentProgram fp;
    fp.prog = &fprog;
    fp.blend.valid = false;

    Ctx c;
    c.vp = &vp; c.fp = &fp;
    c.fp_enable = true;
    c.ub[1][GXM_DEFAULT_UB] = 0x400;

    SurfaceDesc cd;
    cd.data = 0x1000; cd.width = 32; cd.height = 32; cd.stride = 32; cd.valid = true;
    DepthDesc dd;

    bool ok = true;
    if (!be_begin_scene(c, nullptr, cd, dd, nullptr, nullptr)) { fprintf(stderr, "begin_scene failed\n"); ok = false; }
    if (ok && be_draw(c, GXM_PRIM_TRIANGLES, GXM_INDEX_U16, 0x100, 3) != GXM_OK) { fprintf(stderr, "draw failed\n"); ok = false; }
    if (ok) be_end_scene(c, Notif{}, Notif{});

    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    if (ok && !gxm_debug_readback(0x1000, &px, &w, &h)) { fprintf(stderr, "readback failed\n"); ok = false; }
    if (ok) {
        size_t o = ((size_t)(h / 2) * w + w / 2) * 4;
        printf("SEAM_PIXEL: %u %u %u %u (expect ~64 128 191 255)\n", px[o], px[o + 1], px[o + 2], px[o + 3]);
        if (std::abs((int)px[o] - 64) > 3 || std::abs((int)px[o + 1] - 128) > 3 || std::abs((int)px[o + 2] - 191) > 3 || px[o + 3] < 250) {
            fprintf(stderr, "SEAM: pixel mismatch\n");
            ok = false;
        }
    }

    be_shutdown();
    free(g_gmem);
    g_gmem = nullptr;
    if (g_ctx) SDL_GL_DeleteContext(g_ctx);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    printf(ok ? "GL_SEAM PASS\n" : "GL_SEAM FAIL\n");
    return ok ? 0 : 1;
}
