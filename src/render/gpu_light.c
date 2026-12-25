/**
 * @file render/gpu_light.c
 * @brief Light uniforms, the cluster pass and the light and reflection probe bindings of the
 * forward pass.
 *
 * Every view with point or spot lights or reflection probes runs etc/shaders/cluster.wgsl before
 * it draws: it lists, per cluster of the view frustum, the lights that reach it and the probes
 * that overlap it in one shared index list.
 *
 * The list starts from a budget and grows to what the pass allocated, read back a few frames
 * later.
 */

#include "gpu.h"
#include "gpu_cull.h"
#include "gpu_environment.h"
#include "gpu_atmosphere.h"
#include "gpu_bake.h"
#include "gpu_terrain.h"
#include "reflect.h"
#include "packet_light.h"
#include "packet_water.h"
#include "gpu_effects.h"
#include "gpu_fog_volume.h"
#include "gpu_light.h"
#include "gpu_planar.h"
#include "gpu_shadow.h"
#include "gpu_texture.h"
#include "gpu_transmission.h"
#include "gpu_water.h"

#ifdef BOX_RENDER_WGPU

/** Clusters across the image */
#define BOX_GPU_CLUSTER_X (16)

/** Clusters down the image */
#define BOX_GPU_CLUSTER_Y (9)

/** Depth slices of the view frustum */
#define BOX_GPU_CLUSTER_Z (24)

/** Clusters per axis of one workgroup of the cluster shader */
#define BOX_GPU_CLUSTER_GROUP (4)

/** Clusters of a view */
#define BOX_GPU_CLUSTER_COUNT ((uint64_t)BOX_GPU_CLUSTER_X * BOX_GPU_CLUSTER_Y * BOX_GPU_CLUSTER_Z)

/** Words before the index list: the allocated entries, then offset and count word per cluster */
#define BOX_GPU_CLUSTER_HEADER (1 + 2 * BOX_GPU_CLUSTER_COUNT)

/** Largest cluster buffer, the default maxStorageBufferBindingSize of WebGPU */
#define BOX_GPU_CLUSTER_BYTES_MAX ((uint64_t)128 * 1024 * 1024)

/** Point and spot lights per cluster the light index list of a view starts from at most */
#define BOX_GPU_CLUSTER_BUDGET_LIGHTS (32)

/** Reflection probes a cluster lists at most, CLUSTER_PROBES of etc/shaders/include/lights.wgsl */
#define BOX_GPU_CLUSTER_PROBES (8)

/** Anisotropic samples of the cookie sampler, which filters along the long axis of the footprint
 * of a pixel etc/shaders/include/cookie.wgsl gives */
#define BOX_GPU_COOKIE_ANISOTROPY (16)

/** Cull passes after which the cluster buffer of a view that no target rendered is released */
#define BOX_GPU_CLUSTER_IDLE (240)

/** Frames the index list of a view must be four times larger than its passes allocate before it
 * shrinks, so a light that comes and goes, such as a flash, doesn't shrink and regrow it */
#define BOX_GPU_CLUSTER_SHRINK_FRAMES (300)

/** Entries the index list holds at most within BOX_GPU_CLUSTER_BYTES_MAX */
#define BOX_GPU_CLUSTER_ENTRIES_MAX (BOX_GPU_CLUSTER_BYTES_MAX / sizeof(uint32_t) - \
    BOX_GPU_CLUSTER_HEADER)

/** State of the read back of the entries a cluster pass allocated */
typedef enum box_gpu_cluster_readback_t {
    BOX_GPU_CLUSTER_FREE,       /**< No copy in flight */
    BOX_GPU_CLUSTER_COPIED,     /**< The copy is recorded, mapped once a later frame starts */
    BOX_GPU_CLUSTER_MAPPING,    /**< The copy is being mapped */
    BOX_GPU_CLUSTER_MAPPED,     /**< The copy can be read */
    BOX_GPU_CLUSTER_FAILED,     /**< The map failed */
    BOX_GPU_CLUSTER_ABANDONED   /**< Freed while mapping, the map callback frees it */
} box_gpu_cluster_readback_t;

/** Get the bytes of a cluster buffer.
 *
 * @param entries Entries of its index list
 * @return The bytes
 */
static uint64_t box_gpu_cluster_bytes(
    uint64_t entries)
{
    return (BOX_GPU_CLUSTER_HEADER + entries) * sizeof(uint32_t);
}

/** Get the reflection probes a cluster lists at most.
 *
 * @param probes Reflection probes the clusters of a view list
 * @return The probes, at most BOX_GPU_CLUSTER_PROBES
 */
static uint64_t box_gpu_cluster_probes(
    uint64_t probes)
{
    return probes < BOX_GPU_CLUSTER_PROBES ? probes : BOX_GPU_CLUSTER_PROBES;
}

/** Get the entries an index list holds when every light reaches every cluster and every
 * cluster lists its most probes.
 *
 * @param lights Point and spot lights
 * @param probes Reflection probes the clusters list
 * @return The entries, at most BOX_GPU_CLUSTER_ENTRIES_MAX
 */
