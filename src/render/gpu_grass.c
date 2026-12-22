/**
 * @file render/gpu_grass.c
 * @brief Grass passes of the webgpu backend: per lit view a compute pass updates the cache of the
 * blades of each Grass of its scene around its camera (gpu_grass_cache.c) and culls them into the
 * lists its forward pass draws with one indirect draw per Grass and level of detail
 * (grass_place.wgsl, grass.wgsl). The depth prepass leaves them out: drawn in both, the blades
 * cost their vertices twice for the few fragments the prepass saves the forward pass. A view that
 * culls by occlusion culls its blades after the depth pyramid of what it drew first (gpu_hiz.c)
 * and draws them in its late forward pass, the patches and blades behind it culled.
 *
 * The frames of the culls and the draws are in a uniform ring. The blades kept and drawn per
 * level, the patches made and the GPU time of the passes are read back later.
 */

#include "gpu.h"
#include "wind.h"
#include "gpu_grass.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "packet_light.h"
#include "packet_terrain.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_portal_stencil.h"
#include "portal_marks.h"

#include <math.h>
#include <stdlib.h>

#ifdef BOX_RENDER_WGPU

WGPUBuffer box_gpu_grass_buffer(
    box_gpu_t *gpu,
    uint64_t size,
    WGPUBufferUsage usage)
{
    return wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = usage,
        .size = size
    });
}

/** Create the bind group layouts and pipeline layouts of the passes.
 *
 * @param gpu The backend
 * @param s The grass passes
 */
static void box_gpu_grass_layouts(
    box_gpu_t *gpu,
    box_gpu_grass_t *s)
{
    WGPUShaderStage c = WGPUShaderStage_Compute;
    WGPUBindGroupLayoutEntry all[11] = {
        box_gpu_entry_uniform(0, c, sizeof(box_gpu_grass_config_t)),
        box_gpu_entry_dynamic(1, c, sizeof(box_gpu_grass_frame_t)),
        box_gpu_entry_storage(2, c),
        box_gpu_entry_storage(3, c),
        box_gpu_entry_storage(4, c),
        box_gpu_entry_storage(5, c),
        box_gpu_entry_storage(6, c),
        box_gpu_entry_readonly(7, c, 0),
        box_gpu_entry_readonly(8, c, 0),
        box_gpu_entry_storage(9, c),
        box_gpu_entry_storage(10, c)
    };
    WGPUBindGroupLayoutEntry validate[7] = {
        all[0], all[1], all[2], all[3], all[5], all[6], all[8]
    };
    WGPUBindGroupLayoutEntry generate[8] = {
        all[0], all[1], all[2], all[3], all[4], all[5], all[7], all[10]
    };
    WGPUBindGroupLayoutEntry patches[6] = { all[0], all[1], all[2], all[3], all[6], all[10] };
    WGPUBindGroupLayoutEntry cull[7] = { all[0], all[1], all[4], all[5], all[7], all[9], all[10] };
    WGPUBindGroupLayoutEntry draw[4] = {
        box_gpu_entry_uniform(0, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            sizeof(box_gpu_grass_config_t)),
        box_gpu_entry_dynamic(1, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            sizeof(box_gpu_grass_frame_t)),
        box_gpu_entry_readonly(2, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(3, WGPUShaderStage_Vertex, 0)
    };
    const WGPUBindGroupLayoutEntry *entries[BOX_GPU_GRASS_PASSES] = {
        validate, generate, patches, cull, cull
    };
    int32_t counts[BOX_GPU_GRASS_PASSES] = { 7, 8, 6, 7, 7 }, i;
    WGPUBindGroupLayoutEntry hiz = box_gpu_entry_texture(0, c,
        WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
    s->hiz_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &hiz });
    s->draw_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 4, .entries = draw });
    s->empty_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 0 });
    s->empty_group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = s->empty_layout,
        .entryCount = 0
    });
    for (i = 0; i < BOX_GPU_GRASS_PASSES; i ++) {
        bool build = i == BOX_GPU_GRASS_VALIDATE || i == BOX_GPU_GRASS_GENERATE;
        s->layouts[i] = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = (size_t)counts[i],
            .entries = entries[i]
        });
        WGPUBindGroupLayout groups[3] = {
            build ? gpu->terrain->sample_layout : s->empty_layout, s->layouts[i], s->hiz_layout
        };
        s->pipeline_layouts[i] = box_gpu_pipeline_layout_create(gpu,
            &(WGPUPipelineLayoutDescriptor){
                .bindGroupLayoutCount = build ? 2u : 3u,
                .bindGroupLayouts = groups
            });
    }

    WGPUBindGroupLayout draw_groups[2] = { gpu->view_layout, s->draw_layout };
    s->draw_pipeline_layout = box_gpu_layout_get(gpu, draw_groups, 2);
    WGPUBindGroupLayout shadow_groups[2] = { s->empty_layout, s->draw_layout };
    s->shadow_pipeline_layout = box_gpu_pipeline_layout_create(gpu,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = shadow_groups
        });
}

