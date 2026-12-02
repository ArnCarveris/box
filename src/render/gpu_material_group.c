/**
 * @file render/gpu_material_group.c
 * @brief The material, blend and layers bind groups of the batches of the webgpu backend and
 * the group and content a forward draw binds.
 *
 * A plain batch binds its layers as one cached material group. A TextureBlend batch binds a
 * texture array per map of its layers instead (gpu_blend_array.c).
 *
 * A layers group binds the entries of the material or blend group of its batch, one texture
 * array of the maps of its layers and the uniform buffer of each layer entity, which every
 * batch with the layer shares and which is written only when the values of the layer change.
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

_Static_assert(sizeof(box_render_texture_layer_t) == 128, "TextureLayer of mesh_layers.wgsl");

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
    gpu->layer_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_LAYER_ENTRIES,
            .entries = plain
        });
    gpu->blend_layer_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_BLEND_LAYER_ENTRIES,
            .entries = blend
        });
    WGPUBindGroupLayout groups[4] = {
        gpu->view_layout, gpu->layer_layout, gpu->instance_layout, gpu->probe_volumes->layout
    };
    gpu->layer_mesh_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = groups
        });
    groups[1] = gpu->blend_layer_layout;
    gpu->blend_layer_mesh_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = groups
        });
    box_render_texture_layer_t none = {0};
    gpu->blends->layer_none = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = sizeof(box_render_texture_layer_t)
    });
    box_gpu_queue_write_buffer(gpu->queue, gpu->blends->layer_none, 0, &none, sizeof(none));
done:
    return;
}

WGPUPipelineLayout box_gpu_layer_pipeline_layout(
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
        (b->water && b->pipeline == BOX_RENDER_SHADER_MESH_EXTENDED));
}

/** Get the uniform buffer of a layer entity, created on first use, and write its values when
 * they changed since the last write: every batch with the layer shares it, so one write
 * animates all of them.
 *
 * @param gpu The backend
 * @param entity The layer entity
 * @param values Its values of this packet
 * @return The buffer
 */
static WGPUBuffer box_gpu_layer_buffer(
    box_gpu_t *gpu,
    ecs_entity_t entity,
    const box_render_texture_layer_t *values)
{
    box_gpu_layer_buffer_t *l;
    for (l = gpu->blends->layer_buffers; l; l = l->next) {
        if (l->entity == entity) {
            break;
        }
    }

    if (!l) {
        l = ecs_os_calloc_t(box_gpu_layer_buffer_t);
        l->entity = entity;
        l->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = sizeof(box_render_texture_layer_t)
        });
        box_gpu_queue_write_buffer(gpu->queue, l->buffer, 0, values, sizeof(*values));
        l->values = *values;
        l->used = -1;
        l->next = gpu->blends->layer_buffers;
        gpu->blends->layer_buffers = l;
        gpu->blends->alive ++;
    } else if (ecs_os_memcmp(&l->values, values, ECS_SIZEOF(*values))) {
        box_gpu_queue_write_buffer(gpu->queue, l->buffer, 0, values, sizeof(*values));
        l->values = *values;
    }

    if (l->used != gpu->blends->frame) {
        l->used = gpu->blends->frame;
        gpu->blends->marks ++;
    }

    return l->buffer;
}

/** Release a layers group and its reference to its array, and forget the groups the batches
 * drew with.
 *
 * @param gpu The backend
 * @param g The group
 */
static void box_gpu_layer_group_free(
    box_gpu_t *gpu,
    box_gpu_layer_group_t *g)
{
    gpu->blends->alive --;
    gpu->blends->arrays_stale = true;
    box_gpu_batches_forget(gpu, false);
    if (g->array) {
        g->array->refs --;
    }

    if (g->group) {
        wgpuBindGroupRelease(g->group);
        gpu->forward_stamp ++;
    }

    ecs_os_free(g);
}

/** Make the bind group of a layers group from the images the backend has now.
 *
 * @param gpu The backend
 * @param g The group, with its key, array, buffers and, for a blend batch, its blend group
 * @param bg The blend group of a blend batch, NULL for the plain variant
 */
