/* gl_test.cpp - standalone OpenGL 4.4+ capability/core test (plan.md Phase 3).
 *
 * Creates a core context through SDL2 and proves, before any game code runs:
 *   - the driver exposes a GL >= 4.4 core context (the Phase 0 gate);
 *   - an SSBO can be read from the vertex and fragment stages;
 *   - the SHADER_ABI default-block uniforms (ub_base/fb/zv) reach the shader;
 *   - a sampler2D binding works;
 *   - an RGBA8 FBO renders and reads back;
 *   - the NDC -> window gradient is correct (clip origin/depth are logged);
 *   - optionally, every translated shader in --shaders DIR compiles on this
 *     driver (the target-driver compile-all check).
 *
 * Usage: gxm_gl_test [--shaders DIR]
 * Exit:  0 pass, 1 pixel/shader failure, 2 SDL/context failure, 3 GL < 4.4.
 */
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include "gl_api.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace grgl;

#if defined(_WIN32)
/* Opt-in to the discrete GPU on Optimus laptops (plan.md D5). */
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

static const int RTW = 256;
static const int RTH = 256;

static const char *kVert = R"GLSL(#version 430 core
layout(std430, binding = 0) readonly buffer GxmRing { uvec4 ring[]; };
uniform uint ub_base[16];
uniform vec4 fb;
uniform vec4 zv;
out vec2 vUV;
void main() {
    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0,
                  gl_VertexID == 2 ? 3.0 : -1.0);
    vUV = p * 0.5 + 0.5;
    float s = uintBitsToFloat(ring[ub_base[0]].x);
    gl_Position = vec4(p * s, zv.x, 1.0);
}
)GLSL";

static const char *kFrag = R"GLSL(#version 430 core
layout(std430, binding = 0) readonly buffer GxmRing { uvec4 ring[]; };
uniform uint ub_base[16];
uniform vec4 fb;
uniform vec4 zv;
layout(binding = 0) uniform sampler2D tex;
in vec2 vUV;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 t = texture(tex, vUV);
    float a = uintBitsToFloat(ring[ub_base[8]].x);
    outColor = vec4(vUV.x * (fb.z > 0.0 ? 1.0 : 0.0),
                    vUV.y * zv.y,
                    t.b,
                    a);
}
)GLSL";

static const char *gl_err_name(GLenum e) {
    switch (e) {
    case 0x0500: return "GL_INVALID_ENUM";
    case 0x0501: return "GL_INVALID_VALUE";
    case 0x0502: return "GL_INVALID_OPERATION";
    case 0x0505: return "GL_OUT_OF_MEMORY";
    case 0x0506: return "GL_INVALID_FRAMEBUFFER_OPERATION";
    default: return "GL_ERROR";
    }
}

static int check_gl(const char *where) {
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) {
        fprintf(stderr, "GL error %s (0x%04X) at %s\n", gl_err_name(e), (unsigned)e, where);
        return -1;
    }
    return 0;
}

