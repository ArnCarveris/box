/**
 * @file render/gpu.c
 * @brief The webgpu backend: instance, adapter and device on the rendering thread.
 *
 * init creates the device and the objects the targets share, render applies the target
 * resources of a packet and renders its targets, fini releases everything init created.
 */

#include "gpu_environment.h"
#include "../app/load.h"
#include "gpu_atmosphere.h"
#include "gpu_bake.h"
#include "gpu_batch.h"
#include "gpu_debug.h"
#include "gpu_outline.h"
#include "gpu_draw.h"
#include "reflect.h"
#include "packet_atmosphere.h"
#include "packet_light.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"
#include "gpu_effects.h"
#include "gpu_fog_volume.h"
#include "gpu_grass.h"
#include "gpu_history.h"
#include "gpu_light.h"
#include "gpu_material.h"
#include "gpu_cull.h"
#include "gpu_impostor.h"
#include "gpu_particle.h"
#include "gpu_planar.h"
#include "gpu_shadow.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_graph.h"
#include "gpu_water.h"
#include "gpu_shader_cache.h"
#include <math.h>
#include <time.h>

#ifdef BOX_RENDER_WGPU

/** Bytes of the blocks box_gpu_write_changed compares, a multiple of 4 */
#define BOX_GPU_WRITE_BLOCK (256)

/** Unchanged bytes between changed blocks that box_gpu_write_changed writes as one */
#define BOX_GPU_WRITE_GAP (4096)

BOX_GPU_THREAD_LOCAL box_render_gpu_api_t box_gpu_api;
BOX_GPU_THREAD_LOCAL box_gpu_api_shared_t box_gpu_api_shared;
BOX_GPU_THREAD_LOCAL WGPUCommandEncoder box_gpu_frame_shared;

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else

/** Log a webgpu message.
 *
 * @param prefix What the message is about
 * @param message The message
 */
static void box_gpu_report(
    const char *prefix,
    WGPUStringView message)
{
    int len = 0;
    if (message.data) {
        len = message.length == WGPU_STRLEN
            ? ecs_os_strlen(message.data)
            : (int)message.length;
    }

    ecs_err("%s: %.*s", prefix, len, message.data ? message.data : "");
}

/** Forward the warnings and errors of wgpu to the log.
 *
 * @param level Severity of the message
 * @param message The message
 * @param userdata Unused
 */
static void box_gpu_log(
    WGPULogLevel level,
    WGPUStringView message,
    void *userdata)
{
    (void)userdata;
    box_gpu_report(level == WGPULogLevel_Error ? "wgpu error" : "wgpu warning", message);
}

/** Keep the adapter of an adapter request.
 *
 * @param status Outcome of the request
 * @param adapter The adapter on success
 * @param message Error text
 * @param userdata1 The backend
 * @param userdata2 Unused
 */
static void box_gpu_on_adapter(
    WGPURequestAdapterStatus status,
    WGPUAdapter adapter,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_t *gpu = userdata1;
    (void)userdata2;
    if (status == WGPURequestAdapterStatus_Success) {
        gpu->adapter = adapter;
    } else {
        box_gpu_report("no webgpu adapter", message);
    }
}

/** Keep the device of a device request.
 *
 * @param status Outcome of the request
 * @param device The device on success
 * @param message Error text
 * @param userdata1 The backend
 * @param userdata2 Unused
 */
static void box_gpu_on_device(
    WGPURequestDeviceStatus status,
    WGPUDevice device,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_t *gpu = userdata1;
    (void)userdata2;
    if (status == WGPURequestDeviceStatus_Success) {
        gpu->device = device;
    } else {
        box_gpu_report("no webgpu device", message);
    }
}

/** Count and log an error no error scope caught, unless the device is lost: releasing what
 * belonged to a lost device reports errors, and the ring recovers from the loss itself. An
 * error of a creation that captures the errors of its thread goes to its capture.
 *
 * @param device The device
 * @param type Kind of error
 * @param message Error text
 * @param userdata1 The backend
 * @param userdata2 Unused
 */
static void box_gpu_on_error(
    WGPUDevice const *device,
    WGPUErrorType type,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)device;
    (void)type;
    (void)userdata2;
    if (!box_gpu_error_capture_take(message) && !((box_gpu_t*)userdata1)->lost) {
        ((box_gpu_t*)userdata1)->pending.errors ++;
        box_gpu_report("webgpu device error", message);
    }
}

/** Flag the loss of the device for the ring, and count and log it unless it was destroyed.
 *
 * @param device The device
 * @param reason Why it was lost
 * @param message Error text
 * @param userdata1 The backend
 * @param userdata2 Unused
 */
static void box_gpu_on_lost(
    WGPUDevice const *device,
    WGPUDeviceLostReason reason,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    (void)device;
    (void)userdata2;
    if (reason != WGPUDeviceLostReason_CallbackCancelled) {
        ((box_gpu_t*)userdata1)->lost = true;
    }

    if (reason != WGPUDeviceLostReason_Destroyed &&
        reason != WGPUDeviceLostReason_CallbackCancelled)
    {
        ((box_gpu_t*)userdata1)->pending.errors ++;
        box_gpu_report("webgpu device lost", message);
    }
}

#endif

/** Create the layouts and sampler the blit pipelines share.
 *
 * @param gpu The backend
 */
static void box_gpu_blit_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_texture(0, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(1, WGPUShaderStage_Fragment, WGPUSamplerBindingType_Filtering)
    };
    WGPUBindGroupLayoutDescriptor layout = { .entryCount = 2, .entries = entries };
    WGPUSamplerDescriptor sampler = {
        .addressModeU = WGPUAddressMode_ClampToEdge,
        .addressModeV = WGPUAddressMode_ClampToEdge,
        .addressModeW = WGPUAddressMode_ClampToEdge,
        .magFilter = WGPUFilterMode_Linear,
        .minFilter = WGPUFilterMode_Linear,
        .mipmapFilter = WGPUMipmapFilterMode_Nearest,
        .lodMaxClamp = 32,
        .maxAnisotropy = 1
    };
    WGPUBindGroupLayoutEntry mip[3] = {
        box_gpu_entry_texture(0, WGPUShaderStage_Compute, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(1, WGPUShaderStage_Compute, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_storage_texture(2, WGPUShaderStage_Compute,
            WGPUStorageTextureAccess_WriteOnly, BOX_GPU_TEXTURE_FORMAT,
            WGPUTextureViewDimension_2D)
    };
    gpu->blit_layout = box_gpu_bind_layout_create(gpu, &layout);
    gpu->blit_pipeline_layout = box_gpu_pipeline_layout1(gpu, gpu->blit_layout);
    gpu->mip_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = mip });
    gpu->mip_pipeline_layout = box_gpu_pipeline_layout1(gpu, gpu->mip_layout);
    gpu->sampler = box_gpu_sampler(gpu, &sampler);
}

#ifdef __EMSCRIPTEN__

/** Check whether the page handed the module a device, see apps/boxrun/shell.html.
 *
 * @return Whether Module.preinitializedWebGPUDevice is set
 */
EM_JS(bool, box_gpu_web_has_device, (void), {
    return !!Module['preinitializedWebGPUDevice'];
});

/** Take the device the page requested before the module started.
 *
 * The browser requests adapters and devices asynchronously and a frame cannot wait for a
 * promise, so the shell page requests the device and passes it as preinitializedWebGPUDevice.
 *
 * @param gpu The backend
 */