/** Create the readbacks of the counts.
 *
 * @param gpu The backend
 * @param s The grass passes
 */
static void box_gpu_grass_readbacks_init(
    box_gpu_t *gpu,
    box_gpu_grass_t *s)
{
    int32_t i;
    s->current = -1;
    for (i = 0; i < BOX_GPU_GRASS_READBACKS; i ++) {
        box_gpu_readback_reserve(gpu, &s->readbacks[i], BOX_GPU_GRASS_STATS);
    }
}

void box_gpu_grass_init(
    box_gpu_t *gpu)
{
    box_gpu_grass_t *s = ecs_os_calloc_t(box_gpu_grass_t);
    ecs_vec_init_t(NULL, &s->hiz_groups, box_gpu_cached_group_t, 0);
    box_gpu_grass_layouts(gpu, s);
    box_gpu_grass_readbacks_init(gpu, s);
    s->stats = box_gpu_grass_buffer(gpu, BOX_GPU_GRASS_STATS,
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst);
    s->no_signatures = box_gpu_grass_buffer(gpu, 16u, WGPUBufferUsage_Storage);
    s->no_pyramid_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_R32Float
    });
    s->no_hiz = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = s->hiz_layout,
        .entryCount = 1,
        .entries = &(WGPUBindGroupEntry){ .binding = 0, .textureView = s->no_pyramid_view }
    });
    ecs_map_init(&s->entities, NULL);
    ecs_map_init(&s->terrains, NULL);
    gpu->grass = s;
}

/** Release the caches of a Grass entity and the entity.
 *
 * @param ptr The box_gpu_grass_entity_t
 */
static void box_gpu_grass_entity_free(
    void *ptr)
{
    box_gpu_grass_entity_t *e = ptr;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&e->caches); i ++) {
        box_gpu_grass_cache_free(*ecs_vec_get_t(&e->caches, box_gpu_grass_cache_t*, i));
    }

    ecs_vec_fini_t(NULL, &e->caches, box_gpu_grass_cache_t*);
    ecs_os_free(e);
}

/** Release the signatures of a terrain.
 *
 * @param ptr The box_gpu_grass_terrain_t
 */
static void box_gpu_grass_terrain_release(
    void *ptr)
{
    box_gpu_grass_terrain_t *t = ptr;
    BOX_GPU_RELEASE(t->buffer, wgpuBufferRelease);
    ecs_os_free(t->written);
    ecs_os_free(t);
}

