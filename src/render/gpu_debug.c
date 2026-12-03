/**
 * @file render/gpu_debug.c
 * @brief Debug passes of the webgpu backend: what View.debug draws over a view after its effects,
 * the infinite grid of etc/shaders/debug_grid.wgsl, the wireframe of etc/shaders/debug_wire.wgsl
 * the probes of etc/shaders/debug_probes.wgsl, the overdraw heat map of
 * etc/shaders/debug_overdraw.wgsl and the spatial index trees of etc/shaders/debug_bvh.wgsl.
 *
 * A view with a debug item on records one render pass after its effects that loads the color
 * of the target and reads the depth of the view; without debug items it records nothing, and
 * the captures and bakes never do.
 *
 * A grid draw binds its uniform in group 1 and a wire draw in group 3, from one growing buffer;
 * a wire draw binds its mesh in group 1, the depth only instances in group 2 and a shared index
 * sequence. Probe draws bind theirs in group 1 at a dynamic offset, with groups 0, 2 and 3.
 */

#include "gpu.h"
#include "gpu_bake.h"
#include "gpu_cull.h"
#include "gpu_debug.h"
#include "gpu_draw.h"
#include "reflect.h"

#ifdef BOX_RENDER_WGPU

/** Bytes the uniform of a draw takes in the buffer: the offset alignment of webgpu */
#define BOX_GPU_DEBUG_UNIFORM_STRIDE (256u)

/** Smallest buffer of the draws of a packet in bytes */
#define BOX_GPU_DEBUG_BUFFER_MIN (4096u)

/** Width of the major lines and the axes over the width of the minor lines */
#define BOX_GPU_DEBUG_MAJOR_WIDTH (1.5f)

/** Vertices of the quad of a probe sphere */
#define BOX_GPU_DEBUG_SPHERE_VERTICES (6u)

/** Vertices of the 12 lines of a box */
#define BOX_GPU_DEBUG_BOX_VERTICES (24u)

/** Uniform of the probe draws of a view, matching ProbeDebug in debug_probes.wgsl */
typedef struct box_gpu_probe_uniforms_t {
    vec4 params;                    /**< World radius of the spheres, 0 for the default, three
                                     *   unused */
} box_gpu_probe_uniforms_t;

/** Uniform of a grid draw, matching Grid in debug_grid.wgsl */
typedef struct box_gpu_grid_uniforms_t {
    vec4 color;                     /**< Minor lines, linear, straight alpha */
    vec4 major_color;               /**< Major lines, linear, straight alpha */
    vec4 params;                    /**< Height, cell size, fade distance, line width */
    vec4 config;                    /**< Cells between major lines, width of the major lines,
                                     *   two unused */
} box_gpu_grid_uniforms_t;

/** Uniform of a wire draw, matching Wire in debug_wire.wgsl */
typedef struct box_gpu_wire_uniforms_t {
    vec4 color;                     /**< Lines, linear, straight alpha */
    vec4 params;                    /**< Width of the lines in pixels, three unused */
} box_gpu_wire_uniforms_t;

/** Uniform of the BVH draw of a view, matching BvhRange in debug_bvh.wgsl */
typedef struct box_gpu_bvh_uniforms_t {
    uint32_t box_first;             /**< First box of the view in the boxes of the packet */
    uint32_t pose_first;            /**< First pose of the view in the poses of the packet */
    uint32_t pad[2];                /**< Unused */
} box_gpu_bvh_uniforms_t;

/** Format of the texture the overdraw pass counts the fragments of a pixel in: the plain meshes
 * in red, the alpha tested meshes in green */
#define BOX_GPU_DEBUG_OVERDRAW_FORMAT (WGPUTextureFormat_RG16Float)

/** Constant depth bias of the overlay wireframe toward the camera, in the smallest depth steps */
#define BOX_GPU_DEBUG_WIRE_BIAS (4)

/** Slope scaled depth bias of the overlay wireframe toward the camera */
#define BOX_GPU_DEBUG_WIRE_SLOPE_BIAS (1.0f)

/** The pipelines of a debug overlay: its shader and what its pipelines share */
typedef struct box_gpu_debug_overlay_desc_t {
    uint32_t shader;                /**< Handle of the shader */
    size_t layout;                  /**< Offset of its pipeline layout in box_gpu_debug_t */
    WGPUCompareFunction depth;      /**< Test against the depth of the view, which it does not
                                     *   write */
    WGPUPrimitiveTopology topology; /**< Primitives */
    bool over;                      /**< Whether the premultiplied color and alpha blend over the
                                     *   target, else they replace it */
} box_gpu_debug_overlay_desc_t;

/** The debug overlays. The overlay wireframe tests the depth with GreaterEqual, biased toward the
 * camera; the BVH lines are pulled toward the camera by the shader. The probe spheres and boxes,
 * and the overdraw heat map, which ignores the depth, replace the color. */
