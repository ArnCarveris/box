/**
 * @file render/gpu_draw.c
 * @brief Meshes, buffers and the forward pass of the webgpu backend.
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
#include "gpu_portal_stencil.h"
#include "../portal/portal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef BOX_RENDER_WGPU

/** Convert a display encoded channel to linear light.
 *
 * @param value The channel
 * @return The linear value
 */
static double box_gpu_linear(
    uint8_t value)
{
    double c = (double)value / 255.0;

    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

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

/** Create a pipeline layout of the forward pass: the view, a material group, the instance
 * streams and the probe volume.
 *
 * @param gpu The backend
 * @param material Layout of group 1, material_layout or the blend_layout of the texture_blend
 * variant
 * @return The pipeline layout
 */
static WGPUPipelineLayout box_gpu_mesh_layout(
    box_gpu_t *gpu,
    WGPUBindGroupLayout material)
{
    WGPUBindGroupLayout groups[4] = {
        gpu->view_layout, material, gpu->instance_layout, gpu->volume_layout
    };

    return wgpuDeviceCreatePipelineLayout(gpu->device, &(WGPUPipelineLayoutDescriptor){
        .bindGroupLayoutCount = 4,
        .bindGroupLayouts = groups
    });
}

void box_gpu_draw_init(
    box_gpu_t *gpu)
{
    box_gpu_cull_init(gpu);
    box_gpu_volume_init(gpu);
    box_gpu_reflect_init(gpu);
    box_gpu_environment_init(gpu);
    gpu->view_layout = box_gpu_light_layout(gpu);
    gpu->mesh_layout = box_gpu_mesh_layout(gpu, gpu->material_layout);
    gpu->blend_mesh_layout = box_gpu_mesh_layout(gpu, gpu->blend_layout);
    gpu->prepass_empty_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 0 });
    gpu->prepass_empty = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->prepass_empty_layout,
        .entryCount = 0
    });
    ecs_map_init(&gpu->meshes, NULL);
    ecs_vec_init_t(NULL, &gpu->mesh_pages, box_gpu_mesh_page_t, 0);
    ecs_map_init(&gpu->buffers, NULL);
    ecs_map_init(&gpu->forward, NULL);
    ecs_map_init(&gpu->forward_previous, NULL);
    ecs_vec_init_t(NULL, &gpu->view_data, uint8_t, 0);
    ecs_vec_init_t(NULL, &gpu->view_unfogged, int32_t, 0);
    box_gpu_copy_init(gpu);
    box_gpu_light_init(gpu);
    box_gpu_shadow_init(gpu);
    box_gpu_effects_init(gpu);
    box_gpu_gtao_init(gpu);
    box_gpu_history_init(gpu);
    box_gpu_transmission_init(gpu);
    box_gpu_portal_stencil_init(gpu);
    box_gpu_atmosphere_init(gpu);
    box_gpu_particles_init(gpu);
    box_gpu_water_fields_init(gpu);
    box_gpu_fog_volumes_init(gpu);
    box_gpu_star_fields_init(gpu);
    box_gpu_planets_init(gpu);
    box_gpu_debug_init(gpu);
    box_gpu_planar_init(gpu);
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
    ecs_os_free(m->terrain_serials);
    ecs_os_free(m->terrain_mask_serials);
    if (m->terrain_mask_view) {
        wgpuTextureViewRelease(m->terrain_mask_view);
    }

    if (m->terrain_masks) {
        wgpuTextureRelease(m->terrain_masks);
    }

    box_gpu_terrain_bake_free(m);
    if (m->buffer) {
        box_gpu_mesh_pool_free(gpu, m->page, m->offset, m->alloc_size);
    }

    ecs_os_free(m);
    box_gpu_count(gpu, BOX_GPU_STAT_MESH_DESTROYED);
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
    WGPUBindGroupLayoutEntry entries[7] = {{
        .binding = 0,
        .visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Compute,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }, {
        .binding = 6,
        .visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Compute,
        .buffer = {
            .type = WGPUBufferBindingType_Uniform,
            .minBindingSize = sizeof(box_gpu_instance_page_t)
        }
    }, {
        .binding = 1,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }, {
        .binding = 3,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }, {
        .binding = 2,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }, {
        .binding = 4,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }, {
        .binding = 5,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage }
    }};
    gpu->instance_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 7, .entries = entries });
    gpu->transform_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 4, .entries = entries });
    gpu->material_instance_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 6, .entries = entries });
    gpu->no_materials = box_gpu_buffer_new(gpu, sizeof(box_render_material_t),
        WGPUBufferUsage_Storage);
    wgpuQueueWriteBuffer(gpu->queue, gpu->no_materials, 0, &fallback, sizeof(fallback));
    gpu->no_water_waves = box_gpu_buffer_new(gpu,
        BOX_RENDER_WATER_WAVE_SETS * sizeof(box_render_water_waves_t), WGPUBufferUsage_Uniform);
    gpu->page_still = box_gpu_buffer_new(gpu, sizeof(box_gpu_instance_page_t),
        WGPUBufferUsage_Uniform);
    gpu->page_mover = box_gpu_buffer_new(gpu, sizeof(box_gpu_instance_page_t),
        WGPUBufferUsage_Uniform);
    box_gpu_instance_page_t zero = {0};
    wgpuQueueWriteBuffer(gpu->queue, gpu->page_still, 0, &zero, sizeof(zero));
    wgpuQueueWriteBuffer(gpu->queue, gpu->page_mover, 0, &zero, sizeof(zero));
}