static uint64_t box_gpu_cluster_limit(
    uint64_t lights,
    uint64_t probes)
{
    uint64_t result = BOX_GPU_CLUSTER_COUNT * (lights + box_gpu_cluster_probes(probes));

    return result < BOX_GPU_CLUSTER_ENTRIES_MAX ? result : BOX_GPU_CLUSTER_ENTRIES_MAX;
}

/** Get the entries an index list starts from.
 *
 * @param lights Point and spot lights
 * @param probes Reflection probes the clusters list
 * @return BOX_GPU_CLUSTER_BUDGET_LIGHTS or fewer lights and the most probes in every cluster
 */
static uint64_t box_gpu_cluster_budget(
    uint64_t lights,
    uint64_t probes)
{
    return box_gpu_cluster_limit(
        lights < BOX_GPU_CLUSTER_BUDGET_LIGHTS ? lights : BOX_GPU_CLUSTER_BUDGET_LIGHTS, probes);
}

/** Round entries up to a power of two, within a limit.
 *
 * @param entries Entries
 * @param limit Largest result
 * @return The entries rounded up, at most limit
 */
static uint64_t box_gpu_cluster_round(
    uint64_t entries,
    uint64_t limit)
{
    uint64_t result = 1;
    while (result < entries) {
        result <<= 1;
    }

    return result < limit ? result : limit;
}

/** Create a cluster buffer.
 *
 * @param gpu The backend
 * @param bytes Bytes of the buffer
 * @return The buffer
 */
static WGPUBuffer box_gpu_cluster_buffer_new(
    box_gpu_t *gpu,
    uint64_t bytes)
{
    WGPUBufferDescriptor desc = {
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc,
        .size = bytes
    };

    return wgpuDeviceCreateBuffer(gpu->device, &desc);
}

/** Release the buffers of the cluster state of a view and the state, which the map callback
 * frees instead while its read back is mapping.
 *
 * @param gpu The backend
 * @param c The state
 */
static void box_gpu_cluster_free(
    box_gpu_t *gpu,
    box_gpu_cluster_t *c)
{
    if (c->buffer) {
        wgpuBufferRelease(c->buffer);
        gpu->gauge.cluster_entries -= (int64_t)c->entries;
    }

    BOX_GPU_RELEASE(c->readback, wgpuBufferRelease);
    if (c->state == BOX_GPU_CLUSTER_MAPPING) {
        c->state = BOX_GPU_CLUSTER_ABANDONED;
    } else {
        ecs_os_free(c);
    }
}

void box_gpu_light_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[4] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Compute, sizeof(box_gpu_view_uniforms_t)),
        box_gpu_entry_readonly(1, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(2, WGPUShaderStage_Compute),
        box_gpu_entry_readonly(3, WGPUShaderStage_Compute, 0)
    };
    WGPUBindGroupLayoutDescriptor layout = { .entryCount = 4, .entries = entries };
    WGPUBufferDescriptor empty = {
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(box_render_light_t)
    };
    WGPUBufferDescriptor no_probes = {
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(box_render_reflection_probe_t)
    };
    box_gpu_lights_t *l = ecs_os_calloc_t(box_gpu_lights_t);
    gpu->lights = l;
    l->cluster_layout = box_gpu_bind_layout_create(gpu, &layout);
    l->cluster_pipeline_layout = box_gpu_pipeline_layout1(gpu, l->cluster_layout);
    l->none = wgpuDeviceCreateBuffer(gpu->device, &empty);
    l->no_probes = wgpuDeviceCreateBuffer(gpu->device, &no_probes);
    l->no_clips = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(box_render_clip_t)
    });
    l->no_sectors = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform,
        .size = BOX_GPU_SECTORS_SIZE
    });
    ecs_vec_init_t(NULL, &l->sector_views, const box_render_view_t*, 0);
}

void box_gpu_light_fini(
    box_gpu_t *gpu)
{
    box_gpu_lights_t *l = gpu->lights;
    if (!l) {
        goto done;
    }

    box_gpu_compute_set_release(&l->cluster);
    BOX_GPU_RELEASE(l->none, wgpuBufferRelease);
    BOX_GPU_RELEASE(l->no_clips, wgpuBufferRelease);
    BOX_GPU_RELEASE(l->no_sectors, wgpuBufferRelease);
    BOX_GPU_RELEASE(l->sector_buffer, wgpuBufferRelease);
    ecs_vec_fini_t(NULL, &l->sector_views, const box_render_view_t*);
    BOX_GPU_RELEASE(l->no_probes, wgpuBufferRelease);
    BOX_GPU_RELEASE(l->cluster_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(l->cluster_layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(l);
    gpu->lights = NULL;
done:
    return;
}

/** Get the light buffer of a view.
 *
 * @param gpu The backend
 * @param v The view
 * @return The buffer, NULL when the backend does not have it
 */
static box_gpu_buffer_t* box_gpu_light_buffer(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    return v->lights.buffer
        ? ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, v->lights.buffer)
        : NULL;
}

/** Get the reflection probe buffer of a view.
 *
 * @param gpu The backend
 * @param v The view
 * @return The buffer, NULL when the view has none or the backend does not have it
 */
static box_gpu_buffer_t* box_gpu_probe_buffer(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    return v->reflections
        ? ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, v->reflections)
        : NULL;
}

/** Count the reflection probes the clusters of a view list.
 *
 * @param gpu The backend
 * @param v The view
 * @return The probes before the scene probe that the reflection probe buffer holds, 0 when
 *         the view is unlit
 */