static void box_gpu_layer_group_bind(
    box_gpu_t *gpu,
    box_gpu_layer_group_t *g,
    const box_gpu_blend_group_t *bg)
{
    WGPUBindGroupEntry entries[BOX_GPU_BLEND_LAYER_ENTRIES];
    int32_t i, n = 0;
    if (g->group) {
        wgpuBindGroupRelease(g->group);
        gpu->forward_stamp ++;
        g->group = NULL;
    }

    if (bg) {
        n = box_gpu_blend_entries(gpu, bg, g->array->view, entries);
    } else {
        n = box_gpu_material_entries(gpu, g->key.textures, g->key.wrap, g->key.anisotropy,
            entries);
        entries[n ++] = (WGPUBindGroupEntry){
            .binding = BOX_GPU_LAYER_MAPS_BINDING,
            .textureView = g->array->view
        };
        for (i = 0; i < BOX_GPU_MATERIAL_TEXTURES; i ++) {
            g->generations[i] = box_gpu_blend_generation(gpu, g->key.textures[i]);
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
    g->group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = bg ? gpu->blend_layer_layout : gpu->layer_layout,
        .entryCount = (size_t)n,
        .entries = entries
    });
}

WGPUBindGroup box_gpu_layer_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    const box_render_texture_layers_t *l = box_render_packet_data(packet, b->layers);
    uint32_t sources[BOX_GPU_ARRAY_SLICES] = {0};
    WGPUBuffer buffers[BOX_RENDER_LAYERS];
    box_gpu_blend_group_t *bg = NULL;
    box_gpu_layer_group_t *g;
    box_gpu_layer_key_t key;
    uint32_t base = 0, count, flat = 0, k, m;
    int32_t i;
    bool stale;
    box_gpu_layer_layouts(gpu);
    ecs_os_memset_t(&key, 0, box_gpu_layer_key_t);
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        bool shows = l->values[k].color[3] > 0.0f;
        for (m = 0; shows && m < BOX_RENDER_LAYER_MAPS; m ++) {
            if (m != BOX_RENDER_LAYER_NORMAL || l->values[k].coverage[2] > 0.0f) {
                box_gpu_texture_graph_sampled(gpu, l->maps[k][m]);
            }
        }

        buffers[k] = l->entities[k]
            ? box_gpu_layer_buffer(gpu, l->entities[k], &l->values[k]) : gpu->blends->layer_none;
    }

    key.wrap = b->wrap;
    key.anisotropy = packet->anisotropy;
    if (box_gpu_texture_blends(b)) {
        bg = box_gpu_blend_group_get(gpu, packet, b);
        key.blend = 1;
        key.record = bg->blend;
        key.emissive = bg->emissive;
        base = bg->arrays[0]->count;
        for (k = 0; k < base; k ++) {
            sources[k] = bg->blend.contrast > 0.0f ? bg->blend.layers[k][BOX_RENDER_BLEND_HEIGHT]
                : 0;
        }
    } else {
        for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
            bool self = gpu->rendering &&
                b->textures[i] == (BOX_RENDER_TEXTURE_TARGET | gpu->rendering);
            key.textures[i] = self ? 0 : b->textures[i];
        }

        key.textures[BOX_RENDER_TEXTURE_SLOTS] = b->water && !(gpu->rendering &&
            b->foam == (BOX_RENDER_TEXTURE_TARGET | gpu->rendering)) ? b->foam : 0;
    }

    ecs_os_memcpy_n(key.entities, l->entities, ecs_entity_t, BOX_RENDER_LAYERS);
    ecs_os_memcpy(key.maps, l->maps, ECS_SIZEOF(key.maps));
    key.count = l->count < 1 ? 1 : l->count > BOX_RENDER_LAYERS ? BOX_RENDER_LAYERS : l->count;
    key.quality = l->quality;
    box_gpu_batch_t *rec = box_gpu_batch_get(gpu, b);
    g = rec ? rec->layers : NULL;
    if (g && !ecs_os_memcmp(&g->key, &key, ECS_SIZEOF(key))) {
        goto found;
    }

    for (g = gpu->blends->layer_groups; g; g = g->next) {
        if (!ecs_os_memcmp(&g->key, &key, ECS_SIZEOF(key))) {
            break;
        }
    }

    if (!g) {
        g = ecs_os_calloc_t(box_gpu_layer_group_t);
        g->key = key;
        g->checked = -1;
        g->used = -1;
        g->next = gpu->blends->layer_groups;
        gpu->blends->layer_groups = g;
        gpu->blends->alive ++;
    }

    if (rec) {
        rec->layers = g;
    }