void box_gpu_instance_layouts_fini(
    box_gpu_t *gpu)
{
    if (gpu->instance_layout) {
        wgpuBindGroupLayoutRelease(gpu->instance_layout);
        gpu->instance_layout = NULL;
    }

    if (gpu->transform_layout) {
        wgpuBindGroupLayoutRelease(gpu->transform_layout);
        gpu->transform_layout = NULL;
    }

    if (gpu->material_instance_layout) {
        wgpuBindGroupLayoutRelease(gpu->material_instance_layout);
        gpu->material_instance_layout = NULL;
    }

    if (gpu->no_materials) {
        wgpuBufferRelease(gpu->no_materials);
        gpu->no_materials = NULL;
    }

    if (gpu->no_water_waves) {
        wgpuBufferRelease(gpu->no_water_waves);
        gpu->no_water_waves = NULL;
    }

    if (gpu->page_still) {
        wgpuBufferRelease(gpu->page_still);
        gpu->page_still = NULL;
    }

    if (gpu->page_mover) {
        wgpuBufferRelease(gpu->page_mover);
        gpu->page_mover = NULL;
    }
}

void box_gpu_instance_pages_origin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    const double *delta = packet->local.delta;
    box_gpu_instance_page_t still = {0}, mover = {0};
    int32_t i;
    for (i = 0; i < 3; i ++) {
        gpu->render_delta[i] = delta[i];
        still.place[i] = (float)delta[i];
        still.delta[i] = (float)delta[i];
        mover.delta[i] = (float)delta[i];
    }

    if (gpu->page_still && gpu->page_mover) {
        wgpuQueueWriteBuffer(gpu->queue, gpu->page_still, 0, &still, sizeof(still));
        wgpuQueueWriteBuffer(gpu->queue, gpu->page_mover, 0, &mover, sizeof(mover));
    }
}

void box_gpu_view_relative(
    const double delta[3],
    box_gpu_view_uniforms_t *u)
{
    mat4 move;
    if (delta[0] == 0.0 && delta[1] == 0.0 && delta[2] == 0.0) {
        glm_mat4_copy(u->view_proj, u->render_view_proj);
        glm_vec4_zero(u->render_delta);
        goto done;
    }

    glm_translate_make(move, (vec3){ (float)delta[0], (float)delta[1], (float)delta[2] });
    glm_mat4_mul(u->view_proj, move, u->render_view_proj);
    u->render_delta[0] = (float)delta[0];
    u->render_delta[1] = (float)delta[1];
    u->render_delta[2] = (float)delta[2];
    u->render_delta[3] = 0.0f;
done:
    return;
}

/** Fill the members of the uniforms of a view about the render origin from its camera: the
 * camera moved by minus the render origin in f64, so a camera at the render origin is at 0 and
 * render_view_proj keeps the precision of the positions near it.
 *
 * @param delta The render origin in local units
 * @param v The view
 * @param proj Projection of the view
 * @param u The uniforms, view_proj set
 */
static void box_gpu_view_render(
    const double delta[3],
    const box_render_view_t *v,
    const mat4 proj,
    box_gpu_view_uniforms_t *u)
{
    mat4 camera, view;
    int32_t i;
    box_gpu_view_relative(delta, u);
    if (delta[0] == 0.0 && delta[1] == 0.0 && delta[2] == 0.0) {
        goto done;
    }

    glm_mat4_copy(ECS_CONST_CAST(vec4*, v->camera_transform), camera);
    for (i = 0; i < 3; i ++) {
        camera[3][i] = (float)((double)v->camera_transform[3][i] - delta[i]);
    }

    glm_mat4_inv(camera, view);
    glm_mat4_mul(ECS_CONST_CAST(vec4*, proj), view, u->render_view_proj);
done:
    return;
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
    WGPUBuffer page = transforms->composed ? gpu->page_mover : gpu->page_still;
    const box_gpu_buffer_t *materials = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_MATERIALS);
    WGPUBindGroupEntry entry[7] = {
        {.binding = 0, .buffer = transform_buffer, .size = transforms->size},
        {.binding = 6, .buffer = page, .size = sizeof(box_gpu_instance_page_t)},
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
    size_t counts[3] = { 4, 7, 6 };

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layouts[binds],
        .entryCount = counts[binds],
        .entries = entry
    });
}

