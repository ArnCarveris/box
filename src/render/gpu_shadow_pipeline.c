/**
 * @file render/gpu_shadow_pipeline.c
 * @brief The shadow pipelines and their variants and the caster draws of the webgpu backend.
 *
 * Casters render depth only and reversed Z; alpha tested ones discard below their cutoff. A point
 * light tile records the casters of each octant, the octant in the dynamic offset; the
 * shadow_clip variant clips to the octant with clip distances, the core one discards.
 */

#include "gpu_shadow.h"
#include "gpu_bundle.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "gpu_forward.h"
#include "gpu_material.h"

#ifdef BOX_RENDER_WGPU

/** Check whether a shadow key is that of a plain or an alpha tested caster without anything else,
 * whose pipelines box_gpu_shadow_pipeline and box_gpu_shadow_point_pipeline make.
 *
 * @param key The key
 * @return Whether it is the key of a base pipeline
 */
static bool box_gpu_shadow_base(
    uint32_t key)
{
    uint32_t mode = key & ~BOX_GPU_SHADOW_CUTOUT;

    return mode == 0 || mode == BOX_GPU_SHADOW_POINT || mode == BOX_GPU_SHADOW_POOLED;
}

/** Release the shadow pipelines made on first use of the cascades or the point light octants.
 *
 * @param gpu The backend
 * @param point Whether to release those of the point light octants
 */
static void box_gpu_shadow_variants_release(
    box_gpu_t *gpu,
    bool point)
{
    uint32_t key;
    for (key = 0; key < BOX_GPU_SHADOW_KEYS; key ++) {
        if (!box_gpu_shadow_base(key) && !(key & BOX_GPU_SHADOW_POINT) == !point) {
            box_gpu_pipelines_release(&gpu->shadows->pipelines[key], 1);
        }
    }
}

void box_gpu_shadow_pipelines_fini(
    box_gpu_t *gpu)
{
    box_gpu_shadows_t *s = gpu->shadows;
    box_gpu_pipelines_release(s->pipelines, BOX_GPU_SHADOW_KEYS);
    box_gpu_pipelines_release(s->next, BOX_GPU_SHADOW_BASE_COUNT);
    box_gpu_pipelines_release(s->point_next, 2);
    box_gpu_pipelines_release(&s->clear, 1);
    box_gpu_pipelines_release(&s->restore, 1);
    s->point_shader = 0;
    s->point_requested_shader = 0;
    s->requested = 0;
}