found:
    if (g->used != gpu->blends->frame) {
        g->used = gpu->blends->frame;
        gpu->blends->marks ++;
    }

    if (g->checked == gpu->blends->frame && g->group) {
        goto done;
    }

    g->checked = gpu->blends->frame;
    if (g->group && g->seen_textures == gpu->texture_generation &&
        (!bg || bg->bound == g->base) &&
        !ecs_os_memcmp(buffers, g->buffers, ECS_SIZEOF(buffers)))
    {
        goto done;
    }

    for (k = 0; k < key.count; k ++) {
        for (m = 0; m < BOX_RENDER_LAYER_MAPS; m ++) {
            uint32_t slice = base + k * BOX_RENDER_LAYER_MAPS + m;
            sources[slice] = l->maps[k][m];
            flat |= m == BOX_RENDER_LAYER_NORMAL ? 1u << slice : 0u;
        }
    }

    count = base + key.count * BOX_RENDER_LAYER_MAPS;
    box_gpu_blend_array_t *a = box_gpu_array_get(gpu, BOX_GPU_LAYER_MAP, sources, count,
        key.quality, flat);
    stale = !g->group || a != g->array || a->version != g->version ||
        (bg && bg->bound != g->base) ||
        ecs_os_memcmp(buffers, g->buffers, ECS_SIZEOF(buffers));
    for (i = 0; !bg && !stale && i < BOX_GPU_MATERIAL_TEXTURES; i ++) {
        stale = box_gpu_blend_generation(gpu, key.textures[i]) != g->generations[i];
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
        box_gpu_layer_group_bind(gpu, g, bg);
    }

done:
    return g->group;
}

WGPUBindGroup box_gpu_forward_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    box_gpu_batch_t *rec = box_gpu_batch_get(gpu, b);
    WGPUBindGroup result = NULL;
    int32_t i;
    if (rec && rec->material_stamp == gpu->forward_stamp &&
        rec->material_rendering == gpu->rendering)
    {
        result = rec->material;
        goto found;
    }

    if (!box_gpu_layered(b)) {
        result = box_gpu_material_group(gpu, packet, b);
        goto done;
    }

    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        box_gpu_texture_graph_sampled(gpu, b->textures[i]);
    }

    if (b->water) {
        box_gpu_texture_graph_sampled(gpu, b->foam);
    }

    result = box_gpu_layer_group(gpu, packet, b);
done:
    if (rec) {
        rec->material_stamp = gpu->forward_stamp;
        rec->material_rendering = gpu->rendering;
        rec->material = result;
    }

found:
    return result;
}

/** Hash bytes (FNV-1a) into a hash.
 *
 * @param hash The hash so far
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash
 */
static uint64_t box_gpu_content_hash(
    uint64_t hash,
    const void *data,
    size_t size)
{
    const uint8_t *bytes = data;
    size_t i;
    for (i = 0; i < size; i ++) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }

    return hash;
}

