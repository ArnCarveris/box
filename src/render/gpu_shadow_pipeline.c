/**
 * @file render/gpu_shadow_pipeline.c
 * @brief The shadow pipelines and their variants and the caster draws of the webgpu backend.
 *
 * Casters render depth only and reversed Z; alpha tested ones discard below their cutoff. A point
 * light tile records the casters of each octant, the octant in the dynamic offset; the
 * shadow_clip variant clips to the octant with clip distances, the core one discards.
 */

#include "gpu_shadow.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "gpu_material.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_shadow_variants_release(
    box_gpu_t *gpu,
    bool point)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_SHADOW_VARIANTS; i ++) {
        BOX_GPU_RELEASE(gpu->shadow_variants[point][i], wgpuRenderPipelineRelease);
    }
}

/** Create a shadow pipeline from the shadow shader.
 *
 * The plain vertex stages pass on the position only and the plain fragment stage writes nothing;
 * the alpha tested ones pass on what the alpha test reads and discard below the cutoff. The
 * surface variants of the vertex stages place the vertices of parametric surfaces.
 *
 * The point light pipelines project into an octant of the tile; without clip distances their
 * fragment stages discard outside the octant. An alpha tested pipeline of
 * a TextureBlend binds the blend group in group 2 (shadow_blend_layout, made on first use).
 *
 * @param gpu The backend
 * @param module The shadow shader module
 * @param cutout Whether to create the alpha tested pipeline
 * @param point Whether to create a pipeline of the octants of the point light tiles
 * @param discard Whether that pipeline discards outside the octant instead of clipping
 * @param texture_blend Whether the alpha tested pipeline blends the layers of a TextureBlend;
 * ignored without cutout
 * @param surface Whether the casters are parametric surfaces
 * @param wind Whether the vertex stage moves the vertices by the WindSway of their material
 * (the material_wind constant), as the mesh shaders do
 * @param data Whether the vertex stage reads the per vertex data of the mesh for its
 * VertexReveal or the pivots of its WindSway (the _data entry points, a third vertex buffer);
 * ignored without cutout or wind
 * @param range Whether the casters have a DrawRange: both stages have the draw_range constant
 * and a plain caster discards with fs_range; ignored by the point light pipelines
 * @param impostor Whether the casters are impostor cards, drawn with vs_impostor and
 * fs_impostor from the frame of their atlases nearest the light; not for the point lights
 * @return The pipeline
 */
static WGPURenderPipeline box_gpu_shadow_create(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    bool cutout,
    bool point,
    bool discard,
    bool texture_blend,
    bool surface,
    bool wind,
    bool data,
    bool range,
    bool impostor)
{
    range = range && !point;
    impostor = impostor && !point;
    WGPUConstantEntry vertex_constants[BOX_GPU_MESH_VERTEX_CONSTANTS];
    size_t vertex_count = box_gpu_mesh_vertex_constants(0, 0, wind, range, vertex_constants);

    static const char *vertex[2][2][2] = {
        { { "vs", "vs_surface" }, { "vs_cutout", "vs_cutout_surface" } },
        { { "vs_point", "vs_point_surface" }, { "vs_point_cutout", "vs_point_cutout_surface" } }
    };
    static const char *vertex_data[2][2][2] = {
        { { "vs_data", "vs_surface_data" }, { "vs_cutout_data", "vs_cutout_surface_data" } },
        { { "vs_point_data", "vs_point_surface_data" },
          { "vs_point_cutout_data", "vs_point_cutout_surface_data" } }
    };
    data = data && (cutout || wind);
    const char *vs = data ? vertex_data[point][cutout][surface]
        : vertex[point][cutout][surface];
    const char *fs = point
        ? (cutout ? "fs_point_cutout" : (discard ? "fs_point" : "fs"))
        : (cutout ? "fs_cutout" : (range ? "fs_range" : "fs"));
    WGPUPipelineLayout layout = gpu->shadow_pipeline_layout;
    texture_blend = texture_blend && cutout;
    if (texture_blend) {
        WGPUBindGroupLayout groups[3] = {
            gpu->shadow_layout, gpu->instance_layout, gpu->blend_layout
        };
        if (!gpu->shadow_blend_layout) {
            gpu->shadow_blend_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
                &(WGPUPipelineLayoutDescriptor){
                    .bindGroupLayoutCount = 3,
                    .bindGroupLayouts = groups
                });
        }

        fs = point ? "fs_point_cutout_blend" : "fs_cutout_blend";
        layout = gpu->shadow_blend_layout;
    }

    if (impostor) {
        vs = "vs_impostor";
        fs = "fs_impostor";
        data = true;
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_SHADOW_FORMAT,
        .depthWriteEnabled = WGPUOptionalBool_True,
        .depthCompare = WGPUCompareFunction_Greater,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };
    WGPUFragmentState fragment = {
        .module = module,
        .entryPoint = { .data = fs, .length = WGPU_STRLEN },
        .constantCount = range ? 1 : 0,
        .constants = range ? &box_gpu_draw_range : NULL
    };
    WGPURenderPipelineDescriptor desc = {
        .layout = layout,
        .vertex = {
            .module = module,
            .entryPoint = { .data = vs, .length = WGPU_STRLEN },
            .constantCount = vertex_count,
            .constants = vertex_count ? vertex_constants : NULL,
            .bufferCount = data ? 3 : 2,
            .buffers = buffers
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };

    return box_gpu_render_pipeline(gpu, &desc);
}

