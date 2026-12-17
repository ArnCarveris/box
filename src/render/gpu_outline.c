/**
 * @file render/gpu_outline.c
 * @brief Outlines of the views of the webgpu backend (ViewOutline), drawn by
 * etc/shaders/outline.wgsl after the effects and the debug pass of a view.
 *
 * The outlined instances draw with the depth modules of their batches into a mask of the size
 * of the target, with the depth of the view read only: once with compare Always, adding where
 * they cover (red) and where an active one does (green), once in front of the depth (blue).
 *
 * A fullscreen pass then blends the line around the red over the color of the target, in its
 * active color next to green and faded where no blue is near. A view without outlined instances
 * records nothing.
 */

#include "gpu.h"
#include "gpu_bake.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include "gpu_effects.h"
#include "gpu_material.h"
#include "gpu_outline.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Smallest buffer of the visible entries and of the uniforms of a packet in bytes */
#define BOX_GPU_OUTLINE_BUFFER_MIN (4096u)

/** Widest line in pixels, which bounds the pixels the line pass looks at around each pixel */
#define BOX_GPU_OUTLINE_REACH (8.0f)
#define BOX_GPU_OUTLINE_TILE (16u)
#define BOX_OUTLINE_FULL (0)
#define BOX_OUTLINE_TILES (1)

/** Packets a mask of a size no outline used is kept for */
#define BOX_GPU_OUTLINE_KEEP (16)

/** Uniform of the line pass of a view, matching Outline in outline.wgsl */
typedef struct box_gpu_outline_uniforms_t {
    vec4 color;                     /**< Color of the line, linear, straight alpha */
    vec4 current;                   /**< Color of the line around active meshes */
    vec4 params;                    /**< Width of the line in pixels, opacity of the line where
                                     *   no mesh is in front, pixels looked at, unused */
} box_gpu_outline_uniforms_t;

/** A mask of one size, which the targets of that size share */
typedef struct box_gpu_outline_mask_t {
    WGPUTexture texture[2];            /**< The mask, BOX_GPU_OUTLINE_FORMAT */
    WGPUTextureView view[2];           /**< View of the mask */
    uint32_t width;                 /**< Width in pixels */
    uint32_t height;                /**< Height in pixels */
    int64_t used;                   /**< Packet that used it last */
    box_gpu_group_t group[2];          /**< Binds the uniforms and the mask to the line pass */
} box_gpu_outline_mask_t;

/** The outlines of the backend */
struct box_gpu_outline_t {
    WGPUBindGroupLayout tiles_layout;
    const box_gpu_layout_t *tiles_pipeline_layout;
    WGPUBindGroupLayout layout;     /**< Uniform at a dynamic offset and mask of the line pass */
    const box_gpu_layout_t *pipeline_layout; /**< The layout of the line pass */
    box_gpu_pipeline_set_t pipelines; /**< Line pass per color format */
    box_gpu_ring_t uniforms;        /**< Uniforms of the line passes of the packet */
    box_gpu_ring_t visible;         /**< Visible entries of the mask draws of the packet */
    ecs_vec_t masks;                /**< box_gpu_outline_mask_t */
    ecs_vec_t entries;              /**< box_gpu_visible_t of the view being recorded */
    int64_t packet;                 /**< Packets begun */
};

void box_gpu_outline_init(
    box_gpu_t *gpu)
{
    box_gpu_outline_t *o = ecs_os_calloc_t(box_gpu_outline_t);
    WGPUShaderStage stages = WGPUShaderStage_Fragment | WGPUShaderStage_Vertex;
    WGPUBindGroupLayoutEntry entries[3] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Fragment, sizeof(box_gpu_outline_uniforms_t)),
        box_gpu_entry_texture(1, stages,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(2, stages,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutEntry tile_entries[2] = {
        box_gpu_entry_texture(1, WGPUShaderStage_Fragment,
            WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(3, WGPUShaderStage_Fragment, WGPUSamplerBindingType_Filtering)
    };
    o->tiles_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 2, .entries = tile_entries });
    o->tiles_pipeline_layout = box_gpu_layout_get(gpu, &o->tiles_layout, 1);
    o->layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = entries });
    o->pipeline_layout = box_gpu_layout_get(gpu, &o->layout, 1);
    ecs_vec_init_t(NULL, &o->masks, box_gpu_outline_mask_t, 0);
    ecs_vec_init_t(NULL, &o->entries, box_gpu_visible_t, 0);
    gpu->outline = o;
}

