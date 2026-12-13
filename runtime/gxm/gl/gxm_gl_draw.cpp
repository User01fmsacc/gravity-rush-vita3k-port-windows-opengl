/* gxm_gl_draw.cpp - OpenGL backend: render targets, programs, textures, draw recording, present (plan.md Phase 3).
 *
 * This is deliberately a straightforward immediate-mode renderer: every draw
 * uploads its vertex data, uniform buffers and index buffer, binds state and
 * issues one glDrawElements. The Vulkan backend's pass splitting, pipeline
 * cache, visibility queries and widescreen HUD analysis are not reproduced.
 */
#include "gxm_gl_internal.h"
#include <algorithm>

namespace {

struct GlTex {
    grgl::GLuint tex = 0;
    grgl::GLenum target = grgl::GL_TEXTURE_2D;
    uint64_t key = 0;
    uint32_t data = 0, size = 0;
    uint64_t last_use = 0;
};

struct GlProg {
    grgl::GLuint id = 0;
    grgl::GLint ub_base = -1, fb = -1, zv = -1, yv = -1;
    bool ok = false;
};

struct GlScene {
    bool active = false;
    Ctx *ctx = nullptr;
    GlRImg *col = nullptr, *dep = nullptr;
    SurfaceDesc cd;
    DepthDesc ds;
    uint32_t vw = 0, vh = 0;
    float scale = 1.0f;
    SyncObj *vsync = nullptr, *fsync = nullptr;
    uint64_t scene_id = 0;
};

thread_local GlScene S;
std::unordered_map<uint32_t, GlRImg *> s_colors;
std::unordered_map<uint64_t, GlRImg *> s_depths;
std::unordered_map<uint64_t, GlTex *> s_texs;
std::unordered_map<uint64_t, GlProg *> s_progs;
uint64_t s_tex_bytes = 0;
uint64_t s_tex_budget = 512ull << 20;
constexpr uint32_t kGlMaxTexUnits = 96;
uint32_t s_bound_tex[kGlMaxTexUnits] = {0};
bool s_bound_cube[kGlMaxTexUnits] = {false};

void *H_(uint32_t a) { return g_gmem + a; }

bool env_on(const char *n, bool dflt) { const char *e = getenv(n); return e ? atoi(e) != 0 : dflt; }

uint64_t fnv64(const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

bool read_text(const std::string &p, std::string &out) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return false; }
    out.resize((size_t)n);
    bool ok = !n || fread(&out[0], 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

std::string shader_path(uint64_t hash, bool fragment) {
    char name[64];
    snprintf(name, sizeof name, "%016llx", (unsigned long long)hash);
    const char *dir = be_shader_dir();
    return std::string(dir ? dir : "") + "/" + name + (fragment ? ".frag.glsl" : ".vert.glsl");
}

/* ------------------------------------------------------------------------------------------------ */
/* render targets                                                                                    */
/* ------------------------------------------------------------------------------------------------ */
void destroy_target(GlRImg *r) {
    if (!r) return;
    if (r->fbo) grgl::glDeleteFramebuffers(1, &r->fbo);
    if (r->tex) grgl::glDeleteTextures(1, &r->tex);
    delete r;
}

void color_gl_format(uint32_t gfmt, grgl::GLenum *internal, grgl::GLenum *format, grgl::GLenum *type) {
    *internal = grgl::GL_RGBA8; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_BYTE;
    switch (gfmt & 0xF1800000u) {
    case 0xF0000000u: *internal = grgl::GL_R16F;    *format = grgl::GL_RED;  *type = grgl::GL_FLOAT; break;
    case 0x00800000u: *internal = grgl::GL_RG16F;   *format = grgl::GL_RG;   *type = grgl::GL_FLOAT; break;
    case 0x10800000u: *internal = grgl::GL_R32F;    *format = grgl::GL_RED;  *type = grgl::GL_FLOAT; break;
    case 0x60800000u: *internal = grgl::GL_RGB10_A2; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_INT_2_10_10_10_REV; break;
    case 0x80800000u: *internal = grgl::GL_R8;      *format = grgl::GL_RED;  *type = grgl::GL_UNSIGNED_BYTE; break;
    case 0xB0800000u: *internal = grgl::GL_RG8;     *format = grgl::GL_RG;   *type = grgl::GL_UNSIGNED_BYTE; break;
    case 0x01000000u: *internal = grgl::GL_RGBA16F; *format = grgl::GL_RGBA; *type = grgl::GL_FLOAT; break;
    case 0x11000000u: *internal = grgl::GL_RG32F;   *format = grgl::GL_RG;   *type = grgl::GL_FLOAT; break;
    default: break;
    }
}

GlRImg *create_color_target(uint32_t key, uint32_t vw, uint32_t vh, uint32_t gfmt) {
    GlRImg *r = new GlRImg();
    r->key = key; r->vw = vw; r->vh = vh; r->gfmt = gfmt;
    r->w = (uint32_t)ceilf(vw * GL.scale);
    r->h = (uint32_t)ceilf(vh * GL.scale);
    if (!r->w) r->w = 1;
    if (!r->h) r->h = 1;
    grgl::GLenum internal, format, type;
    color_gl_format(gfmt, &internal, &format, &type);
    grgl::glGenTextures(1, &r->tex);
    grgl::glBindTexture(grgl::GL_TEXTURE_2D, r->tex);
    grgl::glTexImage2D(grgl::GL_TEXTURE_2D, 0, internal, (grgl::GLsizei)r->w, (grgl::GLsizei)r->h, 0,
                       format, type, nullptr);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MIN_FILTER, grgl::GL_LINEAR);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MAG_FILTER, grgl::GL_LINEAR);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_S, grgl::GL_CLAMP_TO_EDGE);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_T, grgl::GL_CLAMP_TO_EDGE);
    grgl::glGenFramebuffers(1, &r->fbo);
    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, r->fbo);
    grgl::glFramebufferTexture2D(grgl::GL_FRAMEBUFFER, grgl::GL_COLOR_ATTACHMENT0, grgl::GL_TEXTURE_2D, r->tex, 0);
    grgl::GLenum db = grgl::GL_COLOR_ATTACHMENT0;
    grgl::glDrawBuffers(1, &db);
    if (grgl::glCheckFramebufferStatus(grgl::GL_FRAMEBUFFER) != grgl::GL_FRAMEBUFFER_COMPLETE)
        GXM_LOGE("GL color FBO 0x%08x incomplete", key);
    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, 0);
    return r;
}

GlRImg *create_depth_target(uint64_t key, uint32_t vw, uint32_t vh, uint32_t gfmt) {
    GlRImg *r = new GlRImg();
    r->key = (uint32_t)key; r->vw = vw; r->vh = vh; r->depth = true;
    r->w = (uint32_t)ceilf(vw * GL.scale);
    r->h = (uint32_t)ceilf(vh * GL.scale);
    if (!r->w) r->w = 1;
    if (!r->h) r->h = 1;
    bool f32 = gfmt == 0x00044000u || gfmt == 0x000CC000u;
    grgl::glGenTextures(1, &r->tex);
    grgl::glBindTexture(grgl::GL_TEXTURE_2D, r->tex);
    grgl::glTexImage2D(grgl::GL_TEXTURE_2D, 0, f32 ? grgl::GL_DEPTH_COMPONENT32F : grgl::GL_DEPTH_COMPONENT24,
                       (grgl::GLsizei)r->w, (grgl::GLsizei)r->h, 0, grgl::GL_DEPTH_COMPONENT,
                       f32 ? grgl::GL_FLOAT : grgl::GL_UNSIGNED_INT, nullptr);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MIN_FILTER, grgl::GL_NEAREST);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MAG_FILTER, grgl::GL_NEAREST);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_S, grgl::GL_CLAMP_TO_EDGE);
    grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_T, grgl::GL_CLAMP_TO_EDGE);
    return r;
}

GlRImg *get_color_target(const SurfaceDesc &cd) {
    auto it = s_colors.find(cd.data);
    if (it != s_colors.end()) {
        GlRImg *r = it->second;
        if (r->vw == cd.width && r->vh == cd.height && r->gfmt == cd.format) return r;
        destroy_target(r);
        s_colors.erase(it);
    }
    GlRImg *r = create_color_target(cd.data, cd.width, cd.height, cd.format);
    r->vstride = cd.stride ? cd.stride : cd.width;
    s_colors[cd.data] = r;
    GXM_LOGI("GL color target 0x%08x %ux%u fmt=0x%08x (host %ux%u)", cd.data, cd.width, cd.height, cd.format, r->w, r->h);
    return r;
}

GlRImg *get_depth_target(const DepthDesc &ds, uint32_t vw, uint32_t vh) {
    uint32_t addr = ds.depth_data ? ds.depth_data : ds.stencil_data;
    uint64_t key = (uint64_t)addr ^ ((uint64_t)vw << 32) ^ ((uint64_t)vh << 16) ^ ds.format;
    auto it = s_depths.find(key);
    if (it != s_depths.end()) return it->second;
    GlRImg *r = create_depth_target(key, vw, vh, ds.format);
    s_depths[key] = r;
    return r;
}

