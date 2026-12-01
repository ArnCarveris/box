/**
 * @file render/gpu_debug_frustum.c
 * @brief Frustum and location of the frozen camera of a view (ViewFreeze), drawn in
 * its debug pass as lines with a width in pixels (etc/shaders/debug_frustum.wgsl).
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Lines of a frozen camera at most, matching Frustum.lines in debug_frustum.wgsl */
#define BOX_GPU_FRUSTUM_LINES (24)

/** Vertices of the quad of a line */
#define BOX_GPU_FRUSTUM_VERTICES (6u)

/** Bytes the uniform of a draw takes in the buffer, a multiple of the offset alignment */
#define BOX_GPU_FRUSTUM_STRIDE (1280u)

/** Draws a new buffer has room for */
#define BOX_GPU_FRUSTUM_DRAWS (4u)

/** Radius of the lines in points */
#define BOX_GPU_FRUSTUM_RADIUS (0.75f)

/** Radius of the dot at the location in points */
#define BOX_GPU_FRUSTUM_DOT_RADIUS (4.0f)

/** Depth of the camera glyph over half the height of the view at its location */
#define BOX_GPU_FRUSTUM_GLYPH (0.12f)

/** A line, matching FrustumLine in debug_frustum.wgsl */
typedef struct box_gpu_frustum_line_t {
    vec4 a;                         /**< Start in the space of the frozen camera, homogeneous */
    vec4 b;                         /**< End in the space of the frozen camera, homogeneous */
    vec3 color;                     /**< Linear color */
    float radius;                   /**< Half the width in pixels */
} box_gpu_frustum_line_t;

/** Uniform of a draw, matching Frustum in debug_frustum.wgsl */
typedef struct box_gpu_frustum_uniforms_t {
    mat4 clip_from_local;           /**< Space of the frozen camera to clip space of the view */
    vec4 viewport;                  /**< Width and height in pixels, two unused */
    box_gpu_frustum_line_t lines[BOX_GPU_FRUSTUM_LINES]; /**< The lines */
} box_gpu_frustum_uniforms_t;

_Static_assert(sizeof(box_gpu_frustum_uniforms_t) <= BOX_GPU_FRUSTUM_STRIDE,
    "the uniforms of a frozen camera fit in their stride");

struct box_gpu_frustum_t {
    WGPUBindGroupLayout layout;     /**< Uniform of a draw, at a dynamic offset */
    WGPUPipelineLayout pipeline_layout; /**< The group of a draw */
    ecs_map_t pipelines;            /**< Color format to the WGPURenderPipeline */
    int32_t revision;               /**< Revision of the shader of the pipelines */
    WGPUBuffer buffer;              /**< Uniforms of the draws of the packet, NULL until the
                                     *   first draw */
    WGPUBindGroup group;            /**< Binds the buffer at a dynamic offset */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes of the buffer the draws of the packet took */
};

void box_gpu_frustum_init(
    box_gpu_t *gpu)
{
    box_gpu_frustum_t *f = ecs_os_calloc_t(box_gpu_frustum_t);
    WGPUBindGroupLayoutEntry entry = {
        .binding = 0,
        .visibility = WGPUShaderStage_Vertex,
        .buffer = {
            .type = WGPUBufferBindingType_Uniform,
            .hasDynamicOffset = true,
            .minBindingSize = sizeof(box_gpu_frustum_uniforms_t)
        }
    };
    f->layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &entry });
    f->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 1,
            .bindGroupLayouts = &f->layout
        });
    ecs_map_init(&f->pipelines, NULL);
    gpu->frustum = f;
}

/** Release the pipelines of every format.
 *
 * @param f The frustum state
 */
static void box_gpu_frustum_pipelines_free(
    box_gpu_frustum_t *f)
{
    ecs_map_iter_t it = ecs_map_iter(&f->pipelines);
    while (ecs_map_next(&it)) {
        WGPURenderPipeline pipeline = (WGPURenderPipeline)(uintptr_t)ecs_map_value(&it);
        if (pipeline) {
            wgpuRenderPipelineRelease(pipeline);
        }
    }

    ecs_map_clear(&f->pipelines);
}

