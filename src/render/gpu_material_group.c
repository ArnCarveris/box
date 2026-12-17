/**
 * @file render/gpu_material_group.c
 * @brief The bindings of the webgpu backend (BOX_RENDER_BINDING), their material, blend and
 * layers bind groups, and the group and content a forward draw binds.
 *
 * A plain binding binds its layers as one material group. A TextureBlend binding binds a
 * texture array per map of its layers instead (gpu_blend_array.c).
 *
 * A layers group binds the entries of the material or blend group of its binding, one texture
 * array of the maps of its layers and the uniform buffer of each layer entity, which every
 * binding with the layer shares and which is written only when the values of the layer change.
 */

#include "gpu.h"
#include "gpu_bake.h"
#include "gpu_batch.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"
#include "wind.h"
#include "gpu_texture_blend.h"
#include "gpu_material.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_graph.h"

#ifdef BOX_RENDER_WGPU

_Static_assert(sizeof(box_render_texture_layer_t) == 144, "TextureLayer of mesh_layers.wgsl");
_Static_assert(sizeof(box_gpu_blend_uniforms_t) == 2768, "BlendUniforms of blend.wgsl");

/** Make the bind group layouts and pipeline layouts of the layers variants, once. A scene
 * without a TextureLayers batch never makes them.
 *
 * @param gpu The backend
 */
static void box_gpu_layer_layouts(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry plain[BOX_GPU_LAYER_ENTRIES];
    WGPUBindGroupLayoutEntry blend[BOX_GPU_BLEND_LAYER_ENTRIES];
    int32_t i, n, b;
    if (gpu->layer_layout) {
        goto done;
    }

    n = box_gpu_material_layout_entries(plain);
    plain[n ++] = box_gpu_entry_texture(BOX_GPU_LAYER_MAPS_BINDING, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2DArray);
    b = box_gpu_blend_layout_entries(blend);
    for (i = 0; i < BOX_RENDER_LAYERS; i ++) {
        plain[n ++] = blend[b ++] = box_gpu_entry_uniform(
            BOX_GPU_LAYER_UNIFORMS_BINDING + (uint32_t)i, WGPUShaderStage_Fragment,
            sizeof(box_render_texture_layer_t));
    }

    ecs_assert(n == BOX_GPU_LAYER_ENTRIES, ECS_INTERNAL_ERROR, NULL);
    ecs_assert(b == BOX_GPU_BLEND_LAYER_ENTRIES, ECS_INTERNAL_ERROR, NULL);
    gpu->layer_layout = box_gpu_bind_layout_reducible(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_LAYER_ENTRIES,
            .entries = plain
        });
    gpu->blend_layer_layout = box_gpu_bind_layout_reducible(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_BLEND_LAYER_ENTRIES,
            .entries = blend
        });
    WGPUBindGroupLayout groups[4] = {
        gpu->view_layout, gpu->layer_layout, gpu->instance_layout, gpu->probe_volumes->layout
    };
    gpu->layer_mesh_layout = box_gpu_layout_get(gpu, groups, 4);
    groups[1] = gpu->blend_layer_layout;
    gpu->blend_layer_mesh_layout = box_gpu_layout_get(gpu, groups, 4);
    box_render_texture_layer_t none = {0};
    gpu->blends->layer_none = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = sizeof(box_render_texture_layer_t)
    });
    box_gpu_queue_write_buffer(gpu->queue, gpu->blends->layer_none, 0, &none, sizeof(none));
done:
    return;
}

const box_gpu_layout_t* box_gpu_layer_pipeline_layout(
    box_gpu_t *gpu,
    bool blend)
{
    box_gpu_layer_layouts(gpu);

    return blend ? gpu->blend_layer_mesh_layout : gpu->layer_mesh_layout;
}

bool box_gpu_layered(
    const box_render_batch_t *b)
{
    return b->texture_layers && box_render_is_mesh(b->pipeline) && (!b->transmissive ||
        b->water);
}

/** Hold the uniform buffers of the layer entities of a TextureLayers, created on first use, and
 * write their values when they changed since the last write: every binding with the layer
 * shares its buffer, so one write animates all of them.
 *
 * @param gpu The backend
 * @param l The TextureLayers
 */
static void box_gpu_layer_buffers_hold(
    box_gpu_t *gpu,
    const box_render_texture_layers_t *l)
{
    int32_t k;
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        const box_render_texture_layer_t *values = &l->values[k];
        box_gpu_layer_buffer_t *b;
        if (!l->entities[k]) {
            continue;
        }

        b = ecs_map_get_deref(&gpu->blends->layer_buffers, box_gpu_layer_buffer_t, l->entities[k]);
        if (!b) {
            b = ecs_os_calloc_t(box_gpu_layer_buffer_t);
            b->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
                .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
                .size = sizeof(box_render_texture_layer_t)
            });
            box_gpu_queue_write_buffer(gpu->queue, b->buffer, 0, values, sizeof(*values));
            box_gpu_ground_layers(gpu, NULL, values);
            b->values = *values;
            ecs_map_insert_ptr(&gpu->blends->layer_buffers, l->entities[k], b);
        } else if (ecs_os_memcmp(&b->values, values, ECS_SIZEOF(*values))) {
            box_gpu_queue_write_buffer(gpu->queue, b->buffer, 0, values, sizeof(*values));
            box_gpu_ground_layers(gpu, &b->values, values);
            b->values = *values;
        }

        b->refs ++;
    }
}

/** Let go of the uniform buffers of the layer entities of a TextureLayers, releasing those no
 * binding holds any more.
 *
 * @param gpu The backend
 * @param l The TextureLayers
 */