void readback_target(GlRImg *r, uint32_t guest_addr, uint32_t vstride) {
    if (!r || !guest_addr) return;
    std::vector<uint8_t> tmp((size_t)r->w * r->h * 4);
    grgl::glBindFramebuffer(grgl::GL_READ_FRAMEBUFFER, r->fbo);
    grgl::glReadBuffer(grgl::GL_COLOR_ATTACHMENT0);
    grgl::glPixelStorei(grgl::GL_PACK_ALIGNMENT, 1);
    grgl::glReadPixels(0, 0, (grgl::GLsizei)r->w, (grgl::GLsizei)r->h, grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, tmp.data());
    grgl::glBindFramebuffer(grgl::GL_READ_FRAMEBUFFER, 0);
    uint32_t vs = vstride ? vstride : r->vw;
    uint32_t rw = std::min(r->w, vs);
    bool flip = env_on("GR_GL_FLIP_Y", false);
    for (uint32_t y = 0; y < r->h && y < r->vh; y++) {
        uint32_t src = flip ? (r->h - 1 - y) : y;
        memcpy(g_gmem + guest_addr + (size_t)y * vs * 4, tmp.data() + (size_t)src * r->w * 4, (size_t)rw * 4);
    }
}

/* ------------------------------------------------------------------------------------------------ */
/* shaders                                                                                           */
/* ------------------------------------------------------------------------------------------------ */
grgl::GLuint compile_stage(grgl::GLenum type, const std::string &src, const char *what, uint64_t hash) {
    grgl::GLuint sh = grgl::glCreateShader(type);
    const char *p = src.c_str();
    grgl::GLint n = (grgl::GLint)src.size();
    grgl::glShaderSource(sh, 1, &p, &n);
    grgl::glCompileShader(sh);
    grgl::GLint ok = 0;
    grgl::glGetShaderiv(sh, grgl::GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096]; grgl::GLsizei len = 0;
        grgl::glGetShaderInfoLog(sh, (grgl::GLsizei)sizeof log, &len, log);
        log[len < (grgl::GLsizei)sizeof log ? len : (grgl::GLsizei)sizeof log - 1] = 0;
        GXM_LOGE("GLSL %s %016llx compile failed: %s", what, (unsigned long long)hash, log);
        grgl::glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GlProg *get_program(Program *vprog, Program *fprog, bool fp_on) {
    uint64_t key = vprog->hash ^ (fp_on ? fprog->hash * 0x9E3779B97F4A7C15ull : 0xD1B54A32D192ED03ull);
    auto it = s_progs.find(key);
    if (it != s_progs.end()) return it->second;
    GlProg *p = new GlProg();
    s_progs[key] = p;

    std::string src;
    if (!read_text(shader_path(vprog->hash, false), src)) {
        GXM_LOGW("GLSL vertex %016llx missing", (unsigned long long)vprog->hash);
        return p;
    }
    grgl::GLuint vs = compile_stage(grgl::GL_VERTEX_SHADER, src, "vertex", vprog->hash);
    if (!vs) return p;

    grgl::GLuint fs = 0;
    if (fp_on) {
        if (!read_text(shader_path(fprog->hash, true), src)) {
            GXM_LOGW("GLSL fragment %016llx missing", (unsigned long long)fprog->hash);
            grgl::glDeleteShader(vs);
            return p;
        }
        fs = compile_stage(grgl::GL_FRAGMENT_SHADER, src, "fragment", fprog->hash);
    } else {
        static const char *solid =
            "#version 430 core\n"
            "layout(location = 0) out vec4 o;\n"
            "void main() { o = vec4(0.0, 0.0, 0.0, 1.0); }\n";
        fs = compile_stage(grgl::GL_FRAGMENT_SHADER, solid, "solid", 0);
    }
    if (!fs) { grgl::glDeleteShader(vs); return p; }

    p->id = grgl::glCreateProgram();
    grgl::glAttachShader(p->id, vs);
    grgl::glAttachShader(p->id, fs);
    grgl::glLinkProgram(p->id);
    grgl::glDeleteShader(vs);
    grgl::glDeleteShader(fs);
    grgl::GLint ok = 0;
    grgl::glGetProgramiv(p->id, grgl::GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096]; grgl::GLsizei len = 0;
        grgl::glGetProgramInfoLog(p->id, (grgl::GLsizei)sizeof log, &len, log);
        log[len < (grgl::GLsizei)sizeof log ? len : (grgl::GLsizei)sizeof log - 1] = 0;
        GXM_LOGE("GLSL link %016llx+%016llx failed: %s", (unsigned long long)vprog->hash,
                 (unsigned long long)(fp_on ? fprog->hash : 0), log);
        grgl::glDeleteProgram(p->id);
        p->id = 0;
        return p;
    }
    p->ub_base = grgl::glGetUniformLocation(p->id, "ub_base");
    p->fb = grgl::glGetUniformLocation(p->id, "fb");
    p->zv = grgl::glGetUniformLocation(p->id, "zv");
    p->yv = grgl::glGetUniformLocation(p->id, "yv");
    p->ok = true;
    return p;
}

/* ------------------------------------------------------------------------------------------------ */
/* textures                                                                                          */
/* ------------------------------------------------------------------------------------------------ */
bool vk_texture_format(VkFormat f, grgl::GLenum *internal, grgl::GLenum *format, grgl::GLenum *type) {
    switch (f) {
    case VK_FORMAT_R8_UNORM: *internal = grgl::GL_R8; *format = grgl::GL_RED; *type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8_SNORM: *internal = grgl::GL_R8_SNORM; *format = grgl::GL_RED; *type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8_UNORM: *internal = grgl::GL_RG8; *format = grgl::GL_RG; *type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8G8_SNORM: *internal = grgl::GL_RG8_SNORM; *format = grgl::GL_RG; *type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8B8A8_UNORM: *internal = grgl::GL_RGBA8; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8G8B8A8_SNORM: *internal = grgl::GL_RGBA8_SNORM; *format = grgl::GL_RGBA; *type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8B8A8_SRGB: *internal = grgl::GL_SRGB8_ALPHA8; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R16_UNORM: *internal = grgl::GL_R16; *format = grgl::GL_RED; *type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16_SNORM: *internal = grgl::GL_R16_SNORM; *format = grgl::GL_RED; *type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16_SFLOAT: *internal = grgl::GL_R16F; *format = grgl::GL_RED; *type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R16G16_UNORM: *internal = grgl::GL_RG16; *format = grgl::GL_RG; *type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16G16_SNORM: *internal = grgl::GL_RG16_SNORM; *format = grgl::GL_RG; *type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16G16_SFLOAT: *internal = grgl::GL_RG16F; *format = grgl::GL_RG; *type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R16G16B16A16_UNORM: *internal = grgl::GL_RGBA16; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16G16B16A16_SNORM: *internal = grgl::GL_RGBA16_SNORM; *format = grgl::GL_RGBA; *type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16G16B16A16_SFLOAT: *internal = grgl::GL_RGBA16F; *format = grgl::GL_RGBA; *type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R32_SFLOAT: *internal = grgl::GL_R32F; *format = grgl::GL_RED; *type = grgl::GL_FLOAT; return true;
    case VK_FORMAT_R32G32_SFLOAT: *internal = grgl::GL_RG32F; *format = grgl::GL_RG; *type = grgl::GL_FLOAT; return true;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: *internal = grgl::GL_RGB10_A2; *format = grgl::GL_RGBA; *type = grgl::GL_UNSIGNED_INT_2_10_10_10_REV; return true;
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: *internal = grgl::GL_R11F_G11F_B10F; *format = grgl::GL_RGB; *type = grgl::GL_UNSIGNED_INT_10F_11F_11F_REV; return true;
    case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32: *internal = grgl::GL_RGB9_E5; *format = grgl::GL_RGB; *type = grgl::GL_UNSIGNED_INT_5_9_9_9_REV; return true;
    default: return false;
    }
}

grgl::GLint swizzle(VkComponentSwizzle s) {
    switch (s) {
    case VK_COMPONENT_SWIZZLE_R: return grgl::GL_RED;
    case VK_COMPONENT_SWIZZLE_G: return grgl::GL_GREEN;
    case VK_COMPONENT_SWIZZLE_B: return grgl::GL_BLUE;
    case VK_COMPONENT_SWIZZLE_A: return grgl::GL_ALPHA;
    case VK_COMPONENT_SWIZZLE_ONE: return grgl::GL_ONE;
    case VK_COMPONENT_SWIZZLE_ZERO: return grgl::GL_ZERO;
    default: return -1;
    }
}

grgl::GLenum addr_mode(uint32_t m) {
    switch (m) {
    case 0: case 4: return grgl::GL_REPEAT;
    case 1: return grgl::GL_MIRRORED_REPEAT;
    case 3: return grgl::GL_MIRRORED_REPEAT;
    case 5: return grgl::GL_CLAMP_TO_BORDER;
    default: return grgl::GL_CLAMP_TO_EDGE;
    }
}

/* Convert the first mip level of a decoded texture to a plain RGBA8 buffer for
 * debug dumping/statistics. Most color formats already decode to RGBA8 (BC/PVRTC/
 * RGBA8/RGB565), and gamma textures decode to RGBA8_SRGB, so those are memcpy. */