static const box_gpu_debug_overlay_desc_t box_gpu_debug_overlays[BOX_GPU_DEBUG_OVERLAYS] = {
    [BOX_GPU_DEBUG_GRID] = {
        BOX_RENDER_SHADER_DEBUG_GRID, offsetof(box_gpu_debug_t, pipeline_layout),
        WGPUCompareFunction_Greater, WGPUPrimitiveTopology_TriangleList, true
    },
    [BOX_GPU_DEBUG_WIRE] = {
        BOX_RENDER_SHADER_DEBUG_WIRE, offsetof(box_gpu_debug_t, wire_pipeline_layout),
        WGPUCompareFunction_GreaterEqual, WGPUPrimitiveTopology_TriangleList, true
    },
    [BOX_GPU_DEBUG_OVERDRAW] = {
        BOX_RENDER_SHADER_DEBUG_OVERDRAW, offsetof(box_gpu_debug_t, overdraw_map_pipeline_layout),
        WGPUCompareFunction_Always, WGPUPrimitiveTopology_TriangleList, false
    },
    [BOX_GPU_DEBUG_BVH] = {
        BOX_RENDER_SHADER_DEBUG_BVH, offsetof(box_gpu_debug_t, bvh_pipeline_layout),
        WGPUCompareFunction_GreaterEqual, WGPUPrimitiveTopology_LineList, true
    },
    [BOX_GPU_DEBUG_PROBES] = {
        BOX_RENDER_SHADER_DEBUG_PROBES, offsetof(box_gpu_debug_t, probe_pipeline_layout),
        WGPUCompareFunction_Greater, WGPUPrimitiveTopology_TriangleList, false
    },
    [BOX_GPU_DEBUG_FRUSTUM] = {
        BOX_RENDER_SHADER_DEBUG_FRUSTUM, offsetof(box_gpu_debug_t, frustum_pipeline_layout),
        WGPUCompareFunction_GreaterEqual, WGPUPrimitiveTopology_TriangleList, true
    },
    [BOX_GPU_DEBUG_CASCADES] = {
        BOX_RENDER_SHADER_DEBUG_CASCADES, offsetof(box_gpu_debug_t, cascades_pipeline_layout),
        WGPUCompareFunction_Always, WGPUPrimitiveTopology_TriangleList, true
    }
};

/** Convert a display encoded color to linear light with a straight alpha.
 *
 * @param c The color
 * @param out Receives the linear color
 */
static void box_gpu_debug_color(
    rgba c,
    vec4 out)
{
    out[0] = box_srgb8_to_linear(c.r);
    out[1] = box_srgb8_to_linear(c.g);
    out[2] = box_srgb8_to_linear(c.b);
    out[3] = (float)c.a / 255.0f;
}

void box_gpu_debug_init(
    box_gpu_t *gpu)
{
    box_gpu_debug_t *d = ecs_os_calloc_t(box_gpu_debug_t);
    ecs_vec_init_t(NULL, &d->cascades_groups, box_gpu_cached_group_t, 0);
    WGPUBindGroupLayoutEntry entry = box_gpu_entry_dynamic(0, WGPUShaderStage_Fragment,
        sizeof(box_gpu_grid_uniforms_t));
    d->layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &entry });
    WGPUBindGroupLayout groups[2] = { gpu->view_layout, d->layout };
    d->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = groups
        });
    WGPUBindGroupLayoutEntry mesh_entries[3] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(1, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(2, WGPUShaderStage_Vertex, 0)
    };
    d->wire_mesh_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 2, .entries = mesh_entries });
    d->wire_data_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = mesh_entries });
    WGPUBindGroupLayoutEntry wire_entry = box_gpu_entry_dynamic(0, WGPUShaderStage_Fragment,
        sizeof(box_gpu_wire_uniforms_t));
    d->wire_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &wire_entry });
    WGPUBindGroupLayout wire_groups[4] = {
        gpu->view_layout, d->wire_mesh_layout, gpu->transform_layout, d->wire_layout
    };
    d->wire_pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = wire_groups
        });
    WGPUBindGroupLayoutEntry wire_view = box_gpu_entry_dynamic(0, WGPUShaderStage_Vertex,
        sizeof(box_gpu_view_uniforms_t));
    d->wire_view_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &wire_view });
    wire_groups[0] = d->wire_view_layout;
    wire_groups[2] = gpu->material_instance_layout;
    d->wire_wind_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = wire_groups
        });
    wire_groups[1] = d->wire_data_layout;
    d->wire_wind_data_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = wire_groups
        });

    WGPUBindGroupLayoutEntry probe = box_gpu_entry_dynamic(0,
        WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, sizeof(box_gpu_probe_uniforms_t));
    d->probe_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &probe });
    WGPUBindGroupLayout probe_groups[4] = {
        gpu->view_layout, d->probe_layout, gpu->prepass_empty_layout, gpu->probe_volumes->layout
    };
    d->probe_pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 4,
            .bindGroupLayouts = probe_groups
        });

    WGPUBindGroupLayoutEntry map_entry = box_gpu_entry_texture(3, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
    d->overdraw_map_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &map_entry });
    WGPUBindGroupLayout map_groups[2] = { gpu->view_layout, d->overdraw_map_layout };
    d->overdraw_map_pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = map_groups
        });

    WGPUBindGroupLayoutEntry bvh_entries[3] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_readonly(1, WGPUShaderStage_Vertex, 0),
        box_gpu_entry_dynamic(2, WGPUShaderStage_Vertex, sizeof(box_gpu_bvh_uniforms_t))
    };
    d->bvh_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = bvh_entries });
    WGPUBindGroupLayout bvh_groups[2] = { gpu->view_layout, d->bvh_layout };
    d->bvh_pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = bvh_groups
        });

    WGPUBindGroupLayoutEntry depth_entry = box_gpu_entry_texture(0, WGPUShaderStage_Fragment,
        WGPUTextureSampleType_Depth, WGPUTextureViewDimension_2D);
    d->cascades_layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &depth_entry });
    WGPUBindGroupLayout cascade_groups[2] = { gpu->view_layout, d->cascades_layout };
    d->cascades_pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = cascade_groups
        });
    gpu->debug = d;
    box_gpu_frustum_init(gpu);
}