static void box_gpu_device_init(
    box_gpu_t *gpu)
{
    if (!box_gpu_web_has_device()) {
        ecs_err("no webgpu device: the page did not pass preinitializedWebGPUDevice");
        goto done;
    }

    gpu->device = emscripten_webgpu_get_device();
    gpu->queue = wgpuDeviceGetQueue(gpu->device);
    gpu->timestamps = wgpuDeviceHasFeature(gpu->device, WGPUFeatureName_TimestampQuery);
    gpu->clip_distances = wgpuDeviceHasFeature(gpu->device, WGPUFeatureName_ClipDistances);
    gpu->texture_bc = wgpuDeviceHasFeature(gpu->device, WGPUFeatureName_TextureCompressionBC);
    gpu->texture_astc = wgpuDeviceHasFeature(gpu->device,
        WGPUFeatureName_TextureCompressionASTC);
done:
    return;
}

/** Create the instance and take the device the page requested.
 *
 * @param gpu The backend
 * @return 0 when the device exists, nonzero when there is none
 */
static int box_gpu_create(
    box_gpu_t *gpu)
{
    int result = -1;
    gpu->instance = wgpuCreateInstance(NULL);
    if (!gpu->instance) {
        ecs_err("cannot create a webgpu instance");
        goto done;
    }

    box_gpu_device_init(gpu);
    if (gpu->device) {
        result = 0;
    }

done:
    return result;
}

#else

/** Request the device from the adapter and get its queue, with the texture array layers and
 * the sampled textures per shader stage the adapter offers: the forward pass samples more
 * textures in its fragment stage than the 16 of the default limits (box_gpu_draw_init).
 *
 * @param gpu The backend
 */
static void box_gpu_device_init(
    box_gpu_t *gpu)
{
    WGPUDeviceDescriptor desc = WGPU_DEVICE_DESCRIPTOR_INIT;
    WGPUFeatureName timestamps = WGPUFeatureName_TimestampQuery;
    WGPUFeatureName clip = WGPUFeatureName_ClipDistances;
    WGPUFeatureName stencil = WGPUFeatureName_Depth32FloatStencil8;
    WGPUFeatureName first = WGPUFeatureName_IndirectFirstInstance;
    WGPUFeatureName bc = WGPUFeatureName_TextureCompressionBC;
    WGPUFeatureName astc = WGPUFeatureName_TextureCompressionASTC;
    WGPUFeatureName features[6];
    WGPULimits adapter = WGPU_LIMITS_INIT, limits = WGPU_LIMITS_INIT;
    size_t feature_count = 0;
    if (wgpuAdapterHasFeature(gpu->adapter, timestamps)) {
        features[feature_count ++] = timestamps;
    }

    if (wgpuAdapterHasFeature(gpu->adapter, clip)) {
        features[feature_count ++] = clip;
    }

    if (wgpuAdapterHasFeature(gpu->adapter, stencil)) {
        features[feature_count ++] = stencil;
    } else {
        ecs_err("the webgpu adapter has no depth32float-stencil8, the depth format of the views");
    }

    if (wgpuAdapterHasFeature(gpu->adapter, first)) {
        features[feature_count ++] = first;
    }

    if (wgpuAdapterHasFeature(gpu->adapter, bc)) {
        features[feature_count ++] = bc;
    }

    if (wgpuAdapterHasFeature(gpu->adapter, astc)) {
        features[feature_count ++] = astc;
    }

    desc.requiredFeatureCount = feature_count;
    desc.requiredFeatures = feature_count ? features : NULL;

    if (wgpuAdapterGetLimits(gpu->adapter, &adapter) == WGPUStatus_Success) {
        if (adapter.maxTextureArrayLayers != WGPU_LIMIT_U32_UNDEFINED) {
            limits.maxTextureArrayLayers = adapter.maxTextureArrayLayers;
            desc.requiredLimits = &limits;
        }

        if (adapter.maxUniformBuffersPerShaderStage != WGPU_LIMIT_U32_UNDEFINED &&
            adapter.maxUniformBuffersPerShaderStage > BOX_GPU_UNIFORM_BUFFERS)
        {
            limits.maxUniformBuffersPerShaderStage = adapter.maxUniformBuffersPerShaderStage;
            desc.requiredLimits = &limits;
        }

        if (adapter.maxStorageBuffersPerShaderStage != WGPU_LIMIT_U32_UNDEFINED &&
            adapter.maxStorageBuffersPerShaderStage > BOX_GPU_STORAGE_BUFFERS)
        {
            limits.maxStorageBuffersPerShaderStage = adapter.maxStorageBuffersPerShaderStage;
            desc.requiredLimits = &limits;
        }

        if (adapter.maxStorageBuffersPerShaderStage != WGPU_LIMIT_U32_UNDEFINED &&
            adapter.maxStorageBuffersPerShaderStage < BOX_GPU_FORWARD_STORAGE)
        {
            ecs_err("the webgpu adapter has %u storage buffers per shader stage, the forward "
                "pass binds %u", adapter.maxStorageBuffersPerShaderStage,
                BOX_GPU_FORWARD_STORAGE);
        }
    }

    desc.uncapturedErrorCallbackInfo.callback = box_gpu_on_error;
    desc.uncapturedErrorCallbackInfo.userdata1 = gpu;
    desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    desc.deviceLostCallbackInfo.callback = box_gpu_on_lost;
    desc.deviceLostCallbackInfo.userdata1 = gpu;
    wgpuAdapterRequestDevice(gpu->adapter, &desc, (WGPURequestDeviceCallbackInfo){
        .mode = WGPUCallbackMode_AllowSpontaneous,
        .callback = box_gpu_on_device,
        .userdata1 = gpu
    });
    if (gpu->device) {
        gpu->queue = wgpuDeviceGetQueue(gpu->device);
        gpu->timestamps = wgpuDeviceHasFeature(gpu->device, timestamps);
        gpu->clip_distances = wgpuDeviceHasFeature(gpu->device, clip);
        gpu->first_instance = wgpuDeviceHasFeature(gpu->device, first) && !getenv("BOX_NO_FI");
        box_gpu_exit_add(gpu);
        gpu->texture_bc = wgpuDeviceHasFeature(gpu->device, bc);
        gpu->texture_astc = wgpuDeviceHasFeature(gpu->device, astc);
    }
}

/** Create the instance, adapter and device.
 *
 * The instance has the flags of the build of wgpu less the validation of indirect calls, which
 * copies the arguments of every indirect draw through a compute pass before each render pass:
 * the arguments are written by the cull shader of the backend only.
 *
 * @param gpu The backend
 * @return 0 when the device exists, nonzero when it could not be created
 */
static int box_gpu_create(
    box_gpu_t *gpu)
{
    int result = -1;
    wgpuSetLogCallback(box_gpu_log, NULL);
    wgpuSetLogLevel(WGPULogLevel_Warn);
    WGPUInstanceExtras extras = {
        .chain = { .sType = (WGPUSType)WGPUSType_InstanceExtras },
#ifdef FLECS_DEBUG
        .flags = WGPUInstanceFlag_Debug | WGPUInstanceFlag_Validation
#else
        .flags = WGPUInstanceFlag_Empty
#endif
    };
    gpu->instance = wgpuCreateInstance(&(WGPUInstanceDescriptor){
        .nextInChain = &extras.chain
    });
    if (!gpu->instance) {
        ecs_err("cannot create a webgpu instance");
        goto done;
    }

    WGPURequestAdapterOptions options = {
        .powerPreference = WGPUPowerPreference_HighPerformance
    };
    wgpuInstanceRequestAdapter(gpu->instance, &options, (WGPURequestAdapterCallbackInfo){
        .mode = WGPUCallbackMode_AllowSpontaneous,
        .callback = box_gpu_on_adapter,
        .userdata1 = gpu
    });
    if (!gpu->adapter) {
        goto done;
    }

    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(gpu->adapter, &info) == WGPUStatus_Success) {
        ecs_trace("using gpu adapter '%.*s'", (int)info.device.length, info.device.data);
        wgpuAdapterInfoFreeMembers(info);
    }

    box_gpu_device_init(gpu);
    if (gpu->device) {
        result = 0;
    }