static void box_gpu_layer_buffers_release(
    box_gpu_t *gpu,
    const box_render_texture_layers_t *l)
{
    int32_t k;
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        box_gpu_layer_buffer_t *b = l->entities[k] ? ecs_map_get_deref(
            &gpu->blends->layer_buffers, box_gpu_layer_buffer_t, l->entities[k]) : NULL;
        if (b && -- b->refs <= 0) {
            box_gpu_ground_layers(gpu, &b->values, NULL);
            wgpuBufferRelease(b->buffer);
            ecs_map_remove(&gpu->blends->layer_buffers, l->entities[k]);
            ecs_os_free(b);
        }
    }
}

/** Release the bind group of a layers group and its reference to its array.
 *
 * @param gpu The backend
 * @param g The group
 */
static void box_gpu_layer_group_free(
    box_gpu_t *gpu,
    box_gpu_layer_group_t *g)
{
    if (g->array) {
        g->array->refs --;
        gpu->blends->arrays_stale = true;
    }

    box_gpu_layout_group_release(gpu, &g->group);
    ecs_os_memset_t(g, 0, box_gpu_layer_group_t);
}

/** Make the bind group of a layers group from the images the backend has now.
 *
 * @param gpu The backend
 * @param e The binding of the group
 * @param g The group, e->layers or e->self_layers
 * @param bg The blend group of a blend binding, NULL for the plain variant
 */
static void box_gpu_layer_group_bind(
    box_gpu_t *gpu,
    box_gpu_binding_t *e,
    box_gpu_layer_group_t *g,
    const box_gpu_blend_group_t *bg)
{
    WGPUBindGroupEntry entries[BOX_GPU_BLEND_LAYER_ENTRIES];
    int32_t i, n = 0;
    box_gpu_layout_group_release(gpu, &g->group);
    if (bg) {
        n = box_gpu_blend_entries(gpu, bg, g->array->view, entries);
    } else {
        n = box_gpu_material_entries(gpu, g->textures, e->desc.wrap, g->anisotropy, entries);
        entries[n ++] = (WGPUBindGroupEntry){
            .binding = BOX_GPU_LAYER_MAPS_BINDING,
            .textureView = g->array->view
        };
        for (i = 0; i < BOX_GPU_MATERIAL_TEXTURES; i ++) {
            g->generations[i] = box_gpu_blend_generation(gpu, g->textures[i]);
        }
    }

    for (i = 0; i < BOX_RENDER_LAYERS; i ++) {
        entries[n ++] = (WGPUBindGroupEntry){
            .binding = BOX_GPU_LAYER_UNIFORMS_BINDING + (uint32_t)i,
            .buffer = g->buffers[i],
            .offset = 0,
            .size = sizeof(box_render_texture_layer_t)
        };
    }

    g->version = g->array->version;
    g->base = bg ? bg->bound : 0;
    g->group = box_gpu_layout_group_create(gpu, &(WGPUBindGroupDescriptor){
        .layout = bg ? gpu->blend_layer_layout : gpu->layer_layout,
        .entryCount = (size_t)n,
        .entries = entries
    });
}

/** Get the textures of the plain variant a binding binds while a target renders: the layers and
 * the foam texture, those that sample the image of the target replaced by 0.
 *
 * @param e The binding
 * @param target The target being rendered, 0 for none
 * @param out Receives BOX_GPU_MATERIAL_TEXTURES handles
 */
static void box_gpu_binding_textures(
    const box_gpu_binding_t *e,
    uint32_t target,
    uint32_t *out)
{
    uint32_t self = target ? BOX_RENDER_TEXTURE_TARGET | target : 0;
    int32_t i;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        out[i] = self && e->desc.textures[i] == self ? 0 : e->desc.textures[i];
    }

    out[BOX_RENDER_TEXTURE_SLOTS] = self && e->desc.foam == self ? 0 : e->desc.foam;
    out[BOX_RENDER_TEXTURE_SLOTS + 1] = self && e->desc.height == self ? 0 : e->desc.height;
}

/** Check whether a binding binds a texture handle.
 *
 * @param e The binding
 * @param handle The texture handle
 * @return Whether one of its layers or its foam texture has the handle
 */
static bool box_gpu_binding_binds(
    const box_gpu_binding_t *e,
    uint32_t handle)
{
    int32_t i;
    bool result = e->desc.foam == handle || e->desc.height == handle;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        result |= e->desc.textures[i] == handle;
    }

    return result;
}

/** Get the layers group of a binding a batch draws with into the target being rendered: the
 * self_layers of a plain binding that samples the target, else its layers.
 *
 * @param gpu The backend
 * @param e The binding
 * @param b The batch
 * @return The group
 */
static box_gpu_layer_group_t* box_gpu_layer_group_of(
    const box_gpu_t *gpu,
    box_gpu_binding_t *e,
    const box_render_batch_t *b)
{
    bool self = gpu->rendering && !box_gpu_texture_blends(b) &&
        box_gpu_binding_binds(e, BOX_RENDER_TEXTURE_TARGET | gpu->rendering);

    return self ? &e->self_layers : &e->layers;
}

/** Mark the texture graphs a binding samples, once per packet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param e The binding
 */