uint32_t box_gpu_shadow_key(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool point,
    bool alpha,
    bool rest)
{
    bool cutout = b->cutout && alpha;
    bool wind = b->wind && !rest;
    uint32_t result = point ? BOX_GPU_SHADOW_POINT : 0;
    result |= cutout ? BOX_GPU_SHADOW_CUTOUT : 0;
    result |= cutout && box_gpu_texture_blends(b) ? BOX_GPU_SHADOW_BLEND : 0;
    result |= b->surface ? BOX_GPU_SHADOW_SURFACE : 0;
    result |= wind ? BOX_GPU_SHADOW_WIND : 0;
    result |= (cutout || wind) && box_gpu_vertex_data(gpu, b) ? BOX_GPU_SHADOW_DATA : 0;
    result |= !point && box_render_batch_ranged(b) ? BOX_GPU_SHADOW_RANGE : 0;
    result |= !point && b->impostor ? BOX_GPU_SHADOW_IMPOSTOR : 0;

    return result;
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
 * @param key The casters, as box_gpu_shadow_key makes it
 * @param clip Whether a point light pipeline clips to the octant instead of discarding outside
 * it, made from the clip distances variant of the shader
 * @return The held entry of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_shadow_create(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    uint32_t key,
    bool clip)
{
    bool cutout = key & BOX_GPU_SHADOW_CUTOUT;
    bool point = key & BOX_GPU_SHADOW_POINT;
    bool surface = key & BOX_GPU_SHADOW_SURFACE;
    bool wind = key & BOX_GPU_SHADOW_WIND;
    bool data = key & BOX_GPU_SHADOW_DATA;
    bool range = key & BOX_GPU_SHADOW_RANGE;
    WGPUConstantEntry vertex_constants[BOX_GPU_SHADOW_VERTEX_CONSTANTS];
    size_t vertex_count = box_gpu_shadow_vertex_constants(wind, range, vertex_constants);

    static const char *vertex[2][2][2] = {
        { { "vs", "vs_surface" }, { "vs_cutout", "vs_cutout_surface" } },
        { { "vs_point", "vs_point_surface" }, { "vs_point_cutout", "vs_point_cutout_surface" } }
    };
    static const char *vertex_data[2][2][2] = {
        { { "vs_data", "vs_surface_data" }, { "vs_cutout_data", "vs_cutout_surface_data" } },
        { { "vs_point_data", "vs_point_surface_data" },
          { "vs_point_cutout_data", "vs_point_cutout_surface_data" } }
    };
    const char *vs = data ? vertex_data[point][cutout][surface]
        : vertex[point][cutout][surface];
    bool pooled = key & BOX_GPU_SHADOW_POOLED;
    static const char *vertex_pool[2][2][2] = {
        { { "vs_pool", "vs_pool_surface" }, { "vs_cutout_pool", "vs_cutout_pool_surface" } },
        { { "vs_pool_data", "vs_pool_surface_data" },
          { "vs_cutout_pool_data", "vs_cutout_pool_surface_data" } }
    };
    if (pooled) {
        vs = vertex_pool[data][cutout][surface];
    }

    const char *fs = point
        ? (cutout ? "fs_point_cutout" : (clip ? "fs" : "fs_point"))
        : (cutout ? "fs_cutout" : (range ? "fs_range" : "fs"));
    const box_gpu_layout_t *layout = gpu->shadows->pipeline_layout;
    if (key & BOX_GPU_SHADOW_BLEND) {
        WGPUBindGroupLayout groups[3] = {
            gpu->shadows->layout, gpu->instance_layout, gpu->blend_layout
        };
        if (!gpu->shadows->blend_layout) {
            gpu->shadows->blend_layout = box_gpu_layout_get(gpu, groups, 3);
        }

        fs = point ? "fs_point_cutout_blend" : "fs_cutout_blend";
        layout = gpu->shadows->blend_layout;
    }

    if (key & BOX_GPU_SHADOW_IMPOSTOR) {
        vs = "vs_impostor";
        fs = "fs_impostor";
        data = true;
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    if (pooled) {
        box_gpu_pool_vertex_layout(buffers);
    }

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
        .vertex = {
            .module = module,
            .entryPoint = { .data = vs, .length = WGPU_STRLEN },
            .constantCount = vertex_count,
            .constants = vertex_count ? vertex_constants : NULL,
            .bufferCount = pooled ? 1 : data ? 3 : 2,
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

    return box_gpu_render_pipeline_hold(gpu, &desc, layout);
}

/** Create the pipeline that clears a tile of an atlas the pass loads: vs_clear of the shadow
 * shader writes depth 0 over the viewport with depth compare always.
 *
 * @param gpu The backend
 * @param module The shadow shader module
 * @return The held entry of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_shadow_clear_create(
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
        .layout = gpu->shadows->clear_layout,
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

    return box_gpu_render_pipeline_hold(gpu, &desc, NULL);
}

/** Create the pipeline that restores a cascade from its cache: vs_restore and fs_restore of the
 * shadow shader write the depth of the cache into every texel of the layer with depth compare
 * always.
 *
 * @param gpu The backend
 * @param module The shadow shader module
 * @return The held entry of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_shadow_restore_create(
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
    WGPUFragmentState fragment = {
        .module = module,
        .entryPoint = { .data = "fs_restore", .length = WGPU_STRLEN }
    };
    WGPURenderPipelineDescriptor desc = {
        .layout = gpu->shadows->restore_pipeline_layout,
        .vertex = {
            .module = module,
            .entryPoint = { .data = "vs_restore", .length = WGPU_STRLEN }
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

    return box_gpu_render_pipeline_hold(gpu, &desc, NULL);
}

WGPURenderPipeline box_gpu_shadow_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_shadows_t *sh = gpu->shadows;
    box_gpu_shader_t *s = ecs_map_get_deref(
        &gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_SHADOW);
    if (!s || !s->module) {
        goto done;
    }

    if (sh->requested != s->revision) {
        box_gpu_pipelines_release(sh->next, BOX_GPU_SHADOW_BASE_COUNT);
        sh->requested = s->revision;
        sh->next[0] = box_gpu_shadow_create(gpu, s->module, 0, false);
        sh->next[1] = box_gpu_shadow_create(gpu, s->module, BOX_GPU_SHADOW_CUTOUT, false);
        sh->next[2] = box_gpu_shadow_clear_create(gpu, s->module);
        sh->next[3] = box_gpu_shadow_restore_create(gpu, s->module);
        sh->next[4] = box_gpu_shadow_create(gpu, s->module, BOX_GPU_SHADOW_POOLED, false);
        sh->next[5] = box_gpu_shadow_create(gpu, s->module,
            BOX_GPU_SHADOW_POOLED | BOX_GPU_SHADOW_CUTOUT, false);
    }

    box_gpu_pipeline_t **current[BOX_GPU_SHADOW_BASE_COUNT] = {
        &sh->pipelines[0], &sh->pipelines[BOX_GPU_SHADOW_CUTOUT], &sh->clear, &sh->restore,
        &sh->pipelines[BOX_GPU_SHADOW_POOLED],
        &sh->pipelines[BOX_GPU_SHADOW_POOLED | BOX_GPU_SHADOW_CUTOUT]
    };
    if (sh->next[0] && box_gpu_pipelines_swap(current, sh->next, BOX_GPU_SHADOW_BASE_COUNT)) {
        box_gpu_shadow_variants_release(gpu, false);
        sh->revision = sh->requested;
    }

done:
    return s && s->module ? box_gpu_pipeline_render(sh->pipelines[0]) : NULL;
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

    box_gpu_shadows_t *sh = gpu->shadows;
    uint32_t cutout = BOX_GPU_SHADOW_POINT | BOX_GPU_SHADOW_CUTOUT;
    if (sh->point_requested_shader != handle || sh->point_requested != s->revision) {
        bool clip = handle == BOX_RENDER_SHADER_SHADOW_CLIP;
        box_gpu_pipelines_release(sh->point_next, 2);
        sh->point_requested_shader = handle;
        sh->point_requested = s->revision;
        sh->point_next[0] = box_gpu_shadow_create(gpu, s->module, BOX_GPU_SHADOW_POINT, clip);
        sh->point_next[1] = box_gpu_shadow_create(gpu, s->module, cutout, clip);
    }

    box_gpu_pipeline_t **current[2] = {
        &sh->pipelines[BOX_GPU_SHADOW_POINT], &sh->pipelines[cutout]
    };
    if (sh->point_next[0] && box_gpu_pipelines_swap(current, sh->point_next, 2)) {
        box_gpu_shadow_variants_release(gpu, true);
        sh->point_shader = sh->point_requested_shader;
        sh->point_revision = sh->point_requested;
    }

done:
    return s && s->module
        ? box_gpu_pipeline_render(gpu->shadows->pipelines[BOX_GPU_SHADOW_POINT]) : NULL;
}

/** Get the shadow pipeline of a key. One that is not a base pipeline is created on first use
 * from the shader of the other pipelines of the cascades or of the point light tiles, and
 * released with them.
 *
 * @param gpu The backend
 * @param key The casters, as box_gpu_shadow_key makes it
 * @return The pipeline, NULL without a shader module or while it is being created
 */
static WGPURenderPipeline box_gpu_shadow_variant(
    box_gpu_t *gpu,
    uint32_t key)
{
    box_gpu_pipeline_t **slot = &gpu->shadows->pipelines[key];
    uint32_t handle = (key & BOX_GPU_SHADOW_POINT) && gpu->shadows->point_shader
        ? gpu->shadows->point_shader : BOX_RENDER_SHADER_SHADOW;
    box_gpu_shader_t *s = NULL;
    if (*slot || box_gpu_shadow_base(key)) {
        goto done;
    }

    s = ecs_map_get_deref(&gpu->shaders, box_gpu_shader_t, handle);
    if (!s || !s->module) {
        goto done;
    }

    *slot = box_gpu_shadow_create(gpu, s->module, key,
        handle == BOX_RENDER_SHADER_SHADOW_CLIP);
done:
    return box_gpu_pipeline_render(*slot);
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
        if (b->shadow && b->view == -1 && b->blend == Opaque &&
            box_render_is_mesh(b->pipeline))
        {
            box_gpu_shadow_variant(gpu, box_gpu_shadow_key(gpu, b, false, true, false));
            if (b->wind && !b->moving) {
                box_gpu_shadow_variant(gpu, box_gpu_shadow_key(gpu, b, false, true, true));
            }
        }
    }

done:
    return;
}

/** The shadow pipelines and state of a box_gpu_shadow_draw */
typedef struct box_gpu_shadow_run_t {
    bool alpha;                     /**< Whether the alpha tested pipeline exists */
    bool point;                     /**< Whether it renders a face of a point light */
    bool rest;                      /**< Whether the casters draw at rest, into a cache */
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
    uint32_t plain = run->point ? BOX_GPU_SHADOW_POINT : 0;
    if (!result) {
        goto done;
    }

    uint32_t key = box_gpu_shadow_key(gpu, b, run->point, run->alpha, run->rest);
    out->pipeline = box_gpu_shadow_variant(gpu, key);
    if (!box_gpu_shadow_base(key) || (b->cutout && !run->alpha)) {
        run->complete = run->complete && out->pipeline != NULL && (run->alpha || !b->cutout);
    }

    if (!out->pipeline && !(key & (BOX_GPU_SHADOW_SURFACE | BOX_GPU_SHADOW_WIND |
        BOX_GPU_SHADOW_RANGE | BOX_GPU_SHADOW_IMPOSTOR)))
    {
        key = plain;
        out->pipeline = box_gpu_pipeline_render(gpu->shadows->pipelines[plain]);
    }

    bool cutout = key & BOX_GPU_SHADOW_CUTOUT;

    if (!out->pipeline) {
        goto done;
    }

    if (!cutout && !run->untextured) {
        run->untextured = box_gpu_material_group(gpu, packet, &(box_render_batch_t){0});
    }

    out->material = cutout ? box_gpu_material_group(gpu, packet, b) : run->untextured;
    if (!run->point && box_gpu_shadow_poolable(b))
    {
        out->pooled = box_gpu_shadow_variant(gpu, key | BOX_GPU_SHADOW_POOLED);
    }
done:
    return result;
}

bool box_gpu_shadow_dynamic(
    const box_render_batch_t *b,
    float calm,
    float height)
{
    bool full = height > 0.0f && height < b->view_height &&
        !b->range[0] && !b->range_limit;

    return b->moving || (!full && box_render_batch_ranged(b)) ||
        (b->wind && b->wind_reach > calm);
}

bool box_gpu_shadow_poolable(
    const box_render_batch_t *b)
{
    return b->view == -1 && b->blend == Opaque && !b->transmissive && !b->impostor &&
        box_render_is_mesh(b->pipeline) && !box_render_is_terrain(b->pipeline);
}

bool box_gpu_shadow_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    bool point,
    bool counted)
{
    uint32_t cutout = (point ? BOX_GPU_SHADOW_POINT : 0) | BOX_GPU_SHADOW_CUTOUT;
    box_gpu_shadow_run_t run = {
        .alpha = box_gpu_pipeline_render(gpu->shadows->pipelines[cutout]) != NULL,
        .point = point,
        .rest = (cv->flags & BOX_GPU_CULL_STATIC) != 0,
        .complete = true
    };
    box_gpu_draw_state_t state = { .material_group = 2, .instance_group = 1 };
    box_gpu_capture_begin(gpu, pass, &(box_gpu_capture_desc_t){
        .key = BOX_GPU_DRAW_CAPTURE(BOX_GPU_DRAW_CAPTURE_SHADOW, cv->slot, cv->cascade,
            point ? 1 : 0),
        .depth = BOX_GPU_SHADOW_FORMAT });
    int32_t draws = box_gpu_draw_run(gpu, pass, packet, cv, &state, box_gpu_shadow_resolve,
        &run);
    box_gpu_capture_end(gpu);
    if (counted) {
        gpu->pending.shadow_draws += draws;
    }

    return run.complete;
}

#endif