done:
    return result;
}

#endif

/** Get the texture array layers the device supports.
 *
 * @param gpu The backend
 * @return maxTextureArrayLayers of the device, the WebGPU default when it does not tell
 */
static int32_t box_gpu_texture_layers(
    const box_gpu_t *gpu)
{
    uint32_t layers = gpu->limits.maxTextureArrayLayers;
    int32_t result = BOX_RENDER_REFLECT_LAYERS;
    if (layers != WGPU_LIMIT_U32_UNDEFINED && layers <= (uint32_t)INT32_MAX) {
        result = (int32_t)layers;
    }

    return result;
}

/** Create the device and the objects the targets share on the thread that renders.
 *
 * @param ctx The backend
 * @return 0 when the device exists, nonzero when it could not be created
 */
static int box_gpu_init(
    void *ctx)
{
    box_gpu_t *gpu = ctx;
    int result = box_gpu_create(gpu);
    gpu->lost = false;
    gpu->thread = ecs_os_thread_self();
    gpu->limits = WGPU_LIMITS_INIT;
    if (result) {
        goto done;
    }

    if (wgpuDeviceGetLimits(gpu->device, &gpu->limits) != WGPUStatus_Success) {
        gpu->limits = WGPU_LIMITS_INIT;
    }

    box_gpu_progress_init(gpu);
    box_gpu_blit_init(gpu);
    box_gpu_texture_init(gpu);
    box_gpu_draw_init(gpu);
    box_gpu_scatter_init(gpu);
    box_gpu_terrain_init(gpu);
    box_gpu_grass_init(gpu);
    box_gpu_compose_init(gpu);
    ecs_map_init(&gpu->targets, NULL);
    ecs_map_init(&gpu->shaders, NULL);
done:
    box_gpu_stats_publish(gpu);
    ecs_os_mutex_lock(gpu->lock);
    gpu->device_info = (box_render_gpu_device_t){
        .ready = result == 0,
        .failed = result != 0,
        .timestamps = result == 0 && gpu->timestamps,
        .clip_distances = result == 0 && gpu->clip_distances,
        .texture_layers = result == 0 ? box_gpu_texture_layers(gpu) : 0,
        .texture_bc = result == 0 && gpu->texture_bc,
        .texture_astc = result == 0 && gpu->texture_astc
    };
    ecs_os_mutex_unlock(gpu->lock);

    return result;
}

/** Render the targets of a packet: the ones materials sample first, then the others, each
 * group in packet order.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_targets_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, pass, count = ecs_vec_count(&packet->targets);
    for (pass = 0; pass < 2; pass ++) {
        for (i = 0; i < count; i ++) {
            const box_render_target_t *frame = ecs_vec_get_t(
                &packet->targets, box_render_target_t, i);
            box_gpu_target_t *t = ecs_map_get_deref(
                &gpu->targets, box_gpu_target_t, frame->handle);
            bool texture = t && t->desc.texture;
            if (texture != (pass == 0)) {
                continue;
            }

            if (t) {
                t->kept = frame->keep;
            }

            if (!frame->keep) {
                box_gpu_target_render(gpu, packet, frame);
            }
        }
    }
}

/** Keep at most BOX_GPU_FRAMES_IN_FLIGHT frames in flight, waiting for the oldest submission
 * once that many are. The browser paces frames itself, so there it does nothing.
 *
 * @param gpu The backend
 */
static void box_gpu_pace(
    box_gpu_t *gpu)
{
#ifndef __EMSCRIPTEN__
    if (gpu->paced_device != gpu->device) {
        gpu->paced_device = gpu->device;
        gpu->paced_count = 0;
        gpu->paced_next = 0;
    }

    WGPUSubmissionIndex index = wgpuQueueSubmitForIndex(gpu->queue, 0, NULL);
    if (gpu->paced_count == BOX_GPU_FRAMES_IN_FLIGHT) {
        WGPUSubmissionIndex oldest = gpu->paced[gpu->paced_next];
        int32_t prev = box_load_wait();
        wgpuDevicePoll(gpu->device, true, &oldest);
        box_load_resume(prev);
    } else {
        gpu->paced_count ++;
    }

    gpu->paced[gpu->paced_next] = index;
    gpu->paced_next = (gpu->paced_next + 1) % BOX_GPU_FRAMES_IN_FLIGHT;
#else
    (void)gpu;
#endif
}

/** Count a packet and the commands of the main thread it holds, and start the gauges that hold
 * what the packet did.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_packet_count(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_render_gpu_counters_t *p = &gpu->pending;
    gpu->gauge.cull_page_slots = 0;
    p->packets ++;
    p->packet_resources += ecs_vec_count(&packet->resources);
    p->packet_uploads += ecs_vec_count(&packet->uploads);
    p->packet_scatters += ecs_vec_count(&packet->scatters);
    p->packet_copies += ecs_vec_count(&packet->copies);
    p->packet_composes += ecs_vec_count(&packet->composes);
    p->packet_batches += ecs_vec_count(&packet->batches);
    p->packet_views += ecs_vec_count(&packet->views);
    p->packet_bytes += ecs_vec_count(&packet->data);
}

/** Take the render origin of a packet. When it moved, the grids of the probe volumes are written
 * again and the caches of the shadow cascades render whole, as their texels do not line up with
 * the new render space. Instances keep their cells, so none uploads again.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_origin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    if (packet->origin[0] != gpu->origin[0] || packet->origin[1] != gpu->origin[1] ||
        packet->origin[2] != gpu->origin[2])
    {
        box_dvec3_copy(packet->origin, gpu->origin);
        box_gpu_volumes_origin(gpu);
        box_gpu_shadow_invalidate(gpu);
    }
}

/** Apply the resources of a packet, build its atmosphere LUTs, write and process its
 * environments, capture its probes, render its shadow atlases and render its targets.
 *
 * @param ctx The backend
 * @param packet The packet
 */