static void box_gpu_binding_sampled(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    box_gpu_binding_t *e)
{
    const box_render_texture_layers_t *l = &e->desc.layers;
    uint32_t k, m;
    int32_t i;
    if (e->sampled == packet->frame) {
        goto done;
    }

    e->sampled = packet->frame;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        box_gpu_texture_graph_sampled(gpu, e->desc.textures[i]);
    }

    box_gpu_texture_graph_sampled(gpu, e->desc.foam);
    box_gpu_texture_graph_sampled(gpu, e->desc.height);
    for (k = 0; e->desc.texture_layers && k < BOX_RENDER_LAYERS; k ++) {
        bool shows = l->values[k].color[3] > 0.0f;
        for (m = 0; shows && m < BOX_RENDER_LAYER_MAPS; m ++) {
            if (m != BOX_RENDER_LAYER_NORMAL || l->values[k].coverage[2] > 0.0f) {
                box_gpu_texture_graph_sampled(gpu, l->maps[k][m]);
            }
        }
    }

done:
    return;
}

WGPUBindGroup box_gpu_layer_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    box_gpu_binding_t *e = box_gpu_batch_binding(gpu, b);
    const box_render_texture_layers_t *l = &e->desc.layers;
    box_gpu_layer_group_t *g = box_gpu_layer_group_of(gpu, e, b);
    uint32_t sources[BOX_GPU_ARRAY_SLICES] = {0};
    uint32_t textures[BOX_GPU_MATERIAL_TEXTURES] = {0};
    WGPUBuffer buffers[BOX_RENDER_LAYERS];
    box_gpu_blend_group_t *bg = NULL;
    uint32_t base = 0, count, k, m, layers;
    uint64_t flat = 0;
    int32_t i;
    bool stale;
    box_gpu_layer_layouts(gpu);
    box_gpu_binding_sampled(gpu, packet, e);
    if (box_gpu_texture_blends(b)) {
        bg = box_gpu_blend_group_get(gpu, packet, b);
        base = bg->blend.palette ? 0 : bg->arrays[0]->key.count;
        for (k = 0; k < base; k ++) {
            sources[k] = bg->blend.contrast > 0.0f ? bg->blend.layers[k][BOX_RENDER_BLEND_HEIGHT]
                : 0;
        }
    } else {
        box_gpu_binding_textures(e, gpu->rendering, textures);
    }

    bool same = g->group && (bg ? bg->bound == g->base
        : !ecs_os_memcmp(textures, g->textures, ECS_SIZEOF(textures)));
    if (same && g->checked == gpu->blends->frame) {
        goto done;
    }

    g->checked = gpu->blends->frame;
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        box_gpu_layer_buffer_t *lb = l->entities[k] ? ecs_map_get_deref(
            &gpu->blends->layer_buffers, box_gpu_layer_buffer_t, l->entities[k]) : NULL;
        buffers[k] = lb ? lb->buffer : gpu->blends->layer_none;
    }

    same &= g->anisotropy == packet->anisotropy &&
        !ecs_os_memcmp(buffers, g->buffers, ECS_SIZEOF(buffers));
    if (same && g->seen_textures == gpu->texture_generation) {
        goto done;
    }

    layers = l->count < 1 ? 1 : l->count > BOX_RENDER_LAYERS ? BOX_RENDER_LAYERS : l->count;
    for (k = 0; k < layers; k ++) {
        for (m = 0; m < BOX_RENDER_LAYER_MAPS; m ++) {
            uint32_t slice = base + k * BOX_RENDER_LAYER_MAPS + m;
            sources[slice] = l->maps[k][m];
            flat |= m == BOX_RENDER_LAYER_NORMAL ? (uint64_t)1 << slice : 0u;
        }
    }

    count = base + layers * BOX_RENDER_LAYER_MAPS;
    box_gpu_blend_array_t *a = box_gpu_array_get(gpu, BOX_GPU_LAYER_MAP, sources, count,
        l->quality, flat);
    stale = !same || a != g->array || a->version != g->version;
    for (i = 0; !bg && !stale && i < BOX_GPU_MATERIAL_TEXTURES; i ++) {
        stale = box_gpu_blend_generation(gpu, textures[i]) != g->generations[i];
    }

    if (a != g->array) {
        if (g->array) {
            g->array->refs --;
            gpu->blends->arrays_stale = true;
        }

        a->refs ++;
        g->array = a;
    }

    g->seen_textures = gpu->blends->retry ? 0 : gpu->texture_generation;
    if (stale) {
        ecs_os_memcpy(g->buffers, buffers, ECS_SIZEOF(buffers));
        ecs_os_memcpy(g->textures, textures, ECS_SIZEOF(textures));
        g->anisotropy = packet->anisotropy;
        box_gpu_layer_group_bind(gpu, e, g, bg);
    }

done:
    return g->group;
}

WGPUBindGroup box_gpu_forward_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    return box_gpu_layered(b)
        ? box_gpu_layer_group(gpu, packet, b) : box_gpu_material_group(gpu, packet, b);
}

uint64_t box_gpu_forward_content(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    uint64_t result = BOX_HASH_SEED;
    box_gpu_binding_t *e = box_gpu_batch_binding(gpu, b);
    WGPUBindGroup group = box_gpu_forward_group(gpu, packet, b);
    if (box_gpu_texture_blends(b)) {
        const box_gpu_blend_group_t *bg = &e->blend;
        result = box_hash_bytes(result, &bg->blend, ECS_SIZEOF(bg->blend));
        result = box_hash_bytes(result, bg->versions, ECS_SIZEOF(bg->versions));
        uint32_t emissive = box_gpu_blend_serial(gpu, bg->emissive);
        result = box_hash_bytes(result, &emissive, ECS_SIZEOF(uint32_t));
        result = box_hash_bytes(result, &bg->wrap, ECS_SIZEOF(uint32_t));
        result = box_hash_bytes(result, &bg->anisotropy, ECS_SIZEOF(uint32_t));
    }

    if (box_gpu_layered(b) && group) {
        const box_gpu_layer_group_t *g = box_gpu_layer_group_of(gpu, e, b);
        result = box_hash_bytes(result, &e->desc.layers, ECS_SIZEOF(e->desc.layers));
        result = box_hash_bytes(result, g->textures, ECS_SIZEOF(g->textures));
        result = box_hash_bytes(result, &e->desc.wrap, ECS_SIZEOF(uint32_t));
        result = box_hash_bytes(result, &g->anisotropy, ECS_SIZEOF(uint32_t));
        result = box_hash_bytes(result, &g->version, ECS_SIZEOF(g->version));
    }

    return result;
}

