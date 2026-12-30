/**
 * @file render/gpu_draw.c
 * @brief The view uniforms and the forward pass of the webgpu backend.
 *
 * Every view renders in order into the color texture of its target with a depth buffer cleared
 * to 0 and compared with greater (reversed Z), drawing its batches indirectly. A view that culls
 * by occlusion draws twice: what its early cull phase kept, then what its late phase kept.
 *
 * A lit view first draws its opaque meshes depth only (a prepass, early and late around the Hi-Z
 * build with occlusion), then shades them once per pixel with compare Equal and no depth writes,
 * the same instances placed by one function of mesh.wgsl with an invariant clip position.
 */

#include "gpu_forward.h"
#include "gpu_atmosphere.h"
#include "gpu_bake.h"
#include "gpu_batch.h"
#include "gpu_bundle.h"
#include "gpu_cull.h"
#include "gpu_debug.h"
#include "gpu_display.h"
#include "gpu_draw.h"
#include "packet_material.h"
#include "packet_water.h"
#include "gpu_effects.h"
#include "gpu_fog_volume.h"
#include "gpu_grass.h"
#include "gpu_history.h"
#include "gpu_light.h"
#include "gpu_outline.h"
#include "gpu_material.h"
#include "gpu_particle.h"
#include "gpu_planar.h"
#include "reflect.h"
#include "gpu_shadow.h"
#include "gpu_terrain.h"
#include "gpu_transmission.h"
#include "gpu_water.h"
#include "gpu_portal_stencil.h"
#include "../portal/portal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef BOX_RENDER_WGPU

/** Get the layouts of the forward pass: the view, a material group, the instance streams and
 * the probe volume.
 *
 * @param gpu The backend
 * @param material Layout of group 1, material_layout or the blend_layout of the texture_blend
 * variant
 * @return The layouts
 */
static const box_gpu_layout_t* box_gpu_mesh_layout(
    box_gpu_t *gpu,
    WGPUBindGroupLayout material)
{
    WGPUBindGroupLayout groups[4] = {
        gpu->view_layout, material, gpu->instance_layout, gpu->probe_volumes->layout
    };

    return box_gpu_layout_get(gpu, groups, 4);
}

void box_gpu_draw_init(
    box_gpu_t *gpu)
{
    box_gpu_bundles_init(gpu);
    box_gpu_cull_init(gpu);
    box_gpu_volume_init(gpu);
    box_gpu_reflect_init(gpu);
    box_gpu_environment_init(gpu);
    gpu->view_layout = box_gpu_light_layout(gpu);
    gpu->mesh_layout = box_gpu_mesh_layout(gpu, gpu->material_layout);
    gpu->blend_mesh_layout = box_gpu_mesh_layout(gpu, gpu->blend_layout);
    gpu->prepass_empty_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 0 });
    gpu->prepass_empty = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->prepass_empty_layout,
        .entryCount = 0
    });
    box_gpu_resources_init(gpu);
    ecs_map_init(&gpu->forward, NULL);
    ecs_map_init(&gpu->forward_previous, NULL);
    ecs_map_init(&gpu->forward_prewarmed, NULL);
    ecs_vec_init_t(NULL, &gpu->view_data, uint8_t, 0);
    ecs_vec_init_t(NULL, &gpu->lenses, box_gpu_lens_t, 0);
    ecs_vec_init_t(NULL, &gpu->view_unfogged, int32_t, 0);
    box_gpu_copy_init(gpu);
    box_gpu_light_init(gpu);
    box_gpu_cookie_init(gpu);
    box_gpu_shadow_init(gpu);
    box_gpu_effects_init(gpu);
    box_gpu_gtao_init(gpu);
    box_gpu_ground_init(gpu);
    box_gpu_history_init(gpu);
    box_gpu_transmission_init(gpu);
    box_gpu_portal_stencil_init(gpu);
    box_gpu_atmosphere_init(gpu);
    box_gpu_particles_init(gpu);
    box_gpu_water_fields_init(gpu);
    box_gpu_fog_volumes_init(gpu);
    box_gpu_star_fields_init(gpu);
    box_gpu_height_fog_init(gpu);
    box_gpu_planets_init(gpu);
    box_gpu_debug_init(gpu);
    box_gpu_outline_init(gpu);
    box_gpu_planar_init(gpu);
}

void box_gpu_forward_reset(
    box_gpu_t *gpu,
    bool keep)
{
    ecs_map_iter_t it;
    if (!ecs_map_is_init(&gpu->forward)) {
        goto done;
    }

    it = ecs_map_iter(&gpu->forward_previous);
    while (!keep && ecs_map_next(&it)) {
        box_gpu_pipeline_release(ecs_map_ptr(&it));
    }

    if (!keep) {
        ecs_map_clear(&gpu->forward_previous);
    }

    it = ecs_map_iter(&gpu->forward);
    while (ecs_map_next(&it)) {
        box_gpu_pipeline_t *p = ecs_map_ptr(&it);
        if (keep && box_gpu_pipeline_render(p)) {
            ecs_map_val_t *previous = ecs_map_ensure(&gpu->forward_previous, ecs_map_key(&it));
            box_gpu_pipeline_release((box_gpu_pipeline_t*)(uintptr_t)*previous);
            *previous = (ecs_map_val_t)(uintptr_t)p;
        } else {
            box_gpu_pipeline_release(p);
        }
    }

    ecs_map_clear(&gpu->forward);
    ecs_map_clear(&gpu->forward_prewarmed);
done:
    return;
}

void box_gpu_draw_fini(
    box_gpu_t *gpu)
{
    box_gpu_bundles_fini(gpu);
    box_gpu_resources_fini(gpu);
    box_gpu_copy_fini(gpu);
    ecs_vec_fini_t(NULL, &gpu->view_data, uint8_t);
    ecs_vec_fini_t(NULL, &gpu->lenses, box_gpu_lens_t);
    ecs_vec_fini_t(NULL, &gpu->view_unfogged, int32_t);
    box_gpu_forward_reset(gpu, false);
    box_gpu_batches_fini(gpu);
    ecs_map_fini(&gpu->forward);
    ecs_map_fini(&gpu->forward_previous);
    ecs_map_fini(&gpu->forward_prewarmed);
    box_gpu_light_fini(gpu);
    box_gpu_cookie_fini(gpu);
    box_gpu_shadow_fini(gpu);
    box_gpu_cull_fini(gpu);
    box_gpu_bake_fini(gpu);
    box_gpu_volume_fini(gpu);
    box_gpu_reflect_fini(gpu);
    box_gpu_environment_fini(gpu);
    box_gpu_effects_fini(gpu);
    box_gpu_gtao_fini(gpu);
    box_gpu_ground_fini(gpu);
    box_gpu_history_fini(gpu);
    box_gpu_transmission_fini(gpu);
    box_gpu_portal_stencil_fini(gpu);
    box_gpu_atmosphere_fini(gpu);
    box_gpu_particles_fini(gpu);
    box_gpu_water_fields_fini(gpu);
    box_gpu_fog_volumes_fini(gpu);
    box_gpu_star_fields_fini(gpu);
    box_gpu_height_fog_fini(gpu);
    box_gpu_planets_fini(gpu);
    box_gpu_debug_fini(gpu);
    box_gpu_outline_fini(gpu);
    box_gpu_planar_fini(gpu);
    BOX_GPU_RELEASE(gpu->view_buffer, wgpuBufferRelease);
    gpu->mesh_layout = NULL;
    gpu->blend_mesh_layout = NULL;
    BOX_GPU_RELEASE(gpu->prepass_empty, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(gpu->prepass_empty_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->view_layout, wgpuBindGroupLayoutRelease);
}

/** Make the view buffer hold the uniforms of a number of views.
 *
 * @param gpu The backend
 * @param count Views of the target
 */
static void box_gpu_view_reserve(
    box_gpu_t *gpu,
    int32_t count)
{
    int32_t capacity = gpu->view_capacity ? gpu->view_capacity : 4;
    if (gpu->view_buffer && count <= gpu->view_capacity) {
        goto done;
    }

    while (capacity < count) {
        capacity *= 2;
    }

    BOX_GPU_RELEASE(gpu->view_buffer, wgpuBufferRelease);

    gpu->view_capacity = capacity;
    gpu->view_buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)capacity * BOX_GPU_VIEW_STRIDE
    });
