/**
 * @file render/gpu_resource.c
 * @brief Meshes, buffers, instance bind groups and uploads of the webgpu backend.
 *
 * A mesh holds its vertices and indices in a page of the mesh pool, a buffer is a storage or
 * uniform buffer the extract writes with uploads and copies, and an instance page binds the
 * streams of its pages in one instance group per layout and mesh.
 */

#include "gpu_draw.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_debug.h"
#include "gpu_terrain.h"
#include "packet_material.h"
#include "packet_water.h"

#ifdef BOX_RENDER_WGPU

/** Create a buffer.
 *
 * @param gpu The backend
 * @param size Bytes of the buffer
 * @param usage Usage of the buffer
 * @return The buffer
 */
static WGPUBuffer box_gpu_buffer_new(
    box_gpu_t *gpu,
    uint64_t size,
    WGPUBufferUsage usage)
{
    WGPUBufferDescriptor desc = {
        .usage = usage | WGPUBufferUsage_CopyDst,
        .size = (size + 3) & ~(uint64_t)3
    };

    return wgpuDeviceCreateBuffer(gpu->device, &desc);
}

/** Release the buffers of a mesh and the mesh.
 *
 * @param gpu The backend
 * @param m The mesh
 */
static void box_gpu_mesh_free(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m)
{
    box_gpu_debug_mesh_free(m);
    wgpuBufferRelease(m->surface_assets);
    box_gpu_terrain_mesh_free(m);
    if (m->buffer) {
        box_gpu_mesh_pool_free(gpu, m->page, m->offset, m->alloc_size);
    }

    ecs_os_free(m);
    gpu->pending.meshes --;
}

void box_gpu_instance_layouts_init(
    box_gpu_t *gpu)
{
    box_render_material_t fallback = {
        .color = 204u | (204u << 8) | (204u << 16),
        .metallic = BOX_MATERIAL_METALLIC,
        .roughness = BOX_MATERIAL_ROUGHNESS,
        .attenuation_color = 0xFFFFFFu,
        .uv = { 1.0f, 1.0f, 0.0f, 0.0f },
        .ior = BOX_MATERIAL_IOR,
        .attenuation_distance = BOX_MATERIAL_ATTENUATION_DISTANCE,
        .diffuse_transmission = 0u,
        .thickness = 0.0f
    };
    WGPUBindGroupLayoutEntry entries[6] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Vertex | WGPUShaderStage_Compute, 0),
        box_gpu_entry_readonly(1, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(3, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(2, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(4, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(5, WGPUShaderStage_Vertex, 0)
    };
    gpu->instance_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 6, .entries = entries });
    gpu->transform_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = entries });
    gpu->material_instance_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 5, .entries = entries });
    gpu->no_materials = box_gpu_buffer_new(gpu, sizeof(box_render_material_t),
        WGPUBufferUsage_Storage);
    box_gpu_queue_write_buffer(gpu->queue, gpu->no_materials, 0, &fallback, sizeof(fallback));
    gpu->no_water_waves = box_gpu_buffer_new(gpu,
        BOX_RENDER_WATER_WAVE_SETS * sizeof(box_render_water_waves_t), WGPUBufferUsage_Uniform);
}

void box_gpu_instance_layouts_fini(
    box_gpu_t *gpu)
{
    BOX_GPU_RELEASE(gpu->instance_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->transform_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->material_instance_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->no_materials, wgpuBufferRelease);
    BOX_GPU_RELEASE(gpu->no_water_waves, wgpuBufferRelease);
}

/** Create a bind group of the streams of an instance page and surface assets.
 *
 * A page without a surface stream binds gpu->no_surfaces at binding 3 and one without a frame
 * stream gpu->no_frames at 5: one zero record each, which the vertex shaders load only inside
 * the buffer (surfaces) or for a MappingFrame material (frames).
 *
 * A group with the shading stream binds the material table too, or the default record before
 * the main thread sent one. A mover page binds the world records of the compose pass in place
 * of its transform and frame streams.
 *
 * @param gpu The backend
 * @param streams The buffers of the streams of the page, by stream, NULL for the surface or
 * frame stream of a page without one
 * @param assets The surface assets
 * @param size Bytes of the surface assets
 * @param binds The streams to bind, box_gpu_instance_binds_t
 * @return The bind group
 */