static void box_gpu_render(
    void *ctx,
    const box_render_packet_t *packet)
{
    box_gpu_t *gpu = ctx;
    int32_t i, count = ecs_vec_count(&packet->resources);
    box_gpu_layout_use(gpu);
    gpu->polled = false;
    box_gpu_batches_begin(gpu, packet);
    box_gpu_packet_count(gpu, packet);
    box_gpu_origin(gpu, packet);
    box_gpu_pipelines_deliver(gpu, packet);
    box_gpu_shader_deliver(gpu);
    for (i = 0; i < count; i ++) {
        const box_render_resource_t *r = ecs_vec_get_t(
            &packet->resources, box_render_resource_t, i);
        const box_render_target_desc_t *desc = NULL;
        const void *data = r->op != BOX_RENDER_DESTROY && r->size
            ? box_render_packet_data(packet, r->data)
            : NULL;
        if (r->kind == BOX_RENDER_SHADER) {
            box_gpu_shader_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_shader_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_MESH) {
            gpu->mesh_serial ++;
            box_gpu_mesh_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_mesh_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_MESH_EDGES) {
            box_gpu_debug_mesh_edges(gpu, r->handle,
                r->size >= sizeof(box_render_mesh_edges_t) ? data : NULL, r->size);
        } else if (r->kind == BOX_RENDER_BUFFER) {
            box_gpu_buffer_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_buffer_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_TEXTURE) {
            box_gpu_texture_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_texture_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_VOLUME) {
            box_gpu_volume_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_volume_desc_t) ? data : NULL, r->size);
        } else if (r->kind == BOX_RENDER_REFLECTION) {
            box_gpu_reflect_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_reflection_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_ATMOSPHERE) {
            box_gpu_atmosphere_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_atmosphere_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_ENVIRONMENT) {
            box_gpu_environment_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_environment_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_ENVIRONMENT_IMAGE) {
            box_gpu_environment_image_apply(gpu, r->handle, data, data ? r->size : 0);
        } else if (r->kind == BOX_RENDER_ATMOSPHERE_ENVIRONMENT) {
            box_gpu_atmosphere_environment_apply(gpu, r->handle,
                r->size >= sizeof(box_render_atmosphere_env_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_SHADOW_ATLAS) {
            box_gpu_atlas_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_shadow_atlas_desc_t) ? data : NULL);
        } else if (r->kind == BOX_RENDER_TEXTURE_NODE_KIND) {
            box_gpu_texture_node_kind_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_texture_node_kind_t) ? data : NULL, r->size);
        } else if (r->kind == BOX_RENDER_TEXTURE_GRAPH) {
            box_gpu_texture_graph_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_texture_graph_t) ? data : NULL, r->size);
        } else if (r->kind == BOX_RENDER_BINDING) {
            box_gpu_binding_apply(gpu, r->op, r->handle,
                r->size >= sizeof(box_render_binding_t) ? data : NULL);
        }

        if (r->kind != BOX_RENDER_TARGET) {
            continue;
        }

        if (r->op != BOX_RENDER_DESTROY && r->size >= sizeof(box_render_target_desc_t)) {
            desc = box_render_packet_data(packet, r->data);
        }

        if (r->op == BOX_RENDER_DESTROY || desc) {
            box_gpu_target_apply(gpu, r->op, r->handle, desc);
        }
    }

    box_gpu_texture_graphs_evaluate(gpu, packet);
    box_gpu_terrain_heights(gpu, packet);
    box_gpu_texture_mips(gpu, packet);
    box_gpu_terrain_samples(gpu, packet);
    box_gpu_pcg_run(gpu, packet);
    box_gpu_copy(gpu, packet);
    box_gpu_upload(gpu, packet);
    box_gpu_scatter(gpu, packet);
    box_gpu_compose(gpu, packet);
    box_gpu_batches_resolve(gpu, packet);
    box_gpu_atmosphere_build(gpu, packet);
    box_gpu_planet_lights_prepare(gpu, packet);
    box_gpu_environment_image_render(gpu, packet);
    box_gpu_atmosphere_environment(gpu, packet);
    box_gpu_environment_process(gpu, packet);
    box_gpu_particles_simulate(gpu, packet);
    box_gpu_water_fields_simulate(gpu, packet);
    box_gpu_ground_render(gpu, packet);
    box_gpu_fog_volumes_begin(gpu, packet);
    box_gpu_star_fields_begin(gpu);
    box_gpu_planets_begin(gpu);
    box_gpu_debug_begin(gpu);
    box_gpu_outline_begin(gpu);
    box_gpu_grass_begin(gpu, packet);
    box_gpu_frame_submit(gpu);
    box_gpu_bake_capture(gpu, packet);
    box_gpu_atlas_render(gpu, packet);
    box_gpu_shadow_regions(gpu, packet);
    box_gpu_targets_render(gpu, packet);
    box_gpu_grass_end(gpu, packet);
    box_gpu_impostor_render(gpu, packet);
    box_gpu_profile_frame(gpu, packet);
    box_gpu_frame_submit(gpu);
    box_gpu_pace(gpu);

    box_gpu_history_sweep(gpu, packet);
    box_gpu_atmosphere_sweep(gpu, packet);
    box_gpu_planar_sweep(gpu, packet);
    box_gpu_batches_end(gpu);
    box_gpu_stats_publish(gpu);
}

/** Take the options and the device loss request of the main thread, which the ring does before
 * each packet; another palette codec makes the groups look up their arrays again. Destroy the
 * device when gpu->lose asks for it, which loses it, and check whether the device was lost.
 *
 * @param ctx The backend
 * @return Whether the device was lost, so the ring recreates it
 */
static bool box_gpu_lost(
    void *ctx)
{
    box_gpu_t *gpu = ctx;
    bool lose;
    ecs_os_mutex_lock(gpu->lock);
    if (gpu->options.palette_codec != gpu->options_set.palette_codec) {
        gpu->texture_generation ++;
    }

    gpu->options = gpu->options_set;
    lose = gpu->lose;
    gpu->lose = false;
    ecs_os_mutex_unlock(gpu->lock);
#ifndef __EMSCRIPTEN__
    if (lose && gpu->device) {
        wgpuDeviceDestroy(gpu->device);
        gpu->lost = true;
    }
#else
    (void)lose;
#endif

    return gpu->lost;
}

void box_gpu_map_sweep(
    ecs_map_t *map,
    int64_t frame,
    size_t frame_offset,
    box_gpu_free_t free_value)
{
    ecs_map_key_t stale[16];
    int32_t i, count;
    do {
        ecs_map_iter_t it = ecs_map_iter(map);
        count = 0;
        while (ecs_map_next(&it) && count < 16) {
            void *value = ecs_map_ptr(&it);
            if (*(int64_t*)ECS_OFFSET(value, frame_offset) != frame) {
                stale[count ++] = ecs_map_key(&it);
            }
        }

        for (i = 0; i < count; i ++) {
            free_value(ecs_map_get_ptr(map, stale[i]));
            ecs_map_remove(map, stale[i]);
        }
    } while (count);
}

/** Release the group of a slot and the references to its layout and bound objects.
 *
 * @param slot The slot
 */
static void box_gpu_group_unref(
    box_gpu_group_t *slot)
{
    int32_t i;
    if (slot->gpu) {
        box_gpu_layout_group_remove(slot->gpu, slot->group);
        slot->gpu = NULL;
    }

    for (i = 0; i < slot->count; i ++) {
        WGPUBindGroupEntry *e = &slot->entries[i];
        BOX_GPU_RELEASE(e->buffer, wgpuBufferRelease);
        BOX_GPU_RELEASE(e->sampler, wgpuSamplerRelease);
        BOX_GPU_RELEASE(e->textureView, wgpuTextureViewRelease);
    }

    BOX_GPU_RELEASE(slot->layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(slot->group, wgpuBindGroupRelease);
}

/** Check whether a slot holds a group made with a layout and entries.
 *
 * @param slot The slot
 * @param layout Layout of the group
 * @param entries Entries of the group
 * @param count Entries
 * @return Whether the group of the slot binds the same objects
 */
static bool box_gpu_group_same(
    const box_gpu_group_t *slot,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count)
{
    bool result = false;
    int32_t i;
    if (!slot->group || slot->layout != layout || slot->count != count) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        const WGPUBindGroupEntry *a = &slot->entries[i], *b = &entries[i];
        if (a->binding != b->binding || a->buffer != b->buffer || a->offset != b->offset ||
            a->size != b->size || a->sampler != b->sampler ||
            a->textureView != b->textureView || a->nextInChain != b->nextInChain)
        {
            goto done;
        }
    }

    result = true;
done:
    return result;
}