done:
    return;
}

/** Get a plane in framebuffer space, so a fragment stage can test its position against it.
 *
 * @param v The view
 * @param proj Its projection
 * @param u Its uniforms, their viewport set
 * @param near_clip The plane, relative to the render origin
 * @param out Receives the plane in framebuffer space
 */
static void box_gpu_view_cut_plane(
    const box_render_view_t *v,
    mat4 proj,
    const box_gpu_view_uniforms_t *u,
    const vec4 near_clip,
    vec4 out)
{
    mat4 inv;
    vec4 plane, clip;
    int32_t i;

    for (i = 0; i < 4; i ++) {
        plane[i] = glm_vec4_dot(ECS_CONST_CAST(float*, v->camera_transform[i]),
            ECS_CONST_CAST(float*, near_clip));
    }

    glm_mat4_inv(proj, inv);
    for (i = 0; i < 4; i ++) {
        clip[i] = glm_vec4_dot(inv[i], plane);
    }

    out[0] = 2.0f * u->viewport[2] * clip[0];
    out[1] = -2.0f * u->viewport[3] * clip[1];
    out[2] = clip[2];
    out[3] = clip[3] - clip[0] + clip[1];
}

/** Get the pixels a box covers in a view.
 *
 * @param u The uniforms of the view, their view_proj and viewport set
 * @param box Its smallest and largest corner, relative to the render origin
 * @param out Receives left, top, right and bottom: the whole view when a corner lies behind it
 */
static void box_gpu_view_rect(
    const box_gpu_view_uniforms_t *u,
    const vec3 box[2],
    vec4 out)
{
    bool behind = false;
    int32_t i;

    glm_vec4_copy((vec4){ FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX }, out);
    for (i = 0; i < 8; i ++) {
        vec4 at = { box[i & 1][0], box[(i >> 1) & 1][1], box[i >> 2][2], 1 }, clip;

        glm_mat4_mulv(ECS_CONST_CAST(vec4*, u->view_proj), at, clip);
        if (clip[3] <= 0.0f) {
            behind = true;
        } else {
            float x = (clip[0] / clip[3] * 0.5f + 0.5f) * u->viewport[0];
            float y = (0.5f - clip[1] / clip[3] * 0.5f) * u->viewport[1];

            out[0] = fminf(out[0], x);
            out[1] = fminf(out[1], y);
            out[2] = fmaxf(out[2], x);
            out[3] = fmaxf(out[3], y);
        }
    }

    if (behind) {
        glm_vec4_copy((vec4){ 0, 0, u->viewport[0], u->viewport[1] }, out);
    }
}

/** Get the near clip of a view through a warp in framebuffer space (view_cut of view.wgsl), and
 * where a body that passes the warp moves it.
 *
 * @param v The view
 * @param proj Its projection
 * @param u Its uniforms, their view_proj and viewport set, whose cut and spill are set
 */
static void box_gpu_view_cut(
    const box_render_view_t *v,
    mat4 proj,
    box_gpu_view_uniforms_t *u)
{
    if (v->outer) {
        box_gpu_view_cut_plane(v, proj, u, v->near_clip, u->cut);
    }

    if (v->outer && v->near_spill > 0.0f) {
        vec4 later;

        glm_vec4_copy(ECS_CONST_CAST(float*, v->near_clip), later);
        later[3] += v->near_spill;
        box_gpu_view_cut_plane(v, proj, u, later, u->spill_cut);
        box_gpu_view_rect(u, v->spill_box, u->spill_rect);
    }
}

/** Get the view of its own a view is drawn in.
 *
 * @param packet The packet
 * @param v The view
 * @return The view, or the outermost one of a view through a warp, whose effects run on it too
 */
static const box_render_view_t* box_gpu_view_own(
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    while (v->outer) {
        v = ecs_vec_get_t(&packet->views, box_render_view_t, v->outer - 1);
    }

    return v;
}

/** Write the uniforms of the views a target renders into the view buffer, then those of their
 * planar reflections after them (box_gpu_planar_add), then the copies of the views with fog
 * volumes whose blended draws are not fogged (box_gpu_fog_volumes_unfogged_write).
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param frame The target of the packet
 * @return The number of views the target renders
 */
static int32_t box_gpu_view_write(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame)
{
    int32_t i, result = 0, extra = 0, unfogged = 0, slot = 0;
    int32_t count = ecs_vec_count(&packet->views);
    ecs_vec_set_count_t(NULL, &gpu->view_data, uint8_t, count * BOX_GPU_VIEW_STRIDE);
    ecs_vec_clear(&gpu->lights->sector_views);
    box_gpu_bundles_frame(gpu);
    box_gpu_cull_begin(gpu, t, packet);
    box_gpu_particles_cull_begin(gpu);
    box_gpu_planar_begin(gpu);
    box_gpu_shadow_begin(gpu, packet->frame);
    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (!box_render_target_has_view(frame, v)) {
            continue;
        }

        box_gpu_view_uniforms_t *u = (box_gpu_view_uniforms_t*)ecs_vec_get_t(
            &gpu->view_data, uint8_t, result * BOX_GPU_VIEW_STRIDE);
        mat4 proj;
        ecs_os_memset_t(u, 0, box_gpu_view_uniforms_t);
        box_camera_projection(&v->camera_data,
            (float)t->desc.point_width, (float)t->desc.point_height, proj);
        glm_mat4_mul(proj, ECS_CONST_CAST(vec4*, v->view_matrix), u->view_proj);
        glm_mat4_inv(u->view_proj, u->inv_view_proj);
        glm_vec3_copy(ECS_CONST_CAST(float*, v->camera_transform[3]), u->camera);
        u->camera[3] = 1;
        u->viewport[0] = (float)t->desc.render_width;
        u->viewport[1] = (float)t->desc.render_height;
        u->viewport[2] = 1.0f / (float)(t->desc.render_width > 0 ? t->desc.render_width : 1);
        u->viewport[3] = 1.0f / (float)(t->desc.render_height > 0 ? t->desc.render_height : 1);
        box_gpu_history_uniforms(gpu, t, packet, v, proj, u);
        box_gpu_light_uniforms(gpu, v, proj, u);
        u->reflection[3] = t->desc.texture ? 1u : 0u;
        box_gpu_lens_t *lens = box_gpu_lens_write(gpu, t, v, result);
        box_gpu_lens_shadow_plane(lens->view, u->shadow_plane);
        box_gpu_shadow_uniforms(gpu, packet, v, lens->proj, result, u);
        box_gpu_atlas_uniforms(gpu, v, u);
        box_gpu_atmosphere_uniforms(gpu, v, u);
        box_gpu_environment_uniforms(gpu, v, u);
        box_gpu_cookie_uniforms(gpu, v, u);
        box_gpu_water_fields_uniforms(gpu, v, u);
        box_gpu_fog_volumes_uniforms(gpu, t, v, u);
        box_gpu_display_uniforms(gpu, packet, box_gpu_view_own(packet, v), u);
        box_gpu_view_cut(v, proj, u);
        glm_vec4_copy(ECS_CONST_CAST(float*, v->water_clip), u->water_clip);
        box_gpu_height_fog_uniforms(gpu, v, u);
        box_gpu_ground_uniforms(gpu, v->scene, packet->origin, u);
        box_gpu_origin_split(packet->origin, u->origin);
        box_gpu_cull_add(gpu, t, packet, i, result, lens, u);
        *ecs_vec_append_t(NULL, &gpu->lights->sector_views, const box_render_view_t*) = v;
        box_gpu_particles_cull_add(gpu, packet, v, NULL, result, lens->view_proj,
            lens->proj[1][1] * (float)t->desc.render_height * 0.5f);
        result ++;
    }

    for (i = 0; i < count && result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (!box_render_target_has_view(frame, v)) {
            continue;
        }

        extra += box_gpu_planar_add(gpu, t, packet, i, slot,
            (const box_gpu_view_uniforms_t*)ecs_vec_get_t(
                &gpu->view_data, uint8_t, slot * BOX_GPU_VIEW_STRIDE),
            result + extra);
        slot ++;
    }

    if (extra) {
        ecs_vec_set_count_t(NULL, &gpu->view_data, uint8_t,
            (result + extra) * BOX_GPU_VIEW_STRIDE);
        box_gpu_planar_uniforms(gpu, ecs_vec_first(&gpu->view_data));
    }

    unfogged = box_gpu_fog_volumes_unfogged_write(gpu, result, result + extra);
    if (result) {
        box_gpu_cull_upload(gpu);
        box_gpu_particles_cull_upload(gpu);
        box_gpu_shadow_upload(gpu);
        box_gpu_view_reserve(gpu, result + extra + unfogged);
        box_gpu_queue_write_buffer(gpu->queue, gpu->view_buffer, 0,
            ecs_vec_first(&gpu->view_data),
            (size_t)(result + extra + unfogged) * BOX_GPU_VIEW_STRIDE);
        box_gpu_light_sectors(gpu, packet);
    }

    return result;
}