static WGPUBindGroup box_gpu_instance_group_new(
    box_gpu_t *gpu,
    box_gpu_buffer_t *const *streams,
    WGPUBuffer assets,
    uint64_t size,
    int32_t binds)
{
    const box_gpu_buffer_t *transforms = streams[BOX_RENDER_STREAM_TRANSFORM];
    const box_gpu_buffer_t *shadings = streams[BOX_RENDER_STREAM_SHADING];
    const box_gpu_buffer_t *surfaces = streams[BOX_RENDER_STREAM_SURFACE];
    const box_gpu_buffer_t *frames = streams[BOX_RENDER_STREAM_FRAME];
    WGPUBuffer transform_buffer = transforms->composed ? transforms->composed : transforms->buffer;
    WGPUBuffer frame_buffer = !frames ? gpu->no_frames :
        frames->composed ? frames->composed : frames->buffer;
    WGPUBuffer surface_buffer = surfaces ? surfaces->buffer : gpu->no_surfaces;
    uint64_t surface_size = surfaces ? surfaces->size : sizeof(box_render_surface_t);
    const box_gpu_buffer_t *materials = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_MATERIALS);
    WGPUBindGroupEntry entry[6] = {
        {.binding = 0, .buffer = transform_buffer, .size = transforms->size},
        {.binding = 1, .buffer = assets, .size = size},
        {.binding = 3, .buffer = surface_buffer, .size = surface_size},
        {.binding = 2, .buffer = shadings->buffer, .size = shadings->size},
        {
            .binding = 4,
            .buffer = materials ? materials->buffer : gpu->no_materials,
            .size = materials ? materials->size : sizeof(box_render_material_t)
        },
        {
            .binding = 5,
            .buffer = frame_buffer,
            .size = frames ? frames->size : sizeof(box_render_transform_t)
        }
    };

    WGPUBindGroupLayout layouts[3] = {
        gpu->transform_layout, gpu->instance_layout, gpu->material_instance_layout
    };
    size_t counts[3] = { 3, 6, 5 };

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layouts[binds],
        .entryCount = counts[binds],
        .entries = entry
    });
}

/** Get the streams of an instance page.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page
 * @param streams Receives the buffer of each stream, NULL for a stream the page does not have
 * @return Whether every stream of the page exists and is a storage buffer
 */
static bool box_gpu_instance_streams(
    box_gpu_t *gpu,
    uint32_t page,
    box_gpu_buffer_t **streams)
{
    uint32_t kind = box_render_page_kind(page);
    bool surface = kind & BOX_RENDER_PAGE_SURFACE;
    bool frame = kind & BOX_RENDER_PAGE_FRAME;
    bool mover = kind & BOX_RENDER_PAGE_MOVER;
    bool result = true;
    int32_t i;
    for (i = 0; i < BOX_RENDER_INSTANCE_STREAMS; i ++) {
        streams[i] = NULL;
        if ((i == BOX_RENDER_STREAM_SURFACE && !surface) ||
            (i == BOX_RENDER_STREAM_FRAME && !frame) ||
            (i == BOX_RENDER_STREAM_MOVER && !mover))
        {
            continue;
        }

        streams[i] = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, page + (uint32_t)i);
        if (!streams[i] || !(streams[i]->usage & BOX_RENDER_BUFFER_STORAGE)) {
            result = false;
        }
    }

    return result;
}