void box_gpu_layer_layouts_fini(
    box_gpu_t *gpu)
{
    gpu->layer_mesh_layout = NULL;
    gpu->blend_layer_mesh_layout = NULL;
    BOX_GPU_RELEASE(gpu->layer_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->blend_layer_layout, wgpuBindGroupLayoutRelease);
}

/** Release the material groups of a binding.
 *
 * @param gpu The backend
 * @param e The binding
 */
static void box_gpu_binding_release(
    box_gpu_t *gpu,
    box_gpu_binding_t *e)
{
    box_gpu_layout_group_release(gpu, &e->group);
    box_gpu_layout_group_release(gpu, &e->self);
    e->self_target = 0;
}

void box_gpu_materials_forget(
    box_gpu_t *gpu,
    uint32_t handle)
{
    ecs_map_iter_t it = ecs_map_iter(&gpu->bindings);
    while (ecs_map_next(&it)) {
        box_gpu_binding_t *e = ecs_map_ptr(&it);
        if (box_gpu_binding_binds(e, handle)) {
            box_gpu_binding_release(gpu, e);
        }
    }
}

static void box_gpu_blend_group_free(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g);

/** Release a binding: its bind groups, its references to arrays and to the buffers of its
 * layer entities.
 *
 * @param gpu The backend
 * @param e The binding
 */
static void box_gpu_binding_free(
    box_gpu_t *gpu,
    box_gpu_binding_t *e)
{
    box_gpu_binding_release(gpu, e);
    box_gpu_blend_group_free(gpu, &e->blend);
    box_gpu_layer_group_free(gpu, &e->layers);
    box_gpu_layer_group_free(gpu, &e->self_layers);
    if (e->desc.texture_layers) {
        box_gpu_layer_buffers_release(gpu, &e->desc.layers);
    }

    ecs_os_free(e);
}

void box_gpu_materials_clear(
    box_gpu_t *gpu)
{
    ecs_map_iter_t it = ecs_map_iter(&gpu->bindings);
    while (ecs_map_next(&it)) {
        box_gpu_binding_free(gpu, ecs_map_ptr(&it));
    }

    ecs_map_clear(&gpu->bindings);
    box_gpu_binding_release(gpu, &gpu->binding_none);
}

void box_gpu_binding_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_binding_t *desc)
{
    box_gpu_binding_t *e = ecs_map_get_deref(&gpu->bindings, box_gpu_binding_t, handle);
    if (op == BOX_RENDER_DESTROY || !desc) {
        if (e) {
            ecs_map_remove(&gpu->bindings, handle);
            box_gpu_binding_free(gpu, e);
        }

        goto done;
    }

    if (!e) {
        e = ecs_os_calloc_t(box_gpu_binding_t);
        e->sampled = -1;
        ecs_map_insert_ptr(&gpu->bindings, handle, e);
    } else if (ecs_os_memcmp(e->desc.textures, desc->textures, ECS_SIZEOF(desc->textures)) ||
        e->desc.foam != desc->foam || e->desc.height != desc->height ||
        e->desc.wrap != desc->wrap)
    {
        box_gpu_binding_release(gpu, e);
    }

    if (desc->texture_layers) {
        box_gpu_layer_buffers_hold(gpu, &desc->layers);
    }

    if (e->desc.texture_layers) {
        box_gpu_layer_buffers_release(gpu, &e->desc.layers);
    }

    if (!desc->texture_blend) {
        box_gpu_blend_group_free(gpu, &e->blend);
    }

    if (!desc->texture_layers) {
        box_gpu_layer_group_free(gpu, &e->layers);
        box_gpu_layer_group_free(gpu, &e->self_layers);
    }

    e->desc = *desc;
    e->sampled = -1;
    e->blend.seen_textures = 0;
    e->layers.seen_textures = 0;
    e->self_layers.seen_textures = 0;
    e->blend.checked = 0;
    e->layers.checked = 0;
    e->self_layers.checked = 0;
done:
    return;
}

box_gpu_binding_t* box_gpu_binding_get(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_binding_t *result = handle
        ? ecs_map_get_deref(&gpu->bindings, box_gpu_binding_t, handle) : NULL;

    return result ? result : &gpu->binding_none;
}

int32_t box_gpu_material_layout_entries(
    WGPUBindGroupLayoutEntry *out)
{
    int32_t i, n = 0;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        out[n ++] = box_gpu_entry_texture((uint32_t)i, WGPUShaderStage_Fragment,
            WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    }

    out[n ++] = box_gpu_entry_sampler(BOX_RENDER_TEXTURE_SLOTS, WGPUShaderStage_Fragment,
        WGPUSamplerBindingType_Filtering);
    out[n ++] = box_gpu_entry_dynamic(BOX_GPU_DRAW_KIND_BINDING, WGPUShaderStage_Fragment,
        4 * sizeof(uint32_t));
    out[n ++] = box_gpu_entry_texture(BOX_GPU_MATERIAL_FOAM_BINDING, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_MATERIAL_HEIGHT_BINDING, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);

    return n;
}