/** Release a mask and the group that binds it.
 *
 * @param m The mask
 */
static void box_gpu_outline_mask_free(
    box_gpu_outline_mask_t *m)
{
    for (int32_t i = 0; i < 2; i ++) {
        box_gpu_group_release(&m->group[i]);
        BOX_GPU_RELEASE(m->view[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(m->texture[i], wgpuTextureRelease);
    }
}

void box_gpu_outline_fini(
    box_gpu_t *gpu)
{
    box_gpu_outline_t *o = gpu->outline;
    int32_t i;
    if (!o) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&o->masks); i ++) {
        box_gpu_outline_mask_free(ecs_vec_get_t(&o->masks, box_gpu_outline_mask_t, i));
    }

    ecs_vec_fini_t(NULL, &o->masks, box_gpu_outline_mask_t);
    ecs_vec_fini_t(NULL, &o->entries, box_gpu_visible_t);
    box_gpu_pipeline_set_fini(&o->pipelines);
    box_gpu_ring_fini(&o->uniforms);
    box_gpu_ring_fini(&o->visible);
    wgpuBindGroupLayoutRelease(o->tiles_layout);
    wgpuBindGroupLayoutRelease(o->layout);
    ecs_os_free(o);
    gpu->outline = NULL;
done:
    return;
}

void box_gpu_outline_begin(
    box_gpu_t *gpu)
{
    box_gpu_outline_t *o = gpu->outline;
    int32_t i;
    if (!o) {
        goto done;
    }

    o->uniforms.used = 0;
    o->visible.used = 0;
    o->packet ++;
    for (i = ecs_vec_count(&o->masks) - 1; i >= 0; i --) {
        box_gpu_outline_mask_t *m = ecs_vec_get_t(&o->masks, box_gpu_outline_mask_t, i);
        if (o->packet - m->used > BOX_GPU_OUTLINE_KEEP) {
            box_gpu_outline_mask_free(m);
            ecs_vec_remove_t(&o->masks, box_gpu_outline_mask_t, i);
        }
    }

done:
    return;
}

bool box_gpu_outline_enabled(
    const box_render_view_t *v)
{
    return v->outline.count > 0;
}

/** Get the mask of a size, created when no mask has it.
 *
 * @param gpu The backend
 * @param width Width in pixels
 * @param height Height in pixels
 * @return The mask
 */
static box_gpu_outline_mask_t* box_gpu_outline_mask(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_outline_t *o = gpu->outline;
    box_gpu_outline_mask_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&o->masks) && !result; i ++) {
        box_gpu_outline_mask_t *m = ecs_vec_get_t(&o->masks, box_gpu_outline_mask_t, i);
        if (m->width == width && m->height == height) {
            result = m;
        }
    }

    if (!result) {
        result = ecs_vec_append_t(NULL, &o->masks, box_gpu_outline_mask_t);
        ecs_os_memset_t(result, 0, box_gpu_outline_mask_t);
        uint32_t cols = (width + BOX_GPU_OUTLINE_TILE - 1) / BOX_GPU_OUTLINE_TILE;
        uint32_t rows = (height + BOX_GPU_OUTLINE_TILE - 1) / BOX_GPU_OUTLINE_TILE;
        result->texture[BOX_OUTLINE_FULL] = box_gpu_fx_texture(
            gpu, width, height, BOX_GPU_OUTLINE_FORMAT, 1);
        result->texture[BOX_OUTLINE_TILES] = box_gpu_fx_texture(
            gpu, cols, rows, WGPUTextureFormat_R8Unorm, 1);
        for (i = 0; i < 2; i ++) {
            result->view[i] = wgpuTextureCreateView(result->texture[i], NULL);
        }

        result->width = width;
        result->height = height;
    }

    result->used = o->packet;

    return result;
}