uint64_t box_gpu_forward_content(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    uint64_t result = 0xCBF29CE484222325ull;
    WGPUBindGroup group = box_gpu_forward_group(gpu, packet, b);
    const box_gpu_layer_group_t *g;
    if (box_gpu_texture_blends(b)) {
        const box_gpu_blend_group_t *bg = box_gpu_blend_group_get(gpu, packet, b);
        result = box_gpu_content_hash(result, &bg->blend, sizeof(bg->blend));
        result = box_gpu_content_hash(result, bg->versions, sizeof(bg->versions));
        uint32_t emissive = box_gpu_blend_serial(gpu, bg->emissive);
        result = box_gpu_content_hash(result, &emissive, sizeof(uint32_t));
        result = box_gpu_content_hash(result, &bg->wrap, sizeof(uint32_t));
        result = box_gpu_content_hash(result, &bg->anisotropy, sizeof(uint32_t));
    }

    if (!box_gpu_layered(b)) {
        goto done;
    }

    for (g = gpu->blends->layer_groups; g && g->group != group; g = g->next) { }
    if (g) {
        const box_render_texture_layers_t *l = box_render_packet_data(packet, b->layers);
        result = box_gpu_content_hash(result, &g->key, sizeof(g->key));
        result = box_gpu_content_hash(result, &g->version, sizeof(g->version));
        result = box_gpu_content_hash(result, l->values, sizeof(l->values));
    }

done:
    return result;
}

void box_gpu_layers_sweep(
    box_gpu_t *gpu)
{
    box_gpu_layer_group_t **gp;
    box_gpu_layer_buffer_t **lp;
    for (gp = &gpu->blends->layer_groups; *gp; ) {
        box_gpu_layer_group_t *g = *gp;
        if (g->used == gpu->blends->frame) {
            gp = &g->next;
            continue;
        }

        *gp = g->next;
        box_gpu_layer_group_free(gpu, g);
    }

    for (lp = &gpu->blends->layer_buffers; *lp; ) {
        box_gpu_layer_buffer_t *l = *lp;
        if (l->used == gpu->blends->frame) {
            lp = &l->next;
            continue;
        }

        *lp = l->next;
        wgpuBufferRelease(l->buffer);
        ecs_os_free(l);
        gpu->blends->alive --;
    }
}

/** Release the layers groups, the layer buffers and the layouts of the layers variants.
 *
 * @param gpu The backend
 */
void box_gpu_layers_clear(
    box_gpu_t *gpu)
{
    while (gpu->blends->layer_groups) {
        box_gpu_layer_group_t *g = gpu->blends->layer_groups;
        gpu->blends->layer_groups = g->next;
        box_gpu_layer_group_free(gpu, g);
    }

    while (gpu->blends->layer_buffers) {
        box_gpu_layer_buffer_t *l = gpu->blends->layer_buffers;
        gpu->blends->layer_buffers = l->next;
        wgpuBufferRelease(l->buffer);
        ecs_os_free(l);
        gpu->blends->alive --;
    }
}

void box_gpu_layer_layouts_fini(
    box_gpu_t *gpu)
{
    BOX_GPU_RELEASE(gpu->layer_mesh_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->blend_layer_mesh_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->layer_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->blend_layer_layout, wgpuBindGroupLayoutRelease);
}

/** Release the bind groups of a binding.
 *
 * @param gpu The backend
 * @param e The binding
 */
static void box_gpu_binding_release(
    box_gpu_t *gpu,
    box_gpu_binding_t *e)
{
    if (e->group || e->self) {
        gpu->forward_stamp ++;
    }

    BOX_GPU_RELEASE(e->group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(e->self, wgpuBindGroupRelease);
    e->self_target = 0;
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
    bool result = e->desc.foam == handle;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        result |= e->desc.textures[i] == handle;
    }

    return result;
}

/** Release the bind groups of a binding.
 *
 * @param gpu The backend
 * @param e The binding
 */