/** Get the bind group of an instance page with the surface assets of a mesh, made on use.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page
 * @param handle Handle of the mesh
 * @param m The mesh, NULL for a pass that reads no surface assets
 * @param binds The streams to bind, box_gpu_instance_binds_t
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
static WGPUBindGroup box_gpu_instance_group_binds(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    int32_t binds)
{
    WGPUBindGroup result = NULL;
    box_gpu_buffer_t *streams[BOX_RENDER_INSTANCE_STREAMS] = {0};
    uint32_t kind = box_render_page_kind(page);
    bool surface = kind & BOX_RENDER_PAGE_SURFACE;
    bool frame = kind & BOX_RENDER_PAGE_FRAME;
    bool mover = kind & BOX_RENDER_PAGE_MOVER;
    int32_t i;
    for (i = 0; i < BOX_RENDER_INSTANCE_STREAMS; i ++) {
        if ((i == BOX_RENDER_STREAM_SURFACE && !surface) ||
            (i == BOX_RENDER_STREAM_FRAME && !frame) ||
            (i == BOX_RENDER_STREAM_MOVER && !mover))
        {
            continue;
        }

        streams[i] = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, page + (uint32_t)i);
        if (!streams[i] || !(streams[i]->usage & BOX_RENDER_BUFFER_STORAGE)) {
            goto done;
        }
    }

    box_gpu_buffer_t *b = streams[BOX_RENDER_STREAM_TRANSFORM];
    if (!m || !m->assets) {
        WGPUBindGroup *groups[3] = { &b->transforms, &b->instances, &b->materials };
        WGPUBindGroup *group = groups[binds];
        if (!*group) {
            *group = box_gpu_instance_group_new(gpu, streams, gpu->no_assets, sizeof(vec4),
                binds);
        }

        result = *group;
        goto done;
    }

    box_gpu_instance_group_t *g = NULL;
    for (i = 0; i < ecs_vec_count(&b->mesh_groups); i ++) {
        g = ecs_vec_get_t(&b->mesh_groups, box_gpu_instance_group_t, i);
        if (g->mesh == handle && g->binds == binds) {
            break;
        }

        g = NULL;
    }

    if (g && g->assets != m->surface_assets) {
        wgpuBindGroupRelease(g->group);
        wgpuBufferRelease(g->assets);
    } else if (g) {
        result = g->group;
        goto done;
    } else {
        g = ecs_vec_append_t(NULL, &b->mesh_groups, box_gpu_instance_group_t);
        g->mesh = handle;
        g->binds = binds;
    }

    g->assets = m->surface_assets;
    wgpuBufferAddRef(g->assets);
    g->group = box_gpu_instance_group_new(gpu, streams, m->surface_assets,
        m->surface_asset_size, binds);
    result = g->group;
done:
    return result;
}

WGPUBindGroup box_gpu_instance_group(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    bool shading)
{
    return box_gpu_instance_group_binds(gpu, page, handle, m,
        shading ? BOX_GPU_INSTANCE_ALL : BOX_GPU_INSTANCE_TRANSFORMS);
}

WGPUBindGroup box_gpu_instance_group_material(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m)
{
    return box_gpu_instance_group_binds(gpu, page, handle, m, BOX_GPU_INSTANCE_MATERIALS);
}

void box_gpu_instance_groups_release(
    box_gpu_buffer_t *b)
{
    int32_t i;
    if (b->instances) {
        wgpuBindGroupRelease(b->instances);
        b->instances = NULL;
    }

    if (b->transforms) {
        wgpuBindGroupRelease(b->transforms);
        b->transforms = NULL;
    }

    if (b->materials) {
        wgpuBindGroupRelease(b->materials);
        b->materials = NULL;
    }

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
    if (b->composed) {
        wgpuBufferRelease(b->composed);
    }

    wgpuBufferRelease(b->buffer);
    ecs_os_free(b->mirror);
    ecs_os_free(b->mirror_known);
    ecs_os_free(b);
    box_gpu_count(gpu, BOX_GPU_STAT_BUFFER_DESTROYED);
}

/** Release the forward pipelines of a map and empty it.
 *
 * @param map The pipelines
 */
static void box_gpu_forward_release(
    ecs_map_t *map)
{
    ecs_map_iter_t it = ecs_map_iter(map);
    while (ecs_map_next(&it)) {
        WGPURenderPipeline pipeline = ecs_map_ptr(&it);
        if (pipeline) {
            wgpuRenderPipelineRelease(pipeline);
        }
    }

    ecs_map_clear(map);
}

void box_gpu_forward_reset(
    box_gpu_t *gpu,
    bool keep)
{
    ecs_map_iter_t it;
    if (!ecs_map_is_init(&gpu->forward)) {
        goto done;
    }

    if (!keep) {
        box_gpu_forward_release(&gpu->forward_previous);
    }

    it = ecs_map_iter(&gpu->forward);
    while (keep && ecs_map_next(&it)) {
        ecs_map_val_t *previous = ecs_map_ensure(&gpu->forward_previous, ecs_map_key(&it));
        if (*previous) {
            wgpuRenderPipelineRelease((WGPURenderPipeline)(uintptr_t)*previous);
        }

        *previous = ecs_map_value(&it);
    }

    if (keep) {
        ecs_map_clear(&gpu->forward);
    } else {
        box_gpu_forward_release(&gpu->forward);
    }

done:
    return;
}

void box_gpu_draw_fini(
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
    box_gpu_copy_fini(gpu);
    ecs_vec_fini_t(NULL, &gpu->view_data, uint8_t);
    ecs_vec_fini_t(NULL, &gpu->view_unfogged, int32_t);
    box_gpu_forward_reset(gpu, false);
    ecs_map_fini(&gpu->forward);
    ecs_map_fini(&gpu->forward_previous);
    box_gpu_light_fini(gpu);
    box_gpu_shadow_fini(gpu);
    box_gpu_cull_fini(gpu);
    box_gpu_bake_fini(gpu);
    box_gpu_volume_fini(gpu);
    box_gpu_reflect_fini(gpu);
    box_gpu_environment_fini(gpu);
    box_gpu_effects_fini(gpu);
    box_gpu_gtao_fini(gpu);
    box_gpu_history_fini(gpu);
    box_gpu_transmission_fini(gpu);
    box_gpu_portal_stencil_fini(gpu);
    box_gpu_atmosphere_fini(gpu);
    box_gpu_particles_fini(gpu);
    box_gpu_water_fields_fini(gpu);
    box_gpu_fog_volumes_fini(gpu);
    box_gpu_star_fields_fini(gpu);
    box_gpu_planets_fini(gpu);
    box_gpu_debug_fini(gpu);
    box_gpu_planar_fini(gpu);
    if (gpu->view_buffer) {
        wgpuBufferRelease(gpu->view_buffer);
        gpu->view_buffer = NULL;
    }

    if (gpu->mesh_layout) {
        wgpuPipelineLayoutRelease(gpu->mesh_layout);
        gpu->mesh_layout = NULL;
    }

    if (gpu->blend_mesh_layout) {
        wgpuPipelineLayoutRelease(gpu->blend_mesh_layout);
        gpu->blend_mesh_layout = NULL;
    }

    if (gpu->prepass_empty) {
        wgpuBindGroupRelease(gpu->prepass_empty);
        gpu->prepass_empty = NULL;
    }

    if (gpu->prepass_empty_layout) {
        wgpuBindGroupLayoutRelease(gpu->prepass_empty_layout);
        gpu->prepass_empty_layout = NULL;
    }

    if (gpu->view_layout) {
        wgpuBindGroupLayoutRelease(gpu->view_layout);
        gpu->view_layout = NULL;
    }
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
    WGPULimits limits = WGPU_LIMITS_INIT;
    if (wgpuDeviceGetLimits(gpu->device, &limits) != WGPUStatus_Success ||
        vertex_size > limits.maxBufferSize || index_size > limits.maxBufferSize ||
        index_size > limits.maxStorageBufferBindingSize ||
        asset_size > limits.maxBufferSize || asset_size > limits.maxStorageBufferBindingSize)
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
    if (alloc_size > limits.maxBufferSize) {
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
    m->wireable = vertex_size <= limits.maxStorageBufferBindingSize &&
        index_size * 2 <= limits.maxStorageBufferBindingSize &&
        data_size <= limits.maxStorageBufferBindingSize;
    m->surface_asset_size = desc->surface_asset_count ?
        (uint64_t)desc->surface_asset_count * sizeof(vec4) : sizeof(vec4);
    m->assets = desc->surface_asset_count != 0;
    m->surface_assets = box_gpu_buffer_new(gpu, m->surface_asset_size, WGPUBufferUsage_Storage);
    if (desc->surface_asset_count) {
        wgpuQueueWriteBuffer(gpu->queue, m->surface_assets, 0,
            vertices + vertex_size + index_size, m->surface_asset_size);
    }

    m->index_count = desc->index_count;
    box_gpu_mesh_bounds(m, (const box_vertex_t*)vertices, desc->vertex_count);
    wgpuQueueWriteBuffer(gpu->queue, m->buffer, m->offset, vertices, (size_t)vertex_size);
    wgpuQueueWriteBuffer(gpu->queue, m->buffer, m->index_offset, vertices + vertex_size,
        (size_t)index_size);
    if (data_size) {
        wgpuQueueWriteBuffer(gpu->queue, m->buffer, m->data_offset, vertices + vertex_size +
            index_size + (uint64_t)desc->surface_asset_count * sizeof(vec4), (size_t)data_size);
    }

    box_gpu_debug_mesh_adjacency(gpu, m, (const box_vertex_t*)vertices, desc->vertex_count,
        (const uint32_t*)(vertices + vertex_size));
    ecs_map_insert_ptr(&gpu->meshes, handle, m);
    box_gpu_count(gpu, BOX_GPU_STAT_MESH_CREATED);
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
        box_gpu_count(gpu, BOX_GPU_STAT_ERRORS);
        goto done;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, from->buffer, 0, to->buffer, 0, size);
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, NULL);
    wgpuQueueSubmit(gpu->queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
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
    box_gpu_count(gpu, BOX_GPU_STAT_BUFFER_CREATED);
done:
    if (b) {
        box_gpu_buffer_free(gpu, b);
    }

    return;
}