/** Get the bind group of an instance page with the surface assets of a mesh, made on use. A
 * group the page has is returned without a lookup of its streams.
 *
 * @param gpu The backend
 * @param b The transform stream of the page
 * @param page Handle of the transform stream of the page
 * @param handle Handle of the mesh
 * @param m The mesh, NULL for a pass that reads no surface assets
 * @param binds The streams to bind, box_gpu_instance_binds_t
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
static WGPUBindGroup box_gpu_instance_group_binds(
    box_gpu_t *gpu,
    box_gpu_buffer_t *b,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    int32_t binds)
{
    WGPUBindGroup result = NULL;
    box_gpu_buffer_t *streams[BOX_RENDER_INSTANCE_STREAMS];
    box_gpu_instance_group_t *g = NULL;
    int32_t i;
    if (!m || !m->assets) {
        WGPUBindGroup *groups[3] = { &b->transforms, &b->instances, &b->materials };
        WGPUBindGroup *group = groups[binds];
        if (!*group && box_gpu_instance_streams(gpu, page, streams)) {
            *group = box_gpu_instance_group_new(gpu, streams, gpu->no_assets, sizeof(vec4),
                binds);
        }

        result = *group;
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&b->mesh_groups); i ++) {
        g = ecs_vec_get_t(&b->mesh_groups, box_gpu_instance_group_t, i);
        if (g->mesh == handle && g->binds == binds) {
            break;
        }

        g = NULL;
    }

    WGPUBuffer assets = m->skinned ? gpu->skin_palettes : m->surface_assets;
    uint64_t asset_size = m->skinned ? gpu->skin_palette_size : m->surface_asset_size;
    if (g && g->assets == assets) {
        result = g->group;
        goto done;
    }

    if (!box_gpu_instance_streams(gpu, page, streams)) {
        goto done;
    }

    if (g) {
        wgpuBindGroupRelease(g->group);
        wgpuBufferRelease(g->assets);
    } else {
        g = ecs_vec_append_t(NULL, &b->mesh_groups, box_gpu_instance_group_t);
        g->mesh = handle;
        g->binds = binds;
    }

    g->assets = assets;
    wgpuBufferAddRef(g->assets);
    g->group = box_gpu_instance_group_new(gpu, streams, assets, asset_size, binds);
    result = g->group;
done:
    return result;
}

/** Get the transform stream of an instance page.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page
 * @return The stream, NULL when it is missing or not a storage buffer
 */
static box_gpu_buffer_t* box_gpu_instance_page(
    box_gpu_t *gpu,
    uint32_t page)
{
    box_gpu_buffer_t *result = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, page);

    return result && (result->usage & BOX_RENDER_BUFFER_STORAGE) ? result : NULL;
}

WGPUBindGroup box_gpu_page_group(
    box_gpu_t *gpu,
    box_gpu_buffer_t *b,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    bool shading)
{
    return b ? box_gpu_instance_group_binds(gpu, b, page, handle, m,
        shading ? BOX_GPU_INSTANCE_ALL : BOX_GPU_INSTANCE_TRANSFORMS) : NULL;
}

WGPUBindGroup box_gpu_instance_group(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    bool shading)
{
    return box_gpu_page_group(gpu, box_gpu_instance_page(gpu, page), page, handle, m, shading);
}

WGPUBindGroup box_gpu_instance_group_material(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m)
{
    box_gpu_buffer_t *b = box_gpu_instance_page(gpu, page);

    return b ? box_gpu_instance_group_binds(gpu, b, page, handle, m,
        BOX_GPU_INSTANCE_MATERIALS) : NULL;
}