std::vector<uint8_t> tex_level0_rgba8(const TexImage &img, uint32_t &ow, uint32_t &oh) {
    ow = img.lw.empty() ? 0 : img.lw[0];
    oh = img.lh.empty() ? 0 : img.lh[0];
    size_t n = (size_t)ow * oh;
    std::vector<uint8_t> out(n * 4, 255);
    if (!n || img.offs.empty()) return out;
    const uint8_t *b = img.bytes.data() + img.offs[0];
    switch (img.fmt) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: case VK_FORMAT_R8G8B8A8_SNORM:
        memcpy(out.data(), b, n * 4); break;
    case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM:
        for (size_t i = 0; i < n; i++) out[i * 4] = out[i * 4 + 1] = out[i * 4 + 2] = b[i]; break;
    case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM:
        for (size_t i = 0; i < n; i++) { out[i * 4] = b[i * 2]; out[i * 4 + 1] = b[i * 2 + 1]; out[i * 4 + 2] = 0; } break;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        for (size_t i = 0; i < n; i++) {
            uint32_t v; memcpy(&v, b + i * 4, 4);
            out[i * 4 + 0] = (uint8_t)((v & 1023) * 255 / 1023);
            out[i * 4 + 1] = (uint8_t)(((v >> 10) & 1023) * 255 / 1023);
            out[i * 4 + 2] = (uint8_t)(((v >> 20) & 1023) * 255 / 1023);
            out[i * 4 + 3] = (uint8_t)(((v >> 30) & 3) * 255 / 3);
        } break;
    case VK_FORMAT_R16G16B16A16_UNORM:
        for (size_t i = 0; i < n; i++) {
            uint16_t q[4]; memcpy(q, b + i * 8, 8);
            for (int c = 0; c < 4; c++) out[i * 4 + c] = (uint8_t)(q[c] >> 8);
        } break;
    default: {
        uint32_t obpp = 4;
        if (img.offs.size() > 1 && img.offs[1] > img.offs[0]) obpp = (uint32_t)((img.offs[1] - img.offs[0]) / n);
        if (obpp == 0) obpp = 4;
        for (size_t i = 0; i < n; i++) {
            const uint8_t *p = b + i * obpp;
            out[i * 4 + 0] = p[0]; out[i * 4 + 1] = obpp > 1 ? p[1] : p[0];
            out[i * 4 + 2] = obpp > 2 ? p[2] : p[0]; out[i * 4 + 3] = obpp > 3 ? p[3] : 255;
        } break;
    }
    }
    return out;
}

GlTex *texture_get(const TexInfo &t) {
    uint64_t key = fnv64(t.cw, 16) ^ (tex_hash_guest(t) * 0x9E3779B97F4A7C15ull);
    auto it = s_texs.find(key);
    if (it != s_texs.end()) { it->second->last_use = S.scene_id; return it->second; }

    TexImage img;
    if (!tex_decode(t, img, true)) return nullptr;
    {
        const char *dt = getenv("GR_DUMP_TEX");
        if (dt && !img.lw.empty()) {
            static std::unordered_map<uint32_t, int> dseen;
            bool want = (strcmp(dt, "all") == 0) || ((uint32_t)strtoul(dt, nullptr, 16) == t.data);
            static int dtotal = 0;
            uint32_t w0 = img.lw[0], h0 = img.lh[0];
            bool video = (w0 >= 700 && h0 >= 400);      /* skip the 720x416 opening-movie frames */
            bool huge = (w0 > 1024 || h0 > 1024);
            if (want && !video && !huge && dseen[t.data]++ < 1 && dtotal++ < 500) {
                std::vector<uint8_t> rgba = tex_level0_rgba8(img, w0, h0);
                std::string dir = getenv("GR_DUMP_DIR") ? getenv("GR_DUMP_DIR") : ".";
                char path[512];
                snprintf(path, sizeof path, "%s/tex_%08x_%ux%u_fmt%d_vk%d.bmp", dir.c_str(), t.data, w0, h0, (int)t.base, (int)img.fmt);
                FILE *fp = fopen(path, "wb");
                if (fp) {
                    uint32_t imgsz = w0 * h0 * 4, fsz = 54 + imgsz;
                    uint8_t fh[54] = {0}; fh[0] = 'B'; fh[1] = 'M';
                    memcpy(fh + 2, &fsz, 4); fh[10] = 54;
                    uint32_t hdrsz = 40; memcpy(fh + 14, &hdrsz, 4);
                    memcpy(fh + 18, &w0, 4); memcpy(fh + 22, &h0, 4);
                    uint16_t planes = 1, bpp = 32;
                    memcpy(fh + 26, &planes, 2); memcpy(fh + 28, &bpp, 2);
                    memcpy(fh + 34, &imgsz, 4);
                    fwrite(fh, 1, 54, fp);
                    std::vector<uint8_t> row((size_t)w0 * 4);
                    for (int y = (int)h0 - 1; y >= 0; y--) {
                        const uint8_t *src = rgba.data() + (size_t)y * w0 * 4;
                        for (uint32_t x = 0; x < w0; x++) {
                            row[x * 4 + 0] = src[x * 4 + 2]; row[x * 4 + 1] = src[x * 4 + 1];
                            row[x * 4 + 2] = src[x * 4 + 0]; row[x * 4 + 3] = src[x * 4 + 3];
                        }
                        fwrite(row.data(), 1, row.size(), fp);
                    }
                    fclose(fp);
                    GXM_LOGI("GL dt ex dumped %s", path);
                }
            }
        }
    }
    if (env_on("GXM_GL_TEXSTAT", false) && !img.lw.empty()) {
        static std::unordered_map<uint32_t, int> seen;
        if (seen[t.data]++ < 1) {
            uint32_t w0, h0;
            std::vector<uint8_t> rgba = tex_level0_rgba8(img, w0, h0);
            size_t n = (size_t)w0 * h0;
            double sr = 0, sg = 0, sb = 0; uint32_t mx = 0; bool colored = false;
            for (size_t i = 0; i < n; i++) {
                uint32_t r = rgba[i * 4], g = rgba[i * 4 + 1], bl = rgba[i * 4 + 2];
                sr += r; sg += g; sb += bl;
                if (r > mx) mx = r; if (g > mx) mx = g; if (bl > mx) mx = bl;
                uint32_t cmax = std::max(r, std::max(g, bl)), cmin = std::min(r, std::min(g, bl));
                if (cmax - cmin > 24) colored = true;
            }
            if (n) GXM_LOGI("GL texstat data=0x%08x fmt=%d vkfmt=%d %ux%u avg=%.1f,%.1f,%.1f max=%u colored=%d",
                            t.data, (int)t.base, (int)img.fmt, w0, h0, sr / n, sg / n, sb / n, mx, colored ? 1 : 0);
        }
    }
    grgl::GLenum internal, format, type;
    if (!vk_texture_format(img.fmt, &internal, &format, &type)) {
        GXM_LOGW("GL texture format %d unsupported", (int)img.fmt);
        return nullptr;
    }
    if (s_tex_bytes > s_tex_budget) {   /* evict the least recently used textures not touched this scene */
        std::vector<std::pair<uint64_t, uint64_t>> order;
        for (auto &kv : s_texs) if (kv.second->last_use != S.scene_id) order.push_back({ kv.second->last_use, kv.first });
        std::sort(order.begin(), order.end());
        for (auto &o : order) {
            GlTex *e = s_texs[o.second];
            grgl::glDeleteTextures(1, &e->tex);
            s_tex_bytes -= (uint64_t)e->size;
            delete e; s_texs.erase(o.second);
            if (s_tex_bytes <= s_tex_budget * 9 / 10) break;
        }
    }
    GlTex *e = new GlTex();
    e->key = key; e->data = t.data; e->last_use = S.scene_id;
    e->target = t.cube ? grgl::GL_TEXTURE_CUBE_MAP : grgl::GL_TEXTURE_2D;
    grgl::glGenTextures(1, &e->tex);
    grgl::glBindTexture(e->target, e->tex);
    uint32_t levels = img.levels ? img.levels : 1;
    uint32_t faces = t.cube ? 6 : 1;
    for (uint32_t face = 0; face < faces; face++) {
        grgl::GLenum face_target = t.cube ? (grgl::GL_TEXTURE_CUBE_MAP_POSITIVE_X + face) : grgl::GL_TEXTURE_2D;
        for (uint32_t l = 0; l < levels; l++) {
            uint32_t lw = img.lw[l], lh = img.lh[l];
            const uint8_t *bytes = img.bytes.data() + img.offs[(size_t)face * levels + l];
            grgl::glTexImage2D(face_target, (grgl::GLint)l, (grgl::GLint)internal, (grgl::GLsizei)lw, (grgl::GLsizei)lh,
                               0, format, type, bytes);
        }
    }
    grgl::GLenum minf = (t.minf & 1) ? grgl::GL_LINEAR : grgl::GL_NEAREST;
    if (levels > 1 && t.mipf) minf = (t.minf & 1) ? grgl::GL_LINEAR_MIPMAP_LINEAR : grgl::GL_NEAREST_MIPMAP_LINEAR;
    grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_MIN_FILTER, (grgl::GLint)minf);
    grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_MAG_FILTER, (t.magf & 1) ? grgl::GL_LINEAR : grgl::GL_NEAREST);
    grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_WRAP_S, (grgl::GLint)addr_mode(t.u));
    grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_WRAP_T, (grgl::GLint)addr_mode(t.v));
    grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_MAX_LEVEL, (grgl::GLint)(levels - 1));
    if (t.cube) {
        grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_WRAP_R, (grgl::GLint)addr_mode(t.v));
    }
    if (t.u == 5 || t.v == 5) {
        grgl::GLfloat border[4] = { 0, 0, 0, 0 };
        grgl::glTexParameterfv(e->target, grgl::GL_TEXTURE_BORDER_COLOR, border);
    }
    {   /* component mapping */
        grgl::GLint r = swizzle(img.map.r), g = swizzle(img.map.g), b = swizzle(img.map.b), a = swizzle(img.map.a);
        if (r >= 0) grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_SWIZZLE_R, r);
        if (g >= 0) grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_SWIZZLE_G, g);
        if (b >= 0) grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_SWIZZLE_B, b);
        if (a >= 0) grgl::glTexParameteri(e->target, grgl::GL_TEXTURE_SWIZZLE_A, a);
    }
    e->size = tex_bytes_estimate(t);
    s_tex_bytes += e->size;
    s_texs[key] = e;
    return e;
}