WGPUBindGroup box_gpu_group_get(
    box_gpu_t *gpu,
    box_gpu_group_t *slot,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count)
{
    int32_t i;
    if (box_gpu_group_same(slot, layout, entries, count)) {
        goto done;
    }

    box_gpu_group_unref(slot);
    if (slot->count != count) {
        slot->entries = ecs_os_realloc_n(slot->entries, WGPUBindGroupEntry, count);
        slot->count = count;
    }

    ecs_os_memcpy_n(slot->entries, entries, WGPUBindGroupEntry, count);
    for (i = 0; i < count; i ++) {
        WGPUBindGroupEntry *e = &slot->entries[i];
        if (e->buffer) {
            wgpuBufferAddRef(e->buffer);
        }

        if (e->sampler) {
            wgpuSamplerAddRef(e->sampler);
        }

        if (e->textureView) {
            wgpuTextureViewAddRef(e->textureView);
        }
    }

    wgpuBindGroupLayoutAddRef(layout);
    slot->layout = layout;
    slot->group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layout,
        .entryCount = (size_t)count,
        .entries = entries
    });
    box_gpu_layout_group_add(gpu, slot->group, layout, entries, count);
    slot->gpu = gpu;
done:
    return slot->group;
}

void box_gpu_group_release(
    box_gpu_group_t *slot)
{
    box_gpu_group_unref(slot);
    ecs_os_free(slot->entries);
    slot->entries = NULL;
    slot->count = 0;
}

WGPUBindGroup box_gpu_group_find(
    box_gpu_t *gpu,
    ecs_vec_t *cache,
    int64_t frame,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count)
{
    box_gpu_cached_group_t *found = NULL;
    int32_t i, cached = ecs_vec_count(cache);
    for (i = 0; i < cached; i ++) {
        box_gpu_cached_group_t *g = ecs_vec_get_t(cache, box_gpu_cached_group_t, i);
        if (box_gpu_group_same(&g->group, layout, entries, count)) {
            found = g;
            break;
        }
    }

    if (!found) {
        found = ecs_vec_append_t(NULL, cache, box_gpu_cached_group_t);
        *found = (box_gpu_cached_group_t){0};
    }

    found->frame = frame;

    return box_gpu_group_get(gpu, &found->group, layout, entries, count);
}

void box_gpu_groups_sweep(
    ecs_vec_t *cache,
    int64_t oldest)
{
    int32_t i;
    for (i = ecs_vec_count(cache) - 1; i >= 0; i --) {
        box_gpu_cached_group_t *g = ecs_vec_get_t(cache, box_gpu_cached_group_t, i);
        if (g->frame < oldest) {
            box_gpu_group_release(&g->group);
            ecs_vec_remove_t(cache, box_gpu_cached_group_t, i);
        }
    }
}

void box_gpu_groups_fini(
    ecs_vec_t *cache)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(cache); i ++) {
        box_gpu_group_release(&ecs_vec_get_t(cache, box_gpu_cached_group_t, i)->group);
    }

    ecs_vec_fini_t(NULL, cache, box_gpu_cached_group_t);
}

/** Release the groups and parts of a view state and free it.
 *
 * @param gpu The backend
 * @param s The state
 */
static void box_gpu_view_state_free(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s)
{
    box_gpu_cluster_purge(gpu, s, true);
    box_gpu_hiz_history_purge(gpu, s, true);
    box_gpu_froxels_purge(gpu, s, true);
    box_gpu_gtao_purge(gpu, s, true);
    box_gpu_fx_states_purge(gpu, s, true);
    box_gpu_group_release(&s->group);
    box_gpu_group_release(&s->planar_group);
    box_gpu_group_release(&s->cluster_group);
    ecs_os_free(s);
}

box_gpu_view_state_t* box_gpu_view_state(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v)
{
    box_gpu_view_state_t *result = NULL;
    int32_t i, count = ecs_vec_count(&t->views);
    for (i = 0; i < count; i ++) {
        box_gpu_view_state_t *s = ecs_vec_get_t(&t->views, box_gpu_view_state_t*, i)[0];
        if (s->view == v->view) {
            result = s;
            break;
        }
    }

    if (!result) {
        result = ecs_os_calloc_t(box_gpu_view_state_t);
        result->view = v->view;
        ecs_vec_init_t(NULL, &result->effects, box_gpu_fx_state_t*, 0);
        ecs_vec_append_t(NULL, &t->views, box_gpu_view_state_t*)[0] = result;
    }

    result->stamp = gpu->cull->stamp;

    return result;
}

void box_gpu_view_states_purge(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    int64_t idle)
{
    int32_t i = 0;
    if (idle >= 0 && t->kept) {
        goto done;
    }

    while (i < ecs_vec_count(&t->views)) {
        box_gpu_view_state_t **s = ecs_vec_get_t(&t->views, box_gpu_view_state_t*, i);
        if (idle >= 0 && gpu->cull->stamp - s[0]->stamp <= idle) {
            box_gpu_cluster_purge(gpu, s[0], false);
            box_gpu_hiz_history_purge(gpu, s[0], false);
            box_gpu_froxels_purge(gpu, s[0], false);
            box_gpu_gtao_purge(gpu, s[0], false);
            box_gpu_fx_states_purge(gpu, s[0], false);
            i ++;
            continue;
        }

        box_gpu_view_state_free(gpu, s[0]);
        ecs_vec_remove_t(&t->views, box_gpu_view_state_t*, i);
    }

    box_gpu_fx_target_purge(gpu, t, idle < 0);
    if (idle < 0) {
        ecs_vec_fini_t(NULL, &t->views, box_gpu_view_state_t*);
    }

done:
    return;
}

void box_gpu_texture_release(
    WGPUTexture *texture,
    WGPUTextureView *view)
{
    BOX_GPU_RELEASE(*view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(*texture, wgpuTextureRelease);
}

/** Release everything init created. Forget the submissions box_gpu_pace waits on, as a
 * restarted device may get the address of this one.
 *
 * @param ctx The backend
 */
static void box_gpu_fini(
    void *ctx)
{
    box_gpu_t *gpu = ctx;
    box_gpu_frame_drop();
    box_gpu_profile_fini(gpu);
    if (gpu->device) {
        box_gpu_texture_graphs_fini(gpu);
        box_gpu_impostor_fini(gpu);
        box_gpu_target_fini(gpu);
        ecs_map_fini(&gpu->targets);
        box_gpu_shader_fini(gpu);
        ecs_map_fini(&gpu->shaders);
        box_gpu_draw_fini(gpu);
        box_gpu_texture_fini(gpu);
        box_gpu_scatter_fini(gpu);
        box_gpu_grass_fini(gpu);
        box_gpu_pcg_fini(gpu);
        box_gpu_terrain_fini(gpu);
        box_gpu_compose_fini(gpu);
        box_gpu_progress_fini(gpu);
    }

    box_gpu_pipeline_set_fini(&gpu->blits);
    box_gpu_compute_set_release(&gpu->mips_stored);
    box_gpu_pipelines_fini(gpu);
    box_gpu_capture_writer_fini(gpu);
    box_gpu_layout_fini(gpu);
    BOX_GPU_RELEASE(gpu->blit_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->blit_layout, wgpuBindGroupLayoutRelease);
    box_gpu_exit_remove(gpu);
    BOX_GPU_RELEASE(gpu->mip_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->mip_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->queue, wgpuQueueRelease);
    BOX_GPU_RELEASE(gpu->device, wgpuDeviceRelease);
    gpu->paced_device = NULL;
    gpu->paced_count = 0;
    gpu->paced_next = 0;
    BOX_GPU_RELEASE(gpu->adapter, wgpuAdapterRelease);
    BOX_GPU_RELEASE(gpu->instance, wgpuInstanceRelease);
    box_gpu_stats_publish(gpu);
    ecs_os_mutex_lock(gpu->lock);
    gpu->device_info = (box_render_gpu_device_t){ .failed = gpu->device_info.failed };
    ecs_os_mutex_unlock(gpu->lock);
}

/** Free the backend state on the main thread.
 *
 * @param ctx The backend
 */
static void box_gpu_free(
    void *ctx)
{
    box_gpu_t *gpu = ctx;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&gpu->results); i ++) {
        ecs_os_free(ecs_vec_get_t(&gpu->results, box_render_shader_result_t, i)->message);
    }

    ecs_vec_fini_t(NULL, &gpu->results, box_render_shader_result_t);
    for (i = 0; i < ecs_vec_count(&gpu->graph_results); i ++) {
        ecs_os_free(ecs_vec_get_t(&gpu->graph_results,
            box_render_texture_graph_result_t, i)->error);
    }

    for (i = 0; i < ecs_vec_count(&gpu->graph_reads); i ++) {
        ecs_os_free(ecs_vec_get_t(&gpu->graph_reads, box_render_texture_read_t, i)->texels);
    }

    ecs_vec_fini_t(NULL, &gpu->graph_results, box_render_texture_graph_result_t);
    ecs_vec_fini_t(NULL, &gpu->graph_requests, box_render_texture_read_t);
    ecs_vec_fini_t(NULL, &gpu->graph_reads, box_render_texture_read_t);
    ecs_vec_fini_t(NULL, &gpu->timings, box_render_gpu_timing_t);
    ecs_vec_fini_t(NULL, &gpu->held_compiles, void*);
    ecs_os_free(gpu->shader_salt);
    ecs_os_mutex_free(gpu->lock);
    ecs_os_free(gpu);
}