static uint32_t box_gpu_cluster_probe_count(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    box_gpu_buffer_t *b = box_gpu_probe_buffer(gpu, v);
    uint32_t capacity = b ? b->size / (uint32_t)sizeof(box_render_reflection_probe_t) : 0;

    return v->lights.enabled ? glm_min(v->reflection_listed, capacity) : 0;
}

void box_gpu_light_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    mat4 proj,
    box_gpu_view_uniforms_t *u)
{
    const Camera *c = &v->camera_data;
    const box_render_view_lights_t *l = &v->lights;
    box_gpu_buffer_t *b = box_gpu_light_buffer(gpu, v);
    uint32_t capacity = b ? b->size / (uint32_t)sizeof(box_render_light_t) : 0;
    float near_ = glm_max(c->near_, 1e-3f);
    float far_ = c->far_ > near_ ? c->far_ : glm_max(BOX_CAMERA_FAR, near_ * 2.0f);
    glm_mat4_copy(ECS_CONST_CAST(vec4*, v->view_matrix), u->view);
    glm_vec4_copy(ECS_CONST_CAST(float*, l->ambient_sky), u->ambient_sky);
    glm_vec4_copy(ECS_CONST_CAST(float*, l->ambient_ground), u->ambient_ground);
    u->cluster[0] = proj[0][0] != 0 ? 1.0f / proj[0][0] : 1.0f;
    u->cluster[1] = proj[1][1] != 0 ? 1.0f / proj[1][1] : 1.0f;
    u->cluster[2] = near_;
    u->cluster[3] = far_;
    u->lights[1] = glm_min(l->count, capacity);
    u->lights[0] = glm_min(l->directional, u->lights[1]);
    u->lights[2] = l->enabled ? 1u : v->impostor ? v->impostor + 1u : 0u;
    u->lights[3] = c->ortho ? 1u : 0u;
    u->grid[0] = BOX_GPU_CLUSTER_X;
    u->grid[1] = BOX_GPU_CLUSTER_Y;
    u->grid[2] = BOX_GPU_CLUSTER_Z;
    u->grid[3] = box_gpu_cluster_probe_count(gpu, v);
    if (box_gpu_reflect_of(gpu, v)) {
        box_gpu_buffer_t *p = box_gpu_probe_buffer(gpu, v);
        uint32_t probes = p->size / (uint32_t)sizeof(box_render_reflection_probe_t);
        u->reflection[0] = glm_min(v->reflection_count, probes);
    }
}

/** Count the point and spot lights a view shades with.
 *
 * @param gpu The backend
 * @param v The view
 * @return The lights after the directional ones that the light buffer holds
 */
static uint64_t box_gpu_cluster_lights(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    box_gpu_buffer_t *b = box_gpu_light_buffer(gpu, v);
    uint32_t capacity = b ? b->size / (uint32_t)sizeof(box_render_light_t) : 0;
    uint32_t count = glm_min(v->lights.count, capacity);

    return count > v->lights.directional ? count - v->lights.directional : 0;
}

/** Check whether a view runs the cluster pass.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view is lit and has point or spot lights or probes the clusters list
 */
static bool box_gpu_cluster_runs(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    return v->lights.enabled &&
        (box_gpu_cluster_lights(gpu, v) || box_gpu_cluster_probe_count(gpu, v));
}

/** Get the cluster state of a view in a target, created on first use.
 *
 * The state is kept per view and target, not per slot: the slots of every target start at 0,
 * so the views of two targets that shared a slot would resize each other's index list.
 *
 * @param gpu The backend
 * @param t The target that renders the view
 * @param v The view
 * @return The state
 */
static box_gpu_cluster_t* box_gpu_cluster_get(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v)
{
    box_gpu_view_state_t *state = box_gpu_view_state(gpu, t, v);
    box_gpu_cluster_t *result = state->cluster;
    if (!result) {
        result = ecs_os_calloc_t(box_gpu_cluster_t);
        result->oversized = -1;
        state->cluster = result;
    }

    result->stamp = gpu->cull->stamp;

    return result;
}

/** Replace the cluster buffer of a view slot with one of another size.
 *
 * @param gpu The backend
 * @param c The cluster state of the slot
 * @param entries Entries of the new index list
 */
static void box_gpu_cluster_resize(
    box_gpu_t *gpu,
    box_gpu_cluster_t *c,
    uint64_t entries)
{
    if (c->buffer) {
        wgpuBufferRelease(c->buffer);
        gpu->gauge.cluster_entries -= (int64_t)c->entries;
    }

    c->buffer = box_gpu_cluster_buffer_new(gpu, box_gpu_cluster_bytes(entries));
    c->entries = entries;
    c->oversized = -1;
    gpu->gauge.cluster_entries += (int64_t)entries;
    gpu->pending.cluster_resizes ++;
}

/** Receive the map of the read back of a cluster pass.
 *
 * @param status Whether the map succeeded
 * @param message Unused
 * @param userdata1 The cluster state of the view
 * @param userdata2 Unused
 */