void box_gpu_instance_groups_release(
    box_gpu_buffer_t *b)
{
    int32_t i;
    BOX_GPU_RELEASE(b->instances, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(b->transforms, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(b->materials, wgpuBindGroupRelease);

    for (i = 0; i < ecs_vec_count(&b->mesh_groups); i ++) {
        box_gpu_instance_group_t *g = ecs_vec_get_t(
            &b->mesh_groups, box_gpu_instance_group_t, i);
        wgpuBindGroupRelease(g->group);
        wgpuBufferRelease(g->assets);
    }

    ecs_vec_clear(&b->mesh_groups);
}

/** Release the bind groups of the instance pages with the surface assets of a mesh, once the
 * mesh is released.
 *
 * @param gpu The backend
 * @param handle Handle of the mesh
 */
static void box_gpu_instance_groups_drop(
    box_gpu_t *gpu,
    uint32_t handle)
{
    ecs_map_iter_t it = ecs_map_iter(&gpu->buffers);
    int32_t i;
    while (ecs_map_next(&it)) {
        box_gpu_buffer_t *b = ecs_map_ptr(&it);
        for (i = ecs_vec_count(&b->mesh_groups) - 1; i >= 0; i --) {
            box_gpu_instance_group_t *g = ecs_vec_get_t(
                &b->mesh_groups, box_gpu_instance_group_t, i);
            if (g->mesh == handle) {
                wgpuBindGroupRelease(g->group);
                wgpuBufferRelease(g->assets);
                ecs_vec_remove_t(&b->mesh_groups, box_gpu_instance_group_t, i);
            }
        }
    }
}

/** Release the bind groups of the instance page a buffer is a stream of, before the buffer is
 * created again or destroyed: they live with the transform stream of the page. The material
 * table is bound by the groups of every page, which are all released with it.
 *
 * @param gpu The backend
 * @param handle Handle of the buffer
 */
static void box_gpu_instance_page_changed(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_buffer_t *b;
    if (handle == BOX_RENDER_BUFFER_MATERIALS) {
        ecs_map_iter_t it = ecs_map_iter(&gpu->buffers);
        while (ecs_map_next(&it)) {
            box_gpu_instance_groups_release(ecs_map_ptr(&it));
        }

        goto done;
    }

    if (handle < BOX_RENDER_BUFFER_FIRST || handle >= BOX_RENDER_BUFFER_PAGES_END) {
        goto done;
    }

    handle -= (handle - BOX_RENDER_BUFFER_FIRST) % BOX_RENDER_INSTANCE_STREAMS;
    b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, handle);
    if (b) {
        box_gpu_instance_groups_release(b);
    }

done:
    return;
}

/** Release a buffer and its handle.
 *
 * @param gpu The backend
 * @param b The buffer
 */
static void box_gpu_buffer_free(
    box_gpu_t *gpu,
    box_gpu_buffer_t *b)
{
    box_gpu_instance_groups_release(b);
    ecs_vec_fini_t(NULL, &b->mesh_groups, box_gpu_instance_group_t);
    box_gpu_group_release(&b->compose_group);
    BOX_GPU_RELEASE(b->composed, wgpuBufferRelease);

    wgpuBufferRelease(b->buffer);
    ecs_os_free(b);
    gpu->pending.buffers --;
}

void box_gpu_resources_init(
    box_gpu_t *gpu)
{
    ecs_map_init(&gpu->meshes, NULL);
    ecs_vec_init_t(NULL, &gpu->mesh_pages, box_gpu_mesh_page_t, 0);
    ecs_map_init(&gpu->buffers, NULL);
}

void box_gpu_resources_fini(
    box_gpu_t *gpu)
{
    ecs_map_iter_t it = ecs_map_iter(&gpu->meshes);
    while (ecs_map_next(&it)) {
        box_gpu_mesh_free(gpu, ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&gpu->buffers);
    while (ecs_map_next(&it)) {
        box_gpu_buffer_free(gpu, ecs_map_ptr(&it));
    }

    ecs_map_fini(&gpu->meshes);
    box_gpu_mesh_pool_fini(gpu);
    ecs_map_fini(&gpu->buffers);
}

void box_gpu_mesh_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_mesh_desc_t *desc)
{
    box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, handle);
    if (m) {
        if (m->assets) {
            box_gpu_instance_groups_drop(gpu, handle);
        }

        ecs_map_remove(&gpu->meshes, handle);
        box_gpu_mesh_free(gpu, m);
    }

    if (op == BOX_RENDER_DESTROY || !desc || !desc->vertex_count || !desc->index_count) {
        goto done;
    }

    uint64_t vertex_size = (uint64_t)desc->vertex_count * sizeof(box_vertex_t);
    uint64_t index_size = (uint64_t)desc->index_count * sizeof(uint32_t);
    uint64_t asset_size = desc->surface_asset_count ?
        (uint64_t)desc->surface_asset_count * sizeof(vec4) : sizeof(vec4);
    const WGPULimits *limits = &gpu->limits;
    if (vertex_size > limits->maxBufferSize || index_size > limits->maxBufferSize ||
        index_size > limits->maxStorageBufferBindingSize ||
        asset_size > limits->maxBufferSize || asset_size > limits->maxStorageBufferBindingSize)
    {
        ecs_err("surface mesh exceeds device buffer capacity");
        goto done;
    }

    const uint8_t *vertices = (const uint8_t*)(desc + 1);
    uint64_t vertex_span = (vertex_size + BOX_GPU_MESH_ALIGN - 1) &
        ~(uint64_t)(BOX_GPU_MESH_ALIGN - 1);
    uint64_t data_size = desc->data
        ? (uint64_t)desc->vertex_count * BOX_RENDER_DATA_VECS * sizeof(vec4) : 0;
    uint64_t data_span = (data_size + BOX_GPU_MESH_ALIGN - 1) &
        ~(uint64_t)(BOX_GPU_MESH_ALIGN - 1);
    uint64_t alloc_size = vertex_span + data_span + index_size;
    if (alloc_size > limits->maxBufferSize) {
        ecs_err("surface mesh exceeds device buffer capacity");
        goto done;
    }

    m = ecs_os_calloc_t(box_gpu_mesh_t);
    if (!box_gpu_mesh_pool_alloc(gpu, alloc_size, &m->page, &m->offset)) {
        ecs_err("failed to allocate mesh buffer space");
        ecs_os_free(m);
        goto done;
    }

    m->buffer = box_gpu_mesh_pool_buffer(gpu, m->page);
    m->alloc_size = alloc_size;
    m->vertex_size = vertex_size;
    m->data_offset = m->offset + vertex_span;
    m->data_size = data_size;
    m->index_offset = m->offset + vertex_span + data_span;
    m->index_size = index_size;
    m->id = ++ gpu->mesh_ids;
    m->wireable = vertex_size <= limits->maxStorageBufferBindingSize &&
        index_size * 2 <= limits->maxStorageBufferBindingSize &&
        data_size <= limits->maxStorageBufferBindingSize;
    m->surface_asset_size = desc->surface_asset_count ?
        (uint64_t)desc->surface_asset_count * sizeof(vec4) : sizeof(vec4);
    m->skinned = desc->skinned != 0;
    m->assets = desc->surface_asset_count != 0 || m->skinned;
    m->surface_assets = box_gpu_buffer_new(gpu, m->surface_asset_size, WGPUBufferUsage_Storage);
    if (desc->surface_asset_count) {
        box_gpu_queue_write_buffer(gpu->queue, m->surface_assets, 0,
            vertices + vertex_size + index_size, m->surface_asset_size);
    }

    m->index_count = desc->index_count;
    box_gpu_mesh_bounds(m, (const box_vertex_t*)vertices, desc->vertex_count);
    box_gpu_queue_write_buffer(gpu->queue, m->buffer, m->offset, vertices, (size_t)vertex_size);
    box_gpu_queue_write_buffer(gpu->queue, m->buffer, m->index_offset, vertices + vertex_size,
        (size_t)index_size);
    if (data_size) {
        box_gpu_queue_write_buffer(gpu->queue, m->buffer, m->data_offset, vertices + vertex_size +
            index_size + (uint64_t)desc->surface_asset_count * sizeof(vec4), (size_t)data_size);
    }

    ecs_map_insert_ptr(&gpu->meshes, handle, m);
    gpu->pending.meshes ++;
done:
    return;
}