void bind_unit(uint32_t unit, grgl::GLuint tex, bool cube) {
    if (unit >= kGlMaxTexUnits) return;
    if (s_bound_tex[unit] == tex && s_bound_cube[unit] == cube) return;
    grgl::glActiveTexture(grgl::GL_TEXTURE0 + unit);
    if (cube) {
        grgl::glBindTexture(grgl::GL_TEXTURE_CUBE_MAP, tex ? tex : GL.dummy_cube);
        grgl::glBindTexture(grgl::GL_TEXTURE_2D, GL.dummy);
    } else {
        grgl::glBindTexture(grgl::GL_TEXTURE_2D, tex ? tex : GL.dummy);
        grgl::glBindTexture(grgl::GL_TEXTURE_CUBE_MAP, GL.dummy_cube);
    }
    s_bound_tex[unit] = tex;
    s_bound_cube[unit] = cube;
}

struct TexBind { grgl::GLuint tex; bool cube; };

TexBind resolve_tex(const uint32_t cw[4], bool want_cube) {
    TexInfo t;
    tex_parse(cw, t);
    if (!t.data || t.cube != want_cube) return { GL.dummy, want_cube };
    if (!want_cube) {
        GlRImg *rt = gl_find_target(t.data);
        if (rt && rt->valid) return { rt->tex, false };
    }
    GlTex *e = texture_get(t);
    if (!e) {
        if (env_on("GXM_GL_TEXLOG", false)) {
            static std::unordered_map<uint64_t, int> seen;
            uint64_t k = ((uint64_t)t.data << 20) ^ ((uint64_t)t.base << 8) ^ t.width ^ ((uint64_t)t.height << 16);
            if (seen[k]++ < 4)
                GXM_LOGW("GL tex unresolved data=0x%08x fmt=%u %ux%u mips=%u swz=%u pal=0x%08x type=0x%08x cw=%08x,%08x,%08x,%08x",
                         t.data, t.base, t.width, t.height, t.mips, t.swz, t.palette, t.type,
                         t.cw[0], t.cw[1], t.cw[2], t.cw[3]);
        }
        return { GL.dummy, want_cube };
    }
    if (env_on("GXM_GL_TEXLOG", false)) {
        static std::unordered_map<uint32_t, int> seen;
        if (seen[t.data]++ < 2)
            GXM_LOGW("GL tex data=0x%08x fmt=%u %ux%u mips=%u swz=%u pal=0x%08x type=0x%08x",
                     t.data, t.base, t.width, t.height, t.mips, t.swz, t.palette, t.type);
    }
    return { e->tex, want_cube };
}

/* ------------------------------------------------------------------------------------------------ */
/* vertex formats                                                                                    */
/* ------------------------------------------------------------------------------------------------ */
struct GlAttrFmt { grgl::GLint n; grgl::GLenum type; grgl::GLboolean norm; bool integer; };

VkFormat vertex_format(uint32_t af, uint32_t comps, uint32_t ptype) {
    bool intin = (ptype == GXM_PT_U32 || ptype == GXM_PT_S32 || ptype == GXM_PT_U16 || ptype == GXM_PT_S16 || ptype == GXM_PT_U8 || ptype == GXM_PT_S8);
    if (comps < 1) comps = 1;
    if (comps > 4) comps = 4;
    auto pick = [&](VkFormat a, VkFormat b, VkFormat c3, VkFormat d) { return comps == 1 ? a : comps == 2 ? b : comps == 3 ? c3 : d; };
    switch (af) {
    case GXM_AF_U8: return intin ? pick(VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT, VK_FORMAT_R8G8B8A8_UINT)
                                 : pick(VK_FORMAT_R8_USCALED, VK_FORMAT_R8G8_USCALED, VK_FORMAT_R8G8B8_USCALED, VK_FORMAT_R8G8B8A8_USCALED);
    case GXM_AF_S8: return intin ? pick(VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT, VK_FORMAT_R8G8B8A8_SINT)
                                 : pick(VK_FORMAT_R8_SSCALED, VK_FORMAT_R8G8_SSCALED, VK_FORMAT_R8G8B8_SSCALED, VK_FORMAT_R8G8B8A8_SSCALED);
    case GXM_AF_U8N: return pick(VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM, VK_FORMAT_R8G8B8A8_UNORM);
    case GXM_AF_S8N: return pick(VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM, VK_FORMAT_R8G8B8A8_SNORM);
    case GXM_AF_U16: return intin ? pick(VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT, VK_FORMAT_R16G16B16A16_UINT)
                                  : pick(VK_FORMAT_R16_USCALED, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16G16B16_USCALED, VK_FORMAT_R16G16B16A16_USCALED);
    case GXM_AF_S16: return intin ? pick(VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT, VK_FORMAT_R16G16B16A16_SINT)
                                  : pick(VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED);
    case GXM_AF_U16N: return pick(VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM, VK_FORMAT_R16G16B16A16_UNORM);
    case GXM_AF_S16N: return pick(VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM, VK_FORMAT_R16G16B16A16_SNORM);
    case GXM_AF_F16: return pick(VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT);
    case GXM_AF_F32: return pick(VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT);
    default: return intin ? pick(VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT)
                          : pick(VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT);
    }
}

VkFormat untyped_format(uint32_t ptype, uint32_t comps) {
    if (comps < 1) comps = 1;
    if (comps > 4) comps = 4;
    auto pick = [&](VkFormat a, VkFormat b, VkFormat c3, VkFormat d) { return comps == 1 ? a : comps == 2 ? b : comps == 3 ? c3 : d; };
    switch (ptype) {
    case GXM_PT_F16: return pick(VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT);
    case GXM_PT_U16: return pick(VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16A16_UINT, VK_FORMAT_R16G16B16A16_UINT);
    case GXM_PT_S16: return pick(VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16A16_SINT, VK_FORMAT_R16G16B16A16_SINT);
    case GXM_PT_U8:  return pick(VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_UINT);
    case GXM_PT_S8:  return pick(VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8A8_SINT, VK_FORMAT_R8G8B8A8_SINT);
    case GXM_PT_U32: return pick(VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT);
    case GXM_PT_S32: return pick(VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT);
    default: return pick(VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT);
    }
}