/** Get the mesh an outlined instance draws: the mesh of its level of detail.
 *
 * @param r The record of its batch
 * @param level The level
 * @return The mesh, NULL when the backend has none
 */
static box_gpu_mesh_t* box_gpu_outline_mesh(
    const box_gpu_batch_t *r,
    uint32_t level)
{
    box_gpu_mesh_t *result = r->mesh;
    if (level && level < BOX_LOD_LEVELS_MAX && r->level_meshes[level]) {
        result = r->level_meshes[level];
    }

    return result;
}

/** Write the visible entries of the instances of an outline into the buffer of the packet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param items The instances
 * @param count Instances
 * @return Byte offset of the first entry in the buffer
 */
static uint64_t box_gpu_outline_entries(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_outline_t *items,
    int32_t count)
{
    box_gpu_outline_t *o = gpu->outline;
    uint64_t size = (uint64_t)count * sizeof(box_gpu_visible_t), result;
    int32_t i;
    box_gpu_visible_t *out = ecs_vec_grow_t(NULL, &o->entries, box_gpu_visible_t, count);
    for (i = 0; i < count; i ++) {
        const box_gpu_batch_t *r = items[i].batch < ecs_vec_count(&packet->batches)
            ? box_gpu_batch_at(gpu, items[i].batch) : NULL;
        const box_gpu_mesh_t *m = r ? box_gpu_outline_mesh(r, items[i].level) : NULL;
        out[i] = (box_gpu_visible_t){
            .slot = items[i].slot,
            .asset_base = m ? m->asset_base : 0,
            .base_vertex = m ? m->base_vertex : 0
        };
    }

    result = box_gpu_ring_reserve(gpu, &o->visible, size, WGPUBufferUsage_Vertex,
        BOX_GPU_OUTLINE_BUFFER_MIN);
    box_gpu_queue_write_buffer(gpu->queue, o->visible.buffer, result, out, (size_t)size);
    ecs_vec_clear(&o->entries);

    return result;
}

/** Record the mask draw of a run of outlined instances of one batch, level and active flag.
 *
 * @param gpu The backend
 * @param pass The mask pass
 * @param packet The packet
 * @param item The first instance of the run
 * @param count Instances of the run
 * @param offset Byte offset of the visible entry of the first instance
 * @param front Whether it draws only what is in front of the depth of the view
 * @param bound The pipeline bound in the pass, updated
 * @return Whether the draw was recorded
 */