void box_gpu_debug_fini(
    box_gpu_t *gpu)
{
    box_gpu_debug_t *d = gpu->debug;
    int32_t i;
    if (!d) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_DEBUG_OVERLAYS; i ++) {
        box_gpu_pipeline_set_fini(&d->pipelines[i]);
    }

    box_gpu_ring_fini(&d->ring);
    BOX_GPU_RELEASE(d->sequence, wgpuBufferRelease);

    wgpuPipelineLayoutRelease(d->wire_pipeline_layout);
    wgpuPipelineLayoutRelease(d->wire_wind_layout);
    wgpuPipelineLayoutRelease(d->wire_wind_data_layout);
    wgpuBindGroupLayoutRelease(d->wire_view_layout);
    wgpuBindGroupLayoutRelease(d->wire_layout);
    wgpuBindGroupLayoutRelease(d->wire_mesh_layout);
    wgpuBindGroupLayoutRelease(d->wire_data_layout);

    box_gpu_group_release(&d->probe_group);
    box_gpu_ring_fini(&d->probe_ring);
    box_gpu_group_release(&d->grid_group);
    box_gpu_group_release(&d->wire_group);
    box_gpu_group_release(&d->wire_view_group);
    box_gpu_groups_fini(&d->cascades_groups);

    wgpuPipelineLayoutRelease(d->probe_pipeline_layout);
    wgpuBindGroupLayoutRelease(d->probe_layout);

    BOX_GPU_RELEASE(d->overdraw_group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(d->overdraw_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(d->overdraw, wgpuTextureRelease);
    BOX_GPU_RELEASE(d->overdraw_depth_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(d->overdraw_depth, wgpuTextureRelease);

    wgpuPipelineLayoutRelease(d->overdraw_map_pipeline_layout);
    wgpuBindGroupLayoutRelease(d->overdraw_map_layout);

    box_gpu_group_release(&d->bvh_group);
    box_gpu_ring_fini(&d->bvh_boxes);
    box_gpu_ring_fini(&d->bvh_poses);
    box_gpu_group_release(&d->frustum_group);
    box_gpu_ring_fini(&d->frustum_ring);

    wgpuPipelineLayoutRelease(d->bvh_pipeline_layout);
    wgpuBindGroupLayoutRelease(d->bvh_layout);
    wgpuPipelineLayoutRelease(d->frustum_pipeline_layout);
    wgpuBindGroupLayoutRelease(d->frustum_layout);
    wgpuPipelineLayoutRelease(d->cascades_pipeline_layout);
    wgpuBindGroupLayoutRelease(d->cascades_layout);

    wgpuPipelineLayoutRelease(d->pipeline_layout);
    wgpuBindGroupLayoutRelease(d->layout);
    ecs_os_free(d);
    gpu->debug = NULL;
done:
    return;
}

void box_gpu_debug_begin(
    box_gpu_t *gpu)
{
    box_gpu_debug_t *d = gpu->debug;
    if (d) {
        d->ring.used = 0;
        d->probe_ring.used = 0;
        d->frustum_ring.used = 0;
        d->packet ++;
        box_gpu_groups_sweep(&d->cascades_groups, d->packet - 1);
    }
}

/** Check whether a view draws its light probes: it has them on and samples a volume.
 *
 * @param v The view
 * @return Whether the light probe view of the view is on and has probes to show
 */
static bool box_gpu_debug_light_probes(
    const box_render_view_t *v)
{
    return v->debug.light_probes && v->volume;
}

/** Check whether a view draws its reflection probes: it has them on, is lit and samples
 * reflection probes that its clusters list, which leaves out the scene probe.
 *
 * @param v The view
 * @return Whether the reflection probe view of the view is on and has probes to show
 */
static bool box_gpu_debug_reflection_probes(
    const box_render_view_t *v)
{
    return v->debug.reflection_probes && v->lights.enabled && v->reflections &&
        v->reflection_listed;
}

bool box_gpu_debug_enabled(
    const box_render_view_t *v)
{
    return v->debug.grid.enabled || v->debug.wireframe != WireframeOff ||
        v->debug.overdraw != OverdrawOff || box_gpu_debug_light_probes(v) ||
        box_gpu_debug_reflection_probes(v) || v->debug_box_count > 0 ||
        box_gpu_frustum_enabled(v) || box_gpu_cascades_enabled(v);
}

WGPURenderPipeline box_gpu_debug_pipeline(
    box_gpu_t *gpu,
    box_gpu_debug_overlay_t overlay,
    uint32_t variant,
    const box_gpu_pass_desc_t *desc)
{
    box_gpu_debug_t *d = gpu->debug;
    const box_gpu_debug_overlay_desc_t *o = &box_gpu_debug_overlays[overlay];
    box_gpu_pass_desc_t full = *desc;
    full.shader = o->shader;
    full.layout = full.layout ? full.layout
        : *(const WGPUPipelineLayout*)ECS_OFFSET(d, o->layout);
    full.depth = full.depth ? full.depth : o->depth;
    full.topology = full.topology ? full.topology : o->topology;
    full.blend = full.blend ? full.blend : (o->over ? &box_gpu_blend_over : NULL);
    full.cull = full.cull ? full.cull : WGPUCullMode_None;

    return box_gpu_pipeline_set_get(gpu, &d->pipelines[overlay], variant, &full);
}

/** Get the wire pipeline of a mode that draws into a color format.
 *
 * The overlay tests the depth of the view biased toward the camera, so what is in front hides
 * the lines; WireframeOnly compares Always and shows every line. Neither culls faces.
 *
 * The batches with a WindSway place the vertices with vs_wind as the mesh shaders do, with the
 * shading stream, or with vs_wind_data, which reads the pivots from the per vertex data in the
 * mesh group, when their mesh has it.
 *
 * @param gpu The backend
 * @param mode The mode, WireframeOverlay or WireframeOnly
 * @param format The format of the color target
 * @param wind Whether to get the pipeline of the batches with a WindSway
 * @param data Whether to get the pipeline of the batches with a WindSway whose mesh has per
 * vertex data; ignored without wind
 * @return The pipeline, NULL until the shader and the pipeline exist
 */
static WGPURenderPipeline box_gpu_debug_wire_pipeline(
    box_gpu_t *gpu,
    WireframeMode mode,
    WGPUTextureFormat format,
    bool wind,
    bool data)
{
    box_gpu_debug_t *d = gpu->debug;
    bool overlay = mode == WireframeOverlay;
    WGPUVertexAttribute slot_attr = {
        .format = WGPUVertexFormat_Uint32, .offset = 0, .shaderLocation = 0
    };
    WGPUVertexBufferLayout slots = {
        .stepMode = WGPUVertexStepMode_Instance,
        .arrayStride = sizeof(uint32_t),
        .attributeCount = 1,
        .attributes = &slot_attr
    };
    data = wind && data;

    return box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_WIRE,
        (uint32_t)overlay | ((uint32_t)wind << 1) | ((uint32_t)data << 2),
        &(box_gpu_pass_desc_t){
            .layout = data ? d->wire_wind_data_layout
                : wind ? d->wire_wind_layout : d->wire_pipeline_layout,
            .vertex = data ? "vs_wind_data" : wind ? "vs_wind" : "vs",
            .format = format,
            .depth = overlay ? WGPUCompareFunction_GreaterEqual : WGPUCompareFunction_Always,
            .depth_bias = overlay ? BOX_GPU_DEBUG_WIRE_BIAS : 0,
            .depth_slope = overlay ? BOX_GPU_DEBUG_WIRE_SLOPE_BIAS : 0.0f,
            .buffers = &slots,
            .buffer_count = 1
        });
}

/** Get the pipeline that draws the heat map of an overdraw mode over a color format.
 *
 * @param gpu The backend
 * @param mode The OverdrawMode, not OverdrawOff
 * @param format The format of the color target
 * @return The pipeline, NULL until the shader and the pipeline exist
 */
static WGPURenderPipeline box_gpu_debug_overdraw_map_pipeline(
    box_gpu_t *gpu,
    OverdrawMode mode,
    WGPUTextureFormat format)
{
    WGPUConstantEntry constant = {
        .key = { .data = "mode", .length = WGPU_STRLEN },
        .value = (double)mode
    };

    return box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_OVERDRAW, (uint32_t)mode,
        &(box_gpu_pass_desc_t){
            .format = format,
            .constants = &constant,
            .constant_count = 1
        });
}