WGPUCommandEncoder box_gpu_frame_encoder(
    box_gpu_t *gpu)
{
    if (!box_gpu_frame_shared) {
        box_gpu_frame_shared = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    }

    return box_gpu_frame_shared;
}

void box_gpu_submit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder)
{
    WGPUCommandBuffer commands = box_gpu_encoder_finish(encoder, NULL);
    box_gpu_queue_submit(gpu->queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    box_gpu_encoder_release(encoder);
}

WGPUBindGroupLayoutEntry box_gpu_entry_uniform(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .buffer = { .type = WGPUBufferBindingType_Uniform, .minBindingSize = min_size }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_dynamic(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .buffer = {
            .type = WGPUBufferBindingType_Uniform,
            .hasDynamicOffset = true,
            .minBindingSize = min_size
        }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_readonly(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .buffer = { .type = WGPUBufferBindingType_ReadOnlyStorage, .minBindingSize = min_size }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_storage(
    uint32_t binding,
    WGPUShaderStage visibility)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .buffer = { .type = WGPUBufferBindingType_Storage }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_texture(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUTextureSampleType type,
    WGPUTextureViewDimension dimension)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .texture = { .sampleType = type, .viewDimension = dimension }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_storage_texture(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUStorageTextureAccess access,
    WGPUTextureFormat format,
    WGPUTextureViewDimension dimension)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .storageTexture = { .access = access, .format = format, .viewDimension = dimension }
    };
}

WGPUBindGroupLayoutEntry box_gpu_entry_sampler(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUSamplerBindingType type)
{
    return (WGPUBindGroupLayoutEntry){
        .binding = binding,
        .visibility = visibility,
        .sampler = { .type = type }
    };
}

WGPUPipelineLayout box_gpu_pipeline_layout1(
    box_gpu_t *gpu,
    WGPUBindGroupLayout layout)
{
    return box_gpu_pipeline_layout_create(gpu, &(WGPUPipelineLayoutDescriptor){
        .bindGroupLayoutCount = 1,
        .bindGroupLayouts = &layout
    });
}

void box_gpu_frame_submit(
    box_gpu_t *gpu)
{
    if (box_gpu_frame_shared) {
        box_gpu_queue_submit(gpu->queue, 0, NULL);
    }
}

void box_gpu_frame_drop(void)
{
    BOX_GPU_RELEASE(box_gpu_frame_shared, wgpuCommandEncoderRelease);
}

void box_gpu_poll(
    box_gpu_t *gpu)
{
#ifndef __EMSCRIPTEN__
    if (!gpu->polled) {
        gpu->polled = true;
        wgpuDevicePoll(gpu->device, false, NULL);
    }
#else
    (void)gpu;
#endif
}

bool box_gpu_buffer_reserve(
    box_gpu_t *gpu,
    WGPUBuffer *buffer,
    uint64_t *size,
    uint64_t needed,
    WGPUBufferUsage usage,
    uint64_t min)
{
    uint64_t capacity = *size ? *size : min;
    bool result = false;
    if (*buffer && needed <= *size) {
        goto done;
    }

    while (capacity < needed) {
        capacity *= 2;
    }

    BOX_GPU_RELEASE(*buffer, wgpuBufferRelease);
    *buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = usage | WGPUBufferUsage_CopyDst,
        .size = capacity
    });
    *size = capacity;
    result = true;
done:
    return result;
}

uint64_t box_gpu_ring_reserve(
    box_gpu_t *gpu,
    box_gpu_ring_t *ring,
    uint64_t need,
    WGPUBufferUsage usage,
    uint64_t min)
{
    uint64_t offset = (ring->used + BOX_GPU_RING_ALIGN - 1) &
        ~(uint64_t)(BOX_GPU_RING_ALIGN - 1);
    if (!ring->buffer || offset + need > ring->size) {
        uint64_t size = ring->size ? ring->size : min;
        while (size < (offset + need) * 2) {
            size *= 2;
        }

        BOX_GPU_RELEASE(ring->buffer, wgpuBufferRelease);
        ring->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = usage | WGPUBufferUsage_CopyDst,
            .size = size
        });
        ring->size = size;
        offset = 0;
    }

    ring->used = offset + need;

    return offset;
}

void box_gpu_ring_fini(
    box_gpu_ring_t *ring)
{
    BOX_GPU_RELEASE(ring->buffer, wgpuBufferRelease);
    ring->size = 0;
    ring->used = 0;
}

/** Find whether a block of bytes differs from the bytes written there last.
 *
 * @param w The bytes written last
 * @param data The bytes
 * @param at Byte offset of the block in data
 * @param n Bytes of the block
 * @return Whether the block differs, or reaches past the bytes written last
 */
static bool box_gpu_block_changed(
    const box_gpu_written_t *w,
    const uint8_t *data,
    size_t at,
    size_t n)
{
    return at + n > w->size || ecs_os_memcmp(w->data + at, data + at, (ecs_size_t)n) != 0;
}

/** Write the blocks of a range of a buffer whose bytes differ from the bytes written there last,
 * the runs of changed blocks less than BOX_GPU_WRITE_GAP apart as one write.
 *
 * @param gpu The backend
 * @param w The bytes written last at the offset of the range
 * @param buffer The buffer
 * @param data The bytes
 * @param size Bytes of data
 * @return Whether any block was written
 */
static bool box_gpu_write_blocks(
    box_gpu_t *gpu,
    const box_gpu_written_t *w,
    WGPUBuffer buffer,
    const uint8_t *data,
    size_t size)
{
    size_t at = 0, start = 0, end = 0;
    bool open = false, result = false;
    while (at < size) {
        size_t n = size - at < BOX_GPU_WRITE_BLOCK ? size - at : BOX_GPU_WRITE_BLOCK;
        bool changed = box_gpu_block_changed(w, data, at, n);
        if (changed && open && at - end >= BOX_GPU_WRITE_GAP) {
            box_gpu_queue_write_buffer(gpu->queue, buffer, w->offset + start, data + start,
                end - start);
            open = false;
        }

        if (changed) {
            start = open ? start : at;
            end = at + n;
            open = true;
            result = true;
        }

        at += n;
    }

    if (open) {
        box_gpu_queue_write_buffer(gpu->queue, buffer, w->offset + start, data + start,
            end - start);
    }

    return result;
}