/** Record the star fields of a view once per region of its stencil that sees the outdoors.
 *
 * @param gpu The backend
 * @param pass The pass
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @return Whether a star field was drawn, which replaced the pipeline and groups
 */
static bool box_gpu_draw_stars(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    bool result = false;
    int32_t region = -1;

    while (box_gpu_portal_stencil_next(pass, v, &region)) {
        result = box_gpu_star_fields_draw(gpu, pass, format, packet, v) || result;
    }

    return result;
}

/** Record the sky of a view in a pass of a phase that draws the background, then bind the
 * groups of the forward pass again, which the sky pipeline does not share.
 *
 * @param gpu The backend
 * @param t The target
 * @param pass The render pass of the view
 * @param format The format of the color target
 * @param v The view
 * @param group The bind group of the view
 * @param offset Offset of the uniforms of the view in the view buffer
 * @return Whether the sky was drawn, so the pipeline and material bound before are not
 */
static bool box_gpu_draw_sky(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    WGPUBindGroup group,
    uint32_t offset)
{
    bool result = false;
    int32_t region = -1;
    while (box_gpu_portal_stencil_next(pass, v, &region)) {
        result = box_gpu_atmosphere_draw_sky(gpu, t, pass, format, v) || result;
    }

    if (result) {
        box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
        box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    return result;
}

/** The render pass of a view the batches record into, which soft particles, fog volumes, planet
 * shells and the snapshots of transmission split. Once nothing that draws later writes the depth
 * the passes after a split keep it read only, so they can all sample it without splitting again */
typedef struct box_gpu_view_pass_t {
    WGPURenderPassEncoder pass;     /**< The pass being recorded */
    WGPUCommandEncoder encoder;     /**< Encoder of the frame */
    WGPUTextureView color;          /**< Color attachment of the pass */
    WGPUTextureView depth;          /**< Depth and stencil attachment */
    WGPUTextureView depth_sample;   /**< Depth aspect of the attachment, which soft particles,
                                     *   fog volumes and planet shells read */
    WGPUStoreOp depth_store;        /**< Store op of the depth of the passes after the split */
    bool soft;                      /**< The particles draw in a pass of their own that reads
                                     *   the depth instead of writing it */
    bool fog;                       /**< The fog volumes draw in a pass of their own that reads
                                     *   the depth instead of writing it */
    bool planets;                   /**< The planet atmosphere shells draw in a pass of their own
                                     *   that reads the depth instead of writing it */
    box_gpu_snapshot_t *snapshot;   /**< Snapshot the image is copied into before transmissive
                                     *   draws (box_gpu_draw_snapshot), NULL without them */
    WGPUTextureFormat format;       /**< Format of the color attachment */
    int32_t phase;                  /**< Phase of the pass (box_gpu_draw_pass) */
    int32_t snapshots;              /**< Snapshots the pass took, at most
                                     *   BOX_GPU_TRANSMISSION_SNAPSHOTS */
    int32_t plan[BOX_GPU_TRANSMISSION_SNAPSHOTS]; /**< Draws of the view the snapshots are
                                     *   taken before, ascending
                                     *   (box_gpu_transmission_plan) */
    int32_t planned;                /**< Snapshots in plan */
    WGPUTexture depth_texture;      /**< Texture of the depth attachment, which the glass depth
                                     *   copies */
    int32_t front;                  /**< Index of the draw after the last transmissive draw of
                                     *   a view with fog volumes, before which the volumes apply
                                     *   the rays in front of the glass, -1 for none */
    WGPUTextureView glass;          /**< Depth of the nearest transmissive surfaces over the
                                     *   opaque depth, NULL until box_gpu_draw_glass */
    bool read_only;                 /**< The depth of the pass is read only */
    int32_t writes;                 /**< Draw of the view from which on none writes the depth */
} box_gpu_view_pass_t;

/** End the pass of a view, unless it ended, and begin one that continues its image and depth,
 * counted among the forward passes. A pass that writes the depth stores it when a later one may
 * read it.
 *
 * @param gpu The backend
 * @param vp The pass of the view, its pass replaced
 * @param read_only Whether the depth is read only, so the pass can sample it
 */
static void box_gpu_view_pass_continue(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    bool read_only)
{
    WGPURenderPassColorAttachment attachment = {
        .view = vp->color,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassDepthStencilAttachment depth = {
        .view = vp->depth,
        .depthLoadOp = WGPULoadOp_Load,
        .depthStoreOp = vp->soft || vp->fog || vp->planets ||
            (vp->snapshot && vp->snapshots < vp->planned)
            ? WGPUStoreOp_Store
            : vp->depth_store,
        .stencilLoadOp = WGPULoadOp_Load,
        .stencilStoreOp = WGPUStoreOp_Store
    };
    if (read_only) {
        depth.depthLoadOp = WGPULoadOp_Undefined;
        depth.depthStoreOp = WGPUStoreOp_Undefined;
        depth.depthReadOnly = true;
        depth.stencilLoadOp = WGPULoadOp_Undefined;
        depth.stencilStoreOp = WGPUStoreOp_Undefined;
        depth.stencilReadOnly = true;
    }

    WGPURenderPassDescriptor desc = {
        .colorAttachmentCount = 1,
        .colorAttachments = &attachment,
        .depthStencilAttachment = &depth,
        .occlusionQuerySet = vp->snapshot ? box_gpu_transmission_queries(vp->snapshot) : NULL
    };

    if (vp->pass) {
        wgpuRenderPassEncoderEnd(vp->pass);
        wgpuRenderPassEncoderRelease(vp->pass);
    }

    gpu->pending.forward_passes ++;

    vp->pass = box_gpu_render_pass(gpu, vp->encoder, &desc, "forward");
    vp->read_only = read_only;
}

/** Make the pass of a view able to sample its depth, continuing it read only unless it is.
 *
 * @param gpu The backend
 * @param vp The pass of the view, its pass replaced when it writes the depth
 * @return Whether it was replaced
 */
static bool box_gpu_view_pass_read(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp)
{
    bool result = !vp->read_only;
    if (result) {
        box_gpu_view_pass_continue(gpu, vp, true);
    }

    return result;
}

/** Make the pass of a view write its depth again when a draw from one on writes it.
 *
 * @param gpu The backend
 * @param vp The pass of the view, its pass replaced when it is read only and a later draw writes
 * the depth
 * @param next The draw of the view after what the pass drew
 * @return Whether it was replaced
 */
static bool box_gpu_view_pass_write(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    int32_t next)
{
    bool result = vp->read_only && next < vp->writes;
    if (result) {
        box_gpu_view_pass_continue(gpu, vp, false);
    }

    return result;
}

/** Get what a transmissive mesh binds in the glass depth pass.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch
 * @param ctx Unused
 * @param out Receives what the draw binds
 * @return Whether the pass draws the batch
 */
static bool box_gpu_draw_glass_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out)
{
    (void)ctx;
    if (b->transmissive) {
        out->pipeline = box_gpu_prepass_pipeline(gpu, b, WGPUTextureFormat_Undefined,
            false);
        out->material = box_gpu_forward_group(gpu, packet, b);
    }

    return b->transmissive;
}

/** Get what a mesh drawn without a depth prepass binds when it draws into the depth of the
 * receiver masks of its view.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch
 * @param ctx Unused
 * @param out Receives what the draw binds
 * @return Whether the batch draws into that depth
 */
static bool box_gpu_draw_receivers_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out)
{
    bool result = box_render_is_mesh(b->pipeline) && !box_gpu_prepass_draws(b);
    (void)ctx;
    if (result) {
        out->pipeline = box_gpu_prepass_pipeline(gpu, b, WGPUTextureFormat_Undefined,
            BOX_GPU_PREPASS_PLAIN);
        out->material = box_gpu_forward_group(gpu, packet, b);
    }

    return result;
}