int32_t box_gpu_blend_layout_entries(
    WGPUBindGroupLayoutEntry *out)
{
    int32_t i, n = 0;
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_EMISSIVE, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_sampler(BOX_GPU_BLEND_SAMPLER, WGPUShaderStage_Fragment,
        WGPUSamplerBindingType_Filtering);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_MASK, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_uniform(BOX_GPU_BLEND_UNIFORMS, WGPUShaderStage_Fragment,
        sizeof(box_gpu_blend_uniforms_t));
    for (i = 0; i < BOX_RENDER_BLEND_MAPS; i ++) {
        out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_ARRAYS + (uint32_t)i,
            WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2DArray);
    }

    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_HEIGHTS, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2DArray);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_BAKE, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2DArray);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_PAGES, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_PAGE_NORMAL, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_PAGE_TABLE, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Uint, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_WIND, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_texture(BOX_GPU_BLEND_PAGE_ORMH, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D);
    out[n ++] = box_gpu_entry_dynamic(BOX_GPU_DRAW_KIND_BINDING, WGPUShaderStage_Fragment,
        4 * sizeof(uint32_t));

    return n;
}

/** Queue the textures a new bind group binds in a color layer whose levels average stored values.
 *
 * The next frame generates their levels again in linear light, which then stays: a texture
 * shared by a color and a data layer is filtered as color. A single channel texture keeps its
 * levels, which every layer reads as stored.
 *
 * @param gpu The backend
 * @param textures Texture handles of the layers, 0 for the default
 */
void box_gpu_material_mips(
    box_gpu_t *gpu,
    const uint32_t *textures)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_COLOR_LAYERS; i ++) {
        box_gpu_texture_t *tex = box_gpu_texture_get(gpu, textures[i]);
        if (!tex || tex->mips == 1 || !tex->mipped || tex->single ||
            tex->space == BOX_GPU_MIP_SRGB)
        {
            continue;
        }

        tex->space = BOX_GPU_MIP_SRGB;
        tex->mipped = false;
        *ecs_vec_append_t(NULL, &gpu->mips, uint32_t) = textures[i];
    }
}

/** Get the view a layer binds: the texture of its handle or the default of the layer, also for
 * a float32 texture, which a layer can not filter.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for the default
 * @param slot The layer, BOX_RENDER_TEXTURE_SLOTS for the foam texture of a water batch, stored
 * with a white default
 * @return The view
 */
WGPUTextureView box_gpu_material_view(
    box_gpu_t *gpu,
    uint32_t handle,
    int32_t slot)
{
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);
    box_gpu_target_t *target = handle & BOX_RENDER_TEXTURE_TARGET
        ? ecs_map_get_deref(&gpu->targets, box_gpu_target_t, handle & ~BOX_RENDER_TEXTURE_TARGET)
        : NULL;
    bool color = slot < BOX_GPU_COLOR_LAYERS;
    WGPUTextureView result = NULL;
    if (target && target->output_view) {
        result = target->output_view;
        goto done;
    }

    if (!tex || !box_gpu_texture_filterable(tex)) {
        tex = slot == BOX_RENDER_TEXTURE_SLOTS - 1 ? gpu->flat : gpu->white;
    }

    result = color ? tex->srgb : tex->linear;
done:
    return result;
}

int32_t box_gpu_material_entries(
    box_gpu_t *gpu,
    const uint32_t *textures,
    uint32_t wrap,
    uint32_t anisotropy,
    WGPUBindGroupEntry *out)
{
    int32_t i, n = 0;
    box_gpu_material_mips(gpu, textures);
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        out[n ++] = (WGPUBindGroupEntry){
            .binding = (uint32_t)i,
            .textureView = box_gpu_material_view(gpu, textures[i], i)
        };
    }

    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_RENDER_TEXTURE_SLOTS,
        .sampler = box_gpu_texture_sampler(gpu, wrap, anisotropy)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_DRAW_KIND_BINDING,
        .buffer = gpu->draw_kinds,
        .size = 4 * sizeof(uint32_t)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_MATERIAL_FOAM_BINDING,
        .textureView = box_gpu_material_view(gpu, textures[BOX_RENDER_TEXTURE_SLOTS],
            BOX_RENDER_TEXTURE_SLOTS)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_MATERIAL_HEIGHT_BINDING,
        .textureView = box_gpu_material_view(gpu, textures[BOX_RENDER_TEXTURE_SLOTS + 1],
            BOX_RENDER_TEXTURE_SLOTS)
    };

    return n;
}

int32_t box_gpu_blend_entries(
    box_gpu_t *gpu,
    const box_gpu_blend_group_t *g,
    WGPUTextureView heights,
    WGPUBindGroupEntry *out)
{
    uint32_t bake_layout, bake_serial;
    int32_t i, n = 0;
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_EMISSIVE,
        .textureView = box_gpu_material_view(gpu, g->emissive, 1)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_SAMPLER,
        .sampler = box_gpu_texture_sampler(gpu, g->wrap, g->anisotropy)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_MASK,
        .textureView = box_gpu_blend_mask_view(gpu, &g->blend)
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_UNIFORMS,
        .buffer = g->uniforms,
        .offset = 0,
        .size = sizeof(box_gpu_blend_uniforms_t)
    };
    for (i = 0; i < BOX_RENDER_BLEND_MAPS; i ++) {
        out[n ++] = (WGPUBindGroupEntry){
            .binding = BOX_GPU_BLEND_ARRAYS + (uint32_t)i,
            .textureView = g->arrays[i]->view
        };
    }

    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_HEIGHTS,
        .textureView = heights
    };
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_BAKE,
        .textureView = box_gpu_terrain_bake_view(gpu, &g->blend, &bake_layout, &bake_serial)
    };
    n += box_gpu_terrain_cache_entries(gpu, g->cache, &out[n]);
    out[n ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_DRAW_KIND_BINDING,
        .buffer = gpu->draw_kinds,
        .size = 4 * sizeof(uint32_t)
    };

    return n;
}

