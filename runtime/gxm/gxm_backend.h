/* gxm_backend.h - renderer backend seam. Owner: runtime/gxm.
 *
 * The SceGxm/SceDisplay API layer (gxm_api.cpp, gxm_display.cpp) and the
 * portable core talk to the active renderer only through the be_* entry
 * points declared here. Exactly one backend implements them:
 *
 *   GR_RENDERER=vulkan (default)  gxm_vk_core.cpp + gxm_vk_draw.cpp
 *   GR_RENDERER=gl               OpenGL backend (plan.md Phase 3+)
 *
 * This header is included by gxm_internal.h after the neutral core types
 * (Ctx, SurfaceDesc, DepthDesc, SyncObj, DisplayFB, Notif, VertexProgram) are
 * declared, so it is not standalone.
 *
 * Phase 1 keeps the Vulkan type in the shader entry point on purpose (the
 * mechanical rename comes before the type is abstracted); GR_RENDERER=gl
 * will replace VkShaderModule with an opaque handle when that backend lands.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <memory>
#include <vector>

struct GpuFrameTiming;
using GpuFrameTimingRef = std::shared_ptr<GpuFrameTiming>;

/* ---- lifecycle ---- */
bool  be_init(const SceGxmInitParamsHost &p);
void  be_shutdown();

/* ---- scenes and draws ---- */
bool  be_begin_scene(Ctx &c, const RenderTargetObj *rt, const SurfaceDesc &col, const DepthDesc &ds, SyncObj *vsync, SyncObj *fsync);
void  be_end_scene(Ctx &c, const Notif &vn, const Notif &fn);
void  be_midscene_flush(Ctx &c, const Notif &vn);
int   be_draw(Ctx &c, uint32_t prim, uint32_t idxfmt, uint32_t index_data, uint32_t count);

/* ---- GPU submission / completion ---- */
void  be_finish();                         /* wait until all submitted GPU work finished */
uint64_t be_last_serial();
void  be_wait_serial(uint64_t s);
bool  be_serial_done(uint64_t s);
GpuFrameTimingRef be_gpu_frame_boundary();  /* seal the producer's frame before queuing its display callback */
void  be_gpu_frame_presented(GpuFrameTiming &frame);

/* ---- guest memory / textures ---- */
void  be_invalidate_range(uint32_t addr, uint32_t size);   /* guest memory unmapped/overwritten: drop cached textures */

/* ---- display ---- */
bool  be_present(const DisplayFB &fb);     /* true if the swapchain accepted the present (including SUBOPTIMAL) */
void  be_set_notification(uint32_t addr, uint32_t value);
void  be_register_visibility(uint32_t buf);

/* ---- shaders ---- */
void  be_build_vertex_input(VertexProgram &vp, const uint8_t *attrs, uint32_t attr_count, const uint8_t *streams, uint32_t stream_count);
VkShaderModule be_create_shader(const uint32_t *words, size_t bytes, uint64_t hash, bool fragment);
extern const char *be_shader_dir();
extern const uint32_t g_fallback_vs[], g_fallback_fs[];
extern const size_t g_fallback_vs_size, g_fallback_fs_size;