static void box_gpu_binding_release(
    box_gpu_t *gpu,
    box_gpu_binding_t *e)
{
    if (e->group || e->self) {
        gpu->forward_stamp ++;
    }

    BOX_GPU_RELEASE(e->group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(e->self, wgpuBindGroupRelease);
    e->self_target = 0;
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
    bool result = e->desc.foam == handle;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        result |= e->desc.textures[i] == handle;
    }

    return result;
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

void box_gpu_materials_clear(
    box_gpu_t *gpu)
{
    ecs_map_iter_t it = ecs_map_iter(&gpu->bindings);
    while (ecs_map_next(&it)) {
        box_gpu_binding_t *e = ecs_map_ptr(&it);
        box_gpu_binding_release(gpu, e);
        ecs_os_free(e);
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
    if (e) {
        box_gpu_binding_release(gpu, e);
    }

    if (op == BOX_RENDER_DESTROY || !desc) {
        if (e) {
            ecs_map_remove(&gpu->bindings, handle);
            ecs_os_free(e);
        }

        goto done;
    }

    if (!e) {
        e = ecs_os_calloc_t(box_gpu_binding_t);
        ecs_map_insert_ptr(&gpu->bindings, handle, e);
    }

    e->desc = *desc;
    e->sampled = -1;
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
    out[n ++] = box_gpu_entry_dynamic(BOX_GPU_DRAW_KIND_BINDING, WGPUShaderStage_Fragment,
        4 * sizeof(uint32_t));

    return n;
}

static WGPUBindGroup box_gpu_blend_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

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
    uint32_t self = target ? BOX_RENDER_TEXTURE_TARGET | target : 0;
    int32_t i;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        textures[i] = self && e->desc.textures[i] == self ? 0 : e->desc.textures[i];
    }

    textures[BOX_RENDER_TEXTURE_SLOTS] = self && e->desc.foam == self ? 0 : e->desc.foam;

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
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
    box_gpu_batch_t *rec = box_gpu_batch_resolved(gpu, b);
    box_gpu_binding_t *e = rec && rec->binding ? rec->binding
        : box_gpu_binding_get(gpu, b->binding);
    uint32_t anisotropy = packet->anisotropy;
    WGPUBindGroup result = NULL;
    int32_t i;
    if (e->sampled != packet->frame) {
        e->sampled = packet->frame;
        for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
            box_gpu_texture_graph_sampled(gpu, e->desc.textures[i]);
        }

        box_gpu_texture_graph_sampled(gpu, e->desc.foam);
    }

    if (box_gpu_texture_blends(b)) {
        result = box_gpu_blend_group(gpu, packet, b);
        goto done;
    }

    if (gpu->rendering && box_gpu_binding_binds(e, BOX_RENDER_TEXTURE_TARGET | gpu->rendering)) {
        if (!e->self || e->self_target != gpu->rendering || e->self_anisotropy != anisotropy) {
            BOX_GPU_RELEASE(e->self, wgpuBindGroupRelease);
            e->self = box_gpu_binding_group(gpu, e, gpu->rendering, anisotropy);
            e->self_target = gpu->rendering;
            e->self_anisotropy = anisotropy;
            gpu->forward_stamp ++;
        }

        result = e->self;
        goto done;
    }

    if (!e->group || e->anisotropy != anisotropy) {
        BOX_GPU_RELEASE(e->group, wgpuBindGroupRelease);
        e->group = box_gpu_binding_group(gpu, e, 0, anisotropy);
        e->anisotropy = anisotropy;
        gpu->forward_stamp ++;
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

/** Get the grid mesh whose mask atlas a terrain blend binds.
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

    return result && result->terrain && result->terrain->masks.view ? result : NULL;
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

    return blend->terrain ? (m ? m->terrain->masks.version : 0)
        : box_gpu_blend_generation(gpu, blend->mask);
}

WGPUTextureView box_gpu_blend_mask_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend)
{
    box_gpu_mesh_t *m = box_gpu_blend_terrain(gpu, blend);
    box_gpu_texture_t *mask = blend->terrain ? NULL : box_gpu_blend_source(gpu, blend->mask);

    return m ? m->terrain->masks.view : mask ? mask->linear : gpu->white->linear;
}

/** Release a blend group and its references to its arrays, and forget the groups the batches
 * drew with.
 *
 * @param gpu The backend
 * @param g The group
 */
static void box_gpu_blend_group_free(
    box_gpu_t *gpu,
    box_gpu_blend_group_t *g)
{
    int32_t m;
    gpu->blends->alive --;
    gpu->blends->arrays_stale = true;
    box_gpu_batches_forget(gpu, true);
    for (m = 0; m < BOX_RENDER_BLEND_SOURCES; m ++) {
        if (g->arrays[m]) {
            g->arrays[m]->refs --;
        }
    }

    if (g->group) {
        wgpuBindGroupRelease(g->group);
        gpu->forward_stamp ++;
    }

    BOX_GPU_RELEASE(g->uniforms, wgpuBufferRelease);

    ecs_os_free(g);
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
    if (g->group) {
        wgpuBindGroupRelease(g->group);
        gpu->forward_stamp ++;
    }

    ecs_os_memcpy(u.transforms, g->blend.transforms, ECS_SIZEOF(u.transforms));
    u.count = g->arrays[0]->count;
    u.flags = (mask ? BOX_GPU_BLEND_MASKED : 0) |
        (mask && mask->single ? BOX_GPU_BLEND_SINGLE : 0) |
        (g->blend.tiles ? BOX_GPU_BLEND_TILES : 0) |
        (g->blend.terrain ? BOX_GPU_BLEND_TERRAIN : 0) |
        (terrain ? BOX_GPU_BLEND_MASKED : 0);
    u.contrast = g->blend.contrast;
    u.variation = g->blend.variation;
    u.strata = g->blend.strata |
        ((uint32_t)(glm_clamp(g->blend.strata_tint, 0.0f, 1.0f) * 255.0f + 0.5f) << 8);
    u.strata_fold = g->blend.strata_fold;
    u.grass = g->grass;
    u.terrain = terrain
        ? terrain->terrain->masks.texels | (terrain->terrain->masks.columns << 16) : 0;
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
    g->bound = gpu->blends->frame;
    g->group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->blend_layout,
        .entryCount = (size_t)count,
        .entries = entries
    });
}