static bool box_gpu_outline_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_outline_t *item,
    uint32_t count,
    uint64_t offset,
    bool front,
    WGPURenderPipeline *bound)
{
    bool result = false;
    if (item->batch < 0 || item->batch >= ecs_vec_count(&packet->batches)) {
        goto done;
    }

    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, item->batch);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, item->batch);
    box_gpu_mesh_t *m = r && r->ready ? box_gpu_outline_mesh(r, item->level) : NULL;
    WGPURenderPipeline pipeline = m && (m->data_size || !r->data)
        ? box_gpu_outline_pipeline(gpu, b, front) : NULL;
    WGPUBindGroup instances = pipeline
        ? box_gpu_page_group(gpu, r->page, b->instances, m, true) : NULL;
    WGPUBindGroup material = instances ? box_gpu_forward_group(gpu, packet, b) : NULL;
    if (!material) {
        goto done;
    }

    uint32_t kind = 0;
    WGPUColor constant = front ? (WGPUColor){ 0, 0, 1, 0 }
        : (WGPUColor){ 1, item->active ? 1 : 0, 0, 0 };
    if (pipeline != *bound) {
        box_gpu_pass_bind_pipeline(pass, pipeline);
        *bound = pipeline;
    }

    box_gpu_pass_bind_group(pass, 1, material, 1, &kind);
    box_gpu_pass_bind_group(pass, 2, instances, 0, NULL);
    wgpuRenderPassEncoderSetBlendConstant(pass, &constant);
    box_gpu_pass_bind_vertices(pass, 0, m->buffer, m->vertex_bind,
        m->vertex_bind ? m->vertex_size : WGPU_WHOLE_SIZE);
    box_gpu_pass_bind_vertices(pass, 1, gpu->outline->visible.buffer, offset,
        (uint64_t)count * sizeof(box_gpu_visible_t));
    if (m->data_size) {
        box_gpu_pass_bind_vertices(pass, 2, m->buffer, m->data_offset, m->data_size);
    }

    box_gpu_pass_bind_indices(pass, m->buffer, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    box_gpu_pass_draw_indexed(pass, m->index_count, count, m->first_index,
        (int32_t)m->base_vertex, 0);
    result = true;
done:
    return result;
}

/** Record the mask pass of a view: its outlined instances with the depth of the view read only,
 * every run once over the depth and once in front of it.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param mask The mask, of the size of the depth of the target
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
static void box_gpu_outline_mask_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_gpu_outline_mask_t *mask,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    const box_render_outline_t *items = box_render_packet_data(packet, v->outline.data);
    int32_t i, j, count = v->outline.count, pass_index;
    uint64_t base = box_gpu_outline_entries(gpu, packet, items, count);
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPURenderPipeline bound = NULL;
    WGPURenderPassColorAttachment attachment = {
        .view = mask->view[BOX_OUTLINE_FULL],
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Clear,
        .storeOp = WGPUStoreOp_Store,
        .clearValue = { 0, 0, 0, 0 }
    };
    WGPURenderPassDepthStencilAttachment depth = {
        .view = t->depth_view,
        .depthLoadOp = WGPULoadOp_Undefined,
        .depthStoreOp = WGPUStoreOp_Undefined,
        .depthReadOnly = true
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment,
            .depthStencilAttachment = &depth
        }, "outline mask");
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    for (pass_index = 0; pass_index < 2; pass_index ++) {
        for (i = 0; i < count; i = j) {
            j = i + 1;
            while (j < count && items[j].batch == items[i].batch &&
                items[j].level == items[i].level && items[j].active == items[i].active)
            {
                j ++;
            }

            if (box_gpu_outline_draw(gpu, pass, packet, &items[i], (uint32_t)(j - i),
                base + (uint64_t)i * sizeof(box_gpu_visible_t), pass_index == 1, &bound))
            {
                gpu->pending.draws ++;
            }
        }
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

/** Write the uniform of the line pass of a view into the buffer of the packet.
 *
 * @param gpu The backend
 * @param t The target, whose render pixels per point scale the width
 * @param v The view
 * @return Byte offset of the uniform in the buffer
 */
static uint32_t box_gpu_outline_uniform(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_view_t *v)
{
    box_gpu_outline_t *o = gpu->outline;
    const box_render_view_outline_t *s = &v->outline;
    box_gpu_outline_uniforms_t u;
    float scale = t->desc.point_width > 0
        ? (float)t->desc.render_width / (float)t->desc.point_width : 1.0f;
    float width = glm_clamp(s->width * scale, 0.0f, BOX_GPU_OUTLINE_REACH);
    uint64_t at = box_gpu_ring_reserve(gpu, &o->uniforms, sizeof(u), WGPUBufferUsage_Uniform,
        BOX_GPU_OUTLINE_BUFFER_MIN);
    ecs_os_memset_t(&u, 0, box_gpu_outline_uniforms_t);
    u.color[0] = box_srgb8_to_linear(s->color.r);
    u.color[1] = box_srgb8_to_linear(s->color.g);
    u.color[2] = box_srgb8_to_linear(s->color.b);
    u.color[3] = (float)s->color.a / 255.0f;
    u.current[0] = box_srgb8_to_linear(s->active_color.r);
    u.current[1] = box_srgb8_to_linear(s->active_color.g);
    u.current[2] = box_srgb8_to_linear(s->active_color.b);
    u.current[3] = (float)s->active_color.a / 255.0f;
    u.params[0] = width;
    u.params[1] = s->hidden;
    u.params[2] = ceilf(width);
    box_gpu_queue_write_buffer(gpu->queue, o->uniforms.buffer, at, &u, sizeof(u));

    return (uint32_t)at;
}