static void box_gpu_cluster_on_map(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_cluster_t *c = userdata1;
    (void)message;
    (void)userdata2;
    if (c->state == BOX_GPU_CLUSTER_ABANDONED) {
        ecs_os_free(c);
    } else {
        c->state = status == WGPUMapAsyncStatus_Success
            ? BOX_GPU_CLUSTER_MAPPED
            : BOX_GPU_CLUSTER_FAILED;
    }
}

/** Resize the index list of a slot to the entries its last read back pass allocated.
 *
 * A list that was too small grows quietly to the next power of two. Only a list at its largest
 * that still cut a pass is reported, once until a pass fits again; the entries the list held in
 * that pass decide, since the read back can be from a pass with more lights than now.
 *
 * A list four times too large for BOX_GPU_CLUSTER_SHRINK_FRAMES shrinks to twice the most a pass
 * allocated in that time, so a light that comes and goes doesn't shrink and regrow it.
 *
 * @param gpu The backend
 * @param c The cluster state of the slot
 * @param allocated Entries the pass allocated
 * @param lights Point and spot lights of the view
 * @param probes Reflection probes the clusters of the view list
 */
static void box_gpu_cluster_fit(
    box_gpu_t *gpu,
    box_gpu_cluster_t *c,
    uint64_t allocated,
    uint64_t lights,
    uint64_t probes)
{
    uint64_t limit = box_gpu_cluster_limit(lights, probes);
    uint64_t budget = box_gpu_cluster_budget(lights, probes);
    uint64_t held = c->copied ? c->copied : c->entries;
    bool cut = false;
    if (allocated > c->entries) {
        uint64_t grown = box_gpu_cluster_round(allocated, limit);
        if (grown > c->entries) {
            ecs_dbg("the clusters of a view needed %u light and probe index entries but held "
                "%u; the list grows to %u entries", (uint32_t)allocated,
                (uint32_t)c->entries, (uint32_t)grown);
            box_gpu_cluster_resize(gpu, c, grown);
        } else {
            cut = c->entries >= BOX_GPU_CLUSTER_ENTRIES_MAX && allocated > held;
        }
    }

    if (cut) {
        if (!c->cut) {
            ecs_warn("the clusters of a view needed %u light and probe index entries but held "
                "%u, so some clusters missed lights or reflection probes; the list stays at its "
                "largest, %u entries", (uint32_t)allocated, (uint32_t)held,
                (uint32_t)c->entries);
        }

        c->oversized = -1;
    } else if (allocated * 4 < c->entries) {
        if (c->oversized < 0) {
            c->oversized = gpu->cull->frame;
            c->peak = 0;
        }

        if (allocated > c->peak) {
            c->peak = allocated;
        }

        if (gpu->cull->frame - c->oversized >= BOX_GPU_CLUSTER_SHRINK_FRAMES) {
            uint64_t shrunk = box_gpu_cluster_round(c->peak * 2, limit);
            shrunk = shrunk > budget ? shrunk : budget;
            if (shrunk < c->entries) {
                ecs_dbg("the clusters of a view needed at most %u light and probe index "
                    "entries for %u frames; the list shrinks from %u to %u entries",
                    (uint32_t)c->peak, BOX_GPU_CLUSTER_SHRINK_FRAMES, (uint32_t)c->entries,
                    (uint32_t)shrunk);
                box_gpu_cluster_resize(gpu, c, shrunk);
            }

            c->oversized = -1;
        }
    } else {
        c->oversized = -1;
    }

    c->cut = cut;
}

/** Advance the read back of the entries the cluster pass of a view allocated.
 *
 * @param gpu The backend
 * @param c The cluster state of the view
 * @param lights Point and spot lights of the view
 * @param probes Reflection probes the clusters of the view list
 */
static void box_gpu_cluster_poll(
    box_gpu_t *gpu,
    box_gpu_cluster_t *c,
    uint64_t lights,
    uint64_t probes)
{
#ifndef __EMSCRIPTEN__
    if (c->state == BOX_GPU_CLUSTER_MAPPING) {
        box_gpu_poll(gpu);
    }
#endif

    if (c->state == BOX_GPU_CLUSTER_MAPPED) {
        const uint32_t *allocated = wgpuBufferGetConstMappedRange(
            c->readback, 0, sizeof(uint32_t));
        uint64_t value = allocated ? *allocated : 0;
        wgpuBufferUnmap(c->readback);
        c->state = BOX_GPU_CLUSTER_FREE;
        box_gpu_cluster_fit(gpu, c, value, lights, probes);
    } else if (c->state == BOX_GPU_CLUSTER_FAILED) {
        c->state = BOX_GPU_CLUSTER_FREE;
    } else if (c->state == BOX_GPU_CLUSTER_COPIED && gpu->cull->frame > c->frame) {
        c->state = BOX_GPU_CLUSTER_MAPPING;
        gpu->pending.maps[BOX_RENDER_MAP_LIGHT] ++;
        wgpuBufferMapAsync(c->readback, WGPUMapMode_Read, 0, sizeof(uint32_t),
            (WGPUBufferMapCallbackInfo){
                .mode = WGPUCallbackMode_AllowSpontaneous,
                .callback = box_gpu_cluster_on_map,
                .userdata1 = c
            });
    }
}