void box_gpu_frustum_fini(
    box_gpu_t *gpu)
{
    box_gpu_frustum_t *f = gpu->frustum;
    if (!f) {
        goto done;
    }

    box_gpu_frustum_pipelines_free(f);
    ecs_map_fini(&f->pipelines);
    if (f->group) {
        wgpuBindGroupRelease(f->group);
    }

    if (f->buffer) {
        wgpuBufferRelease(f->buffer);
    }

    wgpuPipelineLayoutRelease(f->pipeline_layout);
    wgpuBindGroupLayoutRelease(f->layout);
    ecs_os_free(f);
    gpu->frustum = NULL;
done:
    return;
}

void box_gpu_frustum_begin(
    box_gpu_t *gpu)
{
    if (gpu->frustum) {
        gpu->frustum->used = 0;
    }
}

bool box_gpu_frustum_enabled(
    const box_render_view_t *v)
{
    return v->freeze.enabled && box_camera_has_depth(&v->freeze.camera_data);
}

/** Create the pipeline that draws the lines into a color format.
 *
 * The lines test the depth of the view with GreaterEqual and do not write it; the
 * premultiplied color and alpha blend over the target.
 *
 * @param gpu The backend
 * @param module The shader
 * @param format The format of the color target
 * @return The pipeline, NULL while it is created
 */
static WGPURenderPipeline box_gpu_frustum_pipeline_new(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    WGPUTextureFormat format)
{
    WGPUBlendComponent over = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_One,
        .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
    };
    WGPUBlendState blend = { .color = over, .alpha = over };
    WGPUColorTargetState target = {
        .format = format,
        .blend = &blend,
        .writeMask = WGPUColorWriteMask_All
    };
    WGPUFragmentState fragment = {
        .module = module,
        .entryPoint = { .data = "fs", .length = WGPU_STRLEN },
        .targetCount = 1,
        .targets = &target
    };
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = WGPUOptionalBool_False,
        .depthCompare = WGPUCompareFunction_GreaterEqual,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };

    return box_gpu_render_pipeline(gpu, &(WGPURenderPipelineDescriptor){
        .layout = gpu->frustum->pipeline_layout,
        .vertex = {
            .module = module,
            .entryPoint = { .data = "vs", .length = WGPU_STRLEN }
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    });
}

WGPURenderPipeline box_gpu_frustum_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format)
{
    box_gpu_frustum_t *f = gpu->frustum;
    box_gpu_shader_t *shader = ecs_map_get_deref(
        &gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_DEBUG_FRUSTUM);
    WGPURenderPipeline result = NULL;
    ecs_map_val_t *cached;
    if (!f || !shader || !shader->module) {
        goto done;
    }

    if (f->revision != shader->revision) {
        box_gpu_frustum_pipelines_free(f);
        f->revision = shader->revision;
    }

    cached = ecs_map_ensure(&f->pipelines, (ecs_map_key_t)(uint32_t)format);
    if (!*cached) {
        *cached = (ecs_map_val_t)(uintptr_t)box_gpu_frustum_pipeline_new(
            gpu, shader->module, format);
    }

    result = (WGPURenderPipeline)(uintptr_t)*cached;
done:
    return result;
}

/** Append a line.
 *
 * @param u The uniform the line is appended to
 * @param count The lines so far, incremented
 * @param a Start in the space of the frozen camera, homogeneous
 * @param b End in the space of the frozen camera, homogeneous
 * @param color Linear color
 * @param radius Half the width in pixels
 */
static void box_gpu_frustum_line(
    box_gpu_frustum_uniforms_t *u,
    int32_t *count,
    const vec4 a,
    const vec4 b,
    const vec3 color,
    float radius)
{
    ecs_assert(*count < BOX_GPU_FRUSTUM_LINES, ECS_INTERNAL_ERROR, NULL);
    box_gpu_frustum_line_t *l = &u->lines[(*count) ++];
    glm_vec4_copy(ECS_CONST_CAST(float*, a), l->a);
    glm_vec4_copy(ECS_CONST_CAST(float*, b), l->b);
    glm_vec3_copy(ECS_CONST_CAST(float*, color), l->color);
    l->radius = radius;
}

/** Get a corner of a cross section of the frustum, a point at infinity for a perspective camera
 * without a far plane.
 *
 * @param camera The frozen camera
 * @param proj Its projection
 * @param distance Distance of the cross section, 0 for infinity
 * @param corner The corner, 0 to 3 around the cross section
 * @param out Receives the corner, homogeneous
 */