static GLuint compile_shader(GLenum type, const char *src, const char *label) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint n = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &n);
        std::string log(n > 1 ? n : 1, '\0');
        glGetShaderInfoLog(s, n, nullptr, &log[0]);
        fprintf(stderr, "%s: compile failed\n%s\n%s\n", label, src, log.c_str());
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint link_program(GLuint vs, GLuint fs, const char *label) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint n = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &n);
        std::string log(n > 1 ? n : 1, '\0');
        glGetProgramInfoLog(p, n, nullptr, &log[0]);
        fprintf(stderr, "%s: link failed\n%s\n", label, log.c_str());
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static bool is_suffix(const std::string &s, const char *suffix) {
    size_t n = strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

static int compile_all_shaders(const char *dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        fprintf(stderr, "shaders: %s is not a directory (%s)\n", dir, ec.message().c_str());
        return 1;
    }
    int ok = 0, bad = 0;
    std::vector<std::string> failures;
    for (const auto &ent : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!ent.is_regular_file()) continue;
        std::string path = ent.path().string();
        bool vert = is_suffix(path, ".vert.glsl");
        bool frag = is_suffix(path, ".frag.glsl");
        if (!vert && !frag) continue;
        std::ifstream f(path, std::ios::binary);
        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        GLenum type = vert ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER;
        GLuint s = glCreateShader(type);
        const char *cs = src.c_str();
        glShaderSource(s, 1, &cs, nullptr);
        glCompileShader(s);
        GLint st = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &st);
        if (st) {
            ++ok;
        } else {
            ++bad;
            if (failures.size() < 8) {
                GLint n = 0;
                glGetShaderiv(s, GL_INFO_LOG_LENGTH, &n);
                std::string log(n > 1 ? n : 1, '\0');
                glGetShaderInfoLog(s, n, nullptr, &log[0]);
                failures.push_back(ent.path().filename().string() + ": " + log);
            }
        }
        glDeleteShader(s);
    }
    printf("SHADER_COMPILE: ok=%d fail=%d dir=%s\n", ok, bad, dir);
    for (const auto &msg : failures) printf("  %s\n", msg.c_str());
    return bad ? 1 : 0;
}