WGPUBuffer box_gpu_cluster_buffer(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v)
{
    box_gpu_cluster_t *c = box_gpu_cluster_get(gpu, t, v);
    uint64_t lights = box_gpu_cluster_lights(gpu, v);
    uint64_t probes = box_gpu_cluster_probe_count(gpu, v);
    uint64_t budget = box_gpu_cluster_budget(lights, probes);
    if (!c->buffer || c->entries < budget) {
        box_gpu_cluster_resize(gpu, c, budget);
    }

    return c->buffer;
}

/** Get the cluster pipeline, created again when the cluster shader was recompiled; the
 * previous one stays until the new one exists.
 *
 * @param gpu The backend
 * @return The pipeline, NULL while the shader has no module or the first one is created
 */
static WGPUComputePipeline box_gpu_cluster_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_compute_set_t *set = &gpu->lights->cluster;
    box_gpu_compute_entry_t entry = { gpu->lights->cluster_pipeline_layout, "main" };

    return box_gpu_compute_set_update(gpu, set, BOX_RENDER_SHADER_CLUSTER, &entry, 1)
        ? box_gpu_compute_set_pipeline(set, 0) : NULL;
}

void box_gpu_cookie_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u)
{
    const box_render_view_cookie_t *c = &v->lights.cookie;
    if (!v->lights.enabled || !v->lights.directional || !c->texture ||
        !(v->features & BOX_RENDER_FEATURE_COOKIES) || !box_gpu_texture_cookie(gpu, c->texture))
    {
        goto done;
    }

    u->cookie[0] = c->inv_size;
    u->cookie[1] = c->height;
    u->cookie[2] = c->threshold;
    u->cookie[3] = c->softness;
    u->cookie_offset[0] = c->offset[0];
    u->cookie_offset[1] = c->offset[1];
    const box_gpu_cookie_set_t *s = NULL;
    if (c->projection == BOX_RENDER_COOKIE_CLOUDS) {
        double size = 1.0 / (double)c->inv_size;
        s = box_gpu_cookie_set(gpu, v);
        if (!s) {
            goto done;
        }

        double extent = size * (double)(1 << (BOX_GPU_COOKIE_MIPS - 1)) /
            (double)s->windows[0].rate;
        u->cookie[0] = (float)(1.0 / extent);
        u->cookie_offset[0] = (float)box_wrap((double)c->tile[0] * size + c->offset[0], extent);
        u->cookie_offset[1] = (float)box_wrap((double)c->tile[1] * size + c->offset[1], extent);
        box_gpu_cookie_levels(s, v, u);
    }

    u->cookie_offset[2] = c->strength;
    u->cookie_offset[3] = c->density;
    glm_vec3_copy(ECS_CONST_CAST(float*, c->axis_x), u->cookie_x);
    glm_vec3_copy(ECS_CONST_CAST(float*, c->axis_y), u->cookie_y);
    u->cookie_config[0] = 1;
    u->cookie_config[1] = c->projection;
done:
    return;
}

/** Get the view of the light cookie a view binds.
 *
 * @param gpu The backend
 * @param t The target, NULL for the probe and reflection captures
 * @param v The view
 * @return Its cookie texture, else the white one
 */
static WGPUTextureView box_gpu_cookie_view(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v)
{
    const box_render_view_cookie_t *c = &v->lights.cookie;
    WGPUTextureView result = NULL;
    if (t && c->texture && box_gpu_texture_cookie(gpu, c->texture)) {
        const box_gpu_cookie_set_t *s = c->projection == BOX_RENDER_COOKIE_CLOUDS
            ? box_gpu_cookie_set(gpu, v) : NULL;
        result = c->projection != BOX_RENDER_COOKIE_CLOUDS
            ? box_gpu_texture_layered(box_gpu_texture_get(gpu, c->texture))
            : s ? s->view : NULL;
    }

    return result ? result : box_gpu_texture_layered(gpu->no_cookie);
}

WGPUBuffer box_gpu_light_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    uint64_t *size)
{
    box_gpu_buffer_t *b = box_gpu_light_buffer(gpu, v);
    *size = b ? b->size : sizeof(box_render_light_t);

    return b ? b->buffer : gpu->lights->none;
}

/** Record the cluster pass of a view with explicit buffers, when it has point or spot lights or
 * reflection probes.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param v The view
 * @param uniforms Buffer with the uniforms of the view
 * @param offset Byte offset of the uniforms in the buffer
 * @param clusters Cluster buffer the pass writes
 * @param slot Slot that keeps the bind group of the pass
 */