bool attr_gl(VkFormat f, GlAttrFmt *o) {
    o->norm = grgl::GL_FALSE; o->integer = false;
    switch (f) {
    case VK_FORMAT_R8_UINT: o->n = 1; o->type = grgl::GL_UNSIGNED_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8_SINT: o->n = 1; o->type = grgl::GL_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8_UINT: o->n = 2; o->type = grgl::GL_UNSIGNED_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8_SINT: o->n = 2; o->type = grgl::GL_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8B8_UINT: o->n = 3; o->type = grgl::GL_UNSIGNED_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8B8_SINT: o->n = 3; o->type = grgl::GL_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8B8A8_UINT: o->n = 4; o->type = grgl::GL_UNSIGNED_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8G8B8A8_SINT: o->n = 4; o->type = grgl::GL_BYTE; o->integer = true; return true;
    case VK_FORMAT_R8_USCALED: o->n = 1; o->type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8_SSCALED: o->n = 1; o->type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8_USCALED: o->n = 2; o->type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8G8_SSCALED: o->n = 2; o->type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8B8_USCALED: o->n = 3; o->type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8G8B8_SSCALED: o->n = 3; o->type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8G8B8A8_USCALED: o->n = 4; o->type = grgl::GL_UNSIGNED_BYTE; return true;
    case VK_FORMAT_R8G8B8A8_SSCALED: o->n = 4; o->type = grgl::GL_BYTE; return true;
    case VK_FORMAT_R8_UNORM: o->n = 1; o->type = grgl::GL_UNSIGNED_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8_SNORM: o->n = 1; o->type = grgl::GL_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8_UNORM: o->n = 2; o->type = grgl::GL_UNSIGNED_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8_SNORM: o->n = 2; o->type = grgl::GL_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8B8_UNORM: o->n = 3; o->type = grgl::GL_UNSIGNED_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8B8_SNORM: o->n = 3; o->type = grgl::GL_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8B8A8_UNORM: o->n = 4; o->type = grgl::GL_UNSIGNED_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R8G8B8A8_SNORM: o->n = 4; o->type = grgl::GL_BYTE; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16_UINT: o->n = 1; o->type = grgl::GL_UNSIGNED_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16_SINT: o->n = 1; o->type = grgl::GL_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16_UINT: o->n = 2; o->type = grgl::GL_UNSIGNED_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16_SINT: o->n = 2; o->type = grgl::GL_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16B16_UINT: o->n = 3; o->type = grgl::GL_UNSIGNED_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16B16_SINT: o->n = 3; o->type = grgl::GL_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16B16A16_UINT: o->n = 4; o->type = grgl::GL_UNSIGNED_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16G16B16A16_SINT: o->n = 4; o->type = grgl::GL_SHORT; o->integer = true; return true;
    case VK_FORMAT_R16_USCALED: o->n = 1; o->type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16_SSCALED: o->n = 1; o->type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16G16_USCALED: o->n = 2; o->type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16G16_SSCALED: o->n = 2; o->type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16G16B16_USCALED: o->n = 3; o->type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16G16B16_SSCALED: o->n = 3; o->type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16G16B16A16_USCALED: o->n = 4; o->type = grgl::GL_UNSIGNED_SHORT; return true;
    case VK_FORMAT_R16G16B16A16_SSCALED: o->n = 4; o->type = grgl::GL_SHORT; return true;
    case VK_FORMAT_R16_UNORM: o->n = 1; o->type = grgl::GL_UNSIGNED_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16_SNORM: o->n = 1; o->type = grgl::GL_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16_UNORM: o->n = 2; o->type = grgl::GL_UNSIGNED_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16_SNORM: o->n = 2; o->type = grgl::GL_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16B16_UNORM: o->n = 3; o->type = grgl::GL_UNSIGNED_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16B16_SNORM: o->n = 3; o->type = grgl::GL_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16B16A16_UNORM: o->n = 4; o->type = grgl::GL_UNSIGNED_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16G16B16A16_SNORM: o->n = 4; o->type = grgl::GL_SHORT; o->norm = grgl::GL_TRUE; return true;
    case VK_FORMAT_R16_SFLOAT: o->n = 1; o->type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R16G16_SFLOAT: o->n = 2; o->type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R16G16B16_SFLOAT: o->n = 3; o->type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R16G16B16A16_SFLOAT: o->n = 4; o->type = grgl::GL_HALF_FLOAT; return true;
    case VK_FORMAT_R32_UINT: o->n = 1; o->type = grgl::GL_UNSIGNED_INT; o->integer = true; return true;
    case VK_FORMAT_R32_SINT: o->n = 1; o->type = grgl::GL_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32_UINT: o->n = 2; o->type = grgl::GL_UNSIGNED_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32_SINT: o->n = 2; o->type = grgl::GL_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32B32_UINT: o->n = 3; o->type = grgl::GL_UNSIGNED_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32B32_SINT: o->n = 3; o->type = grgl::GL_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32B32A32_UINT: o->n = 4; o->type = grgl::GL_UNSIGNED_INT; o->integer = true; return true;
    case VK_FORMAT_R32G32B32A32_SINT: o->n = 4; o->type = grgl::GL_INT; o->integer = true; return true;
    case VK_FORMAT_R32_SFLOAT: o->n = 1; o->type = grgl::GL_FLOAT; return true;
    case VK_FORMAT_R32G32_SFLOAT: o->n = 2; o->type = grgl::GL_FLOAT; return true;
    case VK_FORMAT_R32G32B32_SFLOAT: o->n = 3; o->type = grgl::GL_FLOAT; return true;
    case VK_FORMAT_R32G32B32A32_SFLOAT: o->n = 4; o->type = grgl::GL_FLOAT; return true;
    default: return false;
    }
}

}  // namespace

void be_build_vertex_input(VertexProgram &vp, const uint8_t *attrs_guest_ptr, uint32_t attr_count, const uint8_t *streams_guest_ptr, uint32_t stream_count) {
    vp.binds.clear(); vp.attrs.clear(); vp.stream_count = stream_count;
    for (uint32_t i = 0; i < stream_count && i < GXM_MAX_STREAMS; i++) {
        uint16_t stride, src; memcpy(&stride, streams_guest_ptr + i * 4, 2); memcpy(&src, streams_guest_ptr + i * 4 + 2, 2);
        vp.stream_stride[i] = stride;
        VkVertexInputBindingDescription b{};
        b.binding = i; b.stride = stride;
        b.inputRate = (src & 2) ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
        vp.binds.push_back(b);
    }
    for (uint32_t i = 0; i < attr_count; i++) {
        const uint8_t *a = attrs_guest_ptr + i * 8;
        uint16_t stream, off, reg; memcpy(&stream, a, 2); memcpy(&off, a + 2, 2);
        uint8_t fmt = a[4], comps = a[5]; memcpy(&reg, a + 6, 2);
        const AttrInfo *ai = nullptr;
        for (auto &x : vp.prog->attrs) if (x.resource_index == reg) { ai = &x; break; }
        if (!ai) continue;
        if (stream >= stream_count) continue;
        VkVertexInputAttributeDescription d{};
        d.location = ai->location; d.binding = stream; d.offset = off;
        d.format = vertex_format(fmt, comps, ai->ptype);
        if (fmt == GXM_AF_UNTYPED) d.format = untyped_format(ai->ptype, ai->comps ? ai->comps : comps);
        vp.attrs.push_back(d);
    }
    std::vector<VkVertexInputBindingDescription> nb;
    for (auto &b : vp.binds) {
        bool used = false;
        for (auto &a : vp.attrs) if (a.binding == b.binding) used = true;
        if (used) nb.push_back(b);
    }
    vp.binds = nb;
}