void box_gpu_grass_fini(
    box_gpu_t *gpu)
{
    box_gpu_grass_t *s = gpu->grass;
    int32_t i;
    if (!s) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_free(ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&s->terrains);
    while (ecs_map_next(&it)) {
        box_gpu_grass_terrain_release(ecs_map_ptr(&it));
    }

    ecs_map_fini(&s->entities);
    ecs_map_fini(&s->terrains);
    box_gpu_pipeline_set_fini(&s->draws);
    box_gpu_pipeline_set_fini(&s->shadows);
    box_gpu_compute_set_release(&s->passes);
    for (i = 0; i < BOX_GPU_GRASS_READBACKS; i ++) {
        box_gpu_readback_fini(&s->readbacks[i]);
    }

    BOX_GPU_RELEASE(s->no_hiz, wgpuBindGroupRelease);
    box_gpu_groups_fini(&s->hiz_groups);
    BOX_GPU_RELEASE(s->frames, wgpuBufferRelease);
    BOX_GPU_RELEASE(s->stats, wgpuBufferRelease);
    BOX_GPU_RELEASE(s->no_signatures, wgpuBufferRelease);
    for (i = 0; i < BOX_GPU_GRASS_PASSES; i ++) {
        BOX_GPU_RELEASE(s->pipeline_layouts[i], wgpuPipelineLayoutRelease);
        BOX_GPU_RELEASE(s->layouts[i], wgpuBindGroupLayoutRelease);
    }

    s->draw_pipeline_layout = NULL;
    BOX_GPU_RELEASE(s->shadow_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(s->empty_group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(s->empty_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(s->hiz_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(s->draw_layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(s);
    gpu->grass = NULL;
done:
    return;
}

/** Add the counts of a mapped readback to the counters of the backend, of the made patches
 * and blades what the stats buffer added since a later readback than the last one.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param counts The mapped counts
 */
static void box_gpu_grass_measured(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const uint32_t *counts)
{
    uint32_t i;
    for (i = 0; i < BOX_GRASS_LODS; i ++) {
        gpu->pending.grass_generated[i] += counts[i];
        gpu->pending.grass_drawn[i] += counts[BOX_GRASS_LODS + i];
    }

    gpu->pending.grass_culled_patches += counts[2 * BOX_GRASS_LODS];
    gpu->pending.grass_culled_blades += counts[2 * BOX_GRASS_LODS + 1];
    int32_t patches = (int32_t)(counts[2 * BOX_GRASS_LODS + 2] - s->built[0]);
    if (patches >= 0) {
        gpu->pending.grass_built_patches += patches;
        gpu->pending.grass_built_blades += counts[2 * BOX_GRASS_LODS + 3] - s->built[1];
        s->built[0] = counts[2 * BOX_GRASS_LODS + 2];
        s->built[1] = counts[2 * BOX_GRASS_LODS + 3];
    }

    gpu->pending.grass_reads ++;
}

/** Advance the readbacks by a packet: publish the mapped ones, map the copied ones and mark the
 * ones the packet before wrote copied.
 *
 * Pick one for the packet when it has a Grass and the passes are timed (box_gpu_profile_timed):
 * the blades are counted while the detailed stats or the GPU profile are on.
 *
 * @param gpu The backend
 * @param s The grass passes
 */
static void box_gpu_grass_readbacks(
    box_gpu_t *gpu,
    box_gpu_grass_t *s)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_GRASS_READBACKS; i ++) {
        box_gpu_readback_t *r = &s->readbacks[i];
        const uint32_t *counts = box_gpu_readback_poll(gpu, r);
        if (counts) {
            box_gpu_grass_measured(gpu, s, counts);
            box_gpu_readback_free(r);
        } else if (r->state == BOX_GPU_READBACK_WRITTEN) {
            box_gpu_readback_copied(r, BOX_GPU_GRASS_STATS, r->frame);
        }
    }

    s->current = -1;
    for (i = 0; s->active && box_gpu_profile_timed(gpu) && i < BOX_GPU_GRASS_READBACKS; i ++) {
        if (s->readbacks[i].state == BOX_GPU_READBACK_FREE) {
            s->readbacks[i].state = BOX_GPU_READBACK_RECORDING;
            s->current = i;
            break;
        }
    }
}

/** Get the Grass entity of a Grass of a packet.
 *
 * @param s The grass passes
 * @param packet The packet
 * @param g The Grass
 */
static void box_gpu_grass_entity(
    box_gpu_grass_t *s,
    const box_render_packet_t *packet,
    const box_render_grass_t *g)
{
    box_gpu_grass_entity_t *e = ecs_map_get_deref(&s->entities, box_gpu_grass_entity_t,
        g->grass);
    if (!e) {
        e = ecs_os_calloc_t(box_gpu_grass_entity_t);
        ecs_vec_init_t(NULL, &e->caches, box_gpu_grass_cache_t*, 0);
        ecs_map_insert_ptr(&s->entities, g->grass, e);
    }

    e->grass = *g;
    e->frame = packet->frame;
}

/** Release the Grass entities a packet no longer has and the caches of the views that no longer
 * draw them, those the packet before did not use.
 *
 * @param s The grass passes
 * @param packet The packet
 */
static void box_gpu_grass_sweep(
    box_gpu_grass_t *s,
    const box_render_packet_t *packet)
{
    box_gpu_map_sweep(&s->entities, packet->frame,
        offsetof(box_gpu_grass_entity_t, frame), box_gpu_grass_entity_free);
    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_cache_sweep(ecs_map_ptr(&it), packet->frame - 1);
    }
}

/** Make the ring of frames hold those of every Grass in every view of a packet: the update and
 * the culls of each view, a frame per cascade of its shadows, and the cull and the tiles of the
 * light atlas.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param packet The packet
 */
static void box_gpu_grass_frames_reserve(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const box_render_packet_t *packet)
{
    uint32_t need = (uint32_t)(ecs_vec_count(&packet->grasses) *
        ((ecs_vec_count(&packet->views) + 1) * (4 + BOX_RENDER_SHADOW_CASCADES) + 1 +
        ecs_vec_count(&packet->shadow_tiles) * BOX_RENDER_SHADOW_OCTANTS));
    s->frames_used = 0;
    if (!s->frames || s->frames_capacity < need) {
        uint32_t capacity = s->frames_capacity ? s->frames_capacity : 16u;
        while (capacity < need) {
            capacity *= 2u;
        }

        BOX_GPU_RELEASE(s->frames, wgpuBufferRelease);
        s->frames = box_gpu_grass_buffer(gpu,
            (uint64_t)capacity * BOX_GPU_GRASS_FRAME_STRIDE,
            WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
        s->frames_capacity = capacity;
    }
}

void box_gpu_grass_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_grass_t *s = gpu->grass;
    int32_t i, count = ecs_vec_count(&packet->grasses);
    static const uint32_t zero[BOX_GPU_GRASS_STATS / sizeof(uint32_t)] = {0};
    if (!s) {
        goto done;
    }

    s->active = count > 0;
    box_gpu_grass_readbacks(gpu, s);
    for (i = 0; i < count; i ++) {
        box_gpu_grass_entity(s, packet, ecs_vec_get_t(&packet->grasses, box_render_grass_t, i));
    }

    box_gpu_grass_sweep(s, packet);
    box_gpu_grass_signatures(gpu, s, packet);
    if (!s->active) {
        goto done;
    }

    box_gpu_grass_frames_reserve(gpu, s, packet);
    if (s->current != -1) {
        box_gpu_queue_write_buffer(gpu->queue, s->stats, 0, zero,
            (2 * BOX_GRASS_LODS + 2) * sizeof(uint32_t));
    }

done:
    return;
}

void box_gpu_grass_end(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_grass_t *s = gpu->grass;
    if (!s || s->current == -1) {
        goto done;
    }

    box_gpu_readback_t *r = &s->readbacks[s->current];
    box_gpu_encoder_copy_buffer(box_gpu_frame_encoder(gpu), s->stats, 0, r->buffer, 0,
        BOX_GPU_GRASS_STATS);
    r->frame = packet->frame;
    r->state = BOX_GPU_READBACK_WRITTEN;
    s->current = -1;
done:
    return;
}

bool box_gpu_grass_pipelines(
    box_gpu_t *gpu)
{
    box_gpu_grass_t *s = gpu->grass;
    box_gpu_compute_entry_t entries[BOX_GPU_GRASS_PASSES] = {
        { s->pipeline_layouts[BOX_GPU_GRASS_VALIDATE], "validate" },
        { s->pipeline_layouts[BOX_GPU_GRASS_GENERATE], "generate" },
        { s->pipeline_layouts[BOX_GPU_GRASS_PATCHES], "patches" },
        { s->pipeline_layouts[BOX_GPU_GRASS_CULL], "cull" },
        { s->pipeline_layouts[BOX_GPU_GRASS_COUNT_VISIBLE], "count_visible" }
    };

    return box_gpu_compute_set_update(gpu, &s->passes, BOX_RENDER_SHADER_GRASS_PLACE, entries,
        BOX_GPU_GRASS_PASSES);
}

/** Get the draw pipeline of a color format: the blades as triangle strips, both sides, writing
 * their depth.
 *
 * @param gpu The backend
 * @param format Format of the color target
 * @param portal Whether it tests the portal region of the stencil
 * @return The pipeline, NULL without a draw shader or while it is created
 */
static WGPURenderPipeline box_gpu_grass_draw_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    bool portal)
{
    return box_gpu_pipeline_set_get(gpu, &gpu->grass->draws, portal ? 1u : 0u,
        &(box_gpu_pass_desc_t){
            .shader = BOX_RENDER_SHADER_GRASS,
            .groups = gpu->grass->draw_pipeline_layout,
            .format = format,
            .depth = WGPUCompareFunction_Greater,
            .depth_write = true,
            .cull = WGPUCullMode_None,
            .portal = portal,
            .topology = WGPUPrimitiveTopology_TriangleStrip
        });
}

bool box_gpu_grass_drawn(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_grass_t *s = gpu->grass;
    bool result = false;
    int32_t i, count = ecs_vec_count(&packet->grasses);
    if (!s || !s->active || !v->lights.enabled || v->impostor ||
        v->debug.wireframe == WireframeOnly || !box_camera_has_depth(&v->camera_data) ||
        !box_render_portal_outdoors(v))
    {

        goto done;
    }

    for (i = 0; i < count && !result; i ++) {
        result = ecs_vec_get_t(&packet->grasses, box_render_grass_t, i)->scene == v->scene;
    }

done:
    return result;
}

void box_gpu_grass_pixel(
    const box_render_view_t *v,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u,
    float out[4])
{
    float scale = lens->proj[1][1] != 0 ? 1.0f / lens->proj[1][1] : 1.0f;
    out[box_render_view_cull_camera(v)->ortho ? 1 : 0] = 2.0f * scale * u->viewport[3];
}

WGPUComputePassEncoder box_gpu_grass_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder)
{
    gpu->pending.grass_passes ++;
    box_gpu_profile_sum(gpu, &gpu->pending.grass_ns, &gpu->pending.grass_timed);

    return box_gpu_compute_pass(gpu, encoder, NULL, "grass");
}