/** Check whether a buffer holds the bytes of an upload already, and keep them in its mirror
 * when it does not: the uploads of a buffer of at most BOX_GPU_UPLOAD_MIRROR bytes are mirrored
 * on the CPU until a copy or a scatter writes it.
 *
 * @param b The buffer
 * @param u The upload, within the buffer
 * @param data Its bytes
 * @return Whether the upload would write what the buffer holds
 */
static bool box_gpu_upload_same(
    box_gpu_buffer_t *b,
    const box_render_upload_t *u,
    const void *data)
{
    uint32_t first = u->offset / 4u, last = (u->offset + u->size) / 4u, w;
    int32_t words = (int32_t)((b->size / 4u + 31u) / 32u);
    bool result = false;
    if (b->size > BOX_GPU_UPLOAD_MIRROR || !u->size) {
        goto done;
    }

    if (!b->mirror) {
        b->mirror = ecs_os_malloc((ecs_size_t)b->size);
        b->mirror_known = ecs_os_calloc_n(uint32_t, words);
    } else if (b->mirror_version != b->version) {
        ecs_os_memset_n(b->mirror_known, 0, uint32_t, words);
    }

    result = b->mirror_version == b->version;
    for (w = first; result && w < last; w ++) {
        result = (b->mirror_known[w / 32u] >> (w % 32u)) & 1u;
    }

    result = result && !ecs_os_memcmp(b->mirror + u->offset, data, (ecs_size_t)u->size);
    if (!result) {
        ecs_os_memcpy(b->mirror + u->offset, data, (ecs_size_t)u->size);
        for (w = first; w < last; w ++) {
            b->mirror_known[w / 32u] |= 1u << (w % 32u);
        }
    }

done:
    return result;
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
            box_gpu_count(gpu, BOX_GPU_STAT_ERRORS);
            continue;
        }

        if (box_gpu_upload_same(b, u, data)) {
            continue;
        }

        wgpuQueueWriteBuffer(gpu->queue, b->buffer, u->offset, data, u->size);
        b->version = ++ gpu->buffer_writes;
        b->mirror_version = b->version;
    }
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

    if (gpu->view_buffer) {
        wgpuBufferRelease(gpu->view_buffer);
    }

    gpu->view_capacity = capacity;
    gpu->view_buffer = box_gpu_buffer_new(gpu,
        (uint64_t)capacity * BOX_GPU_VIEW_STRIDE, WGPUBufferUsage_Uniform);
done:
    return;
}

/** Check whether a target renders a view.
 *
 * @param frame The target of the packet
 * @param v The view
 * @return Whether the view is assigned to the target, or, when neither is exclusive, the view
 * is under the view root of the target, or the target has none and no surface claims the view
 */