namespace {

/* ------------------------------------------------------------------------------------------------ */
/* state mapping                                                                                     */
/* ------------------------------------------------------------------------------------------------ */
grgl::GLenum compare_op(uint32_t f) {
    static const grgl::GLenum t[8] = { grgl::GL_NEVER, grgl::GL_LESS, grgl::GL_EQUAL, grgl::GL_LEQUAL,
                                       grgl::GL_GREATER, grgl::GL_NOTEQUAL, grgl::GL_GEQUAL, grgl::GL_ALWAYS };
    return t[f & 7];
}

grgl::GLenum blend_factor(uint32_t f) {
    static const grgl::GLenum t[12] = { grgl::GL_ZERO, grgl::GL_ONE, grgl::GL_SRC_COLOR, grgl::GL_ONE_MINUS_SRC_COLOR,
        grgl::GL_SRC_ALPHA, grgl::GL_ONE_MINUS_SRC_ALPHA, grgl::GL_DST_COLOR, grgl::GL_ONE_MINUS_DST_COLOR,
        grgl::GL_DST_ALPHA, grgl::GL_ONE_MINUS_DST_ALPHA, grgl::GL_SRC_ALPHA_SATURATE, grgl::GL_ONE };
    return t[f % 12];
}

grgl::GLenum blend_op(uint32_t f) {
    static const grgl::GLenum t[6] = { grgl::GL_FUNC_ADD, grgl::GL_FUNC_ADD, grgl::GL_FUNC_SUBTRACT,
                                       grgl::GL_FUNC_REVERSE_SUBTRACT, grgl::GL_MIN, grgl::GL_MAX };
    return t[f % 6];
}

grgl::GLenum primitive(uint32_t prim) {
    switch (prim) {
    case GXM_PRIM_LINES: return grgl::GL_LINES;
    case GXM_PRIM_POINTS: return grgl::GL_POINTS;
    case GXM_PRIM_TRIANGLE_STRIP: return grgl::GL_TRIANGLE_STRIP;
    case GXM_PRIM_TRIANGLE_FAN: return grgl::GL_TRIANGLE_FAN;
    default: return grgl::GL_TRIANGLES;
    }
}

bool ub_slot_for(uint32_t i, int *slot) {
    if (i == GXM_DEFAULT_UB) { *slot = 7; return true; }
    if (i < 7) { *slot = (int)i; return true; }
    return false;
}

void upload_uniforms(Ctx &c, Program *vprog, Program *fprog, bool fp_on, GlProg *p) {
    uint32_t base[16];
    memset(base, 0xFF, sizeof base);
    uint32_t off = 0;
    Program *progs[2] = { vprog, fp_on ? fprog : nullptr };
    for (int st = 0; st < 2; st++) {
        Program *pr = progs[st];
        if (!pr) continue;
        for (uint32_t i = 0; i < GXM_MAX_UB; i++) {
            int slot;
            if (!ub_slot_for(i, &slot)) continue;
            uint32_t gp = c.ub[st][i];
            if (!gp) continue;
            uint32_t words = i == GXM_DEFAULT_UB ? pr->default_words
                            : (pr->ub_words[i] ? pr->ub_words[i] : (pr->ub_mem_words[i] ? pr->ub_mem_words[i] : 4096));
            if (!words) continue;
            if (pr->ub_used[i] && pr->ub_used[i] < words) words = pr->ub_used[i];
            uint32_t bytes = std::min(words * 4u, 65536u);
            uint32_t padded = (bytes + 15u) & ~15u;
            if (off + padded > GL.stage.size()) GL.stage.resize((size_t)off + padded);
            memcpy(GL.stage.data() + off, H_(gp), bytes);
            if (padded > bytes) memset(GL.stage.data() + off + bytes, 0, padded - bytes);
            base[st * 8 + slot] = off / 16u;
            off += padded;
        }
    }
    if (off) {
        grgl::glBindBuffer(grgl::GL_SHADER_STORAGE_BUFFER, GL.ring);
        grgl::glBufferSubData(grgl::GL_SHADER_STORAGE_BUFFER, 0, (grgl::GLsizeiptr)off, GL.stage.data());
        grgl::glBindBufferBase(grgl::GL_SHADER_STORAGE_BUFFER, 0, GL.ring);
    }
    if (env_on("GXM_GL_UBDUMP", false) && fp_on) {
        const char *fh = getenv("GXM_GL_UBDUMP_FS");
        if (!fh || fprog->hash == strtoull(fh, nullptr, 16)) {
            static int ucnt = 0;
            if (ucnt++ < 4) {
                for (int slot = 0; slot < 8; slot++) {
                    uint32_t b = base[8 + slot];
                    if (b == 0xFFFFFFFFu) continue;
                    const uint32_t *w = (const uint32_t *)GL.stage.data() + (size_t)b * 4;
                    GXM_LOGI("GL ubdump fs=%016llx slot=%d words=%u %08x %08x %08x %08x %08x %08x %08x %08x",
                             (unsigned long long)fprog->hash, slot, fprog->ub_words[slot],
                             w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
                }
            }
        }
    }
    if (p->ub_base >= 0) grgl::glUniform1uiv(p->ub_base, 16, (const grgl::GLuint *)base);
}

}  // namespace

/* ================================================================================================ */
/* scenes                                                                                            */
/* ================================================================================================ */
bool be_begin_scene(Ctx &c, const RenderTargetObj *rt, const SurfaceDesc &cd, const DepthDesc &ds, SyncObj *vsync, SyncObj *fsync) {
    (void)rt;
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    if (!GL.ready || !cd.width || !cd.height) return false;
    GlCurrent gc;
    S = GlScene();
    S.vsync = vsync; S.fsync = fsync;
    S.vw = cd.width; S.vh = cd.height; S.scale = GL.scale;
    S.cd = cd; S.ds = ds;
    S.scene_id = be_scene_serial();
    S.col = get_color_target(cd);
    if (!S.col) return false;
    if (ds.valid && (ds.depth_data || ds.stencil_data)) S.dep = get_depth_target(ds, cd.width, cd.height);

    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, S.col->fbo);
    if (S.dep) grgl::glFramebufferTexture2D(grgl::GL_FRAMEBUFFER, grgl::GL_DEPTH_ATTACHMENT, grgl::GL_TEXTURE_2D, S.dep->tex, 0);
    else grgl::glFramebufferTexture2D(grgl::GL_FRAMEBUFFER, grgl::GL_DEPTH_ATTACHMENT, grgl::GL_TEXTURE_2D, 0, 0);

    grgl::glViewport(0, 0, (grgl::GLsizei)S.col->w, (grgl::GLsizei)S.col->h);
    grgl::glDisable(grgl::GL_SCISSOR_TEST);
    grgl::glColorMask(grgl::GL_TRUE, grgl::GL_TRUE, grgl::GL_TRUE, grgl::GL_TRUE);
    grgl::glClearColor(0, 0, 0, 1);
    grgl::glClear(grgl::GL_COLOR_BUFFER_BIT | (S.dep ? grgl::GL_DEPTH_BUFFER_BIT : 0));
    if (S.dep) {
        grgl::glDepthMask(grgl::GL_TRUE);
        grgl::glClearDepth(ds.bg_depth);
        grgl::glClear(grgl::GL_DEPTH_BUFFER_BIT);
    }

    c.viewport_set = false; c.rc_mode = GXM_REGION_NONE; c.in_scene = true;
    S.active = true;
    return true;
}

void be_end_scene(Ctx &c, const Notif &vn, const Notif &fn) {
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    if (!S.active) return;
    GlCurrent gc;
    if (S.col) {
        if (env_on("GR_GL_WRITEBACK", false) && S.cd.data < 0xF0000000u) readback_target(S.col, S.cd.data, S.cd.stride);
        S.col->valid = true;
    }
    if (S.dep) S.dep->valid = true;
    if (vn.address) be_set_notification(vn.address, vn.value);
    if (fn.address) be_set_notification(fn.address, fn.value);
    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, 0);
    S.active = false;
    c.in_scene = false;
}

void be_midscene_flush(Ctx &c, const Notif &vn) {
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    (void)c;
    if (!S.active) return;
    GlCurrent gc;
    if (S.col && env_on("GR_GL_WRITEBACK", false) && S.cd.data < 0xF0000000u) readback_target(S.col, S.cd.data, S.cd.stride);
    if (vn.address) be_set_notification(vn.address, vn.value);
}