bool box_gpu_buffer_copyable(
    const box_gpu_buffer_t *b)
{
    return (b->usage & (BOX_RENDER_BUFFER_STORAGE | BOX_RENDER_BUFFER_COPY)) != 0;
}

/** Copy the bytes a buffer created again has in common with the buffer it replaces from the old
 * one, before the old one is released. The copy is submitted on its own, ahead of the copies,
 * uploads and scatters of the packet, which the queue runs after it.
 *
 * @param gpu The backend
 * @param from The buffer replaced
 * @param to The buffer created
 */
static void box_gpu_buffer_keep(
    box_gpu_t *gpu,
    const box_gpu_buffer_t *from,
    const box_gpu_buffer_t *to)
{
    uint64_t size = from->size < to->size ? from->size : to->size;
    size &= ~(uint64_t)(BOX_RENDER_COPY_ALIGN - 1);
    if (!size) {
        goto done;
    }

    if (!box_gpu_buffer_copyable(from)) {
        ecs_err("buffer of %llu bytes cannot be kept, it was not created as a copy source",
            (unsigned long long)from->size);
        gpu->pending.errors ++;
        goto done;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_encoder_copy_buffer(encoder, from->buffer, 0, to->buffer, 0, size);
    box_gpu_submit(gpu, encoder);
done:
    return;
}

void box_gpu_buffer_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_buffer_desc_t *desc)
{
    box_gpu_buffer_t *b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, handle);
    box_gpu_buffer_t *created = NULL;
    WGPUBufferUsage usage = 0;
    box_gpu_instance_page_changed(gpu, handle);
    if (b) {
        ecs_map_remove(&gpu->buffers, handle);
    }

    if (op == BOX_RENDER_DESTROY || !desc || !desc->size) {
        goto done;
    }

    if (desc->usage & BOX_RENDER_BUFFER_INSTANCE) {
        usage |= WGPUBufferUsage_Vertex;
    }

    if (desc->usage & (BOX_RENDER_BUFFER_STORAGE | BOX_RENDER_BUFFER_COPY)) {
        usage |= WGPUBufferUsage_CopySrc;
    }

    if (desc->usage & BOX_RENDER_BUFFER_STORAGE) {
        usage |= WGPUBufferUsage_Storage;
    }

    if (desc->usage & BOX_RENDER_BUFFER_UNIFORM) {
        usage |= WGPUBufferUsage_Uniform;
    }

    created = ecs_os_calloc_t(box_gpu_buffer_t);
    created->buffer = box_gpu_buffer_new(gpu, desc->size, usage);
    ecs_vec_init_t(NULL, &created->mesh_groups, box_gpu_instance_group_t, 0);
    created->size = desc->size;
    created->usage = desc->usage;
    created->version = ++ gpu->buffer_writes;
    if (b && (desc->usage & BOX_RENDER_BUFFER_KEEP)) {
        box_gpu_buffer_keep(gpu, b, created);
    }

    ecs_map_insert_ptr(&gpu->buffers, handle, created);
    gpu->pending.buffers ++;