/** Record the cull of the blades of a Grass a view draws, culled by occlusion against a depth
 * pyramid.
 *
 * @param gpu The backend
 * @param s The grass passes, hiz binding the pyramid
 * @param pass The pass
 * @param packet The packet
 * @param e The Grass
 * @param c Its cache for the view
 * @param v The view
 * @param lens The camera the view culls with
 * @param u The uniforms of the view
 * @param hiz The pyramid, NULL to cull by none
 */
static void box_gpu_grass_cull_view(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_grass_entity_t *e,
    box_gpu_grass_cache_t *c,
    const box_render_view_t *v,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u,
    const box_gpu_hiz_t *hiz)
{
    box_gpu_grass_frame_t frame;
    uint32_t offset = 0;
    box_gpu_grass_frame(packet, e, c, e->grass.lod[2], BOX_GPU_GRASS_VIEW, &frame);
    ecs_os_memcpy_n(frame.view_proj, lens->view_proj, float, 16);
    box_gpu_grass_pixel(v, lens, u, frame.pixel);
    if (box_render_grass_cascades(&e->grass, &v->shadows)) {
        frame.caster[0] = e->grass.shadow;
        frame.caster[1] = box_render_grass_shadow_fade(&e->grass);
    }

    if (hiz) {
        frame.hiz[0] = hiz->width;
        frame.hiz[1] = hiz->height;
        frame.hiz[2] = hiz->levels;
    }

    if (box_gpu_grass_cull(gpu, s, pass, c, &frame, &offset)) {
        c->recorded = s->recording;
        c->offset = offset;
        c->late = hiz != NULL;
        e->last = c;
    }
}