/** Write the boxes and the poses of the BVH draws of the packet into their buffers, once per
 * packet.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_debug_bvh_upload(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_debug_t *d = gpu->debug;
    uint64_t box_bytes = (uint64_t)ecs_vec_count(&packet->debug_boxes) *
        sizeof(box_render_debug_box_t);
    uint64_t pose_bytes = (uint64_t)ecs_vec_count(&packet->debug_poses) * sizeof(mat4);
    if (d->bvh_packet == d->packet) {
        goto done;
    }

    d->bvh_packet = d->packet;
    d->bvh_boxes.used = 0;
    d->bvh_poses.used = 0;
    box_gpu_ring_reserve(gpu, &d->bvh_boxes, box_bytes, WGPUBufferUsage_Storage,
        BOX_GPU_DEBUG_BUFFER_MIN);
    box_gpu_ring_reserve(gpu, &d->bvh_poses, pose_bytes, WGPUBufferUsage_Storage,
        BOX_GPU_DEBUG_BUFFER_MIN);
    box_gpu_queue_write_buffer(gpu->queue, d->bvh_boxes.buffer, 0,
        ecs_vec_first(&packet->debug_boxes), (size_t)box_bytes);
    box_gpu_queue_write_buffer(gpu->queue, d->bvh_poses.buffer, 0,
        ecs_vec_first(&packet->debug_poses), (size_t)pose_bytes);
done:
    return;
}

/** Get the bind group of the BVH draw of a view, which binds the boxes and the poses of the
 * packet and a uniform with the first box and pose of the view, written into the uniform buffer
 * of the packet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param offset Receives the dynamic offset of the uniform
 * @return The bind group, NULL when the boxes of the view are not in the packet
 */
static WGPUBindGroup box_gpu_debug_bvh_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    uint32_t *offset)
{
    box_gpu_debug_t *d = gpu->debug;
    box_gpu_bvh_uniforms_t u = {0};
    WGPUBindGroup result = NULL;
    if (v->debug_box_first < 0 || v->debug_box_count <= 0 ||
        v->debug_box_first + v->debug_box_count > ecs_vec_count(&packet->debug_boxes) ||
        v->debug_pose_first < 0 || v->debug_pose_count <= 0 ||
        v->debug_pose_first + v->debug_pose_count > ecs_vec_count(&packet->debug_poses))
    {
        goto done;
    }

    box_gpu_debug_bvh_upload(gpu, packet);
    uint64_t at = box_gpu_ring_reserve(gpu, &d->ring, BOX_GPU_DEBUG_UNIFORM_STRIDE,
        WGPUBufferUsage_Uniform, BOX_GPU_DEBUG_BUFFER_MIN);
    u.box_first = (uint32_t)v->debug_box_first;
    u.pose_first = (uint32_t)v->debug_pose_first;
    box_gpu_queue_write_buffer(gpu->queue, d->ring.buffer, at, &u, sizeof(u));
    WGPUBindGroupEntry entries[3] = {{
        .binding = 0,
        .buffer = d->bvh_boxes.buffer,
        .size = d->bvh_boxes.size
    }, {
        .binding = 1,
        .buffer = d->bvh_poses.buffer,
        .size = d->bvh_poses.size
    }, {
        .binding = 2,
        .buffer = d->ring.buffer,
        .size = sizeof(box_gpu_bvh_uniforms_t)
    }};
    *offset = (uint32_t)at;
    result = box_gpu_group_get(gpu, &d->bvh_group, d->bvh_layout, entries, 3);
done:
    return result;
}