/** Create the pipeline that clears a tile of an atlas the pass loads: vs_clear of the shadow
 * shader writes depth 0 over the viewport with depth compare always.
 *
 * @param gpu The backend
 * @param module The shadow shader module
 * @return The pipeline
 */
static WGPURenderPipeline box_gpu_shadow_clear_create(
    box_gpu_t *gpu,
    WGPUShaderModule module)
{
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_SHADOW_FORMAT,
        .depthWriteEnabled = WGPUOptionalBool_True,
        .depthCompare = WGPUCompareFunction_Always,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };
    WGPURenderPipelineDescriptor desc = {
        .layout = gpu->shadow_clear_layout,
        .vertex = {
            .module = module,
            .entryPoint = { .data = "vs_clear", .length = WGPU_STRLEN }
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF }
    };

    return box_gpu_render_pipeline(gpu, &desc);
}

WGPURenderPipeline box_gpu_shadow_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_shader_t *s = ecs_map_get_deref(
        &gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_SHADOW);
    if (!s || !s->module) {
        goto done;
    }

    if (gpu->shadow && gpu->shadow_revision == s->revision) {
        goto done;
    }

    WGPURenderPipeline *current[3] = { &gpu->shadow, &gpu->shadow_cutout, &gpu->shadow_clear };
    WGPURenderPipeline next[3] = {
        box_gpu_shadow_create(gpu, s->module, false, false, false, false, false, false,
            false, false, false),
        box_gpu_shadow_create(gpu, s->module, true, false, false, false, false, false,
            false, false, false),
        box_gpu_shadow_clear_create(gpu, s->module)
    };
    if (!box_gpu_render_pipelines_swap(current, next, 3)) {
        goto done;
    }

    box_gpu_shadow_variants_release(gpu, false);
    gpu->shadow_revision = s->revision;
done:
    return s && s->module ? gpu->shadow : NULL;
}

WGPURenderPipeline box_gpu_shadow_point_pipeline(
    box_gpu_t *gpu)
{
    uint32_t handle = BOX_RENDER_SHADER_SHADOW;
    box_gpu_shader_t *s = NULL;
    if (gpu->clip_distances && !gpu->options.shadow_core) {
        s = ecs_map_get_deref(&gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_SHADOW_CLIP);
        handle = BOX_RENDER_SHADER_SHADOW_CLIP;
    }

    if (!s || !s->module) {
        s = ecs_map_get_deref(&gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_SHADOW);
        handle = BOX_RENDER_SHADER_SHADOW;
    }

    if (!s || !s->module) {
        goto done;
    }

    if (gpu->shadow_point && gpu->shadow_point_shader == handle &&
        gpu->shadow_point_revision == s->revision)
    {
        goto done;
    }

    bool discard = handle == BOX_RENDER_SHADER_SHADOW;
    WGPURenderPipeline *current[2] = { &gpu->shadow_point, &gpu->shadow_point_cutout };
    WGPURenderPipeline next[2] = {
        box_gpu_shadow_create(gpu, s->module, false, true, discard, false, false, false,
            false, false, false),
        box_gpu_shadow_create(gpu, s->module, true, true, discard, false, false, false,
            false, false, false)
    };
    if (!box_gpu_render_pipelines_swap(current, next, 2)) {
        goto done;
    }

    box_gpu_shadow_variants_release(gpu, true);
    gpu->shadow_point_shader = handle;
    gpu->shadow_point_revision = s->revision;
done:
    return s && s->module ? gpu->shadow_point : NULL;
}

/** Get a shadow pipeline of the alpha tested casters with a TextureBlend or per vertex data, of
 * the parametric surfaces, of the casters with a WindSway or with a DrawRange, created on first
 * use from the shader of the other pipelines of the cascades, or of the point light tiles.
 *
 * They are released with those pipelines.
 *
 * @param gpu The backend
 * @param point Whether to get the pipeline of the octants of the point light tiles
 * @param cutout Whether the casters are alpha tested
 * @param texture_blend Whether the alpha tested casters blend the layers of a TextureBlend
 * @param surface Whether the casters are parametric surfaces
 * @param wind Whether the casters sway (the material_wind constant)
 * @param data Whether the alpha tested or swaying casters read the per vertex data of their
 * mesh (box_gpu_vertex_data); ignored without cutout or wind
 * @param range Whether the casters have a DrawRange (the draw_range constant), ignored by the
 * point light tiles
 * @param impostor Whether the casters are impostor cards, which the point light tiles do not
 * draw: the last two variants, without then with a DrawRange
 * @return The pipeline, NULL without a shader module or while it is being created
 */