static void box_gpu_light_cluster_with(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    WGPUBuffer uniforms,
    uint32_t offset,
    WGPUBuffer clusters,
    box_gpu_group_t *slot)
{
    box_gpu_buffer_t *p = box_gpu_cluster_probe_count(gpu, v)
        ? box_gpu_probe_buffer(gpu, v)
        : NULL;
    WGPUComputePipeline pipeline = NULL;
    uint64_t light_size = 0;
    if (!box_gpu_cluster_runs(gpu, v)) {
        goto done;
    }

    pipeline = box_gpu_cluster_pipeline(gpu);
    if (!pipeline) {
        goto done;
    }

    WGPUBuffer lights = box_gpu_light_binding(gpu, v, &light_size);
    uint64_t size = wgpuBufferGetSize(clusters);
    WGPUBindGroupEntry entries[4] = {
        { .binding = 0, .buffer = uniforms, .size = sizeof(box_gpu_view_uniforms_t) },
        { .binding = 1, .buffer = lights, .size = light_size },
        { .binding = 2, .buffer = clusters, .size = size },
        {
            .binding = 3,
            .buffer = p ? p->buffer : gpu->lights->no_probes,
            .size = p ? p->size : sizeof(box_render_reflection_probe_t)
        }
    };
    WGPUBindGroup group = box_gpu_group_get(gpu, slot, gpu->lights->cluster_layout, entries, 4);
    box_gpu_encoder_clear_buffer(encoder, clusters, 0, sizeof(uint32_t));
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "light clusters");
    box_gpu_compute_bind_pipeline(pass, pipeline);
    box_gpu_compute_bind_group(pass, 0, group, 1, &offset);
    box_gpu_compute_dispatch(pass,
        (BOX_GPU_CLUSTER_X + BOX_GPU_CLUSTER_GROUP - 1) / BOX_GPU_CLUSTER_GROUP,
        (BOX_GPU_CLUSTER_Y + BOX_GPU_CLUSTER_GROUP - 1) / BOX_GPU_CLUSTER_GROUP,
        (BOX_GPU_CLUSTER_Z + BOX_GPU_CLUSTER_GROUP - 1) / BOX_GPU_CLUSTER_GROUP);
    box_gpu_compute_pass_end(pass);
done:
    return;
}

void box_gpu_light_cluster(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    int32_t slot,
    box_gpu_group_t *group)
{
    box_gpu_cluster_t *c = NULL;
    if (!box_gpu_cluster_runs(gpu, v)) {
        goto done;
    }

    c = box_gpu_cluster_get(gpu, t, v);
    box_gpu_cluster_poll(gpu, c, box_gpu_cluster_lights(gpu, v),
        box_gpu_cluster_probe_count(gpu, v));
    box_gpu_light_cluster_with(gpu, encoder, v, gpu->view_buffer,
        (uint32_t)(slot * BOX_GPU_VIEW_STRIDE), box_gpu_cluster_buffer(gpu, t, v), group);
    if (c->state != BOX_GPU_CLUSTER_FREE) {
        goto done;
    }

    if (!c->readback) {
        c->readback = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
            .size = sizeof(uint32_t)
        });
    }

    box_gpu_encoder_copy_buffer(encoder, c->buffer, 0, c->readback, 0,
        sizeof(uint32_t));
    c->state = BOX_GPU_CLUSTER_COPIED;
    c->frame = gpu->cull->frame;
    c->copied = c->entries;
done:
    return;
}

void box_gpu_light_sectors(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_lights_t *l = gpu->lights;
    int32_t i, count = ecs_vec_count(&l->sector_views), capacity = l->sector_capacity;
    vec4 zero = {0, 0, 0, 0};

    if (count > capacity || !l->sector_buffer) {
        capacity = capacity ? capacity : 2;
        while (capacity < count) {
            capacity *= 2;
        }

        if (l->sector_buffer) {
            wgpuBufferRelease(l->sector_buffer);
        }

        l->sector_capacity = capacity;
        l->sector_buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = (uint64_t)capacity * BOX_GPU_SECTORS_SIZE
        });
    }

    for (i = 0; i < count; i ++) {
        const box_render_view_t *v = *ecs_vec_get_t(&l->sector_views,
            const box_render_view_t*, i);
        uint64_t offset = (uint64_t)i * BOX_GPU_SECTORS_SIZE;
        bool block = v->sector_count > 0 &&
            (uint64_t)v->sector_count * sizeof(vec4) <= BOX_GPU_SECTORS_SIZE &&
            v->sector_first + v->sector_count <= ecs_vec_count(&packet->sectors);

        if (block) {
            wgpuQueueWriteBuffer(gpu->queue, l->sector_buffer, offset,
                ecs_vec_get_t(&packet->sectors, vec4, v->sector_first),
                (size_t)v->sector_count * sizeof(vec4));
        } else {
            wgpuQueueWriteBuffer(gpu->queue, l->sector_buffer, offset, zero, sizeof(vec4));
        }
    }
}

/** Find the slot of the sector buffer that holds the shading block of a view.
 *
 * @param gpu The backend
 * @param v The view
 * @return The slot, -1 for a view without one in this target
 */
static int32_t box_gpu_light_sector_slot(
    const box_gpu_t *gpu,
    const box_render_view_t *v)
{
    const box_gpu_lights_t *l = gpu->lights;
    int32_t i, result = -1;
    for (i = 0; i < ecs_vec_count(&l->sector_views) && result < 0 && l->sector_buffer; i ++) {
        if (*ecs_vec_get_t(&l->sector_views, const box_render_view_t*, i) == v) {
            result = i;
        }
    }

    return result;
}