/** Get the probe pipelines that draw into a color format: triangles for the light and the
 * reflection probe spheres, lines for the influence and projection boxes.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @param out Receives the light sphere, reflection sphere and box pipelines
 * @return Whether the shader and all three pipelines exist
 */
static bool box_gpu_debug_probe_pipelines(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    WGPURenderPipeline out[3])
{
    static const char *entries[3][2] = {
        { "vs_light", "fs_light" },
        { "vs_reflection", "fs_reflection" },
        { "vs_box", "fs_box" }
    };
    bool result = true;
    uint32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_PROBES, i, &(box_gpu_pass_desc_t){
            .vertex = entries[i][0],
            .fragment = entries[i][1],
            .format = format,
            .topology = i == 2 ? WGPUPrimitiveTopology_LineList : WGPUPrimitiveTopology_Undefined
        });
        result = result && out[i] != NULL;
    }

    return result;
}

/** Bound the probes of a kind a view draws to BOX_GPU_DEBUG_PROBES_MAX; the bake warns about
 * a volume past it, naming the view.
 *
 * @param count The probes of the kind
 * @return The probes to draw
 */
static uint32_t box_gpu_debug_probe_bound(
    uint32_t count)
{
    return count < BOX_GPU_DEBUG_PROBES_MAX ? count : BOX_GPU_DEBUG_PROBES_MAX;
}

/** Count the light probes a view draws: the probes of the resident volume it samples.
 *
 * @param gpu The backend
 * @param v The view
 * @return The probes, 0 when the view does not draw them
 */
static uint32_t box_gpu_debug_light_count(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    const box_gpu_volume_t *volume = box_gpu_debug_light_probes(v)
        ? ecs_map_get_deref(&gpu->probe_volumes->map, box_gpu_volume_t, v->volume)
        : NULL;

    return volume ? box_gpu_debug_probe_bound(volume->count) : 0;
}

/** Count the reflection probes a view draws: those its clusters list, within its probe buffer.
 *
 * @param gpu The backend
 * @param v The view
 * @return The probes, 0 when the view does not draw them
 */
static uint32_t box_gpu_debug_reflection_count(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    const box_gpu_buffer_t *b = box_gpu_debug_reflection_probes(v)
        ? ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, v->reflections)
        : NULL;
    uint32_t capacity = b ? b->size / (uint32_t)sizeof(box_render_reflection_probe_t) : 0;

    return box_gpu_debug_probe_bound(
        v->reflection_listed < capacity ? v->reflection_listed : capacity);
}

/** Write the uniform of the probe draws of a view into the probe buffer of the packet,
 * replacing the buffer and its bind group with larger ones when it does not fit; earlier draws
 * keep the old ones.
 *
 * @param gpu The backend
 * @param v The view
 * @return Dynamic offset of the uniform in the buffer
 */
static uint32_t box_gpu_debug_probe_uniform(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    box_gpu_debug_t *d = gpu->debug;
    box_gpu_probe_uniforms_t u;
    uint64_t offset = box_gpu_ring_reserve(gpu, &d->probe_ring, BOX_GPU_DEBUG_UNIFORM_STRIDE,
        WGPUBufferUsage_Uniform, BOX_GPU_DEBUG_BUFFER_MIN);
    WGPUBindGroupEntry entry = {
        .binding = 0,
        .buffer = d->probe_ring.buffer,
        .size = sizeof(box_gpu_probe_uniforms_t)
    };
    box_gpu_group_get(gpu, &d->probe_group, d->probe_layout, &entry, 1);
    ecs_os_memset_t(&u, 0, box_gpu_probe_uniforms_t);
    u.params[0] = v->debug.probe_size > 0 ? v->debug.probe_size : 0;
    box_gpu_queue_write_buffer(gpu->queue, d->probe_ring.buffer, offset, &u, sizeof(u));

    return (uint32_t)offset;
}

/** Get the bind group of a grid draw with its uniform, written into the buffer of the packet.
 *
 * @param gpu The backend
 * @param s The grid settings of the view
 * @param offset Receives the dynamic offset of the uniform
 * @return The bind group
 */
static WGPUBindGroup box_gpu_debug_grid_group(
    box_gpu_t *gpu,
    const GridSettings *s,
    uint32_t *offset)
{
    box_gpu_debug_t *d = gpu->debug;
    box_gpu_grid_uniforms_t u;
    uint64_t at = box_gpu_ring_reserve(gpu, &gpu->debug->ring, BOX_GPU_DEBUG_UNIFORM_STRIDE,
        WGPUBufferUsage_Uniform, BOX_GPU_DEBUG_BUFFER_MIN);
    ecs_os_memset_t(&u, 0, box_gpu_grid_uniforms_t);
    box_gpu_debug_color(s->color, u.color);
    box_gpu_debug_color(s->major_color, u.major_color);
    u.params[0] = s->height;
    u.params[1] = s->cell_size;
    u.params[2] = s->fade_distance;
    u.params[3] = s->line_width;
    u.config[0] = (float)(s->major_every > 0 ? s->major_every : 0);
    u.config[1] = s->line_width * BOX_GPU_DEBUG_MAJOR_WIDTH;
    box_gpu_queue_write_buffer(gpu->queue, d->ring.buffer, at, &u, sizeof(u));
    WGPUBindGroupEntry entry = {
        .binding = 0,
        .buffer = d->ring.buffer,
        .size = sizeof(box_gpu_grid_uniforms_t)
    };
    *offset = (uint32_t)at;

    return box_gpu_group_get(gpu, &d->grid_group, d->layout, &entry, 1);
}

/** Create the bind group of the wire draws of a view with its uniform, written into the buffer
 * of the packet.
 *
 * @param gpu The backend
 * @param s The debug settings of the view
 * @param offset Receives the dynamic offset of the uniform
 * @return The bind group
 */