static void box_gpu_frustum_corner(
    const Camera *camera,
    const mat4 proj,
    float distance,
    int32_t corner,
    vec4 out)
{
    float scale = camera->ortho ? 1.0f : distance > 0 ? distance : 1.0f;
    out[0] = (corner == 1 || corner == 2 ? scale : -scale) / proj[0][0];
    out[1] = (corner >= 2 ? scale : -scale) / proj[1][1];
    out[2] = camera->ortho || distance > 0 ? -distance : -1.0f;
    out[3] = camera->ortho || distance > 0 ? 1.0f : 0.0f;
}

/** Append the lines of the frustum and the glyph and dot at the location of the camera.
 *
 * @param camera The frozen camera
 * @param proj Its projection
 * @param glyph Depth of the glyph
 * @param scale Pixels a point
 * @param u The uniform the lines are appended to
 * @return The lines
 */
static uint32_t box_gpu_frustum_lines(
    const Camera *camera,
    const mat4 proj,
    float glyph,
    float scale,
    box_gpu_frustum_uniforms_t *u)
{
    const vec3 edge = {1.0f, 0.5f, 0.02f}, body = {0.0f, 0.75f, 1.0f}, dot = {1.0f, 0.02f, 0.02f};
    const vec4 eye = {0, 0, 0, 1};
    float radius = BOX_GPU_FRUSTUM_RADIUS * scale;
    float half_height = camera->ortho ? glyph * 0.5f : glyph / proj[1][1];
    float half_width = half_height * proj[1][1] / proj[0][0];
    bool far_plane = camera->ortho || camera->far_ > 0;
    vec4 near_corner[4], far_corner[4], glyph_corner[4];
    vec4 up[3] = {
        {-half_width * 0.5f, half_height * 1.15f, -glyph, 1},
        {half_width * 0.5f, half_height * 1.15f, -glyph, 1},
        {0, half_height * 1.8f, -glyph, 1}
    };
    int32_t i, count = 0;
    for (i = 0; i < 4; i ++) {
        box_gpu_frustum_corner(camera, proj, camera->near_, i, near_corner[i]);
        box_gpu_frustum_corner(camera, proj, far_plane ? camera->far_ : 0, i, far_corner[i]);
        glyph_corner[i][0] = i == 1 || i == 2 ? half_width : -half_width;
        glyph_corner[i][1] = i >= 2 ? half_height : -half_height;
        glyph_corner[i][2] = -glyph;
        glyph_corner[i][3] = 1;
    }

    for (i = 0; i < 4; i ++) {
        int32_t next = (i + 1) % 4;
        box_gpu_frustum_line(u, &count, near_corner[i], far_corner[i], edge, radius);
        box_gpu_frustum_line(u, &count, near_corner[i], near_corner[next], edge, radius);
        if (far_plane) {
            box_gpu_frustum_line(u, &count, far_corner[i], far_corner[next], edge, radius);
        }
    }

    for (i = 0; i < 4; i ++) {
        box_gpu_frustum_line(u, &count, eye, glyph_corner[i], body, radius);
        box_gpu_frustum_line(u, &count, glyph_corner[i], glyph_corner[(i + 1) % 4], body, radius);
    }

    for (i = 0; i < 3; i ++) {
        box_gpu_frustum_line(u, &count, up[i], up[(i + 1) % 3], body, radius);
    }

    box_gpu_frustum_line(u, &count, eye, eye, dot, BOX_GPU_FRUSTUM_DOT_RADIUS * scale);

    return (uint32_t)count;
}

/** Make room for the uniform of a draw, replacing the buffer and its bind group with larger ones
 * when it does not fit; earlier draws keep the old ones.
 *
 * @param gpu The backend
 * @return Offset of the uniform in the buffer
 */
static uint32_t box_gpu_frustum_reserve(
    box_gpu_t *gpu)
{
    box_gpu_frustum_t *f = gpu->frustum;
    uint64_t offset = f->used;
    if (!f->buffer || offset + BOX_GPU_FRUSTUM_STRIDE > f->size) {
        uint64_t size = f->size ? f->size * 2 : BOX_GPU_FRUSTUM_DRAWS * BOX_GPU_FRUSTUM_STRIDE;
        if (f->group) {
            wgpuBindGroupRelease(f->group);
        }

        if (f->buffer) {
            wgpuBufferRelease(f->buffer);
        }

        f->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = size
        });
        WGPUBindGroupEntry entry = {
            .binding = 0,
            .buffer = f->buffer,
            .offset = 0,
            .size = sizeof(box_gpu_frustum_uniforms_t)
        };
        f->group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = f->layout,
            .entryCount = 1,
            .entries = &entry
        });
        f->size = size;
        offset = 0;
    }

    f->used = offset + BOX_GPU_FRUSTUM_STRIDE;

    return (uint32_t)offset;
}