/* ================================================================================================ */
/* draws                                                                                             */
/* ================================================================================================ */
int be_draw(Ctx &c, uint32_t prim, uint32_t idxfmt, uint32_t index_data, uint32_t count) {
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    if (!S.active) return GXM_ERR_NOT_WITHIN_SCENE;
    if (!c.vp || !c.fp) return GXM_ERR_NULL_PROGRAM;
    if (!count) return GXM_OK;
    if (!index_data) return GXM_ERR_INVALID_POINTER;
    GlCurrent gc;

    VertexProgram *vp = c.vp;
    FragmentProgram *fp = c.fp;
    Program *vprog = vp->prog, *fprog = fp->prog;
    const bool fp_on = c.fp_enable;
    {
        const char *sk = getenv("GXM_GL_SKIP_FS");
        if (sk && *sk && fprog->hash == strtoull(sk, nullptr, 16)) {
            static int n; if (n++ < 3) GXM_LOGI("GL skip fs %016llx", (unsigned long long)fprog->hash);
            return GXM_OK;
        }
        sk = getenv("GXM_GL_SKIP_VS");
        if (sk && *sk && vprog->hash == strtoull(sk, nullptr, 16)) {
            static int n; if (n++ < 3) GXM_LOGI("GL skip vs %016llx", (unsigned long long)vprog->hash);
            return GXM_OK;
        }
    }
    GlProg *p = get_program(vprog, fprog, fp_on);
    if (!p || !p->ok) return GXM_OK;

    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, S.col->fbo);
    grgl::glUseProgram(p->id);

    /* uniforms + ring SSBO */
    upload_uniforms(c, vprog, fprog, fp_on, p);
    if (p->fb >= 0) grgl::glUniform4f(p->fb, S.scale, 1.0f / S.scale, (grgl::GLfloat)S.col->w, (grgl::GLfloat)S.col->h);
    float vzo = 0.5f, vzs = 0.5f;
    if (c.viewport_set) { vzo = c.vz_off; vzs = c.vz_sc; }
    if (p->zv >= 0) grgl::glUniform4f(p->zv, vzo, vzs, 0.0f, 0.0f);
    if (p->yv >= 0) grgl::glUniform4f(p->yv, 0.0f, 0.0f, 0.0f, 0.0f);

    /* textures */
    bool selfsample = fp_on && fprog->fb_fetch;   /* draw reads the surface it renders into */
    for (uint32_t i = 0; i < 16; i++) {
        if (fprog && ((fprog->tex_used >> i) & 1u)) {
            bool cube = (fprog->cube_mask >> i) & 1u;
            if (c.ftex_set[i] && S.col) { TexInfo ti; tex_parse(c.ftex[i], ti); if (!cube && ti.data == S.col->key) selfsample = true; }
            TexBind b = c.ftex_set[i] ? resolve_tex(c.ftex[i], cube) : TexBind{ GL.dummy, cube };
            bind_unit(i, b.tex, b.cube);
        }
        if (vprog && ((vprog->tex_used >> i) & 1u)) {
            bool cube = (vprog->cube_mask >> i) & 1u;
            if (c.vtex_set[i] && S.col) { TexInfo ti; tex_parse(c.vtex[i], ti); if (!cube && ti.data == S.col->key) selfsample = true; }
            TexBind b = c.vtex_set[i] ? resolve_tex(c.vtex[i], cube) : TexBind{ GL.dummy, cube };
            bind_unit(16 + i, b.tex, b.cube);
        }
    }
    if (fp_on && fprog->fb_fetch && S.col) bind_unit(64, S.col->tex, false);

    /* vertex input */
    grgl::glBindVertexArray(GL.vao);
    uint32_t mn = 0, mx = 0;
    uint32_t isz = (idxfmt == GXM_INDEX_U32) ? 4u : 2u;
    {
        const uint8_t *ip = (const uint8_t *)H_(index_data);
        if (idxfmt == GXM_INDEX_U32) {
            mn = ~0u; mx = 0;
            for (uint32_t i = 0; i < count; i++) { uint32_t v; memcpy(&v, ip + i * 4, 4); if (v < mn) mn = v; if (v > mx) mx = v; }
        } else {
            uint32_t m0 = ~0u, m1 = 0;
            for (uint32_t i = 0; i < count; i++) { uint16_t v; memcpy(&v, ip + i * 2, 2); if (v < m0) m0 = v; if (v > m1) m1 = v; }
            mn = m0; mx = m1;
        }
    }
    if (mn > mx) return GXM_OK;

    std::vector<uint8_t> vtx;
    std::unordered_map<uint32_t, uint32_t> bind_off;
    for (auto &bd : vp->binds) {
        uint32_t sp = c.streams[bd.binding];
        if (!sp) continue;
        bool inst = bd.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE;
        uint32_t first = inst ? 0u : mn;
        uint32_t nvert = inst ? 1u : (mx - mn + 1u);
        uint64_t bytes64 = (uint64_t)nvert * bd.stride;
        if (!bd.stride || !bytes64 || bytes64 > (64u << 20)) continue;
        uint32_t bytes = (uint32_t)bytes64;
        uint32_t off = (uint32_t)((vtx.size() + 3u) & ~3u);
        vtx.resize((size_t)off + bytes);
        memcpy(vtx.data() + off, (const uint8_t *)H_(sp) + (size_t)first * bd.stride, bytes);
        bind_off[bd.binding] = off;
    }
    if (!vtx.empty()) {
        grgl::glBindBuffer(grgl::GL_ARRAY_BUFFER, GL.vbo);
        grgl::glBufferData(grgl::GL_ARRAY_BUFFER, (grgl::GLsizeiptr)vtx.size(), vtx.data(), grgl::GL_STREAM_DRAW);
    }
    for (int ai = 0; ai < GL.max_attr; ++ai) grgl::glDisableVertexAttribArray((grgl::GLuint)ai);
    for (auto &a : vp->attrs) {
        auto bo = bind_off.find(a.binding);
        GlAttrFmt f;
        if (bo == bind_off.end() || !attr_gl(a.format, &f)) continue;
        uint32_t stride = 0;
        bool inst = false;
        for (auto &bd : vp->binds) if (bd.binding == a.binding) { stride = bd.stride; inst = bd.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE; break; }
        const void *ptr = (const void *)(uintptr_t)(bo->second + a.offset);
        grgl::glEnableVertexAttribArray(a.location);
        if (f.integer) grgl::glVertexAttribIPointer(a.location, f.n, f.type, (grgl::GLsizei)stride, ptr);
        else grgl::glVertexAttribPointer(a.location, f.n, f.type, f.norm, (grgl::GLsizei)stride, ptr);
        grgl::glVertexAttribDivisor(a.location, inst ? 1u : 0u);
    }

    grgl::glBindBuffer(grgl::GL_ELEMENT_ARRAY_BUFFER, GL.ibo);
    grgl::glBufferData(grgl::GL_ELEMENT_ARRAY_BUFFER, (grgl::GLsizeiptr)((uint64_t)count * isz), H_(index_data), grgl::GL_STREAM_DRAW);

    /* viewport + scissor */
    int vx, vy, vw, vh;
    if (c.viewport_set) {
        float ax = fabsf(c.vx_sc), ay = fabsf(c.vy_sc);
        vx = (int)lroundf((c.vx_off - ax) * S.scale);
        vy = (int)lroundf((c.vy_off - ay) * S.scale);
        vw = (int)lroundf(2.0f * ax * S.scale);
        vh = (int)lroundf(2.0f * ay * S.scale);
    } else {
        vx = 0; vy = 0; vw = (int)S.col->w; vh = (int)S.col->h;
    }
    if (vw <= 0 || vh <= 0) return GXM_OK;
    grgl::glViewport(vx, vy, vw, vh);
    if (c.rc_mode == GXM_REGION_OUTSIDE || c.rc_mode == GXM_REGION_INSIDE) {
        int sx = (int)lroundf(c.rc_x0 * S.scale), sy = (int)lroundf(c.rc_y0 * S.scale);
        int sw = (int)lroundf((c.rc_x1 - c.rc_x0 + 1) * S.scale);
        int sh = (int)lroundf((c.rc_y1 - c.rc_y0 + 1) * S.scale);
        if (sw > 0 && sh > 0) {
            grgl::glEnable(grgl::GL_SCISSOR_TEST);
            grgl::glScissor(sx, sy, sw, sh);
        } else grgl::glDisable(grgl::GL_SCISSOR_TEST);
    } else grgl::glDisable(grgl::GL_SCISSOR_TEST);

    /* depth */
    if (S.dep && !env_on("GR_GL_NO_DEPTH", false)) {
        grgl::glEnable(grgl::GL_DEPTH_TEST);
        grgl::glDepthFunc(env_on("GR_GL_DEPTH_ALWAYS", false) ? grgl::GL_ALWAYS : compare_op((c.depth_func >> 22) & 7));
        grgl::glDepthMask((c.depth_write & GXM_DEPTH_WRITE_DISABLED) ? grgl::GL_FALSE : grgl::GL_TRUE);
    } else {
        grgl::glDisable(grgl::GL_DEPTH_TEST);
        grgl::glDepthMask(grgl::GL_FALSE);
    }

    /* cull */
    grgl::glFrontFace(env_on("GR_GL_FLIPWIND", false) ? grgl::GL_CW : grgl::GL_CCW);
    if (env_on("GR_GL_NOCULL", false)) grgl::glDisable(grgl::GL_CULL_FACE);
    else if (c.cull == GXM_CULL_CW) { grgl::glEnable(grgl::GL_CULL_FACE); grgl::glCullFace(grgl::GL_BACK); }
    else if (c.cull == GXM_CULL_CCW) { grgl::glEnable(grgl::GL_CULL_FACE); grgl::glCullFace(grgl::GL_FRONT); }
    else grgl::glDisable(grgl::GL_CULL_FACE);

    /* blend + color mask */
    const BlendInfo &bl = fp->blend;
    bool blend_on = fp_on && bl.valid && (bl.color_func != 0 || bl.alpha_func != 0);
    uint32_t cmask = fp_on ? (bl.valid ? bl.color_mask : 0xFu) : 0u;
    grgl::glColorMask((cmask >> 1) & 1u, (cmask >> 2) & 1u, (cmask >> 3) & 1u, cmask & 1u);
    if (blend_on) {
        grgl::glEnable(grgl::GL_BLEND);
        grgl::glBlendFuncSeparate(blend_factor(bl.color_src), blend_factor(bl.color_dst),
                                  blend_factor(bl.alpha_src), blend_factor(bl.alpha_dst));
        grgl::glBlendEquationSeparate(blend_op(bl.color_func), blend_op(bl.alpha_func));
    } else grgl::glDisable(grgl::GL_BLEND);

    /* framebuffer-fetch / render-target-as-texture: seq the reads before this draw's writes
     * (ARB_texture_barrier; the Vulkan backend emulates the same with a render-pass split) */
    if (selfsample) {
        if (grgl::glTextureBarrier) grgl::glTextureBarrier();
        else {
            static bool warned;
            if (!warned) { warned = true; GXM_LOGW("GL: texture barrier unavailable; feedback draws will be undefined"); }
        }
        if (env_on("GXM_GL_FEEDBACK_LOG", false))
            GXM_LOGI("GL feedback draw vs=%016llx fs=%016llx fbf=%d tgt=0x%08x",
                     (unsigned long long)vprog->hash, (unsigned long long)(fp_on ? fprog->hash : 0),
                     (int)(fp_on && fprog->fb_fetch), S.col->key);
    }

    grgl::GLenum mode = primitive(prim);
    grgl::GLenum itype = (idxfmt == GXM_INDEX_U32) ? grgl::GL_UNSIGNED_INT : grgl::GL_UNSIGNED_SHORT;
    if (env_on("GXM_GL_DRAWLOG", false)) {
        static         const char *dk = getenv("GXM_GL_DRAWLOG_KEY");
        uint32_t only = dk ? (uint32_t)strtoul(dk, nullptr, 16) : 0;
        const char *bn = getenv("GXM_GL_DRAWLOG_BUDGET");
        static int budget = 4000;
        if (bn) budget = atoi(bn);
        const char *an = getenv("GXM_GL_DRAWLOG_AFTER");
        double after = an ? atof(an) : 0.0;
        bool time_ok = (rt_time_us() / 1000000.0 >= after);
        if (time_ok && (!only || S.col->key == only) && budget-- > 0) {
            uint32_t ta = 0, tb = 0, tc = 0, td = 0;
            if (fp_on) {
                TexInfo ti;
                if (c.ftex_set[0]) { tex_parse(c.ftex[0], ti); ta = ti.data; }
                if (c.ftex_set[1]) { tex_parse(c.ftex[1], ti); tb = ti.data; }
                if (c.ftex_set[2]) { tex_parse(c.ftex[2], ti); tc = ti.data; }
                if (c.ftex_set[3]) { tex_parse(c.ftex[3], ti); td = ti.data; }
            }
            GXM_LOGI("draw tgt=0x%08x vs=%016llx fs=%016llx prim=%u cnt=%u blend=%d cm=%x used=0x%x "
                     "tex0=0x%08x tex1=0x%08x tex2=0x%08x tex3=0x%08x fbf=%d",
                     S.col->key, (unsigned long long)vprog->hash,
                     (unsigned long long)(fp_on ? fprog->hash : 0), prim, count,
                     (int)blend_on, cmask, fp_on ? fprog->tex_used : 0u, ta, tb, tc, td,
                     (int)(fp_on && fprog->fb_fetch));
        }
    }
    if (vtx.empty()) grgl::glDrawElements(mode, (grgl::GLsizei)count, itype, nullptr);
    else grgl::glDrawElementsBaseVertex(mode, (grgl::GLsizei)count, itype, nullptr, -(grgl::GLint)mn);

    if (fp_on && fprog->fb_fetch) grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, S.col->fbo);
    return GXM_OK;
}