size_t box_gpu_written_changes(
    const box_gpu_written_t *w,
    const void *data,
    size_t size)
{
    size_t at, result = 0;
    for (at = 0; w->data && at < size; at += BOX_GPU_WRITE_BLOCK) {
        size_t n = size - at < BOX_GPU_WRITE_BLOCK ? size - at : BOX_GPU_WRITE_BLOCK;
        result += box_gpu_block_changed(w, data, at, n) ? n : 0;
    }

    return w->data ? result : size;
}

bool box_gpu_write_changed(
    box_gpu_t *gpu,
    box_gpu_written_t *w,
    bool fresh,
    WGPUBuffer buffer,
    uint64_t offset,
    const void *data,
    size_t size)
{
    bool whole = fresh || !w->data || w->offset != offset || (size % 4) != 0;
    bool result = whole;
    if (!whole) {
        result = box_gpu_write_blocks(gpu, w, buffer, data, size);
    }

    if (!result) {
        goto done;
    }

    if (w->capacity < size) {
        ecs_os_free(w->data);
        w->data = ecs_os_malloc((ecs_size_t)size);
        w->capacity = size;
    }

    ecs_os_memcpy(w->data, data, (ecs_size_t)size);
    w->size = size;
    w->offset = offset;
    if (whole) {
        box_gpu_queue_write_buffer(gpu->queue, buffer, offset, data, size);
    }

done:
    return result;
}

void box_gpu_written_free(
    box_gpu_written_t *w)
{
    ecs_os_free(w->data);
    ecs_os_memset_t(w, 0, box_gpu_written_t);
}

/** Record the outcome of the map of a readback.
 *
 * @param status Outcome of the request
 * @param message Error text
 * @param userdata1 The state of the box_gpu_readback_t
 * @param userdata2 Unused
 */
static void box_gpu_readback_on_map(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    int32_t *state = userdata1;
    (void)message;
    (void)userdata2;
    if (status != WGPUMapAsyncStatus_CallbackCancelled) {
        *state = status == WGPUMapAsyncStatus_Success
            ? BOX_GPU_READBACK_MAPPED : BOX_GPU_READBACK_FAILED;
    }
}

void box_gpu_readback_reserve(
    box_gpu_t *gpu,
    box_gpu_readback_t *r,
    uint64_t size)
{
    if (!r->buffer || r->size < size) {
        BOX_GPU_RELEASE(r->buffer, wgpuBufferRelease);
        r->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
            .size = size
        });
        r->size = size;
    }
}

void box_gpu_readback_copied(
    box_gpu_readback_t *r,
    uint64_t used,
    int64_t frame)
{
    r->used = used;
    r->frame = frame;
    r->state = BOX_GPU_READBACK_COPIED;
}

const void* box_gpu_readback_poll(
    box_gpu_t *gpu,
    box_gpu_readback_t *r)
{
    const void *result = NULL;
    if (r->state == BOX_GPU_READBACK_COPIED) {
        r->state = BOX_GPU_READBACK_MAPPING;
        gpu->pending.maps[r->purpose] ++;
        wgpuBufferMapAsync(r->buffer, WGPUMapMode_Read, 0, (size_t)r->used,
            (WGPUBufferMapCallbackInfo){
                .mode = WGPUCallbackMode_AllowSpontaneous,
                .callback = box_gpu_readback_on_map,
                .userdata1 = &r->state
            });
    } else if (r->state == BOX_GPU_READBACK_MAPPING) {
        box_gpu_poll(gpu);
    } else if (r->state == BOX_GPU_READBACK_FAILED) {
        r->state = BOX_GPU_READBACK_FREE;
    }

    if (r->state == BOX_GPU_READBACK_MAPPED) {
        result = wgpuBufferGetConstMappedRange(r->buffer, 0, (size_t)r->used);
        if (!result) {
            box_gpu_readback_free(r);
        }
    }

    return result;
}

void box_gpu_readback_free(
    box_gpu_readback_t *r)
{
    if (r->state == BOX_GPU_READBACK_MAPPED) {
        wgpuBufferUnmap(r->buffer);
    }

    r->state = BOX_GPU_READBACK_FREE;
}

void box_gpu_readback_fini(
    box_gpu_readback_t *r)
{
    box_gpu_readback_free(r);
    BOX_GPU_RELEASE(r->buffer, wgpuBufferRelease);
    r->size = 0;
}

double box_gpu_timestamp_period(
    box_gpu_t *gpu)
{
#ifdef __EMSCRIPTEN__
    (void)gpu;

    return 1.0;
#else
    return (double)wgpuQueueGetTimestampPeriod(gpu->queue);
#endif
}

void box_gpu_origin_split(
    const double origin[3],
    int32_t out[4])
{
    const double units = (double)(1 << BOX_GPU_ORIGIN_REST_BITS);
    uint32_t rests = 0;
    int32_t k;
    for (k = 0; k < 3; k ++) {
        double v = isfinite(origin[k]) ? origin[k] : 0.0;
        v = v < -2147483648.0 ? -2147483648.0 : v > 2147483647.0 ? 2147483647.0 : v;
        double whole = floor(v);
        double rest = round((v - whole) * units);
        if (rest >= units) {
            rest = 0.0;
            whole += whole < 2147483647.0 ? 1.0 : 0.0;
        }

        out[k] = (int32_t)whole;
        rests |= (uint32_t)rest << (k * BOX_GPU_ORIGIN_REST_BITS);
    }

    out[3] = (int32_t)rests;
}

/** Add counters to counters, member by member.
 *
 * @param dst The counters added to
 * @param src The counters to add
 * @param size The size of both, a multiple of the size of an int64_t
 */
static void box_gpu_counters_add(
    void *dst,
    const void *src,
    ecs_size_t size)
{
    int64_t *d = dst;
    const int64_t *s = src;
    int32_t i, count = size / ECS_SIZEOF(int64_t);
    for (i = 0; i < count; i ++) {
        d[i] += s[i];
    }
}

void box_gpu_stats_publish(
    box_gpu_t *gpu)
{
    box_render_gpu_gauges_t *g = &gpu->gauge;
    g->pipelines_cached = box_gpu_pipelines_cached(gpu);
    g->copy_staging = (int64_t)box_gpu_copy_staging_size(gpu);
    if (g->copy_staging > g->copy_staging_peak) {
        g->copy_staging_peak = g->copy_staging;
    }

    g->texture_graph_cached_bytes = (int64_t)gpu->texture_graph_cached_bytes;
    ecs_os_mutex_lock(gpu->lock);
    box_gpu_counters_add(&gpu->stats.count, &gpu->pending,
        ECS_SIZEOF(box_render_gpu_counters_t));
    box_gpu_counters_add(&gpu->stats.count.api, &box_gpu_api,
        ECS_SIZEOF(box_render_gpu_api_t));
    gpu->stats.gauge = *g;
    ecs_os_mutex_unlock(gpu->lock);
    ecs_os_memset_t(&gpu->pending, 0, box_render_gpu_counters_t);
    ecs_os_memset_t(&box_gpu_api, 0, box_render_gpu_api_t);
}

/** Flush the backend, its flush callback: write the captures that are mapping, read the GPU
 * times of the texture graph evaluations submitted so far and publish the stats.
 *
 * @param ctx The backend
 */