int main(int argc, char **argv) {
    const char *shader_dir = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--shaders") && i + 1 < argc) {
            shader_dir = argv[++i];
        } else if (!strcmp(argv[i], "--help")) {
            printf("usage: %s [--shaders DIR]\n", argv[0]);
            return 0;
        }
    }

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 2;
    }

    SDL_Window *win = nullptr;
    SDL_GLContext ctx = nullptr;
    static const int tries[][2] = {{4, 6}, {4, 5}, {4, 4}};
    for (const auto &v : tries) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, v[0]);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, v[1]);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        win = SDL_CreateWindow("gxm_gl_test", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!win) continue;
        ctx = SDL_GL_CreateContext(win);
        if (ctx) break;
        SDL_DestroyWindow(win);
        win = nullptr;
    }
    if (!ctx) {
        fprintf(stderr, "could not create an OpenGL 4.4+ core context: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }
    if (SDL_GL_MakeCurrent(win, ctx) != 0) {
        fprintf(stderr, "SDL_GL_MakeCurrent failed: %s\n", SDL_GetError());
        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 2;
    }

    int missing = gl_api_load(SDL_GL_GetProcAddress);
    if (missing != 0) {
        fprintf(stderr, "GL loader: %d required entry point(s) missing\n", missing);
        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 3;
    }
    if (check_gl("context creation") != 0) {
        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 3;
    }

    GLint maj = 0, min = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &min);
    const char *vendor = (const char *)glGetString(GL_VENDOR);
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *version = (const char *)glGetString(GL_VERSION);
    const char *glsl = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
    printf("GL_VENDOR: %s\n", vendor ? vendor : "(null)");
    printf("GL_RENDERER: %s\n", renderer ? renderer : "(null)");
    printf("GL_VERSION: %s\n", version ? version : "(null)");
    printf("GL_SHADING_LANGUAGE_VERSION: %s\n", glsl ? glsl : "(null)");
    printf("GL_CONTEXT: %d.%d core\n", (int)maj, (int)min);

    GLint vssbo = 0, fssbo = 0, maxtex = 0;
    glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vssbo);
    glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fssbo);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxtex);
    printf("GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS: %d\n", (int)vssbo);
    printf("GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS: %d\n", (int)fssbo);
    printf("GL_MAX_TEXTURE_SIZE: %d\n", (int)maxtex);

    if (maj < 4 || (maj == 4 && min < 4)) {
        printf("GL_TEST FAIL: OpenGL %d.%d < 4.4\n", (int)maj, (int)min);
        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 3;
    }
    if (vssbo < 1 || fssbo < 1) {
        printf("GL_TEST FAIL: no shader storage buffer support (vertex=%d fragment=%d)\n",
               (int)vssbo, (int)fssbo);
        SDL_GL_DeleteContext(ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    GLint next = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &next);
    auto has_ext = [&](const char *name) {
        for (GLint i = 0; i < next; ++i) {
            const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i);
            if (e && !strcmp(e, name)) return true;
        }
        return false;
    };
    static const char *wanted[] = {
        "GL_ARB_clip_control", "GL_ARB_shader_storage_buffer_object",
        "GL_ARB_texture_barrier", "GL_NV_texture_barrier",
        "GL_ARB_shader_image_load_store", "GL_KHR_debug", "GL_ARB_buffer_storage"};
    for (const char *w : wanted) printf("EXT %-34s %s\n", w, has_ext(w) ? "yes" : "no");

    bool have_clip = glClipControl != nullptr;
    bool clip_upper = false;
    if (have_clip) {
        glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
        if (check_gl("glClipControl") != 0) {
            have_clip = false;
        } else {
            GLint origin = 0, depth = 0;
            glGetIntegerv(GL_CLIP_ORIGIN, &origin);
            glGetIntegerv(GL_CLIP_DEPTH_MODE, &depth);
            clip_upper = (origin == GL_UPPER_LEFT);
            printf("GL_CLIP_CONTROL: on (origin=%s depth=%s)\n",
                   clip_upper ? "UPPER_LEFT" : "LOWER_LEFT",
                   depth == GL_ZERO_TO_ONE ? "ZERO_TO_ONE" : "NEGATIVE_ONE_TO_ONE");
        }
    }
    if (!have_clip) printf("GL_CLIP_CONTROL: unavailable (defaults)\n");

    int fails = 0;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    GLuint rt = 0;
    glGenTextures(1, &rt);
    glBindTexture(GL_TEXTURE_2D, rt);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, RTW, RTH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "framebuffer incomplete: 0x%04X\n", (unsigned)st);
        ++fails;
    }

    const unsigned char texel[4] = {64, 128, 192, 255};
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    GLuint ssbo = 0;
    glGenBuffers(1, &ssbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo);
    uint32_t ring[16 * 4] = {0};
    float one = 1.0f;
    memcpy(&ring[0], &one, 4);   /* ring[0].x = 1.0 -> vertex scale */
    memcpy(&ring[4], &one, 4);   /* ring[1].x = 1.0 -> fragment alpha */
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof(ring), ring, GL_STATIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);

    if (check_gl("setup") != 0) ++fails;

    GLuint vs = compile_shader(GL_VERTEX_SHADER, kVert, "quad.vert");
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, kFrag, "quad.frag");
    GLuint prog = 0;
    if (vs && fs) prog = link_program(vs, fs, "quad");
    if (!prog) ++fails;

    if (prog) {
        glUseProgram(prog);
        GLint lb = glGetUniformLocation(prog, "ub_base");
        if (lb >= 0) {
            GLuint arr[16] = {0};
            arr[0] = 0;
            arr[8] = 1;
            glUniform1uiv(lb, 16, arr);
        } else {
            GLint l0 = glGetUniformLocation(prog, "ub_base[0]");
            GLint l8 = glGetUniformLocation(prog, "ub_base[8]");
            if (l0 < 0) l0 = glGetUniformLocation(prog, "ub_base");
            if (l8 < 0 && l0 >= 0) l8 = l0 + 8;
            if (l0 < 0 || l8 < 0) {
                fprintf(stderr, "ub_base uniform is not active\n");
                ++fails;
            } else {
                glUniform1ui(l0, 0);
                glUniform1ui(l8, 1);
            }
        }
        GLint lfb = glGetUniformLocation(prog, "fb");
        GLint lzv = glGetUniformLocation(prog, "zv");
        const GLfloat fb[4] = {(GLfloat)RTW, (GLfloat)RTH, 1.0f / RTW, 1.0f / RTH};
        const GLfloat zv[4] = {0.5f, 1.0f, 0.0f, 0.0f};
        if (lfb < 0) { fprintf(stderr, "fb uniform is not active\n"); ++fails; } else glUniform4fv(lfb, 1, fb);
        if (lzv < 0) { fprintf(stderr, "zv uniform is not active\n"); ++fails; } else glUniform4fv(lzv, 1, zv);

        glViewport(0, 0, RTW, RTH);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFinish();
        if (check_gl("draw") != 0) ++fails;
    }

    std::vector<unsigned char> px((size_t)RTW * RTH * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, RTW, RTH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    if (check_gl("readback") != 0) ++fails;

    auto P = [&](int x, int y) { return &px[((size_t)y * RTW + x) * 4]; };
    auto expect = [&](const char *what, int x, int y, int r, int g, int b, int a, int tol) {
        const unsigned char *p = P(x, y);
        bool ok = std::abs((int)p[0] - r) <= tol && std::abs((int)p[1] - g) <= tol &&
                  std::abs((int)p[2] - b) <= 2 && std::abs((int)p[3] - a) <= 2;
        printf("  %-14s (%3d,%3d) got %3d %3d %3d %3d expect %3d %3d %3d %3d %s\n",
               what, x, y, p[0], p[1], p[2], p[3], r, g, b, a, ok ? "ok" : "FAIL");
        if (!ok) ++fails;
    };
    auto uvx = [&](int x) { return (int)std::lround((x + 0.5) / RTW * 255.0); };
    auto uvy = [&](int y) { return (int)std::lround((y + 0.5) / RTH * 255.0); };

    /* Measure, do not assume, how NDC y maps onto glReadPixels rows. Row 0 is
     * the bottom row in storage; with GL_UPPER_LEFT, NDC -1 is the top so row 0
     * holds the vUV.y ~= 1 edge. The backend will rely on this fact. */
    int row0_g = P(0, 0)[1];
    bool flip_y = row0_g > 127;
    printf("Y_MAPPING: readback row 0 -> vUV.y near %d (flip=%d)\n", flip_y ? 1 : 0, flip_y ? 1 : 0);
    if (have_clip && clip_upper != flip_y)
        printf("Y_MAPPING: WARNING clip origin UPPER_LEFT=%d but flip=%d\n", clip_upper ? 1 : 0, flip_y ? 1 : 0);
    auto uvy_row = [&](int row) { return uvy(flip_y ? (RTH - 1 - row) : row); };

    printf("pixel checks:\n");
    expect("row0 left", 0, 0, uvx(0), uvy_row(0), 192, 255, 3);
    expect("row0 right", RTW - 1, 0, uvx(RTW - 1), uvy_row(0), 192, 255, 3);
    expect("lastrow left", 0, RTH - 1, uvx(0), uvy_row(RTH - 1), 192, 255, 3);
    expect("lastrow right", RTW - 1, RTH - 1, uvx(RTW - 1), uvy_row(RTH - 1), 192, 255, 3);
    expect("center", RTW / 2, RTH / 2, uvx(RTW / 2), uvy_row(RTH / 2), 192, 255, 3);

    FILE *pf = fopen("gxm_gl_test.ppm", "wb");
    if (pf) {
        fprintf(pf, "P6\n%d %d\n255\n", RTW, RTH);
        for (int y = RTH - 1; y >= 0; --y)
            for (int x = 0; x < RTW; ++x) fwrite(P(x, y), 1, 3, pf);
        fclose(pf);
        printf("wrote gxm_gl_test.ppm\n");
    }

    if (shader_dir) {
        if (compile_all_shaders(shader_dir) != 0) ++fails;
    }

    if (prog) glDeleteProgram(prog);
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);

    printf("GL_TEST %s: %s | %s | %d.%d\n", fails ? "FAIL" : "PASS",
           renderer ? renderer : "(null)", vendor ? vendor : "(null)", (int)maj, (int)min);

    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return fails ? 1 : 0;
}