void box_gpu_outline_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    box_gpu_outline_t *o = gpu->outline;
    WGPURenderPipeline line = NULL;
    if (!o || !color || !t->depth || !t->depth_view) {
        goto done;
    }

    line = box_gpu_pipeline_set_get(gpu, &o->pipelines, 0, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_OUTLINE,
        .groups = o->pipeline_layout,
        .vertex = "vs_line",
        .format = t->format,
        .blend = &box_gpu_blend_over
    });
    WGPURenderPipeline tiles = box_gpu_pipeline_set_get(gpu, &o->pipelines, 1,
        &(box_gpu_pass_desc_t){ .shader = BOX_RENDER_SHADER_OUTLINE,
            .groups = o->tiles_pipeline_layout, .format = WGPUTextureFormat_R8Unorm,
            .fragment = "fs_tiles" });
    if (!v->outline.count || !line || !tiles) {
        goto done;
    }

    box_gpu_outline_mask_t *mask = box_gpu_outline_mask(gpu,
        wgpuTextureGetWidth(t->depth), wgpuTextureGetHeight(t->depth));
    box_gpu_outline_mask_record(gpu, t, encoder, mask, packet, v, group, slot);
    uint32_t offset = box_gpu_outline_uniform(gpu, t, v);
    WGPUBindGroupEntry entries[3] = {
        {
            .binding = 0,
            .buffer = o->uniforms.buffer,
            .size = sizeof(box_gpu_outline_uniforms_t)
        },
        {
            .binding = 1,
            .textureView = mask->view[BOX_OUTLINE_FULL]
        },
        {
            .binding = 2,
            .textureView = mask->view[BOX_OUTLINE_TILES]
        }
    };
    WGPUBindGroupEntry tile_entries[2] = {
        entries[1], { .binding = 3, .sampler = gpu->sampler }
    };
    WGPUBindGroup tile_inputs = box_gpu_group_get(gpu, &mask->group[BOX_OUTLINE_TILES],
        o->tiles_layout, tile_entries, 2);
    box_gpu_fullscreen_pass(gpu, encoder, &(box_gpu_fullscreen_t){
        .view = mask->view[BOX_OUTLINE_TILES], .load = WGPULoadOp_Clear, .pipeline = tiles,
        .group = tile_inputs, .label = "outline tiles" });
    gpu->pending.draws ++;
    WGPUBindGroup lines = box_gpu_group_get(gpu, &mask->group[BOX_OUTLINE_FULL],
        o->layout, entries, 3);
    WGPURenderPassColorAttachment attachment = {
        .view = color,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, "outline");
    box_gpu_pass_bind_pipeline(pass, line);
    box_gpu_pass_bind_group(pass, 0, lines, 1, &offset);
    uint32_t cols = (mask->width + BOX_GPU_OUTLINE_TILE - 1) / BOX_GPU_OUTLINE_TILE;
    uint32_t rows = (mask->height + BOX_GPU_OUTLINE_TILE - 1) / BOX_GPU_OUTLINE_TILE;
    box_gpu_pass_draw(pass, 6 * cols * rows, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    gpu->pending.draws ++;
    gpu->pending.outline_passes ++;
done:
    return;
}

#endif