/** Get the blend group of a TextureBlend batch, created on first use. Once per packet it writes
 * the far field of the Grass on the terrain of a terrain blend into its uniforms when it
 * changed and, after a texture or mesh changed, binds its arrays and images again if they did.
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
    const box_render_texture_blend_t *r = box_render_packet_data(packet, b->blend_layers);
    uint32_t emissive = b->textures[1] & BOX_RENDER_TEXTURE_TARGET ? 0 : b->textures[1];
    box_gpu_blend_group_t *g;
    int32_t m;
    box_render_grass_far_t grass;
    bool heights = false;
    bool stale, moved;
    box_gpu_batch_t *rec = box_gpu_batch_get(gpu, b);
    g = rec ? rec->blend : NULL;
    if (g && g->emissive == emissive && g->wrap == b->wrap &&
        g->anisotropy == packet->anisotropy &&
        !ecs_os_memcmp(&g->blend, r, ECS_SIZEOF(box_render_texture_blend_t)))
    {
        goto found;
    }

    for (g = gpu->blends->groups; g; g = g->next) {
        if (g->emissive == emissive && g->wrap == b->wrap &&
            g->anisotropy == packet->anisotropy &&
            !ecs_os_memcmp(&g->blend, r, ECS_SIZEOF(box_render_texture_blend_t)))
        {
            break;
        }
    }

    if (!g) {
        g = ecs_os_calloc_t(box_gpu_blend_group_t);
        g->blend = *r;
        g->emissive = emissive;
        g->wrap = b->wrap;
        g->anisotropy = packet->anisotropy;
        g->checked = -1;
        g->used = -1;
        g->next = gpu->blends->groups;
        gpu->blends->groups = g;
        gpu->blends->alive ++;
    }

    if (rec) {
        rec->blend = g;
    }

found:
    if (g->used != gpu->blends->frame) {
        g->used = gpu->blends->frame;
        gpu->blends->marks ++;
    }

    if (g->checked == gpu->blends->frame && g->group) {
        goto done;
    }

    g->checked = gpu->blends->frame;
    box_render_grass_far_of(packet, r->terrain, &grass);
    moved = ecs_os_memcmp(&grass, &g->grass, ECS_SIZEOF(box_render_grass_far_t)) != 0;
    g->grass = grass;
    if (g->group && g->seen_textures == gpu->texture_generation &&
        g->seen_meshes == gpu->mesh_serial)
    {
        goto grass;
    }

    for (m = 0; r->contrast > 0.0f && m < (int32_t)r->count; m ++) {
        heights |= r->layers[m][BOX_RENDER_BLEND_HEIGHT] != 0;
    }

    uint32_t bake_layout, bake_serial;
    box_gpu_terrain_bake_view(gpu, r, &bake_layout, &bake_serial);
    stale = !g->group || g->mask_generation != box_gpu_blend_mask_generation(gpu, r) ||
        g->emissive_generation != box_gpu_blend_generation(gpu, emissive) ||
        g->bake_serial != bake_serial;
    for (m = 0; m < BOX_RENDER_BLEND_SOURCES; m ++) {
        box_gpu_blend_array_t *a = m < BOX_RENDER_BLEND_MAPS || heights
            ? box_gpu_blend_array(gpu, r, (uint32_t)m) : NULL;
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
    }

grass:
    if (moved && g->uniforms) {
        box_gpu_queue_write_buffer(gpu->queue, g->uniforms,
            offsetof(box_gpu_blend_uniforms_t, grass), &g->grass,
            sizeof(box_render_grass_far_t));
    }

done:
    return g;
}

/** Get the bind group of a TextureBlend batch, created on first use (box_gpu_blend_group_get).
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch, box_gpu_texture_blends
 * @return The bind group
 */