static bool box_gpu_target_has_view(
    const box_render_target_t *frame,
    const box_render_view_t *v)
{
    bool assigned = v->target || frame->exclusive;

    bool root = frame->view_root ? v->parent == frame->view_root : !v->claimed;

    return assigned ? v->target == frame->handle : root;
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
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame)
{
    int32_t i, result = 0, extra = 0, unfogged = 0, slot = 0;
    int32_t count = ecs_vec_count(&packet->views);
    ecs_vec_set_count_t(NULL, &gpu->view_data, uint8_t, count * BOX_GPU_VIEW_STRIDE);
    ecs_vec_clear(&gpu->area_views);
    gpu->origin[0] = packet->origin[0];
    gpu->origin[1] = packet->origin[1];
    gpu->origin[2] = packet->origin[2];
    box_gpu_cull_begin(gpu, packet);
    box_gpu_planar_begin(gpu);
    box_gpu_shadow_begin(gpu, packet->frame);
    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (!box_gpu_target_has_view(frame, v)) {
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
        box_gpu_view_render(packet->local.delta, v, proj, u);
        glm_vec3_copy(ECS_CONST_CAST(float*, v->camera_transform[3]), u->camera);
        u->camera[3] = 1;
        u->viewport[0] = (float)t->desc.render_width;
        u->viewport[1] = (float)t->desc.render_height;
        u->viewport[2] = 1.0f / (float)(t->desc.render_width > 0 ? t->desc.render_width : 1);
        u->viewport[3] = 1.0f / (float)(t->desc.render_height > 0 ? t->desc.render_height : 1);
        box_gpu_history_uniforms(gpu, t, packet, v, proj, u);
        box_gpu_light_uniforms(gpu, v, proj, u);
        box_gpu_shadow_uniforms(gpu, v, proj, result, packet->frame,
            box_gpu_grass_cascades(gpu, packet, v), u);
        box_gpu_atlas_uniforms(gpu, v, u);
        box_gpu_atmosphere_uniforms(gpu, v, u);
        box_gpu_environment_uniforms(gpu, v, u);
        box_gpu_cookie_uniforms(gpu, v, u);
        box_gpu_water_fields_uniforms(gpu, v, u);
        box_gpu_fog_volumes_uniforms(gpu, t, v, u);
        box_gpu_display_uniforms(gpu, packet, v, u);
        glm_vec4_copy(ECS_CONST_CAST(float*, v->water_clip), u->water_clip);
        box_gpu_origin_split(packet->origin, u->origin);
        box_gpu_cull_add(gpu, t, packet, i, result, proj, u);
        *ecs_vec_append_t(NULL, &gpu->area_views, const box_render_view_t*) = v;
        result ++;
    }

    for (i = 0; i < count && result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (!box_gpu_target_has_view(frame, v)) {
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
        box_gpu_shadow_upload(gpu, result);
        box_gpu_view_reserve(gpu, result + extra + unfogged);
        wgpuQueueWriteBuffer(gpu->queue, gpu->view_buffer, 0,
            ecs_vec_first(&gpu->view_data),
            (size_t)(result + extra + unfogged) * BOX_GPU_VIEW_STRIDE);
        box_gpu_light_areas(gpu, packet);
    }

    return result;
}

/** Record the star fields of a view once per region of its stencil that sees the outdoors.
 *
 * @param gpu The backend
 * @param pass The pass
 * @param t The target
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @return Whether a star field was drawn, which replaced the pipeline and groups
 */
static bool box_gpu_draw_stars(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    bool result = false;
    int32_t region = -1;

    while (box_gpu_portal_stencil_next(pass, v, &region)) {
        result = box_gpu_star_fields_draw(gpu, pass, t, format, packet, v) || result;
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
        wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 1, &offset);
        wgpuRenderPassEncoderSetBindGroup(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    return result;
}

/** The render pass of a view the batches record into, which a soft particle pool splits */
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
    bool hidden;                    /**< None of the transmissive instances of the view is
                                     *   visible: they do not draw, without a snapshot
                                     *   (box_gpu_cull_glass_hidden) */
    box_gpu_snapshot_t *snapshot;   /**< Snapshot the image is copied into before transmissive
                                     *   draws (box_gpu_draw_snapshot), NULL without them */
    int32_t snapshots;              /**< Snapshots the pass took, at most
                                     *   BOX_GPU_TRANSMISSION_SNAPSHOTS */
    int32_t plan[BOX_GPU_TRANSMISSION_SNAPSHOTS]; /**< Draws of the view the snapshots are
                                     *   taken before, ascending
                                     *   (box_gpu_transmission_plan) */
    int32_t planned;                /**< Snapshots in plan */
    WGPUTexture source;             /**< Texture of the color attachment, which the snapshot
                                     *   copies */
    WGPUTexture depth_texture;      /**< Texture of the depth attachment, which the snapshot
                                     *   copies next to its color */
    int32_t front;                  /**< Index of the draw after the last transmissive draw of
                                     *   a view with fog volumes, before which the volumes apply
                                     *   the rays in front of the glass, -1 for none */
    WGPUTextureView glass;          /**< Depth of the nearest transmissive surfaces over the
                                     *   opaque depth, NULL until box_gpu_draw_glass */
} box_gpu_view_pass_t;

/** Begin a pass of a view that continues the image and depth of the pass before it, counted
 * among the forward passes.
 *
 * @param gpu The backend
 * @param vp The pass of the view
 * @param read_only Whether the depth is read only, so the pass can sample it
 * @return The pass
 */
static WGPURenderPassEncoder box_gpu_view_pass_continue(
    box_gpu_t *gpu,
    const box_gpu_view_pass_t *vp,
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
        .depthStoreOp = vp->snapshot && vp->snapshots < vp->planned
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
        .depthStencilAttachment = &depth
    };

    box_gpu_count(gpu, BOX_GPU_STAT_FORWARD_PASS);

    return box_gpu_profile_render_pass(gpu, vp->encoder, &desc, "forward");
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
    WGPURenderPipeline bound = NULL;
    WGPUBindGroup material = NULL, instances = NULL;
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    int32_t i;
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
    WGPURenderPassEncoder pass = box_gpu_profile_render_pass(gpu, vp->encoder,
        &(WGPURenderPassDescriptor){ .depthStencilAttachment = &depth }, "forward glass");
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        if (!b->transmissive) {
            continue;
        }

        WGPURenderPipeline pipeline = box_gpu_prepass_pipeline(gpu, b,
            WGPUTextureFormat_Undefined, false);
        if (!pipeline || d->skip) {
            continue;
        }

        if (pipeline != bound) {
            wgpuRenderPassEncoderSetPipeline(pass, pipeline);
            bound = pipeline;
        }

        WGPUBindGroup layers = box_gpu_forward_group(gpu, packet, b);
        if (layers != material) {
            wgpuRenderPassEncoderSetBindGroup(pass, 1, layers, 1, &(uint32_t){0});
            material = layers;
        }

        if (box_gpu_cull_draw(gpu, pass, packet, d, 2, false, true, &instances)) {
            box_gpu_count(gpu, BOX_GPU_STAT_DRAW);
        }
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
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
 * @param last Whether nothing draws after the particles
 * @return Whether the pipeline and material bound before are lost
 */
static bool box_gpu_draw_particles(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    uint32_t offset,
    bool last)
{
    bool result = true, rebind = true;
    if (!vp->soft && !vp->fog && !vp->planets) {
        result = box_gpu_particles_draw(gpu, vp->pass, format, v, NULL);
        rebind = result;
    } else {
        wgpuRenderPassEncoderEnd(vp->pass);
        wgpuRenderPassEncoderRelease(vp->pass);
        if (vp->fog && vp->front >= 0) {
            box_gpu_draw_glass(gpu, vp, packet, v, group, slot);
        }

        vp->pass = box_gpu_view_pass_continue(gpu, vp, true);
        wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
        int32_t region = -1;
        while (vp->planets && box_gpu_portal_stencil_next(vp->pass, v, &region)) {
            box_gpu_planets_draw(gpu, vp->pass, t, format, packet, v, vp->depth_sample);
        }

        if (vp->fog) {
            box_gpu_fog_volumes_draw(gpu, vp->pass, t, format, packet, v, vp->depth_sample,
                vp->glass, BOX_GPU_FOG_SEGMENT_BEHIND);
        }

        box_gpu_particles_draw(gpu, vp->pass, format, v, vp->depth_sample);
        rebind = !last;
        if (!last) {
            wgpuRenderPassEncoderEnd(vp->pass);
            wgpuRenderPassEncoderRelease(vp->pass);
            vp->pass = box_gpu_view_pass_continue(gpu, vp, false);
        }
    }

    if (rebind) {
        wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
        wgpuRenderPassEncoderSetBindGroup(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    return result;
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
 */
static void box_gpu_draw_fog_front(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    uint32_t offset)
{
    wgpuRenderPassEncoderEnd(vp->pass);
    wgpuRenderPassEncoderRelease(vp->pass);
    vp->pass = box_gpu_view_pass_continue(gpu, vp, true);
    wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
    box_gpu_fog_volumes_draw(gpu, vp->pass, t, format, packet, v, vp->depth_sample, vp->glass,
        BOX_GPU_FOG_SEGMENT_FRONT);
    wgpuRenderPassEncoderEnd(vp->pass);
    wgpuRenderPassEncoderRelease(vp->pass);
    vp->pass = box_gpu_view_pass_continue(gpu, vp, false);
    wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
}

/** End the pass of a view before a transmissive draw, copy its image into the snapshot and
 * blur its pyramid (box_gpu_transmission_record), then continue in a new pass with the groups
 * of the forward pass bound again.
 *
 * It holds everything the view drew before back to front, 2D shapes, particles, fog volumes and
 * the blended meshes behind the glass. Each snapshot of the frame overwrites the same texture;
 * only the first copies the depth, which no blended or transmissive draw writes.
 *
 * @param gpu The backend
 * @param vp The pass of the view, its pass replaced
 * @param v The view
 * @param group The bind group of the view
 * @param offset Offset of the uniforms of the view in the view buffer
 */
static void box_gpu_draw_snapshot(
    box_gpu_t *gpu,
    box_gpu_view_pass_t *vp,
    const box_render_view_t *v,
    WGPUBindGroup group,
    uint32_t offset)
{
    wgpuRenderPassEncoderEnd(vp->pass);
    wgpuRenderPassEncoderRelease(vp->pass);
    box_gpu_transmission_record(gpu, vp->snapshot, vp->encoder, vp->source,
        vp->snapshots ? NULL : vp->depth_texture);
    vp->snapshots ++;
    vp->pass = box_gpu_view_pass_continue(gpu, vp, false);
    wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(vp->pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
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
 * Each level draws its marks, then the meshes of its areas, each tested against the region of
 * its area, and in each level of the outdoors the grass blades.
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
        BOX_PORTAL_OWNER_OUTDOORS);
    int32_t levels = box_gpu_portal_stencil_levels(packet, v);
    bool wired = v->debug.wireframe == WireframeOnly;
    WGPURenderPipeline bound = NULL;
    WGPUBindGroup material = NULL, instances = NULL;
    uint32_t material_kind = 0;
    int32_t i, level;

    for (level = 0; level < levels; level ++) {
        if (box_gpu_portal_stencil_draw(gpu, pass, format, packet, v, level)) {
            bound = NULL;
            material = NULL;
            instances = NULL;
        }

        for (i = 0; cv && tests && i < cv->draw_count; i ++) {
            const box_gpu_cull_draw_t *d = ecs_vec_get_t(
                &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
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

            if (pipeline != bound) {
                wgpuRenderPassEncoderSetPipeline(pass, pipeline);
                bound = pipeline;
            }

            wgpuRenderPassEncoderSetStencilReference(pass, test->ref);

            WGPUBindGroup group = box_gpu_forward_group(gpu, packet, b);
            uint32_t kind = box_gpu_draw_kind(b, false);
            if (group != material || kind != material_kind) {
                wgpuRenderPassEncoderSetBindGroup(pass, 1, group, 1, &kind);
                material = group;
                material_kind = kind;
            }

            if (box_gpu_cull_draw(gpu, pass, packet, d, 2, false, true, &instances)) {
                box_gpu_count(gpu, BOX_GPU_STAT_DRAW);
            }
        }

        bool blades = outdoors.levels & (1u << level);
        if (blades && box_gpu_portal_stencil_grass(gpu, pass, packet, v, format,
            phase == 1 ? BOX_GPU_GRASS_EARLY : BOX_GPU_GRASS_ALL))
        {
            bound = NULL;
            material = NULL;
        }
    }
}

/** Record the indirect draws of the batches a view renders in a pass, in packet order.
 *
 * After the 3D meshes shared by every view come the sky and star fields of a view, the blended
 * layers around the ground of a planet (box_render_batch_t.atmosphere), its planet shells, fog
 * volumes and particles, then its 2D shapes and other blended draws.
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
 * draw of a view after its depth prepasses. A view with portal regions draws only the batches
 * of the areas it sees, those of one area tested against its region but for the opaque meshes
 * of phase 3; phase 0 and 1 draw the opaque meshes level by level first (box_gpu_draw_levels)
 */
static void box_gpu_draw_batches(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    box_gpu_view_pass_t *vp,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    int32_t phase)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    WGPURenderPipeline bound = NULL;
    WGPUBindGroup material = NULL, instances = NULL;
    uint32_t material_kind = 0;
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    uint32_t fogged = offset;
    bool sky = phase == 1 || !box_gpu_atmosphere_sky(gpu, v);
    bool stars = phase == 1 || !box_gpu_star_fields_ready(gpu, v);
    bool particles = phase == 1;
    bool wired = v->debug.wireframe == WireframeOnly;
    box_gpu_portal_test_t *tests = box_gpu_portal_stencil_tests(gpu, packet, v, cv);
    bool ordered = v->region_count && phase < 2;
    int32_t i;
    vp->front = -1;
    vp->glass = NULL;
    vp->planned = vp->snapshot && phase != 1
        ? box_gpu_transmission_plan(gpu, t, packet, v, cv, vp->plan)
        : 0;
    for (i = 0; vp->fog && vp->snapshot && cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
        if (ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch)->transmissive) {
            vp->front = i + 1;
        }
    }

    if (vp->front >= 0) {
        offset = box_gpu_fog_volumes_unfogged(gpu, slot);
        wgpuRenderPassEncoderSetBindGroup(vp->pass, 0, group, 1, &offset);
    }

    if (ordered) {
        box_gpu_draw_levels(gpu, vp->pass, format, packet, v, cv, tests, phase);
    }

    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        if (i == vp->front && vp->glass) {
            offset = fogged;
            box_gpu_draw_fog_front(gpu, t, vp, format, packet, v, group, offset);
            bound = NULL;
            material = NULL;
            instances = NULL;
        }

        box_gpu_portal_test_t test = box_gpu_portal_stencil_of(tests, i);
        bool portal = test.tested && !(phase == 3 && box_gpu_prepass_draws(b));
        WGPURenderPipeline pipeline = box_gpu_forward_pipeline_tested(gpu, format, b,
            phase == 3, false, portal);
        bool mesh = b->view == -1 && box_render_is_mesh(b->pipeline);
        if (!sky && !mesh) {
            sky = true;
            if (box_gpu_draw_sky(gpu, t, vp->pass, format, v, group, offset)) {
                bound = NULL;
                material = NULL;
                instances = NULL;
            }
        }

        if (!stars && !mesh) {
            stars = true;
            if (box_gpu_draw_stars(gpu, vp->pass, t, format, packet, v)) {
                bound = NULL;
                material = NULL;
                instances = NULL;
            }
        }

        if (!particles && !mesh && !b->atmosphere) {
            particles = true;
            if (box_gpu_draw_particles(gpu, t, vp, format, packet, v, group, slot, offset,
                false)) {
                bound = NULL;
                material = NULL;
                instances = NULL;
            }
        }

        if (vp->snapshots < vp->planned && i == vp->plan[vp->snapshots]) {
            box_gpu_draw_snapshot(gpu, vp, v, group, offset);
            bound = NULL;
            material = NULL;
            instances = NULL;
        }

        if (!pipeline || (phase == 1 && !mesh) || (wired && box_render_is_mesh(b->pipeline))) {
            continue;
        }

        if (d->skip || (vp->hidden && b->transmissive)) {
            continue;
        }

        if (!test.levels || (ordered && box_gpu_draw_leveled(b))) {
            continue;
        }

        if (pipeline != bound) {
            wgpuRenderPassEncoderSetPipeline(vp->pass, pipeline);
            bound = pipeline;
        }

        if (tests) {
            wgpuRenderPassEncoderSetStencilReference(vp->pass, test.ref);
        }

        WGPUBindGroup group = box_gpu_forward_group(gpu, packet, b);
        uint32_t kind = box_gpu_draw_kind(b, phase == 3);
        if (group != material || kind != material_kind) {
            wgpuRenderPassEncoderSetBindGroup(vp->pass, 1, group, 1, &kind);
            material = group;
            material_kind = kind;
        }

        if (box_gpu_cull_draw(gpu, vp->pass, packet, d, 2, phase == 2 && mesh, true,
            &instances))
        {
            box_gpu_count(gpu, BOX_GPU_STAT_DRAW);
        }
    }

    if (cv && vp->front == cv->draw_count && vp->glass) {
        offset = fogged;
        box_gpu_draw_fog_front(gpu, t, vp, format, packet, v, group, offset);
    }

    if (!sky) {
        box_gpu_draw_sky(gpu, t, vp->pass, format, v, group, offset);
    }

    if (!stars) {
        box_gpu_draw_stars(gpu, vp->pass, t, format, packet, v);
    }

    if (!particles) {
        box_gpu_draw_particles(gpu, t, vp, format, packet, v, group, slot, offset, true);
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
 * @param snapshot Snapshot of a view with transmissive draws, which every phase but 1 copies
 * before its transmissive draws (box_gpu_draw_batches), NULL for none
 * @param source Texture of the color attachment, the HDR image of a view with effects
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
    box_gpu_snapshot_t *snapshot,
    WGPUTexture source)
{
    bool clear = (v->clear.enabled || hdr) && phase != 2;
    WGPURenderPassColorAttachment attachment = {
        .view = hdr ? hdr : color,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store,
        .clearValue = {
            box_gpu_linear(v->clear.color.r),
            box_gpu_linear(v->clear.color.g),
            box_gpu_linear(v->clear.color.b),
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
        .depth_store = phase == 1 || hdr || fog || planets || box_gpu_debug_enabled(v)
            ? WGPUStoreOp_Store
            : WGPUStoreOp_Discard,
        .soft = phase != 1 && box_gpu_particles_soft(gpu, v),
        .fog = fog,
        .planets = planets,
        .snapshot = phase != 1 ? snapshot : NULL,
        .source = source,
        .depth_texture = t->depth,
        .hidden = box_gpu_cull_glass_hidden(gpu, packet, slot)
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
        .depthStencilAttachment = &depth
    };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPUTextureFormat format = hdr ? BOX_GPU_HDR_FORMAT : t->format;
    vp.pass = box_gpu_profile_render_pass(gpu, encoder, &desc, "forward");
    box_gpu_count(gpu, BOX_GPU_STAT_FORWARD_PASS);
    if (phase == 3) {
        int32_t region = -1;
        while (box_gpu_portal_stencil_next(vp.pass, v, &region)) {
            box_gpu_environment_draw_background(gpu, vp.pass, format, v, offset);
        }
    } else if (phase != 2) {
        box_gpu_environment_draw_background(gpu, vp.pass, format, v, offset);
    }

    wgpuRenderPassEncoderSetBindGroup(vp.pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(vp.pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    if (!v->region_count || phase >= 2) {
        box_gpu_portal_stencil_grass(gpu, vp.pass, packet, v, format,
            phase == 1 ? BOX_GPU_GRASS_EARLY : phase == 2 ? BOX_GPU_GRASS_LATE
                : BOX_GPU_GRASS_ALL);
    }

    box_gpu_draw_batches(gpu, t, &vp, format, packet, v, group, slot, phase);
    wgpuRenderPassEncoderEnd(vp.pass);
    wgpuRenderPassEncoderRelease(vp.pass);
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
    if (!box_gpu_view_write(gpu, t, packet, frame)) {
        goto done;
    }

    box_gpu_portal_stencil_upload(gpu, packet);

    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        if (!box_gpu_target_has_view(frame, v)) {
            continue;
        }

        WGPUTextureView hdr = box_gpu_effects_begin(gpu, t, packet, v);
        box_gpu_display_copy(gpu, t, encoder, packet, v, slot);
        WGPUTexture source = hdr ? box_gpu_effects_image(gpu) : texture;
        bool occludes = box_gpu_cull_occludes(gpu, slot);
        box_gpu_atmosphere_view(gpu, t, encoder, packet, v);
        box_gpu_light_cluster(gpu, t, encoder, v, slot);
        bool prepasses = box_gpu_draw_prepasses(gpu, packet, v, slot);
        box_gpu_cull_record(gpu, encoder, slot);
        box_gpu_grass_record(gpu, encoder, packet, v, slot, prepasses);
        box_gpu_shadow_render(gpu, encoder, packet, i, slot);
        box_gpu_planar_render(gpu, t, encoder, packet, v, slot);
        box_gpu_draw_prewarm(gpu, hdr ? BOX_GPU_HDR_FORMAT : t->format, v,
            v->lights.enabled && (v->features & BOX_RENDER_FEATURE_DEPTH_PREPASS) &&
            box_camera_has_depth(&v->camera_data));
        WGPUTextureView ao = prepasses ? box_gpu_gtao_begin(gpu, t, packet, v) : NULL;
        box_gpu_snapshot_t *snapshot = v->debug.wireframe == WireframeOnly ? NULL :
            box_gpu_transmission_begin(gpu, t, packet, slot, source,
                hdr ? BOX_GPU_HDR_FORMAT : t->format);
        WGPUBindGroup group = box_gpu_light_group(gpu, t, v, slot, ao, snapshot);
        box_gpu_terrain_bake(gpu, encoder, packet, v, group, slot);
        box_gpu_fog_volumes_inject(gpu, t, encoder, packet, v, group, slot);
        if (prepasses) {
            box_gpu_draw_prepass(gpu, t, encoder, packet, v, group, slot, false);
            if (occludes) {
                box_gpu_cull_record_late(gpu, encoder, t->depth_view, slot);
                box_gpu_grass_record_late(gpu, encoder, packet, v, slot);
                box_gpu_draw_prepass(gpu, t, encoder, packet, v, group, slot, true);
                box_gpu_shadow_grass_late(gpu, encoder, packet, i, slot);
            }

            if (ao) {
                box_gpu_gtao_record(gpu, t, encoder, v);
            }

            box_gpu_draw_pass(gpu, t, encoder, color, hdr, packet, v, group, slot, 3,
                snapshot, source);
        } else {
            box_gpu_draw_pass(gpu, t, encoder, color, hdr, packet, v, group, slot,
                occludes ? 1 : 0, snapshot, source);
            if (occludes) {
                box_gpu_cull_record_late(gpu, encoder, t->depth_view, slot);
                box_gpu_grass_record_late(gpu, encoder, packet, v, slot);
                box_gpu_draw_pass(gpu, t, encoder, color, hdr, packet, v, group, slot, 2,
                    snapshot, source);
            }
        }

        if (hdr) {
            box_gpu_effects_run(gpu, t, encoder, packet, v, color);
        }

        if (box_gpu_debug_enabled(v)) {
            box_gpu_debug_record(gpu, t, encoder, color, packet, v, group, slot);
        }

        wgpuBindGroupRelease(group);

        box_gpu_count(gpu, BOX_GPU_STAT_PASS);
        slot ++;
    }

    box_gpu_cull_finish(gpu, encoder, packet);
done:
    return;
}

#endif