WGPUBindGroupLayout box_gpu_light_layout(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[BOX_GPU_VIEW_BINDINGS] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            sizeof(box_gpu_view_uniforms_t)),
        box_gpu_entry_readonly(1, WGPUShaderStage_Fragment, 0),
        box_gpu_entry_readonly(2, WGPUShaderStage_Fragment, 0),
        box_gpu_entry_texture(3, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            WGPUTextureSampleType_Depth, WGPUTextureViewDimension_2DArray),
        box_gpu_entry_sampler(4, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            WGPUSamplerBindingType_Comparison),
        box_gpu_entry_readonly(5, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, 0),
        box_gpu_entry_texture(6, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_CubeArray),
        box_gpu_entry_sampler(7, WGPUShaderStage_Fragment, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_readonly(8, WGPUShaderStage_Fragment, 0),
        box_gpu_entry_texture(9, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_3D),
        box_gpu_entry_sampler(10, WGPUShaderStage_Fragment, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_readonly(11, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, 0),
        box_gpu_entry_texture(12, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_Cube),
        box_gpu_entry_uniform(13, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            BOX_GPU_PROBE_SIZE),
        box_gpu_entry_texture(14, WGPUShaderStage_Fragment, WGPUTextureSampleType_Uint,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(15, WGPUShaderStage_Fragment, WGPUTextureSampleType_Depth,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_uniform(16, WGPUShaderStage_Fragment, BOX_GPU_ATLAS_TILES_SIZE),
        box_gpu_entry_texture(17, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            WGPUTextureSampleType_Float, WGPUTextureViewDimension_2DArray),
        box_gpu_entry_sampler(18, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            WGPUSamplerBindingType_Filtering),
        box_gpu_entry_texture(19, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(20, WGPUShaderStage_Fragment,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(21, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2DArray),
        box_gpu_entry_uniform(BOX_GPU_PLANET_LIGHTS_BINDING, WGPUShaderStage_Fragment,
            BOX_GPU_PLANET_LIGHTS_SIZE),
        box_gpu_entry_storage_texture(BOX_GPU_PLANET_LUTS_BINDING, WGPUShaderStage_Fragment,
            WGPUStorageTextureAccess_ReadOnly, WGPUTextureFormat_RGBA16Float,
            WGPUTextureViewDimension_2DArray),
        box_gpu_entry_uniform(BOX_GPU_WATER_WAVES_BINDING, WGPUShaderStage_Fragment,
            BOX_RENDER_WATER_WAVE_SETS * sizeof(box_render_water_waves_t)),
        [BOX_GPU_FOG_GRID_BINDING] = box_gpu_entry_texture(BOX_GPU_FOG_GRID_BINDING,
            WGPUShaderStage_Fragment, WGPUTextureSampleType_Float, WGPUTextureViewDimension_3D),
        [BOX_GPU_SECTORS_BINDING] = box_gpu_entry_uniform(BOX_GPU_SECTORS_BINDING,
            WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, BOX_GPU_SECTORS_SIZE),
        [BOX_GPU_GROUND_BINDING] = box_gpu_entry_texture(BOX_GPU_GROUND_BINDING,
            WGPUShaderStage_Fragment, WGPUTextureSampleType_UnfilterableFloat,
            WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutDescriptor layout = {
        .entryCount = BOX_GPU_VIEW_BINDINGS, .entries = entries };
    box_gpu_water_fields_layout(entries);
    for (int32_t i = 0; i < BOX_GPU_VIEW_BINDINGS; i ++) {
        entries[i].visibility |= entries[i].storageTexture.access ? 0 : WGPUShaderStage_Compute;
    }

    return box_gpu_bind_layout_reducible(gpu, &layout);
}

/** Fill the entries of the bind group of the forward pass of a view.
 *
 * @param gpu The backend
 * @param t The target, NULL for the placeholders of the probe and reflection captures
 * @param v The view
 * @param uniforms Buffer with the uniforms, bound with a dynamic offset
 * @param clusters Cluster buffer of the view
 * @param shadow Array view of the shadow map the view samples
 * @param ao Ambient occlusion image of the view, NULL for the white image
 * @param snapshot Opaque snapshot of the view, NULL for the white image
 * @param snapshot_depth Depth copy of the opaque snapshot, NULL for the depth placeholder
 * @param out The BOX_GPU_VIEW_BINDINGS entries
 */
static void box_gpu_light_entries(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    WGPUBuffer uniforms,
    WGPUBuffer clusters,
    WGPUTextureView shadow,
    WGPUTextureView ao,
    WGPUTextureView snapshot,
    WGPUTextureView snapshot_depth,
    WGPUBindGroupEntry *out)
{
    uint64_t size = 0;
    WGPUBuffer lights = box_gpu_light_binding(gpu, v, &size);
    const box_gpu_reflect_t *cube = box_gpu_reflect_of(gpu, v);
    box_gpu_buffer_t *p = cube ? box_gpu_probe_buffer(gpu, v) : NULL;
    cube = cube ? cube : gpu->reflections->none;
    box_gpu_buffer_t *clips = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_CLIPS);
    WGPUBuffer tiles = NULL;
    const box_gpu_atlas_t *atlas = t ? box_gpu_atlas_of(gpu, v, &tiles) : NULL;
    int32_t sector = box_gpu_light_sector_slot(gpu, v);
    const box_gpu_buffer_t *waves = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_WATER_WAVES);
    WGPUBindGroupEntry entries[BOX_GPU_VIEW_BINDINGS] = {
        { .binding = 0, .buffer = uniforms, .size = sizeof(box_gpu_view_uniforms_t) },
        { .binding = 1, .buffer = lights, .size = size },
        { .binding = 2, .buffer = clusters, .size = wgpuBufferGetSize(clusters) },
        { .binding = 3, .textureView = shadow },
        { .binding = 4, .sampler = gpu->shadows->sampler },
        {
            .binding = 5,
            .buffer = p ? p->buffer : gpu->lights->no_probes,
            .size = p ? p->size : sizeof(box_render_reflection_probe_t)
        },
        { .binding = 6, .textureView = cube->cube },
        { .binding = 7, .sampler = gpu->reflections->sampler },
        { .binding = 8, .buffer = cube->sh, .size = wgpuBufferGetSize(cube->sh) },
        [11] = {
            .binding = 11,
            .buffer = clips ? clips->buffer : gpu->lights->no_clips,
            .size = clips ? clips->size : sizeof(box_render_clip_t)
        },
        [14] = { .binding = 14, .textureView = ao ? ao : box_gpu_gtao_white(gpu) },
        [15] = {
            .binding = 15,
            .textureView = atlas ? atlas->view : gpu->shadows->no_atlas_view
        },
        [16] = {
            .binding = 16,
            .buffer = atlas ? tiles : gpu->shadows->no_tiles,
            .size = BOX_GPU_ATLAS_TILES_SIZE
        },
        [17] = { .binding = 17, .textureView = box_gpu_cookie_view(gpu, t, v) },
        [18] = {
            .binding = 18,
            .sampler = box_gpu_texture_sampler(gpu, WrapRepeat, BOX_GPU_COOKIE_ANISOTROPY)
        },
        [19] = {
            .binding = 19,
            .textureView = snapshot ? snapshot : box_gpu_transmission_view(gpu, NULL)
        },
        [20] = {
            .binding = 20,
            .textureView = snapshot_depth
                ? snapshot_depth : box_gpu_transmission_depth_view(gpu, NULL)
        },
        [21] = { .binding = 21, .textureView = box_gpu_planar_view(gpu, t, v) },
        [24] = {
            .binding = BOX_GPU_WATER_WAVES_BINDING,
            .buffer = waves ? waves->buffer : gpu->no_water_waves,
            .size = BOX_RENDER_WATER_WAVE_SETS * sizeof(box_render_water_waves_t)
        },
        [BOX_GPU_SECTORS_BINDING] = {
            .binding = BOX_GPU_SECTORS_BINDING,
            .buffer = sector >= 0 ? gpu->lights->sector_buffer : gpu->lights->no_sectors,
            .offset = sector >= 0 ? (uint64_t)sector * BOX_GPU_SECTORS_SIZE : 0,
            .size = BOX_GPU_SECTORS_SIZE
        }
    };
    box_gpu_atmosphere_bindings(gpu, t, v, &entries[9]);
    box_gpu_environment_bindings(gpu, t ? v : NULL, &entries[12]);
    box_gpu_planet_lights_bindings(gpu, &entries[BOX_GPU_PLANET_LIGHTS_BINDING]);
    box_gpu_water_fields_bindings(gpu, v, entries);
    entries[BOX_GPU_FOG_GRID_BINDING] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_FOG_GRID_BINDING,
        .textureView = box_gpu_fog_volumes_grid_view(gpu, t, v)
    };
    entries[BOX_GPU_GROUND_BINDING] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_GROUND_BINDING,
        .textureView = box_gpu_ground_view(gpu, v ? v->scene : 0)
    };
    ecs_os_memcpy_n(out, entries, WGPUBindGroupEntry, BOX_GPU_VIEW_BINDINGS);
}

WGPUBindGroup box_gpu_light_group_with(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    WGPUBuffer uniforms,
    WGPUBuffer clusters,
    WGPUTextureView shadow,
    WGPUTextureView ao,
    WGPUTextureView snapshot,
    WGPUTextureView snapshot_depth)
{
    WGPUBindGroupEntry entries[BOX_GPU_VIEW_BINDINGS];
    box_gpu_light_entries(gpu, t, v, uniforms, clusters, shadow, ao, snapshot, snapshot_depth,
        entries);
    WGPUBindGroupDescriptor desc = {
        .layout = gpu->view_layout,
        .entryCount = BOX_GPU_VIEW_BINDINGS,
        .entries = entries
    };

    return box_gpu_layout_group_create(gpu, &desc);
}

WGPUBindGroup box_gpu_light_group(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    box_gpu_group_t *slot,
    WGPUTextureView ao,
    const box_gpu_snapshot_t *snapshot)
{
    WGPUBindGroupEntry entries[BOX_GPU_VIEW_BINDINGS];
    box_gpu_light_entries(gpu, t, v, gpu->view_buffer, box_gpu_cluster_buffer(gpu, t, v),
        box_gpu_shadow_binding(gpu, v), ao, box_gpu_transmission_view(gpu, snapshot),
        box_gpu_transmission_depth_view(gpu, snapshot), entries);

    return box_gpu_group_get(gpu, slot, gpu->view_layout, entries, BOX_GPU_VIEW_BINDINGS);
}

void box_gpu_cluster_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all)
{
    box_gpu_cluster_t *c = s->cluster;
    if (c && (all || (c->state != BOX_GPU_CLUSTER_MAPPING &&
        gpu->cull->stamp - c->stamp > BOX_GPU_CLUSTER_IDLE)))
    {
        box_gpu_cluster_free(gpu, c);
        s->cluster = NULL;
    }
}

#endif