static WGPUBindGroup box_gpu_blend_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b)
{
    return box_gpu_blend_group_get(gpu, packet, b)->group;
}

void box_gpu_blends_prepare(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    const box_render_batch_t *batches = ecs_vec_first(&packet->batches);
    int32_t i, count = ecs_vec_count(&packet->batches);
    box_gpu_blend_group_t **gp;
    box_gpu_blend_array_t **ap;
    gpu->blends->frame ++;
    gpu->blends->marks = 0;
    gpu->blends->retry = false;
    if (gpu->blends->serial != gpu->texture_serial) {
        gpu->blends->serial = gpu->texture_serial;
        box_gpu_blend_arrays_refresh(gpu);
    }

    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = &batches[i];
        if (!b->texture_blend && !b->texture_layers) {
            continue;
        }

        if (box_gpu_texture_blends(b)) {
            box_gpu_blend_group(gpu, packet, b);
        }

        if (box_gpu_layered(b)) {
            box_gpu_layer_group(gpu, packet, b);
        }
    }

    if (gpu->blends->marks == gpu->blends->alive) {
        goto arrays;
    }

    box_gpu_layers_sweep(gpu);
    for (gp = &gpu->blends->groups; *gp; ) {
        box_gpu_blend_group_t *g = *gp;
        if (g->used == gpu->blends->frame) {
            gp = &g->next;
            continue;
        }

        *gp = g->next;
        box_gpu_blend_group_free(gpu, g);
    }

arrays:
    if (!gpu->blends->arrays_stale) {
        goto done;
    }

    gpu->blends->arrays_stale = false;
    for (ap = &gpu->blends->arrays; *ap; ) {
        box_gpu_blend_array_t *a = *ap;
        if (a->refs > 0 || a->used == gpu->blends->frame) {
            ap = &a->next;
            continue;
        }

        *ap = a->next;
        box_gpu_blend_array_release(gpu, a);
        gpu->pending.blend_arrays --;
        ecs_os_free(a);
    }

done:
    return;
}

void box_gpu_blends_init(
    box_gpu_t *gpu)
{
    gpu->blends = ecs_os_calloc_t(box_gpu_blends_t);
}

void box_gpu_blends_fini(
    box_gpu_t *gpu)
{
    if (!gpu->blends) {
        goto done;
    }

    box_gpu_layers_clear(gpu);
    while (gpu->blends->groups) {
        box_gpu_blend_group_t *g = gpu->blends->groups;
        gpu->blends->groups = g->next;
        box_gpu_blend_group_free(gpu, g);
    }

    while (gpu->blends->arrays) {
        box_gpu_blend_array_t *a = gpu->blends->arrays;
        gpu->blends->arrays = a->next;
        box_gpu_blend_array_release(gpu, a);
        gpu->pending.blend_arrays --;
        ecs_os_free(a);
    }

    BOX_GPU_RELEASE(gpu->blends->layer_none, wgpuBufferRelease);
    ecs_os_free(gpu->blends);
    gpu->blends = NULL;
done:
    return;
}

#endif