done:
    if (b) {
        box_gpu_buffer_free(gpu, b);
    }

    return;
}

void box_gpu_skin_palettes(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    uint64_t size = (uint64_t)ecs_vec_count(&packet->skin_palettes) * sizeof(vec4);
    uint64_t limit = gpu->limits.maxStorageBufferBindingSize < gpu->limits.maxBufferSize
        ? gpu->limits.maxStorageBufferBindingSize : gpu->limits.maxBufferSize;
    if (!size) {
        goto done;
    }

    if (size > limit) {
        ecs_err("skin palettes exceed device buffer capacity");
        gpu->pending.errors ++;
        goto done;
    }

    if (size > gpu->skin_palette_size) {
        uint64_t grown = gpu->skin_palette_size + gpu->skin_palette_size / 2;
        grown = grown > size ? grown : size;
        grown = grown < limit ? grown : limit;
        grown = (grown + 15u) & ~(uint64_t)15u;
        wgpuBufferRelease(gpu->skin_palettes);
        gpu->skin_palette_size = grown;
        gpu->skin_palettes = box_gpu_buffer_new(gpu, grown,
            WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
    }

    box_gpu_queue_write_buffer(gpu->queue, gpu->skin_palettes, 0,
        ecs_vec_first(&packet->skin_palettes), (size_t)size);
done:
    return;
}

void box_gpu_upload(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, count = ecs_vec_count(&packet->uploads);
    for (i = 0; i < count; i ++) {
        const box_render_upload_t *u = ecs_vec_get_t(
            &packet->uploads, box_render_upload_t, i);
        box_gpu_buffer_t *b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, u->buffer);
        const void *data = box_render_packet_data(packet, u->data);
        if (!b || (uint64_t)u->offset + u->size > b->size || (u->offset | u->size) & 3) {
            ecs_err("upload of %u bytes at %u does not fit buffer %u",
                u->size, u->offset, u->buffer);
            gpu->pending.errors ++;
            continue;
        }

        box_gpu_queue_write_buffer(gpu->queue, b->buffer, u->offset, data, u->size);
        b->version = ++ gpu->buffer_writes;
    }
}

#endif