/** Record the transmissive draws of a view depth only into the glass depth of its snapshot, a
 * copy of its opaque depth (box_gpu_transmission_glass), so it holds the nearest transmissive
 * surface in front of the opaque depth. Called between two passes, before the fog volumes.
 *
 * The transmissive draws use the depth prepass pipelines of their batches (vs_depth and
 * fs_depth), which write the depth with compare Greater.
 *
 * @param gpu The backend
 * @param vp The pass of the view, whose glass it sets
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
static void box_gpu_draw_glass(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2 };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPUTextureView attachment = NULL;
    vp->glass = box_gpu_transmission_glass(gpu, vp->snapshot, vp->encoder, vp->depth_texture,
        &attachment);
    WGPURenderPassDepthStencilAttachment depth = {
        .view = attachment,
        .depthLoadOp = WGPULoadOp_Load,
        .depthStoreOp = WGPUStoreOp_Store,
        .stencilLoadOp = WGPULoadOp_Load,
        .stencilStoreOp = WGPUStoreOp_Discard
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, vp->encoder,
        &(WGPURenderPassDescriptor){ .depthStencilAttachment = &depth }, "forward glass");
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    gpu->pending.draws += box_gpu_draw_run(gpu, pass, packet, cv, &state,
        box_gpu_draw_glass_resolve, NULL);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

/** Draw the meshes of a view without a depth prepass, its blended ones, depth only into the
 * depth of its receiver masks, so they hold the surfaces in front of its depth too.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @return The depth they drew into, NULL for a view without such meshes
 */
static WGPUTextureView box_gpu_draw_receivers(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2 };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPUTextureView result = NULL, attachment = NULL;
    int32_t i;
    for (i = 0; cv && i < cv->draw_count && !result; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        result = box_render_is_mesh(b->pipeline) && !box_gpu_prepass_draws(b)
            ? t->depth_view : NULL;
    }

    if (!result) {
        goto done;
    }

    result = box_gpu_receivers_depth(gpu,
        (uint32_t)t->desc.render_width, (uint32_t)t->desc.render_height, &attachment);
    WGPURenderPassDepthStencilAttachment depth = {
        .view = attachment,
        .depthLoadOp = WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f,
        .stencilLoadOp = WGPULoadOp_Clear,
        .stencilStoreOp = WGPUStoreOp_Discard
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){ .depthStencilAttachment = &depth }, "receivers depth");
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    box_gpu_capture_begin(gpu, pass, &(box_gpu_capture_desc_t){
        .key = BOX_GPU_DRAW_CAPTURE(BOX_GPU_DRAW_CAPTURE_RECEIVERS, slot, 0, 0),
        .depth = BOX_GPU_DEPTH_FORMAT });
    gpu->pending.draws += box_gpu_draw_run(gpu, pass, packet, cv, &state,
        box_gpu_draw_receivers_resolve, NULL);
    box_gpu_capture_end(gpu);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
done:
    return result;
}

/** Record the planet atmosphere shells of a view, then its fog volumes, then the particles of
 * its scene, then bind the groups of the forward pass again, which their pipelines do not share.
 *
 * A view with planet shells, fog volumes or a soft pool draws them in a pass of their own that
 * samples its depth. The shells haze the blended layers around the ground of a planet, such as
 * clouds, which come before them, but not the others, such as those in front of a planet.
 *
 * The fog volumes of a view with transmissive draws apply only the rays behind the glass
 * (box_gpu_draw_glass), which its snapshot then holds.
 *
 * @param gpu The backend
 * @param t The target
 * @param vp The pass of the view, its pass replaced by a split
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param offset Offset of the uniforms the forward pass binds in the view buffer, those of the
 * view or the copy whose blended draws are not fogged
 * @param next The draw of the view after the particles, the draw count at the end
 * @return Whether the pipeline and material bound before are lost
 */