static WGPUBindGroup box_gpu_debug_wire_group(
    box_gpu_t *gpu,
    const ViewDebug *s,
    uint32_t *offset)
{
    box_gpu_debug_t *d = gpu->debug;
    box_gpu_wire_uniforms_t u;
    uint64_t at = box_gpu_ring_reserve(gpu, &gpu->debug->ring, BOX_GPU_DEBUG_UNIFORM_STRIDE,
        WGPUBufferUsage_Uniform, BOX_GPU_DEBUG_BUFFER_MIN);
    ecs_os_memset_t(&u, 0, box_gpu_wire_uniforms_t);
    box_gpu_debug_color(s->wireframe_color, u.color);
    u.params[0] = s->wireframe_width;
    box_gpu_queue_write_buffer(gpu->queue, d->ring.buffer, at, &u, sizeof(u));
    WGPUBindGroupEntry entry = {
        .binding = 0,
        .buffer = d->ring.buffer,
        .size = sizeof(box_gpu_wire_uniforms_t)
    };
    *offset = (uint32_t)at;

    return box_gpu_group_get(gpu, &d->wire_group, d->wire_layout, &entry, 1);
}

/** Get the group of a mesh with its vertices, and its indices with their edge adjacency, as the
 * storage buffers of its wire draws, created on first use and kept with the mesh, which
 * releases it.
 *
 * With data it is the group of the wire draws of vs_wind_data, which binds the per vertex data
 * of the mesh too (wire_data_layout); a mesh without data has none.
 *
 * A mesh whose vertices exceed the storage buffer binding size of the device is not wired; it
 * logs one error. A mesh without its edge adjacency (box_gpu_debug_mesh_edges) is not wired
 * either.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param data Whether to get the group with the per vertex data
 * @return The bind group, NULL when the mesh cannot be wired
 */
static WGPUBindGroup box_gpu_debug_mesh_group(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    bool data)
{
    WGPUBindGroup *group = data ? &m->wire_data : &m->wire;
    if (*group || !m->wireable || !m->adjacency || (data && !m->data_size)) {
        if (!m->wireable && !m->wire_reported) {
            ecs_err("mesh exceeds the storage buffer binding size, it is not wired");
            m->wire_reported = true;
        }

        goto done;
    }

    WGPUBindGroupEntry entries[3] = {
        {
            .binding = 0,
            .buffer = m->buffer,
            .offset = m->offset,
            .size = (m->vertex_size + 3) & ~(uint64_t)3
        },
        {
            .binding = 1,
            .buffer = m->adjacency,
            .size = wgpuBufferGetSize(m->adjacency)
        },
        {
            .binding = 2,
            .buffer = m->buffer,
            .offset = m->data_offset,
            .size = m->data_size
        }
    };
    *group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = data ? gpu->debug->wire_data_layout : gpu->debug->wire_mesh_layout,
        .entryCount = data ? 3 : 2,
        .entries = entries
    });
done:
    return *group;
}

void box_gpu_debug_mesh_edges(
    box_gpu_t *gpu,
    uint32_t handle,
    const box_render_mesh_edges_t *desc,
    uint32_t size)
{
    box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, handle);
    uint64_t index_size = m ? (uint64_t)m->index_count * sizeof(uint32_t) : 0;
    if (!desc || !m || !m->wireable || desc->index_count != m->index_count ||
        size < sizeof(box_render_mesh_edges_t) + index_size * 2)
    {
        goto done;
    }

    BOX_GPU_RELEASE(m->wire, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(m->wire_data, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(m->adjacency, wgpuBufferRelease);
    m->adjacency = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = index_size * 2
    });
    box_gpu_queue_write_buffer(gpu->queue, m->adjacency, 0, desc + 1, (size_t)index_size * 2);
done:
    return;
}

void box_gpu_debug_mesh_free(
    box_gpu_mesh_t *m)
{
    BOX_GPU_RELEASE(m->wire, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(m->wire_data, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(m->adjacency, wgpuBufferRelease);
}

/** Check whether the wireframe draws a batch: a mesh batch, opaque or blended.
 *
 * @param b The batch
 * @return Whether the batch is wired
 */
static bool box_gpu_debug_wired(
    const box_render_batch_t *b)
{
    return box_render_is_mesh(b->pipeline);
}

/** Make the sequence index buffer hold at least a number of indices, replacing it with a
 * larger one filled with 0, 1, 2, ...; draws recorded before keep the old one.
 *
 * @param gpu The backend
 * @param count Indices it must hold
 * @return Whether the sequence holds them
 */
static bool box_gpu_debug_sequence(
    box_gpu_t *gpu,
    uint32_t count)
{
    box_gpu_debug_t *d = gpu->debug;
    uint64_t most = gpu->limits.maxBufferSize;
    uint32_t size = d->sequence_count ? d->sequence_count : 1024u;
    uint32_t *data;
    uint32_t i;
    bool result = d->sequence && count <= d->sequence_count;
    if (result || !count) {
        goto done;
    }

    while (size < count) {
        size = size > UINT32_MAX / 2 ? count : size * 2;
    }

    if ((uint64_t)size * sizeof(uint32_t) > most) {
        size = count;
        if ((uint64_t)size * sizeof(uint32_t) > most) {
            goto done;
        }
    }

    BOX_GPU_RELEASE(d->sequence, wgpuBufferRelease);

    data = ecs_os_malloc_n(uint32_t, size);
    for (i = 0; i < size; i ++) {
        data[i] = i;
    }

    d->sequence = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)size * sizeof(uint32_t)
    });
    box_gpu_queue_write_buffer(gpu->queue, d->sequence, 0, data, (size_t)size * sizeof(uint32_t));
    ecs_os_free(data);
    d->sequence_count = size;
    result = true;
done:
    return result;
}

