/**
 * @file render/gpu_portal_stencil.h
 * @brief Portal marks of the webgpu backend: the stencil of a view gets the region of the
 * sector seen in each pixel, so a batch of a sector draws only through the portals of the sector.
 *
 * Each mark (box_render_portal_mark_t) draws its clipped portal three times, as the
 * portal-room demo of WebGPU-Entities does:
 * - A: where the opaque depth is not in front of it and the stencil holds the region in front
 *   of it, invert BOX_RENDER_STENCIL_MARK.
 * - B: where the mark bit is set, replace the region bits with the region behind it and reset
 *   the depth to the far plane, so what the sectors in front left behind the portal (terrain
 *   over a room dug under it) hides nothing of the sector behind it.
 * - C: where the mark bit is set, clear it.
 */

#ifndef BOX_RENDER_GPU_PORTAL_STENCIL_H
#define BOX_RENDER_GPU_PORTAL_STENCIL_H

#include "gpu.h"
#include "gpu_cull.h"
#include "packet_portal.h"

#ifdef BOX_RENDER_WGPU

#ifdef __cplusplus
extern "C" {
#endif

/** Create the shader and pipeline layout of the portal marks.
 *
 * @param gpu The backend, whose view layout exists
 */
void box_gpu_portal_stencil_init(
    box_gpu_t *gpu);

/** Release the portal marks.
 *
 * @param gpu The backend
 */
void box_gpu_portal_stencil_fini(
    box_gpu_t *gpu);

/** Upload the vertices of the portal marks of a packet, before its views draw.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_portal_stencil_upload(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** How the draws of a batch test the portal regions of the stencil of a view */
typedef struct box_gpu_portal_test_t {
    uint32_t levels;        /**< Bit per level the batch draws in, the same draws again in
                             *   each; 0 when the view sees none of its sectors, so it does not
                             *   draw */
    bool tested;            /**< Its draws pass only where the stencil holds the region of its
                             *   sector: Equal under BOX_RENDER_STENCIL_REGION */
    uint32_t ref;           /**< Stencil reference of its draws: the region of its sector when
                             *   tested, else 0, which the dry test of the sea compares to */
    uint32_t regions;       /**< Regions from ref on it draws in, a draw for each: 1, but for
                             *   what a view through a warp cannot tie to one region, which
                             *   draws in each of its own, as the rest is of other views */
} box_gpu_portal_test_t;

/** Open the warp a view is seen through: give the pixels the outer view sees its opening in to the
 * first region of the view, at the far depth. Replaces the pipeline and the vertex buffer at 0.
 *
 * @param gpu The backend
 * @param pass A depth pass over the depth and stencil of the outer view after its last prepass,
 * with the bind group of the view at 0
 * @param v The view, seen through a warp
 */
void box_gpu_portal_stencil_open(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_view_t *v);

/** Close the warp a view was drawn through: give its regions back to the one around the opening,
 * at the depth of the opening, so what the outer view draws next finds a surface there.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame, between two passes
 * @param v The view, seen through a warp
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_portal_stencil_close(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot);

/** Step through the regions a pass that is not of one sector draws in, such as particles, and set
 * the stencil reference to each: those of a view through a warp, a single step without a
 * reference for any other view.
 *
 * @param pass The pass
 * @param v The view
 * @param region The region of the last step, -1 before the first
 * @return Whether there was another
 */
bool box_gpu_portal_stencil_own(
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t *region);

/** Draw the portal marks of one level of a view into the stencil of its pass, after the
 * batches of the levels before it. Replaces the pipeline and the vertex buffer at 0, leaves the
 * stencil reference at 0 when it draws.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, with the bind group of the view at 0
 * @param format The format of the color target of the pass, Undefined for a depth prepass
 * @param packet The packet
 * @param v The view
 * @param level The level whose marks it draws (box_render_portal_mark_t.level)
 * @return Whether a mark was drawn
 */
bool box_gpu_portal_stencil_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t level);

/** Get the stencil face of a pipeline that draws only where the stencil holds the portal
 * region of its reference: Equal, nothing written. The pipeline masks the reads with
 * BOX_RENDER_STENCIL_REGION, or with the dry bit too for water of the outdoors.
 *
 * @return The face
 */
WGPUStencilFaceState box_gpu_portal_stencil_face(void);

/** Get the levels a view draws its batches in: one past the deepest of its marks, 1 for a view
 * without portal regions.
 *
 * @param packet The packet
 * @param v The view
 * @return The levels, at least 1
 */
int32_t box_gpu_portal_stencil_levels(
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Get how the draws of an owner code test the stencil of a view.
 *
 * Without portal regions, or for code 0, a batch draws untested in level 0. A batch of one sector
 * draws in each level of the sector, tested unless it is seen in more than one region, then once
 * in the nearest of its levels. A batch of a portal draws untested in each level of its two
 * sectors, so a mark of a later level that resets the depth behind it does not wipe it.
 *
 * @param packet The packet
 * @param v The view
 * @param owner Owner code of the batch (box_render_batch_t.sector)
 * @return Its levels, whether it is tested and its stencil reference
 */
box_gpu_portal_test_t box_gpu_portal_stencil_test(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    uint32_t owner);

/** Get the regions of a view whose pixels see the outdoors, which the outdoor only draws test
 * one by one: the sky, the star fields, the planet shells and the background.
 *
 * @param v The view
 * @return Bit per region, region 0 for a view without portal regions, 0 when the view does
 * not see the outdoors or is sealed (box_render_view_t.sealed)
 */
uint64_t box_gpu_portal_stencil_outdoors(
    const box_render_view_t *v);

/** Get how each draw of a view tests the portal regions of its stencil
 * (box_gpu_portal_stencil_test), so a pass maps every batch to its level and reference once.
 *
 * The Water whose body is the fog of the view (water_below.c) draws in every region when the eye is
 * lower, as the rooms seen past it are above it; its shader keeps it out of those in front of it.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param cv The cull view of the view
 * @return Per draw of the cull view its test, NULL for a view without portal regions or
 * without draws; the caller frees it
 */
box_gpu_portal_test_t* box_gpu_portal_stencil_tests(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv);

/** Get how a draw of a view tests the portal regions of its stencil.
 *
 * @param tests The tests of the draws of the view (box_gpu_portal_stencil_tests), NULL for a
 * view without portal regions
 * @param i Index of the draw in its cull view
 * @return Its test, untested in level 0 without tests
 */
box_gpu_portal_test_t box_gpu_portal_stencil_of(
    const box_gpu_portal_test_t *tests,
    int32_t i);

/** Record the grass blades of a view that its outdoors sees, tested against the region of the
 * outdoors in a view with portal regions.
 *
 * @param gpu The backend
 * @param pass The pass, with the bind group of the view at 0
 * @param packet The packet
 * @param v The view
 * @param format Format of the color target
 * @param phase Which of the blades it draws, box_gpu_grass_phase_t
 * @return Whether a blade draw was recorded, which replaced the pipeline and group 1
 */
bool box_gpu_portal_stencil_grass(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureFormat format,
    int32_t phase);

/** Step to the next region of the stencil of a view whose pixels see the outdoors and make it
 * the stencil reference of a pass, so an outdoor only draw (sky, star fields, planet shells,
 * background) draws once per such region and nowhere else.
 *
 * A view without portal regions has region 0 only, the region its stencil is cleared to.
 *
 * @param pass The pass
 * @param v The view
 * @param region The region drawn last, -1 before the first; receives the next one
 * @return Whether there is a next region
 */
bool box_gpu_portal_stencil_next(
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t *region);

#ifdef __cplusplus
}
#endif

#endif

#endif