static bool box_gpu_draw_particles(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    uint32_t offset,
    int32_t next)
{
    bool result = true, rebind = true;
    int32_t own = -1;
    if (!vp->soft && !vp->fog && !vp->planets) {
        result = false;
        while (box_gpu_portal_stencil_own(vp->pass, v, &own)) {
            result = box_gpu_particles_draw(gpu, t, vp->pass, format, v, slot, NULL, false) ||
                result;
        }

        rebind = result;
    } else {
        if (vp->fog && vp->front >= 0) {
            wgpuRenderPassEncoderEnd(vp->pass);
            wgpuRenderPassEncoderRelease(vp->pass);
            vp->pass = NULL;
            box_gpu_draw_glass(gpu, vp, packet, v, group, slot);
            box_gpu_view_pass_continue(gpu, vp, true);
        }

        box_gpu_view_pass_read(gpu, vp);
        box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
        int32_t region = -1;
        while (vp->planets && box_gpu_portal_stencil_next(vp->pass, v, &region)) {
            box_gpu_planets_draw(gpu, vp->pass, format, packet, v, vp->depth_sample);
        }

        while (vp->fog && box_gpu_portal_stencil_own(vp->pass, v, &own)) {
            box_gpu_fog_volumes_draw(gpu, vp->pass, t, format, packet, v, vp->depth_sample,
                vp->glass, BOX_GPU_FOG_SEGMENT_BEHIND);
        }

        own = -1;
        while (box_gpu_portal_stencil_own(vp->pass, v, &own)) {
            box_gpu_particles_draw(gpu, t, vp->pass, format, v, slot, vp->depth_sample, false);
        }

        box_gpu_view_pass_write(gpu, vp, next);
    }

    if (rebind) {
        box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
        box_gpu_pass_bind_group(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    return result;
}

/** Record the particles of ParticleAppearance overlay of a view after everything else it draws,
 * so they show over its 2D shapes. A view with a soft pool draws them in a pass of their own that
 * samples its depth.
 *
 * @param gpu The backend
 * @param t The target
 * @param vp The pass of the view, its pass replaced by a split
 * @param format The format of the color target
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param offset Offset of the uniforms of the view in the view buffer
 */
static void box_gpu_draw_overlay(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    uint32_t offset)
{
    int32_t own = -1;
    if (!box_gpu_particles_overlay(gpu, slot)) {
        goto done;
    }

    if (vp->soft && box_gpu_view_pass_read(gpu, vp)) {
        box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
    }

    while (box_gpu_portal_stencil_own(vp->pass, v, &own)) {
        box_gpu_particles_draw(gpu, t, vp->pass, format, v, slot,
            vp->soft ? vp->depth_sample : NULL, true);
    }

done:
    return;
}

/** End the pass of a view after its last transmissive draw, apply its fog volumes from the
 * camera to the nearest transmissive surface of each pixel that has one in a pass that reads the
 * depth, then continue in a new pass with the groups of the forward pass bound again.
 *
 * Together with the part behind the glass, which the snapshot holds, every ray is fogged once,
 * so the glass is fogged as an opaque surface at its depth.
 *
 * Blended shapes and particles drawn before it bind the uniforms of the view without its fog
 * grid (box_gpu_fog_volumes_unfogged), so over glass they are fogged once, as the glass behind
 * them; those drawn after it fog themselves at their depth.
 *
 * @param gpu The backend
 * @param t The target
 * @param vp The pass of the view, its pass replaced
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param offset Offset of the uniforms of the view in the view buffer
 * @param next The draw of the view after the fog volumes, the draw count at the end
 */
static void box_gpu_draw_fog_front(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    uint32_t offset,
    int32_t next)
{
    int32_t own = -1;
    box_gpu_view_pass_read(gpu, vp);
    box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
    while (box_gpu_portal_stencil_own(vp->pass, v, &own)) {
        box_gpu_fog_volumes_draw(gpu, vp->pass, t, format, packet, v, vp->depth_sample,
            vp->glass, BOX_GPU_FOG_SEGMENT_FRONT);
    }

    box_gpu_view_pass_write(gpu, vp, next);
    box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
}

/** Draw the transmissive draws a snapshot of a view is taken for, those from its planned draw to
 * the next planned one, into the occlusion query of the snapshot with their probe pipelines
 * (box_gpu_probe_pipeline), so the snapshot is taken only when a fragment of them passes.
 *
 * @param gpu The backend
 * @param vp The pass of the view
 * @param packet The packet
 * @param cv The cull view of the view
 */
static void box_gpu_draw_probe(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv)
{
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2 };
    int32_t i, last = vp->snapshots + 1 < vp->planned
        ? vp->plan[vp->snapshots + 1] : cv->draw_count;
    wgpuRenderPassEncoderBeginOcclusionQuery(vp->pass, (uint32_t)vp->snapshots);
    for (i = vp->plan[vp->snapshots]; i < last; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        WGPURenderPipeline pipeline = b->transmissive && !d->skip
            ? box_gpu_probe_pipeline(gpu, vp->format, b) : NULL;
        if (!pipeline) {
            continue;
        }

        state.late = vp->phase == 2 && b->view == -1;
        gpu->pending.draws += box_gpu_draw_bound(gpu, vp->pass, packet, &state, d,
            &(box_gpu_draw_bind_t){
                .pipeline = pipeline,
                .material = box_gpu_forward_group(gpu, packet, b)
            });
    }

    wgpuRenderPassEncoderEndOcclusionQuery(vp->pass);
}

/** Probe the transmissive draws of the next snapshot of a view (box_gpu_draw_probe), end its
 * pass, take the snapshot on the GPU when a fragment of them passed (box_gpu_transmission_record)
 * and continue in a new pass with the groups of the forward pass bound again.
 *
 * It holds everything the view drew before back to front, 2D shapes, particles, fog volumes and
 * the blended meshes behind the glass. Each snapshot of the frame overwrites the same texture;
 * only the first taken copies the depth, which no blended or transmissive draw writes.
 *
 * @param gpu The backend
 * @param vp The pass of the view, its pass replaced
 * @param packet The packet
 * @param v The view
 * @param cv The cull view of the view
 * @param group The bind group of the view
 * @param offset Offset of the uniforms of the view in the view buffer
 */
static void box_gpu_draw_snapshot(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    WGPUBindGroup group,
    uint32_t offset)
{
    int32_t next = vp->plan[vp->snapshots];
    box_gpu_draw_probe(gpu, vp, packet, cv);
    wgpuRenderPassEncoderEnd(vp->pass);
    wgpuRenderPassEncoderRelease(vp->pass);
    vp->pass = NULL;
    box_gpu_transmission_record(gpu, vp->snapshot, vp->encoder, vp->snapshots);
    vp->snapshots ++;
    box_gpu_view_pass_continue(gpu, vp, next >= vp->writes);
    box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
}

/** Check whether the forward pass of a view without a depth prepass draws a batch level by
 * level (box_gpu_draw_levels): an opaque mesh that is not transmissive.
 *
 * @param b The batch
 * @return Whether it draws in the levels
 */
static bool box_gpu_draw_leveled(
    const box_render_batch_t *b)
{
    return box_gpu_prepass_draws(b) && !b->transmissive;
}

/** Record the opaque meshes of a view with portal regions in the first forward phase of a view
 * without a depth prepass, level by level, the other batches after them (box_gpu_draw_batches).
 *
 * Each level draws its marks, then the meshes of its sectors, each tested against the region of
 * its sector, and in each level of the outdoors the grass blades.
 *
 * @param gpu The backend
 * @param pass The pass, with the bind groups of the view at 0 and 3
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view, which has portal regions
 * @param cv The cull view of the view, NULL without draws
 * @param tests The tests of its draws (box_gpu_draw_tests), NULL without draws
 * @param phase 0 for the only pass of a view without occlusion, 1 for the early pass of one
 * with occlusion
 */
static void box_gpu_draw_levels(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    const box_gpu_portal_test_t *tests,
    int32_t phase)
{
    box_gpu_portal_test_t outdoors = box_gpu_portal_stencil_test(packet, v,
        BOX_SECTOR_OWNER_OUTDOORS);
    int32_t levels = box_gpu_portal_stencil_levels(packet, v);
    bool wired = v->debug.wireframe == WireframeOnly;
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2 };
    int32_t i, level;

    for (level = 0; level < levels; level ++) {
        if (box_gpu_portal_stencil_draw(gpu, pass, format, packet, v, level)) {
            box_gpu_draw_state_reset(&state);
        }

        state.serial = box_gpu_draw_serial(gpu);
        for (i = 0; cv && tests && i < cv->draw_count; i ++) {
            const box_gpu_cull_draw_t *d = ecs_vec_get_t(
                &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
            const box_render_batch_t *b = ecs_vec_get_t(
                &packet->batches, box_render_batch_t, d->batch);
            const box_gpu_portal_test_t *test = &tests[i];
            bool here = test->levels & (1u << level);
            if (!box_gpu_draw_leveled(b) || !here || d->skip || wired) {
                continue;
            }

            WGPURenderPipeline pipeline = box_gpu_forward_pipeline_tested(gpu, format, b,
                false, false, test->tested);
            if (!pipeline) {
                continue;
            }

            wgpuRenderPassEncoderSetStencilReference(pass, test->ref);
            gpu->pending.draws += box_gpu_draw_bound(gpu, pass, packet, &state, d,
                &(box_gpu_draw_bind_t){
                    .pipeline = pipeline,
                    .material = box_gpu_forward_group(gpu, packet, b),
                    .kind = box_gpu_draw_kind(b, false),
                    .pooled = box_gpu_cull_pooled(d)
                        ? box_gpu_forward_pipeline_pooled(gpu, format, b, false, test->tested)
                        : NULL
                });
        }

        bool blades = outdoors.levels & (1u << level);
        if (blades && box_gpu_portal_stencil_grass(gpu, pass, packet, v, format,
            phase == 1 ? BOX_GPU_GRASS_EARLY : BOX_GPU_GRASS_ALL))
        {
            box_gpu_draw_state_reset(&state);
        }
    }
}

/** Record the fogs of the background of a view, in the order a surface takes them: that of the
 * sectors it is seen through, then the height fog, once per region of a view through a warp.
 *
 * @param gpu The backend
 * @param pass The render pass of the view
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @return Whether the background was fogged, which replaced the pipeline
 */
static bool box_gpu_draw_background_fog(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot)
{
    bool result = box_gpu_sector_fog_draw(gpu, pass, format, packet, v);
    int32_t own = -1;
    while (box_gpu_portal_stencil_own(pass, v, &own)) {
        result = box_gpu_height_fog_draw(gpu, pass, format, v, slot) || result;
    }

    return result;
}

/** Find the draws of a view in a phase that may write the depth, those drawn with a forward
 * pipeline that writes it (box_gpu_forward_writes_depth).
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param cv The cull view of the view
 * @param phase The phase of the pass (box_gpu_draw_batches)
 * @return The draw after the last one that may write the depth, 0 for none
 */
static int32_t box_gpu_draw_writes(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    int32_t phase)
{
    bool wired = v->debug.wireframe == WireframeOnly;
    int32_t result = cv ? cv->draw_count : 0;
    for (; result > 0; result --) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + result - 1);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        bool mesh = box_render_is_mesh(b->pipeline);
        if (!d->skip && (phase != 1 || (mesh && b->view == -1)) && !(wired && mesh) &&
            box_gpu_forward_writes_depth(gpu, b, phase == 3))
        {
            break;
        }
    }

    return result;
}