static void box_gpu_flush(
    void *ctx)
{
    box_gpu_t *gpu = ctx;
    box_gpu_capture_wait(gpu);
    if (gpu->texture_graphs) {
        box_gpu_tg_stamps_flush(gpu, gpu->texture_graphs);
    }

    box_gpu_stats_publish(gpu);
}

/** Create the suffix that renames the entry points of a backend without the shader cache,
 * unique to the process: hashed from the wall clock, the monotonic clock and the addresses the
 * process was given.
 *
 * @param gpu The backend
 * @return The suffix, owned by the caller
 */
static char* box_gpu_shader_salt_new(
    const box_gpu_t *gpu)
{
    time_t wall = time(NULL);
    uint64_t now = ecs_os_now();
    uintptr_t addresses[2] = { (uintptr_t)gpu, (uintptr_t)&wall };
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &wall, ECS_SIZEOF(wall));
    hash = box_hash_bytes(hash, &now, ECS_SIZEOF(now));
    hash = box_hash_bytes(hash, addresses, ECS_SIZEOF(addresses));

    return flecs_asprintf("_nocache_%016llx", (unsigned long long)hash);
}

box_render_backend_t box_render_gpu_backend(
    const box_render_gpu_backend_desc_t *desc)
{
    box_gpu_t *gpu = ecs_os_calloc_t(box_gpu_t);
    gpu->lock = ecs_os_mutex_new();
    gpu->shader_salt = desc->no_shader_cache ? box_gpu_shader_salt_new(gpu) : NULL;
    if (desc->clear_shader_cache) {
        box_gpu_shader_cache_clear();
    }

    gpu->options_set.cull_window = BOX_GPU_CULL_WINDOW;
    gpu->options_set.terrain_bake_ms = BOX_GPU_TERRAIN_BAKE_MS;
    gpu->options = gpu->options_set;
    gpu->profile_log = getenv("BOX_GPU_PROFILE") != NULL;
    ecs_vec_init_t(NULL, &gpu->results, box_render_shader_result_t, 0);
    ecs_vec_init_t(NULL, &gpu->graph_results, box_render_texture_graph_result_t, 0);
    ecs_vec_init_t(NULL, &gpu->graph_requests, box_render_texture_read_t, 0);
    ecs_vec_init_t(NULL, &gpu->graph_reads, box_render_texture_read_t, 0);
    ecs_vec_init_t(NULL, &gpu->held_compiles, void*, 0);
    ecs_vec_init_t(NULL, &gpu->samplers, box_gpu_sampler_t, 0);
    ecs_vec_init_t(NULL, &gpu->placeholders, box_gpu_placeholder_entry_t, 0);
    ecs_vec_init_t(NULL, &gpu->timings, box_render_gpu_timing_t, 0);
    ecs_vec_init_t(NULL, &gpu->captures, box_gpu_capture_t*, 0);
    box_render_backend_t result = {
        .ctx = gpu,
        .init = box_gpu_init,
        .render = box_gpu_render,
        .cascade_lod = true,
        .fini = box_gpu_fini,
        .free = box_gpu_free,
        .flush = box_gpu_flush,
        .lost = box_gpu_lost
    };

    return result;
}

box_gpu_t* box_render_gpu(
    const ecs_world_t *world)
{
    const box_render_backend_t *backend = box_render_get_backend(world);

    return backend->render == box_gpu_render ? backend->ctx : NULL;
}

bool box_render_gpu_stats(
    ecs_world_t *world,
    box_render_gpu_stats_t *stats)
{
    box_gpu_t *gpu = box_render_gpu(world);
    ecs_os_memset_t(stats, 0, box_render_gpu_stats_t);
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        *stats = gpu->stats;
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

bool box_render_gpu_device(
    ecs_world_t *world,
    box_render_gpu_device_t *device)
{
    box_gpu_t *gpu = box_render_gpu(world);
    ecs_os_memset_t(device, 0, box_render_gpu_device_t);
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        *device = gpu->device_info;
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

bool box_render_gpu_get_options(
    ecs_world_t *world,
    box_render_gpu_options_t *options)
{
    box_gpu_t *gpu = box_render_gpu(world);
    ecs_os_memset_t(options, 0, box_render_gpu_options_t);
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        *options = gpu->options_set;
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

bool box_render_gpu_set_options(
    ecs_world_t *world,
    const box_render_gpu_options_t *options)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu && options->cull_window > 0 && options->cull_copies >= 0 &&
        options->terrain_bake_ms > 0.0f;
    if (result) {
        ecs_os_mutex_lock(gpu->lock);
        gpu->options_set = *options;
        ecs_os_mutex_unlock(gpu->lock);
    }

    return result;
}

int32_t box_render_gpu_timings(
    ecs_world_t *world,
    box_render_gpu_timing_t *out,
    int32_t count)
{
    box_gpu_t *gpu = box_render_gpu(world);
    int32_t result = 0;
    if (gpu && count > 0) {
        ecs_os_mutex_lock(gpu->lock);
        int32_t available = ecs_vec_count(&gpu->timings);
        result = available < count ? available : count;
        box_render_gpu_timing_t *timings = ecs_vec_first(&gpu->timings);
        if (result) {
            ecs_os_memcpy_n(out, timings, box_render_gpu_timing_t, result);
            ecs_os_memmove(timings, &timings[result],
                (available - result) * ECS_SIZEOF(box_render_gpu_timing_t));
            ecs_vec_set_count_t(NULL, &gpu->timings, box_render_gpu_timing_t,
                available - result);
        }

        ecs_os_mutex_unlock(gpu->lock);
    }

    return result;
}

bool box_render_gpu_shader_result(
    ecs_world_t *world,
    box_render_shader_result_t *result)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool found = false;
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        if (ecs_vec_count(&gpu->results)) {
            *result = *ecs_vec_first_t(&gpu->results, box_render_shader_result_t);
            ecs_vec_remove_ordered_t(&gpu->results, box_render_shader_result_t, 0);
            found = true;
        }

        ecs_os_mutex_unlock(gpu->lock);
    }

    return found;
}

#else

box_render_backend_t box_render_gpu_backend(
    const box_render_gpu_backend_desc_t *desc)
{
    box_render_backend_t result = {0};
    (void)desc;

    return result;
}

struct box_gpu_t* box_render_gpu(
    const ecs_world_t *world)
{
    (void)world;

    return NULL;
}

bool box_render_gpu_stats(
    ecs_world_t *world,
    box_render_gpu_stats_t *stats)
{
    (void)world;
    ecs_os_memset_t(stats, 0, box_render_gpu_stats_t);

    return false;
}

bool box_render_gpu_device(
    ecs_world_t *world,
    box_render_gpu_device_t *device)
{
    (void)world;
    ecs_os_memset_t(device, 0, box_render_gpu_device_t);

    return false;
}

bool box_render_gpu_get_options(
    ecs_world_t *world,
    box_render_gpu_options_t *options)
{
    (void)world;
    ecs_os_memset_t(options, 0, box_render_gpu_options_t);

    return false;
}

bool box_render_gpu_set_options(
    ecs_world_t *world,
    const box_render_gpu_options_t *options)
{
    (void)world;
    (void)options;

    return false;
}

int32_t box_render_gpu_timings(
    ecs_world_t *world,
    box_render_gpu_timing_t *out,
    int32_t count)
{
    (void)world;
    (void)out;
    (void)count;

    return 0;
}

bool box_render_gpu_shader_result(
    ecs_world_t *world,
    box_render_shader_result_t *result)
{
    (void)world;
    (void)result;

    return false;
}

#endif