/** Write the uniform of a draw and draw its lines, replacing the group 0 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass
 * @param t The target
 * @param u The uniform, its viewport is written
 * @param count The lines
 * @param pipeline The pipeline (box_gpu_frustum_pipeline)
 */
static void box_gpu_frustum_submit(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    box_gpu_frustum_uniforms_t *u,
    uint32_t count,
    WGPURenderPipeline pipeline)
{
    uint32_t offset = box_gpu_frustum_reserve(gpu);
    u->viewport[0] = (float)t->desc.render_width;
    u->viewport[1] = (float)t->desc.render_height;
    wgpuQueueWriteBuffer(gpu->queue, gpu->frustum->buffer, offset, u, sizeof(*u));
    wgpuRenderPassEncoderSetBindGroup(pass, 0, gpu->frustum->group, 1, &offset);
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    wgpuRenderPassEncoderDraw(pass, BOX_GPU_FRUSTUM_VERTICES, count, 0, 0);
    box_gpu_count(gpu, BOX_GPU_STAT_DRAW);
}

/** Get the pixels a point takes in a target, at least one.
 *
 * @param t The target
 * @return The pixels
 */
static float box_gpu_frustum_scale(
    const box_gpu_target_t *t)
{
    float scale = t->desc.point_height > 0
        ? (float)t->desc.render_height / (float)t->desc.point_height : 1.0f;

    return glm_max(scale, 1.0f);
}

void box_gpu_frustum_box(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    mat4 clip_from_box,
    const vec3 color,
    WGPURenderPipeline pipeline)
{
    static const vec4 corners[4] = {{-1, -1, 0, 1}, {1, -1, 0, 1}, {1, 1, 0, 1}, {-1, 1, 0, 1}};
    float radius = BOX_GPU_FRUSTUM_RADIUS * box_gpu_frustum_scale(t);
    box_gpu_frustum_uniforms_t u;
    int32_t i, count = 0;
    ecs_os_memset_t(&u, 0, box_gpu_frustum_uniforms_t);
    glm_mat4_copy(clip_from_box, u.clip_from_local);
    for (i = 0; i < 4; i ++) {
        const float *a = corners[i], *b = corners[(i + 1) % 4];
        vec4 near_a = {a[0], a[1], 1, 1}, near_b = {b[0], b[1], 1, 1};
        box_gpu_frustum_line(&u, &count, a, b, color, radius);
        box_gpu_frustum_line(&u, &count, near_a, near_b, color, radius);
        box_gpu_frustum_line(&u, &count, a, near_a, color, radius);
    }

    box_gpu_frustum_submit(gpu, pass, t, &u, (uint32_t)count, pipeline);
}

void box_gpu_frustum_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    int32_t slot,
    WGPURenderPipeline pipeline)
{
    const box_gpu_lens_t *lens = box_gpu_lens(gpu, slot);
    box_gpu_frustum_uniforms_t u;
    uint32_t count;
    float reach = 1.0f;
    mat4 proj;
    vec4 eye;
    ecs_os_memset_t(&u, 0, box_gpu_frustum_uniforms_t);
    box_camera_projection(&v->camera_data,
        (float)t->desc.point_width, (float)t->desc.point_height, proj);
    glm_mat4_mul(ECS_CONST_CAST(vec4*, v->view_matrix),
        ECS_CONST_CAST(vec4*, v->freeze.camera_transform), u.clip_from_local);
    if (!v->camera_data.ortho) {
        glm_mat4_mulv(ECS_CONST_CAST(vec4*, v->freeze.view_matrix),
            ECS_CONST_CAST(float*, v->camera_transform[3]), eye);
        reach = glm_vec3_norm(eye);
    }

    glm_mat4_mul(proj, u.clip_from_local, u.clip_from_local);
    count = box_gpu_frustum_lines(&v->freeze.camera_data, lens->proj,
        BOX_GPU_FRUSTUM_GLYPH * reach / proj[1][1], box_gpu_frustum_scale(t), &u);
    box_gpu_frustum_submit(gpu, pass, t, &u, count, pipeline);
}

#endif