/** Get the draws a forward pass of a view records first that only draw opaque meshes, before
 * its first draw of another kind, its first transmission snapshot and its fog volumes in front,
 * which its draw capture records.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param vp The pass of the view, with its snapshot plan and the draw its fog volumes precede
 * @param cv The cull view of the view, NULL for none
 * @return The draws
 */
static int32_t box_gpu_draw_meshes(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_view_pass_t *vp,
    const box_gpu_cull_view_t *cv)
{
    int32_t result = 0, count = cv ? cv->draw_count : 0;
    for (; result < count; result ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + result);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        if (b->view != -1 || !box_render_is_mesh(b->pipeline) || result == vp->front ||
            (vp->planned && result == vp->plan[0]))
        {
            break;
        }
    }

    return result;
}

/** Record the indirect draws of the batches a view renders in a pass, in packet order.
 *
 * After the 3D meshes shared by every view come the sky and star fields of a view, the blended
 * layers around the ground of a planet (box_render_batch_t.atmosphere), its planet shells, fog
 * volumes and particles, then its 2D shapes and blended draws, then its overlay particles.
 *
 * After a depth prepass the opaque meshes draw once with the Equal pipelines and the early
 * arguments, which the late phase of occlusion appends to: what both prepasses drew. A
 * view with WireframeOnly draws none of its mesh batches: its debug pass wires them instead.
 *
 * @param gpu The backend
 * @param t The target
 * @param vp The render pass of the view, which the fog volumes and particles may split, and its
 * snapshot, taken right before the first transmissive draw and again before a later one that
 * overlaps the draws since the last one, BOX_GPU_TRANSMISSION_SNAPSHOTS at most
 * (box_gpu_transmission_plan, box_gpu_draw_snapshot). A view
 * with fog volumes and transmissive draws applies the rays behind the glass before the snapshot
 * and those in front of it after the last transmissive draw (box_gpu_draw_fog_front)
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param phase 0 for every draw of a view without occlusion, 1 for the opaque meshes of the
 * early phase, 2 for what the late phase kept, the 2D shapes and the blended draws, 3 for every
 * draw of a view after its depth prepasses. A view with portal regions draws without a capture, as
 * no bundle sets the stencil reference, and only the batches
 * of the sectors it sees, those of one sector tested against its region, the Equal draws of phase 3
 * too, as a sector at the place of another has the same depths; phase 0 and 1 draw the opaque
 * meshes level by level first (box_gpu_draw_levels)
 */