/** Make the sequence index buffer hold the indices of the longest wireable mesh of the mesh
 * batches of a cull view.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param cv The cull view, NULL for none
 * @return Whether the cull view has a wireable mesh and the sequence holds its indices
 */
static bool box_gpu_debug_view_sequence(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv)
{
    uint32_t longest = 0;
    int32_t i;
    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        const box_gpu_mesh_t *m = box_gpu_debug_wired(b)
            ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh) : NULL;
        if (m && m->wireable && m->index_count > longest) {
            longest = m->index_count;
        }
    }

    return longest && box_gpu_debug_sequence(gpu, longest);
}

/** Record the wire draws of a view in its debug pass: every mesh batch of its cull view with
 * the early arguments the cull pass wrote, which hold what the late phase kept too, as
 * box_gpu_draw_batches draws them.
 *
 * The batches with a WindSway draw with the wind pipeline of the mode, once it exists, with
 * the view uniform alone at group 0; those whose mesh has per vertex data with its data variant
 * and the mesh group with the data.
 *
 * @param gpu The backend
 * @param pass The debug pass, with the view group bound
 * @param pipeline The wire pipeline
 * @param packet The packet
 * @param v The view
 * @param group The view group bound in the pass
 * @param slot Slot of the view in the view buffer
 * @param format The format of the color target
 */
static void box_gpu_debug_wire_draws(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPURenderPipeline pipeline,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureFormat format)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    WGPUBindGroup instances = NULL, mesh = NULL, wire = NULL, view = NULL;
    WGPURenderPipeline bound = pipeline;
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE), wire_offset;
    int32_t i;
    if (!box_gpu_debug_view_sequence(gpu, packet, cv)) {
        goto done;
    }

    wire = box_gpu_debug_wire_group(gpu, &v->debug, &wire_offset);
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 3, wire, 1, &wire_offset);
    for (i = 0; i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        if (!box_gpu_debug_wired(b)) {
            continue;
        }

        box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh);
        bool data = b->wind && m && m->data_size;
        WGPUBindGroup mesh_group = m ? box_gpu_debug_mesh_group(gpu, m, data) : NULL;
        WGPURenderPipeline drawn = b->wind
            ? box_gpu_debug_wire_pipeline(gpu, v->debug.wireframe, format, true, data)
            : pipeline;
        if (b->wind && drawn && !view) {
            view = box_gpu_group_get(gpu, &gpu->debug->wire_view_group,
                gpu->debug->wire_view_layout, &(WGPUBindGroupEntry){
                    .binding = 0,
                    .buffer = gpu->view_buffer,
                    .size = sizeof(box_gpu_view_uniforms_t)
                }, 1);
        }

        if (!mesh_group || d->skip || !drawn) {
            continue;
        }

        if (drawn != bound) {
            box_gpu_pass_bind_pipeline(pass, drawn);
            box_gpu_pass_bind_group(pass, 0, b->wind ? view : group, 1, &offset);
            bound = drawn;
        }

        if (mesh_group != mesh) {
            box_gpu_pass_bind_group(pass, 1, mesh_group, 0, NULL);
            mesh = mesh_group;
        }

        if (box_gpu_cull_draw_wire(gpu, pass, packet, d, 2, false, gpu->debug->sequence,
            b->wind, &instances))
        {
            gpu->pending.draws ++;
        }
    }

    if (bound != pipeline) {
        box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    }

done:
    return;
}

/** Make the overdraw count and depth textures at least the size of a target, replacing them and
 * the bind group with larger ones when they are smaller; passes recorded before keep the old
 * ones.
 *
 * @param gpu The backend
 * @param width Width of the target
 * @param height Height of the target
 */
static void box_gpu_debug_overdraw_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_debug_t *d = gpu->debug;
    if (d->overdraw && width <= d->overdraw_width && height <= d->overdraw_height) {
        goto done;
    }

    width = width > d->overdraw_width ? width : d->overdraw_width;
    height = height > d->overdraw_height ? height : d->overdraw_height;
    BOX_GPU_RELEASE(d->overdraw_group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(d->overdraw_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(d->overdraw, wgpuTextureRelease);
    BOX_GPU_RELEASE(d->overdraw_depth_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(d->overdraw_depth, wgpuTextureRelease);

    d->overdraw_depth = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = BOX_GPU_DEPTH_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    d->overdraw_depth_view = wgpuTextureCreateView(d->overdraw_depth, NULL);
    d->overdraw = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = BOX_GPU_DEBUG_OVERDRAW_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    d->overdraw_view = wgpuTextureCreateView(d->overdraw, NULL);
    WGPUBindGroupEntry entry = {
        .binding = 3,
        .textureView = d->overdraw_view
    };
    d->overdraw_group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = d->overdraw_map_layout,
        .entryCount = 1,
        .entries = &entry
    });
    d->overdraw_width = width;
    d->overdraw_height = height;
done:
    return;
}

/** Record the overdraw pass of a view into the overdraw count texture: its depth prepass again,
 * in its draw order with its depth test (box_gpu_draw_overdraw).
 *
 * @param gpu The backend
 * @param t The target, whose size the pass covers
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @return Whether the count texture holds the overdraw of the view
 */
static bool box_gpu_debug_overdraw_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    uint32_t width = wgpuTextureGetWidth(t->depth);
    uint32_t height = wgpuTextureGetHeight(t->depth);
    bool result = width && height;
    if (!result) {
        goto done;
    }

    box_gpu_debug_overdraw_texture(gpu, width, height);
    result = box_gpu_draw_overdraw(gpu, encoder, packet, v, group, slot,
        gpu->debug->overdraw_view, BOX_GPU_DEBUG_OVERDRAW_FORMAT,
        gpu->debug->overdraw_depth_view, width, height);
done:
    return result;
}