/** Make a bind group of the textures and sampler of a binding.
 *
 * @param gpu The backend
 * @param e The binding
 * @param target Target being rendered, whose image the group binds the defaults for, 0 for none
 * @param anisotropy Anisotropic samples of the sampler
 * @return The bind group
 */
static WGPUBindGroup box_gpu_binding_group(
    box_gpu_t *gpu,
    const box_gpu_binding_t *e,
    uint32_t target,
    uint32_t anisotropy)
{
    uint32_t textures[BOX_GPU_MATERIAL_TEXTURES];
    WGPUBindGroupEntry entries[BOX_GPU_MATERIAL_ENTRIES];
    box_gpu_binding_textures(e, target, textures);

    return box_gpu_layout_group_create(gpu, &(WGPUBindGroupDescriptor){
        .layout = gpu->material_layout,
        .entryCount = (size_t)box_gpu_material_entries(gpu, textures, e->desc.wrap, anisotropy,
            entries),
        .entries = entries
    });
}

WGPUBindGroup box_gpu_material_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    box_gpu_binding_t *e = box_gpu_batch_binding(gpu, b);
    uint32_t anisotropy = packet->anisotropy;
    WGPUBindGroup result = NULL;
    box_gpu_binding_sampled(gpu, packet, e);
    if (box_gpu_texture_blends(b)) {
        result = box_gpu_blend_group_get(gpu, packet, b)->group;
        goto done;
    }

    if (gpu->rendering && box_gpu_binding_binds(e, BOX_RENDER_TEXTURE_TARGET | gpu->rendering)) {
        if (!e->self || e->self_target != gpu->rendering || e->self_anisotropy != anisotropy) {
            box_gpu_layout_group_release(gpu, &e->self);
            e->self = box_gpu_binding_group(gpu, e, gpu->rendering, anisotropy);
            e->self_target = gpu->rendering;
            e->self_anisotropy = anisotropy;
        }

        result = e->self;
        goto done;
    }

    if (!e->group || e->anisotropy != anisotropy) {
        box_gpu_layout_group_release(gpu, &e->group);
        e->group = box_gpu_binding_group(gpu, e, 0, anisotropy);
        e->anisotropy = anisotropy;
    }

    result = e->group;
done:
    return result;
}

bool box_gpu_texture_blends(
    const box_render_batch_t *b)
{
    return b->texture_blend && box_render_is_mesh(b->pipeline);
}

/** Get a texture a blend samples: an image of the backend, not the image of a target nor a
 * float32 texture.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for none
 * @return The texture, NULL for none
 */
box_gpu_texture_t* box_gpu_blend_source(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *result = box_gpu_texture_get(gpu, handle);

    return result && box_gpu_texture_filterable(result) ? result : NULL;
}

/** Get the serial of the image a blend samples through a handle.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 for none
 * @return The serial, 0 for none
 */
uint32_t box_gpu_blend_serial(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *tex = box_gpu_blend_source(gpu, handle);

    return tex ? tex->serial : 0;
}

uint32_t box_gpu_blend_generation(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *tex = box_gpu_blend_source(gpu, handle);

    return tex ? tex->generation : 0;
}

/** Get the atlas of a grid mesh the palette of a terrain binds: its control atlas.
 *
 * @param m The mesh
 * @return The atlas
 */
static box_gpu_terrain_atlas_t* box_gpu_blend_atlas(
    box_gpu_mesh_t *m)
{
    return &m->terrain->control;
}

/** Get the grid mesh whose control atlas the palette of a terrain binds.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @return The mesh, NULL for another blend or while it has no atlas
 */
static box_gpu_mesh_t* box_gpu_blend_terrain(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend)
{
    box_gpu_mesh_t *result = blend->terrain
        ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, blend->terrain) : NULL;

    return result && result->terrain && box_gpu_blend_atlas(result)->view
        ? result : NULL;
}

/** Get the generation of the mask a blend group binds: the version of the mask atlas of a
 * terrain blend, else the generation of the texture of the mask.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @return The generation, 0 for none
 */
static uint32_t box_gpu_blend_mask_generation(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend)
{
    box_gpu_mesh_t *m = box_gpu_blend_terrain(gpu, blend);

    return blend->terrain ? (m ? box_gpu_blend_atlas(m)->version : 0)
        : box_gpu_blend_generation(gpu, blend->mask);
}

WGPUTextureView box_gpu_blend_mask_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend)
{
    box_gpu_mesh_t *m = box_gpu_blend_terrain(gpu, blend);
    box_gpu_texture_t *mask = blend->terrain ? NULL : box_gpu_blend_source(gpu, blend->mask);

    return m ? box_gpu_blend_atlas(m)->view : mask ? mask->linear : gpu->white->linear;
}

/** Release the bind group, the uniforms and the references to the arrays of a blend group.
 *
 * @param gpu The backend
 * @param g The group
 */
static void box_gpu_blend_group_free(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g)
{
    int32_t m;
    for (m = 0; m < BOX_RENDER_BLEND_SOURCES; m ++) {
        if (g->arrays[m]) {
            g->arrays[m]->refs --;
            gpu->blends->arrays_stale = true;
        }
    }

    box_gpu_layout_group_release(gpu, &g->group);
    BOX_GPU_RELEASE(g->uniforms, wgpuBufferRelease);
    box_gpu_terrain_cache_free(gpu, g->cache);
    ecs_os_memset_t(g, 0, box_gpu_blend_group_t);
}