/** Get the uniforms of a view.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Its uniforms in view_data
 */
static const box_gpu_view_uniforms_t* box_gpu_grass_uniforms(
    box_gpu_t *gpu,
    int32_t slot)
{
    return (const box_gpu_view_uniforms_t*)ecs_vec_get_t(
        &gpu->view_data, uint8_t, slot * BOX_GPU_VIEW_STRIDE);
}

void box_gpu_grass_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot)
{
    box_gpu_grass_t *s = gpu->grass;
    WGPUComputePassEncoder pass = NULL;
    if (s) {
        s->view = NULL;
        box_gpu_groups_sweep(&s->hiz_groups, packet->frame - 1);
    }

    if (!box_gpu_grass_drawn(gpu, packet, v) || !box_gpu_grass_pipelines(gpu)) {
        goto done;
    }

    const box_gpu_view_uniforms_t *u = box_gpu_grass_uniforms(gpu, slot);
    const box_gpu_lens_t *lens = box_gpu_lens(gpu, slot);
    bool late = box_gpu_cull_occludes(gpu, slot);
    float scale[4] = {0};
    box_gpu_grass_pixel(v, lens, u, scale);
    s->recording ++;
    s->view = v;
    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        float distance = fmaxf(0.0f, lens->camera[1] - e->grass.ground[1]);
        float pixel = scale[0] * distance + scale[1];
        if (e->frame != packet->frame || e->grass.scene != v->scene ||
            e->grass.height[1] <= pixel * e->grass.field_pixels)
        {
            continue;
        }

        box_gpu_grass_cache_t *c = box_gpu_grass_cache(gpu, s, e, v->view);
        if (!pass) {
            pass = box_gpu_grass_pass(gpu, encoder);
        }

        if (!box_gpu_grass_update(gpu, s, pass, packet, e, c, lens->camera)) {
            continue;
        }

        c->prepared = s->recording;
        if (!late) {
            box_gpu_grass_cull_view(gpu, s, pass, packet, e, c, v, lens, u, NULL);
        }

        box_gpu_grass_cull_shadows(gpu, s, pass, packet, e, c, v, lens, u);
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

done:
    return;
}