void box_gpu_debug_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    WGPURenderPipeline grid = NULL, wire = NULL, overdraw = NULL, bvh = NULL;
    WGPURenderPipeline frustum = NULL, tint = NULL, boxes = NULL;
    WGPURenderPipeline probes[3] = { NULL };
    uint32_t lights = 0, reflections = 0, probe_offset = 0;
    WGPUBindGroup grid_group = NULL, bvh_group = NULL;
    uint32_t grid_offset = 0, bvh_offset = 0;
    if (!gpu->debug || !color || !t->depth_view) {
        goto done;
    }

    if (v->debug.grid.enabled) {
        grid = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_GRID, 0,
            &(box_gpu_pass_desc_t){ .format = t->format });
    }

    if (v->debug.wireframe == WireframeOverlay || v->debug.wireframe == WireframeOnly) {
        wire = box_gpu_debug_wire_pipeline(gpu, v->debug.wireframe, t->format, false, false);
    }

    if (v->debug.light_probes || v->debug.reflection_probes) {
        lights = box_gpu_debug_light_count(gpu, v);
        reflections = box_gpu_debug_reflection_count(gpu, v);
        if ((lights || reflections) && !box_gpu_debug_probe_pipelines(gpu, t->format, probes)) {
            lights = reflections = 0;
        }
    }

    if (v->debug.overdraw >= OverdrawAll && v->debug.overdraw <= OverdrawCutout) {
        overdraw = box_gpu_debug_overdraw_map_pipeline(gpu, v->debug.overdraw, t->format);
        if (overdraw && !box_gpu_debug_overdraw_record(gpu, t, encoder, packet, v, group, slot)) {
            overdraw = NULL;
        }
    }

    if (v->debug_box_count > 0) {
        bvh = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_BVH, 0,
            &(box_gpu_pass_desc_t){ .format = t->format });
    }

    if (box_gpu_frustum_enabled(v)) {
        frustum = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_FRUSTUM, 0,
            &(box_gpu_pass_desc_t){ .format = t->format });
    }

    if (box_gpu_cascades_enabled(v)) {
        tint = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_CASCADES, 0,
            &(box_gpu_pass_desc_t){ .format = t->format });
        boxes = box_gpu_debug_pipeline(gpu, BOX_GPU_DEBUG_FRUSTUM, 0,
            &(box_gpu_pass_desc_t){ .format = t->format });
    }

    if (!overdraw && !grid && !wire && !lights && !reflections && !bvh && !frustum && !tint &&
        !boxes)
    {
        goto done;
    }

    if (bvh) {
        bvh_group = box_gpu_debug_bvh_group(gpu, packet, v, &bvh_offset);
    }

    if (grid) {
        grid_group = box_gpu_debug_grid_group(gpu, &v->debug.grid, &grid_offset);
    }

    if (lights || reflections) {
        probe_offset = box_gpu_debug_probe_uniform(gpu, v);
    }

    WGPURenderPassColorAttachment attachment = {
        .view = color,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassDepthStencilAttachment depth = {
        .view = t->depth_view,
        .depthLoadOp = WGPULoadOp_Undefined,
        .depthStoreOp = WGPUStoreOp_Undefined,
        .depthReadOnly = true
    };
    WGPURenderPassDescriptor desc = {
        .colorAttachmentCount = 1,
        .colorAttachments = &attachment,
        .depthStencilAttachment = &depth
    };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "debug");
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    if (overdraw) {
        box_gpu_pass_bind_pipeline(pass, overdraw);
        box_gpu_pass_bind_group(pass, 1, gpu->debug->overdraw_group, 0, NULL);
        box_gpu_pass_draw(pass, 3, 1, 0, 0);
        gpu->pending.draws ++;
    }

    if (tint) {
        box_gpu_cascades_tint(gpu, pass, t, tint);
    }

    if (grid) {
        box_gpu_pass_bind_pipeline(pass, grid);
        box_gpu_pass_bind_group(pass, 1, grid_group, 1, &grid_offset);
        box_gpu_pass_draw(pass, 3, 1, 0, 0);
        gpu->pending.draws ++;
    }

    if (wire) {
        box_gpu_debug_wire_draws(gpu, pass, wire, packet, v, group, slot, t->format);
    }

    if (lights || reflections) {
        box_gpu_pass_bind_group(pass, 1, gpu->debug->probe_group.group, 1, &probe_offset);
        box_gpu_pass_bind_group(pass, 2, gpu->prepass_empty, 0, NULL);
        box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    }

    if (lights) {
        box_gpu_pass_bind_pipeline(pass, probes[0]);
        box_gpu_pass_draw(pass, BOX_GPU_DEBUG_SPHERE_VERTICES, lights, 0, 0);
        gpu->pending.draws ++;
    }

    if (reflections) {
        box_gpu_pass_bind_pipeline(pass, probes[1]);
        box_gpu_pass_draw(pass, BOX_GPU_DEBUG_SPHERE_VERTICES, reflections, 0, 0);
        gpu->pending.draws ++;
        box_gpu_pass_bind_pipeline(pass, probes[2]);
        box_gpu_pass_draw(pass, BOX_GPU_DEBUG_BOX_VERTICES, reflections * 2u, 0, 0);
        gpu->pending.draws ++;
    }

    if (bvh_group) {
        box_gpu_pass_bind_pipeline(pass, bvh);
        box_gpu_pass_bind_group(pass, 1, bvh_group, 1, &bvh_offset);
        box_gpu_pass_draw(pass, BOX_GPU_DEBUG_BOX_VERTICES,
            (uint32_t)v->debug_box_count, 0, 0);
        gpu->pending.draws ++;
    }

    if (boxes) {
        box_gpu_cascades_boxes(gpu, pass, t, slot, boxes);
    }

    if (frustum) {
        box_gpu_frustum_draw(gpu, pass, t, v, slot, frustum);
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    gpu->pending.debug_passes ++;
done:
    return;
}

#endif