static void box_gpu_draw_batches(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    int32_t phase)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2,
        .serial = box_gpu_draw_serial(gpu) };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    uint32_t fogged = offset;
    bool sky = phase == 1 || !box_gpu_atmosphere_sky(gpu, v);
    bool stars = phase == 1 || !box_gpu_star_fields_ready(gpu, v);
    bool background = phase == 1;
    bool particles = phase == 1;
    bool wired = v->debug.wireframe == WireframeOnly;
    box_gpu_portal_test_t *tests = box_gpu_portal_stencil_tests(gpu, packet, v, cv);
    bool ordered = v->region_count && phase < 2;
    int32_t i;
    uint32_t r;
    vp->front = -1;
    vp->glass = NULL;
    vp->writes = box_gpu_draw_writes(gpu, packet, v, cv, phase);
    vp->planned = vp->snapshot && phase != 1
        ? box_gpu_transmission_plan(gpu, t, packet, v, cv, vp->plan)
        : 0;
    for (i = 0; vp->fog && vp->snapshot && cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        if (ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch)->transmissive) {
            vp->front = i + 1;
        }
    }

    if (vp->front >= 0) {
        offset = box_gpu_fog_volumes_unfogged(gpu, slot);
        box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
    }

    if (ordered) {
        box_gpu_draw_levels(gpu, vp->pass, format, packet, v, cv, tests, phase);
    }

    int32_t meshes = tests ? 0 : box_gpu_draw_meshes(gpu, packet, vp, cv);
    if (meshes) {
        box_gpu_capture_begin(gpu, vp->pass, &(box_gpu_capture_desc_t){
            .key = BOX_GPU_DRAW_CAPTURE(BOX_GPU_DRAW_CAPTURE_FORWARD, slot, phase, format),
            .color = format,
            .depth = BOX_GPU_DEPTH_FORMAT });
    }

    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        if (i == meshes && box_gpu_capture_end(gpu)) {
            box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
            box_gpu_pass_bind_group(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
            box_gpu_draw_state_reset(&state);
        }

        if (i == vp->front && vp->glass) {
            offset = fogged;
            box_gpu_draw_fog_front(gpu, t, vp, format, packet, v, group, offset, i);
            box_gpu_draw_state_reset(&state);
        }

        box_gpu_portal_test_t test = box_gpu_portal_stencil_of(tests, i);
        WGPURenderPipeline pipeline = box_gpu_forward_pipeline_tested(gpu, format, b,
            phase == 3, false, test.tested);
        bool mesh = b->view == -1 && box_render_is_mesh(b->pipeline);
        if (!sky && !mesh) {
            sky = true;
            if (box_gpu_draw_sky(gpu, t, vp->pass, format, v, group, offset)) {
                box_gpu_draw_state_reset(&state);
            }
        }

        if (!stars && !mesh) {
            stars = true;
            if (box_gpu_draw_stars(gpu, vp->pass, format, packet, v)) {
                box_gpu_draw_state_reset(&state);
            }
        }

        if (!background && !mesh) {
            background = true;
            if (box_gpu_draw_background_fog(gpu, vp->pass, format, packet, v, slot)) {
                box_gpu_draw_state_reset(&state);
            }
        }

        if (!particles && !mesh && !b->atmosphere) {
            particles = true;
            if (box_gpu_draw_particles(gpu, t, vp, format, packet, v, group, slot, offset, i)) {
                box_gpu_draw_state_reset(&state);
            }
        }

        if (vp->snapshots < vp->planned && i == vp->plan[vp->snapshots]) {
            box_gpu_draw_snapshot(gpu, vp, packet, v, cv, group, offset);
            box_gpu_draw_state_reset(&state);
        }

        if (!pipeline || (phase == 1 && !mesh) || (wired && box_render_is_mesh(b->pipeline))) {
            continue;
        }

        if (d->skip || (b->transmissive && phase != 1 &&
            (!vp->snapshot || !box_gpu_probe_pipeline(gpu, format, b))))
        {
            continue;
        }

        if (!test.levels || (ordered && box_gpu_draw_leveled(b))) {
            continue;
        }

        state.late = phase == 2 && mesh;
        for (r = 0; r < test.regions; r ++) {
            if (tests) {
                wgpuRenderPassEncoderSetStencilReference(vp->pass, test.ref + r);
            }

            gpu->pending.draws += box_gpu_draw_bound(gpu, vp->pass, packet, &state, d,
                &(box_gpu_draw_bind_t){
                    .pipeline = pipeline,
                    .material = box_gpu_forward_group(gpu, packet, b),
                    .kind = box_gpu_draw_kind(b, phase == 3),
                    .pooled = box_gpu_cull_pooled(d)
                        ? box_gpu_forward_pipeline_pooled(gpu, format, b, phase == 3,
                            test.tested)
                        : NULL
                });
        }
    }

    if (cv && meshes == cv->draw_count && box_gpu_capture_end(gpu)) {
        box_gpu_pass_bind_group(vp->pass, 0, group, 1, &offset);
        box_gpu_pass_bind_group(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    if (cv && vp->front == cv->draw_count && vp->glass) {
        offset = fogged;
        box_gpu_draw_fog_front(gpu, t, vp, format, packet, v, group, offset, cv->draw_count);
    }

    if (!sky) {
        box_gpu_draw_sky(gpu, t, vp->pass, format, v, group, offset);
    }

    if (!stars) {
        box_gpu_draw_stars(gpu, vp->pass, format, packet, v);
    }

    if (!background) {
        box_gpu_draw_background_fog(gpu, vp->pass, format, packet, v, slot);
    }

    if (!particles) {
        box_gpu_draw_particles(gpu, t, vp, format, packet, v, group, slot, offset,
            cv ? cv->draw_count : 0);
    }

    if (phase != 1) {
        box_gpu_draw_overlay(gpu, t, vp, format, v, group, slot, offset);
    }

    ecs_os_free(tests);
}

/** Record a render pass of a view and its draws of one phase.
 *
 * Counts the pass among the forward passes, and each pass the snapshots of transmission, the
 * fog volumes and soft particles split it into (box_gpu_view_pass_continue).
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param color The texture view the view renders into
 * @param hdr The HDR image of a view with effects, NULL to render into color
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param phase 0 for the only pass, 1 for the early and 2 for the late pass of a view that
 * culls by occlusion, 3 for the forward pass after the depth prepasses, which clears the color
 * and loads their depth
 * @param cleared Whether a view through a warp of the view drew into the color already, so it is
 * kept
 * @param snapshot Snapshot of a view with transmissive draws, which every phase but 1 copies
 * before its transmissive draws (box_gpu_draw_batches), NULL for none
 */
static void box_gpu_draw_pass(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    WGPUTextureView hdr,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    int32_t phase,
    bool cleared,
    box_gpu_snapshot_t *snapshot)
{
    bool clear = (v->clear.enabled || hdr) && phase != 2 && !cleared;
    WGPURenderPassColorAttachment attachment = {
        .view = hdr ? hdr : color,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store,
        .clearValue = {
            box_srgb8_to_linear(v->clear.color.r),
            box_srgb8_to_linear(v->clear.color.g),
            box_srgb8_to_linear(v->clear.color.b),
            (double)v->clear.color.a / 255.0
        }
    };
    if (hdr && !v->clear.enabled) {
        attachment.clearValue = (WGPUColor){0};
    }

    bool fog = phase != 1 && box_gpu_fog_volumes_ready(gpu, v);
    bool planets = phase != 1 && box_gpu_planets_ready(gpu, v);
    box_gpu_view_pass_t vp = {
        .encoder = encoder,
        .color = hdr ? hdr : color,
        .depth = t->depth_attachment,
        .depth_sample = t->depth_view,
        .depth_store = phase == 1 || v->outer || hdr || fog || planets ||
            box_gpu_debug_enabled(v) || box_gpu_outline_enabled(v)
            ? WGPUStoreOp_Store
            : WGPUStoreOp_Discard,
        .soft = phase != 1 && box_gpu_particles_soft(gpu, v),
        .fog = fog,
        .planets = planets,
        .snapshot = phase != 1 ? snapshot : NULL,
        .format = hdr ? BOX_GPU_HDR_FORMAT : t->format,
        .phase = phase,
        .depth_texture = t->depth
    };
    WGPURenderPassDepthStencilAttachment depth = {
        .view = t->depth_attachment,
        .depthLoadOp = phase < 2 ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .depthStoreOp = vp.soft || vp.snapshot || vp.fog || vp.planets
            ? WGPUStoreOp_Store
            : vp.depth_store,
        .depthClearValue = 0.0f,
        .stencilLoadOp = phase < 2 ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .stencilStoreOp = WGPUStoreOp_Store,
        .stencilClearValue = v->stencil_clear
    };
    WGPURenderPassDescriptor desc = {
        .colorAttachmentCount = 1,
        .colorAttachments = &attachment,
        .depthStencilAttachment = &depth,
        .occlusionQuerySet = vp.snapshot ? box_gpu_transmission_queries(vp.snapshot) : NULL
    };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPUTextureFormat format = vp.format;
    vp.pass = box_gpu_render_pass(gpu, encoder, &desc, "forward");
    gpu->pending.forward_passes ++;
    if (phase == 3) {
        int32_t region = -1;
        while (box_gpu_portal_stencil_next(vp.pass, v, &region)) {
            box_gpu_environment_draw_background(gpu, vp.pass, format, v, offset);
        }
    } else if (phase != 2) {
        box_gpu_environment_draw_background(gpu, vp.pass, format, v, offset);
    }

    box_gpu_pass_bind_group(vp.pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(vp.pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    if (!v->region_count || phase >= 2) {
        box_gpu_portal_stencil_grass(gpu, vp.pass, packet, v, format,
            phase == 1 ? BOX_GPU_GRASS_EARLY : phase == 2 ? BOX_GPU_GRASS_LATE
                : BOX_GPU_GRASS_ALL);
    }

    box_gpu_draw_batches(gpu, t, &vp, format, packet, v, group, slot, phase);
    wgpuRenderPassEncoderEnd(vp.pass);
    wgpuRenderPassEncoderRelease(vp.pass);
}

/** The images a view and the views through its warps draw into */
typedef struct box_gpu_draw_image_t {
    WGPUTextureView color;          /**< The color target */
    WGPUTextureView hdr;            /**< The HDR image of a view with effects, NULL for color */
    WGPUTexture source;             /**< Texture of the one they draw into */
    WGPUTextureFormat format;       /**< Its format */
    bool cleared;                   /**< One of them drew into it in this frame */
} box_gpu_draw_image_t;

/** A view of a target while it is drawn */
typedef struct box_gpu_draw_view_t {
    const box_render_view_t *v;     /**< The view, NULL when the target does not render it */
    int32_t index;                  /**< Its index in the packet */
    int32_t slot;                   /**< Its slot in the view buffer */
    int32_t own;                    /**< Index of the view of its own it is drawn in
                                     *   (box_gpu_view_own) */
    bool occludes;                  /**< It culls by occlusion */
    bool prepasses;                 /**< It draws a depth prepass */
    bool masked;                    /**< Its shadow casters are culled by what receives them */
    WGPUBindGroup group;            /**< Its bind group */
    box_gpu_snapshot_t *snapshot;   /**< Its snapshot, NULL without transmissive draws */
} box_gpu_draw_view_t;

/** Record what a view needs before it draws and make its bind group.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param image The images it draws into
 * @param through Whether it is seen through a warp or sees through one, which both need its
 * depth before its colors
 * @param ao The ambient occlusion a view through a warp shares with the view of its own it is drawn
 * in, NULL for none
 * @param d The view, whose group, snapshot and flags are set
 * @return The ambient occlusion it samples, NULL for none
 */
static WGPUTextureView box_gpu_draw_view_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_gpu_draw_image_t *image,
    bool through,
    WGPUTextureView ao,
    box_gpu_draw_view_t *d)
{
    const box_render_view_t *v = d->v;
    box_gpu_view_state_t *state = box_gpu_view_state(gpu, t, v);
    box_gpu_display_copy(gpu, t, encoder, packet, box_gpu_view_own(packet, v), d->slot);
    box_gpu_atmosphere_view(gpu, t, encoder, packet, v);
    box_gpu_height_fog_record(gpu, t, encoder, packet, v, d->slot);
    box_gpu_light_cluster(gpu, t, encoder, v, d->slot, &state->cluster_group);
    d->occludes = box_gpu_cull_occludes(gpu, d->slot);
    d->prepasses = through || box_gpu_draw_prepasses(gpu, packet, v, d->slot);
    d->masked = d->prepasses && box_gpu_cull_masked(gpu, d->slot);
    box_gpu_cull_record(gpu, encoder, d->slot);
    box_gpu_particles_cull_record(gpu, encoder, d->slot);
    box_gpu_grass_record(gpu, encoder, packet, v, d->slot);

    if (!d->masked) {
        box_gpu_shadow_render(gpu, encoder, packet, d->index, d->slot, false);
    }

    box_gpu_planar_render(gpu, t, encoder, packet, v, d->slot);
    box_gpu_draw_prewarm(gpu, image->format, v, through || (v->lights.enabled &&
        (v->features & BOX_RENDER_FEATURE_DEPTH_PREPASS) &&
        box_camera_has_depth(&v->camera_data)));
    if (!v->outer) {
        ao = d->prepasses ? box_gpu_gtao_begin(gpu, t, packet, v) : NULL;
    }

    d->snapshot = v->debug.wireframe == WireframeOnly ? NULL :
        box_gpu_transmission_begin(gpu, t, packet, d->slot, image->source, image->format);
    d->group = box_gpu_light_group(gpu, t, v, &state->group, ao, d->snapshot);
    box_gpu_terrain_bake(gpu, encoder, packet, v, d->group, d->slot,
        (uint32_t)t->desc.render_width, (uint32_t)t->desc.render_height);
    box_gpu_fog_volumes_inject(gpu, t, encoder, packet, v, d->group, d->slot);

    return ao;
}

/** Record the depth prepasses of a view, and what is culled and shadowed by them.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param d The view
 */
static void box_gpu_draw_view_depth(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_gpu_draw_view_t *d)
{
    const box_render_view_t *v = d->v;
    box_gpu_draw_prepass(gpu, t, encoder, packet, v, d->group, d->slot, false);
    if (d->occludes) {
        box_gpu_cull_record_hiz(gpu, encoder, t->depth_view, d->slot);
        if (d->masked) {
            box_gpu_cull_record_casters(gpu, encoder, t->depth_view,
                box_gpu_draw_receivers(gpu, t, encoder, packet, v, d->group, d->slot),
                (uint32_t)t->desc.render_width, (uint32_t)t->desc.render_height, d->slot);
        }

        box_gpu_cull_record_late(gpu, encoder, d->slot);
        box_gpu_grass_record_late(gpu, encoder, packet, v, d->slot);
        box_gpu_draw_prepass(gpu, t, encoder, packet, v, d->group, d->slot, true);
    }

    if (d->masked) {
        box_gpu_shadow_render(gpu, encoder, packet, d->index, d->slot, true);
    }
}

/** Record the forward pass of a view, or both of one that culls by occlusion without a prepass.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param image The images it draws into
 * @param d The view
 */
static void box_gpu_draw_view_forward(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    box_gpu_draw_image_t *image,
    const box_gpu_draw_view_t *d)
{
    const box_render_view_t *v = d->v;
    box_gpu_draw_pass(gpu, t, encoder, image->color, image->hdr, packet, v, d->group, d->slot,
        d->prepasses ? 3 : d->occludes ? 1 : 0, image->cleared, d->snapshot);
    if (d->occludes && !d->prepasses) {
        box_gpu_cull_record_hiz(gpu, encoder, t->depth_view, d->slot);
        box_gpu_cull_record_late(gpu, encoder, d->slot);
        box_gpu_grass_record_late(gpu, encoder, packet, v, d->slot);
        box_gpu_draw_pass(gpu, t, encoder, image->color, image->hdr, packet, v, d->group,
            d->slot, 2, false, d->snapshot);
    }

    image->cleared = true;
    box_gpu_terrain_cache_feedback(gpu, encoder, packet, d->group, d->slot, t->depth_view,
        (uint32_t)t->desc.render_width, (uint32_t)t->desc.render_height);
}

/** Record a view of its own with the views through its warps.
 *
 * The depth of the view comes first, then that of each view through a warp, an outer one before
 * the ones seen in it: it opens its warp in the depth and the stencil of the view.
 *
 * The colors come the other way around: each view through a warp draws and closes its warp again,
 * so the view it is seen in finds a surface at the opening.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param image The images it draws into
 * @param views The views of the packet
 * @param count Their count
 * @param d The view, one of them
 */
static void box_gpu_draw_view(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    box_gpu_draw_image_t *image,
    box_gpu_draw_view_t *views,
    int32_t count,
    box_gpu_draw_view_t *d)
{
    bool through = false;
    WGPUTextureView ao;
    int32_t i;

    for (i = d->index + 1; i < count; i ++) {
        through = through || (views[i].v && views[i].own == d->index);
    }

    ao = box_gpu_draw_view_begin(gpu, t, encoder, packet, image, through, NULL, d);
    if (d->prepasses) {
        box_gpu_draw_view_depth(gpu, t, encoder, packet, d);
    }

    for (i = d->index + 1; through && i < count; i ++) {
        if (views[i].v && views[i].own == d->index) {
            box_gpu_draw_view_begin(gpu, t, encoder, packet, image, true, ao, &views[i]);
            box_gpu_draw_view_depth(gpu, t, encoder, packet, &views[i]);
        }
    }

    if (ao) {
        box_gpu_gtao_record(gpu, t, encoder, d->v);
    }

    for (i = count - 1; through && i > d->index; i --) {
        if (views[i].v && views[i].own == d->index) {
            box_gpu_draw_view_forward(gpu, t, encoder, packet, image, &views[i]);
            box_gpu_portal_stencil_close(gpu, t, encoder, views[i].v, views[i].group,
                views[i].slot);
        }
    }

    box_gpu_draw_view_forward(gpu, t, encoder, packet, image, d);
}

void box_gpu_draw_views(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    WGPUTexture texture)
{
    int32_t i, slot = 0, count = ecs_vec_count(&packet->views);
    const box_render_view_t *all = ecs_vec_first_t(&packet->views, box_render_view_t);
    box_gpu_draw_view_t *views = NULL;
    box_gpu_cookie_update(gpu, t, packet, frame, encoder);
    if (!box_gpu_view_write(gpu, t, packet, frame)) {
        goto done;
    }

    box_gpu_portal_stencil_upload(gpu, packet);
    views = ecs_os_calloc_n(box_gpu_draw_view_t, count);
    for (i = 0; i < count; i ++) {
        if (box_render_target_has_view(frame, &all[i])) {
            views[i].v = &all[i];
            views[i].index = i;
            views[i].slot = slot ++;
            views[i].own = (int32_t)(box_gpu_view_own(packet, &all[i]) - all);
        }
    }

    for (i = 0; i < count; i ++) {
        box_gpu_draw_view_t *d = &views[i];
        const box_render_view_t *v = d->v;
        if (!v || v->outer) {
            continue;
        }

        WGPUTextureView hdr = box_gpu_effects_begin(gpu, t, packet, v);
        box_gpu_draw_image_t image = {
            .color = color,
            .hdr = hdr,
            .source = hdr ? box_gpu_effects_image(gpu) : texture,
            .format = hdr ? BOX_GPU_HDR_FORMAT : t->format
        };
        box_gpu_draw_view(gpu, t, encoder, packet, &image, views, count, d);

        bool debug = box_gpu_debug_enabled(v);
        box_gpu_fullscreen_t finish = {0};
        if (v->outline.width > 0.0f) {
            finish = box_gpu_outline_prepare(gpu, t, encoder, color, packet, v, d->group,
                d->slot);
        }

        if (hdr) {
            box_gpu_effects_run(gpu, t, encoder, packet, v, d->slot, color,
                debug ? NULL : &finish);
        }

        if (debug) {
            box_gpu_debug_record(gpu, t, encoder, color, packet, v, d->group, d->slot);
        }

        if (finish.pipeline) {
            box_gpu_fullscreen_pass(gpu, encoder, &finish);
        }

        gpu->pending.passes ++;
    }

    box_gpu_cull_finish(gpu, encoder);
done:
    ecs_os_free(views);
}

#endif