/** Make the bind group of a blend group: its arrays, mask, emissive layer, sampler and
 * uniforms, from the images the backend has now.
 *
 * @param gpu The backend
 * @param g The group, with its blend and arrays
 */
static void box_gpu_blend_group_bind(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g)
{
    box_gpu_texture_t *mask = g->blend.terrain
        ? NULL : box_gpu_blend_source(gpu, g->blend.mask);
    box_gpu_mesh_t *terrain = box_gpu_blend_terrain(gpu, &g->blend);
    box_gpu_blend_uniforms_t u = {0};
    uint32_t textures[BOX_RENDER_TEXTURE_SLOTS] = { 0, g->emissive, 0, 0 };
    int32_t m;
    box_gpu_layout_group_release(gpu, &g->group);
    ecs_os_memcpy(u.transforms, g->blend.transforms, ECS_SIZEOF(u.transforms));
    u.count = g->arrays[0]->key.count;
    u.flags = (mask ? BOX_GPU_BLEND_MASKED : 0) |
        (mask && mask->single ? BOX_GPU_BLEND_SINGLE : 0) |
        (g->blend.tiles ? BOX_GPU_BLEND_TILES : 0) |
        (g->blend.terrain ? BOX_GPU_BLEND_TERRAIN : 0) |
        (terrain ? BOX_GPU_BLEND_MASKED : 0) |
        (g->blend.palette && g->arrays[BOX_RENDER_BLEND_NORMAL] &&
            g->arrays[BOX_RENDER_BLEND_NORMAL]->key.codec == BOX_RENDER_CODEC_ASTC
            ? BOX_GPU_BLEND_NORMAL_LA : 0);
    u.contrast = g->blend.contrast;
    ecs_os_memcpy(u.grass, g->grass, ECS_SIZEOF(u.grass));
    ecs_os_memcpy(u.materials, g->blend.materials, ECS_SIZEOF(u.materials));
    for (m = 0; m < BOX_RENDER_BLEND_SLICES; m ++) {
        u.materials[m].grass = g->shares[m];
    }

    if (g->cache) {
        u.cache = g->cache->written;
    }

    if (terrain) {
        u.terrain = terrain->terrain->control_cells | (terrain->terrain->control_cell << 9) |
            (terrain->terrain->control.columns << 16);
    }

    box_gpu_terrain_bake_view(gpu, &g->blend, &u.bake, &g->bake_serial);
    for (m = 0; g->arrays[BOX_RENDER_BLEND_HEIGHT] && m < (int32_t)u.count; m ++) {
        uint32_t serial = g->arrays[BOX_RENDER_BLEND_HEIGHT]->serials[m];
        if (serial && serial != UINT32_MAX) {
            u.flags |= BOX_GPU_BLEND_HEIGHT << m;
        }
    }

    if (!g->uniforms) {
        g->uniforms = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = sizeof(box_gpu_blend_uniforms_t)
        });
    }

    box_gpu_queue_write_buffer(gpu->queue, g->uniforms, 0, &u, sizeof(u));
    box_gpu_material_mips(gpu, textures);
    WGPUBindGroupEntry entries[BOX_GPU_BLEND_ENTRIES];
    int32_t count = box_gpu_blend_entries(gpu, g, g->arrays[BOX_RENDER_BLEND_HEIGHT]
        ? g->arrays[BOX_RENDER_BLEND_HEIGHT]->view : gpu->blend_flat_heights, entries);
    for (m = 0; m < BOX_RENDER_BLEND_SOURCES; m ++) {
        g->versions[m] = g->arrays[m] ? g->arrays[m]->version : 0;
    }

    g->mask_generation = box_gpu_blend_mask_generation(gpu, &g->blend);
    g->emissive_generation = box_gpu_blend_generation(gpu, g->emissive);
    g->cache_version = g->cache ? g->cache->version : 0;
    g->bound = ++ gpu->blends->binds;
    g->group = box_gpu_layout_group_create(gpu, &(WGPUBindGroupDescriptor){
        .layout = gpu->blend_layout,
        .entryCount = (size_t)count,
        .entries = entries
    });
}

/** Get the blend group of the binding of a TextureBlend batch. Once per packet it writes the
 * far field of the Grass on a terrain blend into its uniforms when it changed and, after the
 * binding, a texture or a mesh changed, binds its arrays and images again if they did.
 *
 * The emissive layer and the mask sample loaded images only, not the image of a target. The
 * heights make an array only with a contrast above 0 and a height texture on some layer.
 * Without one every layer is flat at 0.5 and the group binds the one-slice placeholder.
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch, box_gpu_texture_blends
 * @return The blend group
 */