void box_gpu_grass_record_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot)
{
    box_gpu_grass_t *s = gpu->grass;
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    WGPUComputePassEncoder pass = NULL;
    if (!s || s->view != v || !cv || !cv->hiz || !box_gpu_grass_pipelines(gpu)) {
        goto done;
    }

    const box_gpu_view_uniforms_t *u = box_gpu_grass_uniforms(gpu, slot);
    const box_gpu_lens_t *lens = box_gpu_lens(gpu, slot);
    s->hiz = box_gpu_group_find(gpu, &s->hiz_groups, packet->frame, s->hiz_layout,
        &(WGPUBindGroupEntry){ .binding = 0, .textureView = cv->hiz->view }, 1);
    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, v->view);
        if (e->frame != packet->frame || e->grass.scene != v->scene || !c ||
            c->prepared != s->recording)
        {
            continue;
        }

        if (!pass) {
            pass = box_gpu_grass_pass(gpu, encoder);
        }

        box_gpu_grass_cull_view(gpu, s, pass, packet, e, c, v, lens, u, cv->hiz);
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

    s->hiz = NULL;
done:
    return;
}

void box_gpu_grass_placed(
    box_gpu_t *gpu,
    ecs_vec_t *out)
{
    box_gpu_grass_t *s = gpu->grass;
    ecs_vec_clear(out);
    if (!s || !s->view) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, s->view->view);
        if (c && c->recorded == s->recording && c->recorded && c->blades) {
            *ecs_vec_append_t(NULL, out, box_gpu_grass_placed_t) = (box_gpu_grass_placed_t){
                .blades = c->blades,
                .size = c->sizes[0],
                .state = c->state,
                .instances = c->instances,
                .instances_size = c->sizes[2],
                .capacity = c->caps[BOX_GPU_GRASS_VIEW]
            };
        }
    }

done:
    return;
}

bool box_gpu_grass_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureFormat format,
    int32_t phase,
    bool portal)
{
    box_gpu_grass_t *s = gpu->grass;
    WGPURenderPipeline pipeline = NULL;
    bool result = false;
    if (!box_gpu_grass_drawn(gpu, packet, v) || s->view != v) {
        goto done;
    }

    pipeline = box_gpu_grass_draw_pipeline(gpu, format, portal);
    if (!pipeline) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&s->entities);
    while (ecs_map_next(&it)) {
        box_gpu_grass_entity_t *e = ecs_map_ptr(&it);
        const box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, v->view);
        if (!c || c->recorded != s->recording || !c->recorded || !c->draw_group.group ||
            (phase != BOX_GPU_GRASS_ALL && c->late != (phase == BOX_GPU_GRASS_LATE)))
        {
            continue;
        }

        if (!result) {
            box_gpu_pass_bind_pipeline(pass, pipeline);
        }

        gpu->pending.draws += box_gpu_grass_draws(pass, c, BOX_GPU_GRASS_VIEW, c->offset);
        result = true;
    }

done:
    return result;
}

#endif