static WGPURenderPipeline box_gpu_shadow_variant(
    box_gpu_t *gpu,
    bool point,
    bool cutout,
    bool texture_blend,
    bool surface,
    bool wind,
    bool data,
    bool range,
    bool impostor)
{
    texture_blend = texture_blend && cutout;
    data = data && (cutout || wind);
    range = range && !point;
    int32_t index = surface ? 1 + (int32_t)cutout + (int32_t)texture_blend : 0;
    if (wind) {
        index = 4 + (surface ? 3 : 0) + (int32_t)cutout + (int32_t)texture_blend;
    }

    if (range) {
        index = 10 + (wind ? 6 : 0) + (surface ? 3 : 0) + (int32_t)cutout +
            (int32_t)texture_blend;
    }

    if (data && cutout) {
        index = 22 + (range ? 8 : 0) + (wind ? 4 : 0) + (surface ? 2 : 0) +
            (int32_t)texture_blend;
    } else if (data) {
        index = 38 + (range ? 2 : 0) + (surface ? 1 : 0);
    }

    if (impostor) {
        index = 42 + (int32_t)range;
    }

    WGPURenderPipeline *slot = &gpu->shadow_variants[point][index];
    uint32_t handle = point && gpu->shadow_point_shader
        ? gpu->shadow_point_shader : BOX_RENDER_SHADER_SHADOW;
    box_gpu_shader_t *s = NULL;
    if (*slot) {
        goto done;
    }

    s = ecs_map_get_deref(&gpu->shaders, box_gpu_shader_t, handle);
    if (!s || !s->module) {
        goto done;
    }

    *slot = box_gpu_shadow_create(gpu, s->module, cutout, point,
        handle == BOX_RENDER_SHADER_SHADOW, texture_blend, surface, wind, data, range, impostor);
done:
    return *slot;
}

void box_gpu_shadow_request(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i;
    if (!box_gpu_shadow_pipeline(gpu)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&packet->batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        bool blend = b->cutout && box_gpu_texture_blends(b);
        bool data = (b->cutout || b->wind) && box_gpu_vertex_data(gpu, b);
        bool range = box_render_batch_ranged(b);
        if (b->shadow && b->view == -1 && b->blend == Opaque &&
            box_render_is_mesh(b->pipeline) &&
            (b->surface || blend || b->wind || data || range || b->impostor))
        {
            box_gpu_shadow_variant(gpu, false, b->cutout, blend, b->surface, b->wind, data,
                range, b->impostor);
        }
    }

done:
    return;
}

/** The shadow pipelines and state of a box_gpu_shadow_draw */
typedef struct box_gpu_shadow_run_t {
    WGPURenderPipeline plain;       /**< Pipeline of the plain meshes */
    WGPURenderPipeline alpha;       /**< Pipeline of the alpha tested meshes, NULL for none */
    bool point;                     /**< Whether it renders a face of a point light */
    WGPUBindGroup untextured;       /**< Material group of the meshes not alpha tested */
    bool complete;                  /**< Every variant pipeline the draws need exists */
} box_gpu_shadow_run_t;

/** Get what a mesh binds in a shadow pass.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch
 * @param ctx The box_gpu_shadow_run_t
 * @param out Receives what the draw binds
 * @return Whether the pass draws the batch
 */
static bool box_gpu_shadow_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out)
{
    box_gpu_shadow_run_t *run = ctx;
    bool result = !b->impostor || (!run->point && run->alpha);
    if (!result) {
        goto done;
    }

    bool cutout = b->cutout && run->alpha;
    bool blend = cutout && box_gpu_texture_blends(b);
    bool data = (cutout || b->wind) && box_gpu_vertex_data(gpu, b);
    bool range = !run->point && box_render_batch_ranged(b);
    out->pipeline = cutout ? run->alpha : run->plain;
    if (blend || b->surface || b->wind || data || range || b->impostor) {
        out->pipeline = box_gpu_shadow_variant(gpu, run->point, cutout, blend, b->surface,
            b->wind, data, range, b->impostor);
        run->complete = run->complete && out->pipeline != NULL;
    }

    if (!out->pipeline && !b->surface && !b->wind && !range && !b->impostor) {
        cutout = false;
        out->pipeline = run->plain;
    }

    if (!out->pipeline) {
        goto done;
    }

    if (!cutout && !run->untextured) {
        run->untextured = box_gpu_material_group(gpu, packet, &(box_render_batch_t){0});
    }

    out->material = cutout ? box_gpu_material_group(gpu, packet, b) : run->untextured;
done:
    return result;
}

bool box_gpu_shadow_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    WGPURenderPipeline plain,
    WGPURenderPipeline alpha,
    bool point,
    bool counted)
{
    box_gpu_shadow_run_t run = {
        .plain = plain, .alpha = alpha, .point = point, .complete = true
    };
    box_gpu_draw_state_t state = { .material_group = 2, .instance_group = 1 };
    int32_t draws = box_gpu_draw_run(gpu, pass, packet, cv, &state, box_gpu_shadow_resolve,
        &run);
    if (counted) {
        gpu->pending.shadow_draws += draws;
    }

    return run.complete;
}

#endif