box_gpu_blend_group_t* box_gpu_blend_group_get(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    box_gpu_binding_t *e = box_gpu_batch_binding(gpu, b);
    const box_render_texture_blend_t *r = &e->desc.blend;
    uint32_t emissive = e->desc.textures[1] & BOX_RENDER_TEXTURE_TARGET
        ? 0 : e->desc.textures[1];
    box_gpu_blend_group_t *g = &e->blend;
    int32_t m;
    box_render_grass_far_t grass[BOX_RENDER_GRASS_FAR_MAX];
    uint32_t shares[BOX_RENDER_BLEND_SLICES];
    const uint32_t palette_maps[BOX_RENDER_BLEND_MAPS] = { BOX_RENDER_BLEND_ALBEDO,
        BOX_GPU_PALETTE_ORMH, BOX_GPU_PALETTE_NORMAL };
    bool heights = false;
    bool stale, moved;
    if (g->checked == gpu->blends->frame && g->group) {
        goto done;
    }

    g->checked = gpu->blends->frame;
    box_render_grass_fars_of(packet, r->terrain, grass, shares);
    moved = ecs_os_memcmp(grass, g->grass, ECS_SIZEOF(grass)) != 0;
    bool reshared = ecs_os_memcmp(shares, g->shares, ECS_SIZEOF(shares)) != 0;
    ecs_os_memcpy(g->grass, grass, ECS_SIZEOF(grass));
    ecs_os_memcpy(g->shares, shares, ECS_SIZEOF(shares));
    if (g->group && g->seen_textures == gpu->texture_generation &&
        g->seen_meshes == gpu->mesh_serial && g->anisotropy == packet->anisotropy)
    {
        goto grass;
    }

    for (m = 0; !r->palette && r->contrast > 0.0f && m < (int32_t)r->count; m ++) {
        heights |= r->layers[m][BOX_RENDER_BLEND_HEIGHT] != 0;
    }

    uint32_t bake_layout, bake_serial;
    box_gpu_terrain_bake_view(gpu, r, &bake_layout, &bake_serial);
    stale = !g->group || g->emissive != emissive || g->wrap != e->desc.wrap ||
        g->anisotropy != packet->anisotropy ||
        ecs_os_memcmp(&g->blend, r, ECS_SIZEOF(box_render_texture_blend_t)) ||
        g->mask_generation != box_gpu_blend_mask_generation(gpu, r) ||
        g->emissive_generation != box_gpu_blend_generation(gpu, emissive) ||
        g->bake_serial != bake_serial ||
        g->cache_version != (g->cache ? g->cache->version : 0);
    g->blend = *r;
    g->emissive = emissive;
    g->wrap = e->desc.wrap;
    g->anisotropy = packet->anisotropy;
    for (m = 0; m < BOX_RENDER_BLEND_SOURCES; m ++) {
        box_gpu_blend_array_t *a = NULL;
        if (r->palette) {
            a = m < BOX_RENDER_BLEND_MAPS ? box_gpu_palette_array(gpu, r,
                palette_maps[m]) : NULL;
        } else if (m < BOX_RENDER_BLEND_MAPS || heights) {
            a = box_gpu_blend_array(gpu, r, (uint32_t)m);
        }

        if (a != g->arrays[m]) {
            if (g->arrays[m]) {
                g->arrays[m]->refs --;
                gpu->blends->arrays_stale = true;
            }

            if (a) {
                a->refs ++;
            }

            g->arrays[m] = a;
            stale = true;
        }

        stale |= a && g->versions[m] != a->version;
    }

    g->seen_textures = gpu->blends->retry ? 0 : gpu->texture_generation;
    g->seen_meshes = gpu->mesh_serial;
    if (stale) {
        box_gpu_blend_group_bind(gpu, g);
        moved = false;
        reshared = false;
    }

grass:
    if (moved && g->uniforms) {
        box_gpu_queue_write_buffer(gpu->queue, g->uniforms,
            offsetof(box_gpu_blend_uniforms_t, grass), g->grass, sizeof(g->grass));
    }

    if (reshared && g->uniforms) {
        box_render_terrain_material_t materials[BOX_RENDER_BLEND_SLICES];
        ecs_os_memcpy(materials, g->blend.materials, ECS_SIZEOF(materials));
        for (m = 0; m < BOX_RENDER_BLEND_SLICES; m ++) {
            materials[m].grass = g->shares[m];
        }

        box_gpu_queue_write_buffer(gpu->queue, g->uniforms,
            offsetof(box_gpu_blend_uniforms_t, materials), materials, sizeof(materials));
    }

done:
    return g;
}

void box_gpu_blend_group_rebind(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g)
{
    if (g->group) {
        box_gpu_blend_group_bind(gpu, g);
    }
}

void box_gpu_blends_prepare(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    const box_render_batch_t *batches = ecs_vec_first(&packet->batches);
    int32_t i, count = ecs_vec_count(&packet->batches);
    gpu->blends->frame ++;
    gpu->blends->retry = false;
    if (gpu->blends->serial != gpu->texture_serial) {
        gpu->blends->serial = gpu->texture_serial;
        box_gpu_blend_arrays_refresh(gpu);
    }

    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = &batches[i];
        if (box_gpu_texture_blends(b)) {
            box_gpu_blend_group_get(gpu, packet, b);
        }

        if (box_gpu_layered(b)) {
            box_gpu_layer_group(gpu, packet, b);
        }
    }

    if (!gpu->blends->arrays_stale) {
        goto done;
    }

    gpu->blends->arrays_stale = false;
    box_gpu_blend_arrays_sweep(gpu);

done:
    return;
}

void box_gpu_blends_init(
    box_gpu_t *gpu)
{
    gpu->blends = ecs_os_calloc_t(box_gpu_blends_t);
    ecs_vec_init_t(NULL, &gpu->blends->arrays, box_gpu_blend_array_t*, 0);
    ecs_map_init(&gpu->blends->array_lookup, NULL);
    ecs_map_init(&gpu->blends->layer_buffers, NULL);
}

void box_gpu_blends_fini(
    box_gpu_t *gpu)
{
    if (!gpu->blends) {
        goto done;
    }

    box_gpu_blend_arrays_fini(gpu);

    BOX_GPU_RELEASE(gpu->blends->layer_none, wgpuBufferRelease);
    ecs_map_fini(&gpu->blends->layer_buffers);
    ecs_os_free(gpu->blends);
    gpu->blends = NULL;
done:
    return;
}

#endif