/* ================================================================================================ */
/* debug readback                                                                                    */
/* ================================================================================================ */
bool gl_debug_readback_impl(uint32_t data_addr, std::vector<uint8_t> *rgba, uint32_t *w, uint32_t *h) {
    std::lock_guard<std::recursive_mutex> lk(g_be_mu);
    auto it = s_colors.find(data_addr);
    if (it == s_colors.end() || !it->second->valid) return false;
    GlCurrent gc;
    GlRImg *r = it->second;
    grgl::glFinish();
    std::vector<uint8_t> tmp((size_t)r->w * r->h * 4);
    grgl::glBindFramebuffer(grgl::GL_READ_FRAMEBUFFER, r->fbo);
    grgl::glReadBuffer(grgl::GL_COLOR_ATTACHMENT0);
    grgl::glPixelStorei(grgl::GL_PACK_ALIGNMENT, 1);
    grgl::glReadPixels(0, 0, (grgl::GLsizei)r->w, (grgl::GLsizei)r->h, grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, tmp.data());
    grgl::glBindFramebuffer(grgl::GL_READ_FRAMEBUFFER, 0);
    if (rgba) *rgba = std::move(tmp);
    if (w) *w = r->w;
    if (h) *h = r->h;
    return true;
}

/* ================================================================================================ */
/* present                                                                                           */
/* ================================================================================================ */
GlRImg *gl_find_target(uint32_t key) {
    auto it = s_colors.find(key);
    return it == s_colors.end() ? nullptr : it->second;
}

namespace {
GlRImg *raw_present_target(const DisplayFB &fb) {
    uint32_t w = fb.width ? fb.width : 960, h = fb.height ? fb.height : 544;
    uint32_t pitch = fb.pitch ? fb.pitch : w;
    if (!GL.raw_tex) {
        grgl::glGenTextures(1, &GL.raw_tex);
        grgl::glGenFramebuffers(1, &GL.raw_fbo);
    }
    if (GL.raw_w != w || GL.raw_h != h) {
        grgl::glBindTexture(grgl::GL_TEXTURE_2D, GL.raw_tex);
        grgl::glTexImage2D(grgl::GL_TEXTURE_2D, 0, grgl::GL_RGBA8, (grgl::GLsizei)w, (grgl::GLsizei)h, 0,
                           grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, nullptr);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MIN_FILTER, grgl::GL_LINEAR);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_MAG_FILTER, grgl::GL_LINEAR);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_S, grgl::GL_CLAMP_TO_EDGE);
        grgl::glTexParameteri(grgl::GL_TEXTURE_2D, grgl::GL_TEXTURE_WRAP_T, grgl::GL_CLAMP_TO_EDGE);
        grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, GL.raw_fbo);
        grgl::glFramebufferTexture2D(grgl::GL_FRAMEBUFFER, grgl::GL_COLOR_ATTACHMENT0, grgl::GL_TEXTURE_2D, GL.raw_tex, 0);
        GL.raw_w = w; GL.raw_h = h;
    }
    grgl::glBindTexture(grgl::GL_TEXTURE_2D, GL.raw_tex);
    grgl::glPixelStorei(grgl::GL_UNPACK_ALIGNMENT, 1);
    grgl::glPixelStorei(grgl::GL_UNPACK_ROW_LENGTH, (grgl::GLint)pitch);
    grgl::glTexSubImage2D(grgl::GL_TEXTURE_2D, 0, 0, 0, (grgl::GLsizei)w, (grgl::GLsizei)h,
                          grgl::GL_RGBA, grgl::GL_UNSIGNED_BYTE, H_(fb.base));
    grgl::glPixelStorei(grgl::GL_UNPACK_ROW_LENGTH, 0);
    static GlRImg raw;
    raw.fbo = GL.raw_fbo; raw.tex = GL.raw_tex; raw.w = w; raw.h = h; raw.valid = true;
    return &raw;
}
}  // namespace

bool gl_present_fb(const DisplayFB &fb) {
    if (!GL.ready || !fb.base) return false;
    grgl::glFinish();
    GlRImg *src = gl_find_target(fb.base);
    if (!src || !src->valid) src = raw_present_target(fb);
    if (!src) return false;
    {
        static int pn;
        if (++pn % 30 == 0)
            GXM_LOGI("present base=0x%08x %ux%u pitch=%u fmt=0x%08x via=%s src=%ux%u",
                     fb.base, fb.width, fb.height, fb.pitch, fb.pixfmt,
                     gl_find_target(fb.base) ? "target" : "raw", src->w, src->h);
    }

    int dw = 0, dh = 0;
    plat_get_drawable_size(&dw, &dh);
    if (dw <= 0 || dh <= 0) { dw = 960; dh = 544; }
    grgl::glBindFramebuffer(grgl::GL_DRAW_FRAMEBUFFER, 0);
    grgl::glViewport(0, 0, dw, dh);
    grgl::glDisable(grgl::GL_SCISSOR_TEST);
    grgl::glClearColor(0, 0, 0, 1);
    grgl::glClear(grgl::GL_COLOR_BUFFER_BIT);

    float sa = (float)src->w / (float)src->h;
    float da = (float)dw / (float)dh;
    int dx, dy, dW, dH;
    if (sa > da) { dW = dw; dH = (int)(dw / sa + 0.5f); dx = 0; dy = (dh - dH) / 2; }
    else { dH = dh; dW = (int)(dh * sa + 0.5f); dx = (dw - dW) / 2; dy = 0; }
    bool flip = env_on("GR_GL_PRESENT_FLIP", true);   /* guest/FBO rows are top-down; GL window rows are bottom-up */
    int sy0 = flip ? (int)src->h : 0;
    int sy1 = flip ? 0 : (int)src->h;

    grgl::glBindFramebuffer(grgl::GL_READ_FRAMEBUFFER, src->fbo);
    grgl::glBindFramebuffer(grgl::GL_DRAW_FRAMEBUFFER, 0);
    grgl::glBlitFramebuffer(0, sy0, (int)src->w, sy1, dx, dy, dx + dW, dy + dH,
                            grgl::GL_COLOR_BUFFER_BIT, grgl::GL_LINEAR);
    grgl::glBindFramebuffer(grgl::GL_FRAMEBUFFER, 0);
    plat_gl_swap();
    return true;
}

/* ================================================================================================ */
/* invalidation / shutdown / stats                                                                   */
/* ================================================================================================ */
void gl_invalidate_range(uint32_t addr, uint32_t size) {
    uint64_t end = (uint64_t)addr + size;
    for (auto it = s_colors.begin(); it != s_colors.end();) {
        GlRImg *r = it->second;
        if (r != S.col && it->first >= addr && it->first < end) { destroy_target(r); it = s_colors.erase(it); }
        else ++it;
    }
    for (auto it = s_texs.begin(); it != s_texs.end();) {
        GlTex *e = it->second;
        if (e->data < end && (uint64_t)e->data + e->size > addr) {
            grgl::glDeleteTextures(1, &e->tex);
            s_tex_bytes -= (uint64_t)e->size;
            delete e; it = s_texs.erase(it);
        } else ++it;
    }
}

void gl_shutdown() {
    for (auto &kv : s_texs) { grgl::glDeleteTextures(1, &kv.second->tex); delete kv.second; }
    s_texs.clear(); s_tex_bytes = 0;
    for (auto &kv : s_colors) destroy_target(kv.second);
    s_colors.clear();
    for (auto &kv : s_depths) destroy_target(kv.second);
    s_depths.clear();
    for (auto &kv : s_progs) { if (kv.second->id) grgl::glDeleteProgram(kv.second->id); delete kv.second; }
    s_progs.clear();
    if (GL.raw_fbo) { grgl::glDeleteFramebuffers(1, &GL.raw_fbo); GL.raw_fbo = 0; }
    if (GL.raw_tex) { grgl::glDeleteTextures(1, &GL.raw_tex); GL.raw_tex = 0; }
    memset(s_bound_tex, 0, sizeof s_bound_tex);
    memset(s_bound_cube, 0, sizeof s_bound_cube);
}

void gl_program_stats(uint32_t *total, uint32_t *failed) {
    *total = (uint32_t)s_progs.size();
    *failed = 0;
    for (auto &kv : s_progs) if (!kv.second->ok) (*failed)++;
}
