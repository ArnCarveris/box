/**
 * @file render/gpu_forward.c
 * @brief Forward and depth prepass pipelines of the webgpu backend.
 *
 * Creates the pipelines of the forward pass and the depth prepass for the state of a batch and
 * caches them by key, keeping the pipeline of a replaced module until its new one exists.
 */

#include "gpu_forward.h"
#include "gpu_batch.h"
#include "gpu_draw.h"
#include "packet_material.h"
#include "packet_texture_graph.h"
#include "packet_water.h"
#include "gpu_material.h"
#include "gpu_planar.h"
#include "gpu_portal_stencil.h"
#include "gpu_terrain.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef BOX_RENDER_WGPU

/** Get the blend state of a blend mode.
 *
 * The fragment shader shapes its output for the equation: multiply and min mix toward
 * white by the alpha, screen and max scale by it.
 *
 * @param blend The BlendMode
 * @param out Receives the blend state
 */
static void box_gpu_blend_state(
    uint32_t blend,
    WGPUBlendState *out)
{
    WGPUBlendComponent color = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_SrcAlpha,
        .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
    };
    WGPUBlendComponent alpha = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_One,
        .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
    };
    switch (blend) {
    case PremultipliedAlpha:
        color.srcFactor = WGPUBlendFactor_One;
        break;
    case Additive:
        color.dstFactor = WGPUBlendFactor_One;
        alpha.dstFactor = WGPUBlendFactor_One;
        alpha.srcFactor = WGPUBlendFactor_Zero;
        break;
    case Multiply:
        color.srcFactor = WGPUBlendFactor_Dst;
        color.dstFactor = WGPUBlendFactor_Zero;
        break;
    case Screen:
        color.srcFactor = WGPUBlendFactor_One;
        color.dstFactor = WGPUBlendFactor_OneMinusSrc;
        break;
    case Subtractive:
        color.operation = WGPUBlendOperation_ReverseSubtract;
        color.dstFactor = WGPUBlendFactor_One;
        alpha.srcFactor = WGPUBlendFactor_Zero;
        alpha.dstFactor = WGPUBlendFactor_One;
        break;
    case Min:
    case Max:
        color.operation = blend == Min ? WGPUBlendOperation_Min : WGPUBlendOperation_Max;
        color.srcFactor = WGPUBlendFactor_One;
        color.dstFactor = WGPUBlendFactor_One;
        break;
    default:
        break;
    }

    out->color = color;
    out->alpha = alpha;
}

/** The depth and stencil state of a forward pipeline.
 *
 * @param writes Whether the pipeline writes the depth (box_gpu_forward_state_writes)
 * @param shape2d Whether the pipeline draws 2D shapes, which pass on equal depth
 * @param equal Whether the pipeline draws after a depth prepass, which passes on equal depth only
 * @param sea Whether the pipeline draws water of the outdoors, which draws only where the stencil
 * has no BOX_RENDER_STENCIL_DRY
 * @param portal Whether the pipeline draws only where the stencil holds the portal region of
 * the reference (box_gpu_portal_stencil_test)
 * @return The depth and stencil state
 */
static WGPUDepthStencilState box_gpu_forward_depth(
    bool writes,
    bool shape2d,
    bool equal,
    bool sea,
    bool portal)
{
    WGPUCompareFunction compare = WGPUCompareFunction_Greater;
    if (shape2d) {
        compare = WGPUCompareFunction_GreaterEqual;
    } else if (equal) {
        compare = WGPUCompareFunction_Equal;
    }

    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = writes ? WGPUOptionalBool_True : WGPUOptionalBool_False,
        .depthCompare = compare,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };

    if (sea) {
        WGPUStencilFaceState dry = {
            .compare = WGPUCompareFunction_Equal,
            .failOp = WGPUStencilOperation_Keep,
            .depthFailOp = WGPUStencilOperation_Keep,
            .passOp = WGPUStencilOperation_Keep
        };

        depth.stencilFront = dry;
        depth.stencilBack = dry;
        depth.stencilReadMask = BOX_RENDER_STENCIL_DRY;
        depth.stencilWriteMask = 0;
    }

    if (portal) {
        depth.stencilFront = box_gpu_portal_stencil_face();
        depth.stencilBack = box_gpu_portal_stencil_face();
        depth.stencilReadMask = sea
            ? BOX_RENDER_STENCIL_REGION | BOX_RENDER_STENCIL_DRY : BOX_RENDER_STENCIL_REGION;
        depth.stencilWriteMask = 0;
    }

    return depth;
}

/** The state a forward, depth prepass or terrain bake pipeline is created for, with the
 * exclusions between its variants applied (box_gpu_forward_state). Distinct states are distinct
 * pipelines; box_gpu_forward_key packs it into the key of the forward cache. */
typedef struct box_gpu_forward_state_t {
    uint64_t shader : 11;           /**< Shader handle */
    uint64_t format : 12;           /**< Format of the color target, Undefined for a depth
                                     *   prepass, else the format of the overdraw count, the
                                     *   outline mask or the terrain bake */
    uint64_t terrain : 1;           /**< The shader is a variant of the terrain shader */
    uint64_t depth : 3;             /**< box_gpu_depth_mode_t */
    uint64_t blend : 4;             /**< BlendMode, Opaque writes depth and does not blend */
    uint64_t cull : 1;              /**< The back faces are culled (BackFaceCull) */
    uint64_t cutout : 1;            /**< The fragment stage of a mesh shader alpha tests */
    uint64_t transmissive : 1;      /**< The fragments of a mesh shader sample the opaque
                                     *   snapshot: no blending, no depth writes */
    uint64_t water : 1;             /**< The transmissive fragments of the mesh shader are of
                                     *   Water shapes (BOX_WATER) */
    uint64_t sea : 1;               /**< The Water is of the outdoors, not of a sector: it draws
                                     *   only where the stencil is not dry */
    uint64_t texture_blend : 1;     /**< The fragments blend the layers of a TextureBlend with
                                     *   the blend group (blend_mesh_layout) */
    uint64_t surface : 1;           /**< The instances are parametric surfaces (vs_surface) */
    uint64_t mirrored : 1;          /**< The front faces wind clockwise, for a planar
                                     *   reflection */
    uint64_t wind : 1;              /**< The vertex stage moves the vertices by their WindSway
                                     *   (BOX_WIND), and reads the per vertex data of a depth
                                     *   prepass for it */
    uint64_t layers : 1;            /**< The batch has TextureLayers: the layers module of the
                                     *   shader, applied unless transmissive without water, or
                                     *   for a depth prepass the layers layouts */
    uint64_t data : 1;              /**< The vertex stage reads the per vertex data stream
                                     *   (box_gpu_vertex_data) */
    uint64_t range : 1;             /**< The instances dither their DrawRange
                                     *   (BOX_DRAW_RANGE) */
    uint64_t impostor : 1;          /**< The instances are impostor cards (the _impostor entry
                                     *   points), opaque and not culled */
    uint64_t box_shadow : 1;        /**< The fragments of the 2D shape shader are shadows
                                     *   (fs_shadow) */
    uint64_t slice : 1;             /**< The 2D shapes are Rects with an ImageSlice (fs_slice) */
    uint64_t polygon : 1;           /**< The 2D shapes are polygons (Polygon2D) */
    uint64_t terrain_bake : 1;      /**< The pipeline bakes the field of terrain tiles
                                     *   (box_gpu_terrain_bake_pipeline) */
    uint64_t portal : 1;            /**< The fragments draw only where the stencil holds the
                                     *   portal region of the reference
                                     *   (box_gpu_portal_stencil_test) */
    uint64_t terrain_page : 1;      /**< The pipeline bakes the pages of a material cache or,
                                     *   into an R8 target, the wind bands of a terrain
                                     *   (box_gpu_terrain_page_pipeline) */
    uint64_t pooled : 1;            /**< The vertex stage pulls the vertices of a pooled draw
                                     *   (vs_pool, vs_depth_pool) */
    uint64_t cut : 1;               /**< A prepass draw cuts the fragments behind the near clip of
                                     *   the view (BOX_GPU_PREPASS_CUT) */
} box_gpu_forward_state_t;

/** Pack the state of a pipeline into its key in the forward cache.
 *
 * @param s The state
 * @return The key, distinct for every distinct state
 */
static uint64_t box_gpu_forward_key(
    const box_gpu_forward_state_t *s)
{
    return ((uint64_t)s->shader << 52) | ((uint64_t)s->format << 40) |
        ((uint64_t)s->cut << 27) | ((uint64_t)s->terrain << 26) | ((uint64_t)s->depth << 23) |
        ((uint64_t)s->blend << 19) | ((uint64_t)s->cull << 18) | ((uint64_t)s->cutout << 17) |
        ((uint64_t)s->transmissive << 16) | ((uint64_t)s->water << 15) |
        ((uint64_t)s->sea << 14) |
        ((uint64_t)s->texture_blend << 13) |
        ((uint64_t)s->surface << 12) | ((uint64_t)s->mirrored << 11) |
        ((uint64_t)s->wind << 10) | ((uint64_t)s->layers << 9) | ((uint64_t)s->data << 8) |
        ((uint64_t)s->range << 7) | ((uint64_t)s->impostor << 6) |
        ((uint64_t)s->terrain_page << 5) | ((uint64_t)s->pooled << 4) |
        ((uint64_t)s->box_shadow << 3) | ((uint64_t)s->slice << 2) |
        ((uint64_t)s->polygon << 1) | (uint64_t)s->terrain_bake | ((uint64_t)s->portal << 63);
}

/** Fill the state of a pipeline that follows the mesh shader of a batch: what its module was
 * compiled for (the features of the MeshShader the batch matched), not what the shapes of the
 * batch use of it, so every batch of a shader draws with the same pipelines.
 *
 * The tiles of a Terrain follow their batch instead: its biome and TextureLayers pick the entry
 * points of the terrain shader.
 *
 * @param gpu The backend
 * @param b The batch of a mesh shader
 * @param out The state, its shader, transmissive, water, sea, texture_blend, layers, surface, wind,
 * data, range, impostor, cutout and cull set
 */
static void box_gpu_mesh_state(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    box_gpu_forward_state_t *out)
{
    uint32_t f = b->features;
    bool terrain = box_render_is_terrain(b->pipeline);
    bool transmissive = !terrain && (f & BOX_RENDER_FEATURE_TRANSMISSIVE);
    ecs_assert(b->pipeline < (1u << 11), ECS_INTERNAL_ERROR, NULL);
    out->shader = b->pipeline;
    out->terrain = terrain;
    out->transmissive = transmissive;
    out->water = transmissive && (f & BOX_RENDER_FEATURE_WATER);
    out->sea = out->water && b->sector <= BOX_SECTOR_OWNER_OUTDOORS;
    out->texture_blend = box_gpu_texture_blends(b) && !out->water;
    out->layers = box_gpu_layered(b);
    if (terrain) {
        out->surface = b->surface;
        out->cull = b->back_face == BackFaceCull;
        out->cutout = b->cutout;
        out->range = box_render_batch_ranged(b);
        goto done;
    }

    out->impostor = (f & BOX_RENDER_FEATURE_IMPOSTORS) != 0;
    out->surface = (f & BOX_RENDER_FEATURE_SURFACES) != 0;
    out->wind = (f & BOX_RENDER_FEATURE_WIND) != 0;
    out->data = (f & BOX_RENDER_FEATURE_VERTEX_DATA) &&
        (!b->mesh || box_gpu_vertex_data(gpu, b));
    out->range = (f & BOX_RENDER_FEATURE_DRAW_RANGE) != 0;
    out->cutout = (f & BOX_RENDER_FEATURE_ALPHA_CUTOUT) && !transmissive;
    out->cull = !(f & BOX_RENDER_FEATURE_DOUBLE_SIDED);
done:
    return;
}

/** Fill the state of the forward pipeline of a batch.
 *
 * The 2D shape shader blends its edges in the opaque pass too and is never alpha tested,
 * transmissive, layered or Equal.
 *
 * A pipeline that tests Equal does not alpha test: the depth prepass did.
 *
 * @param gpu The backend
 * @param b The batch
 * @param format The format of the color target
 * @param equal Whether the view draws a depth prepass, so a batch the prepass draws tests Equal
 * @param mirrored Whether the view is a planar reflection
 * @param out Receives the state
 * @return Whether the batch has a forward pipeline
 */
static bool box_gpu_forward_state(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat format,
    bool equal,
    bool mirrored,
    box_gpu_forward_state_t *out)
{
    bool shape2d = b->pipeline == BOX_RENDER_SHADER_SHAPE2D;
    bool box_shadow = shape2d && b->box_shadow;
    bool slice = shape2d && b->slice && !box_shadow;
    bool result = b->blend <= Max;
    if (!result) {
        goto done;
    }

    ecs_assert(b->pipeline < (1u << 11), ECS_INTERNAL_ERROR, NULL);
    ecs_assert((uint32_t)format < (1u << 12), ECS_INTERNAL_ERROR, NULL);
    *out = (box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = format,
        .blend = b->blend,
        .cull = b->back_face == BackFaceCull,
        .mirrored = mirrored,
        .box_shadow = box_shadow,
        .slice = slice,
        .polygon = shape2d && b->polygon && !slice
    };
    if (box_render_is_mesh(b->pipeline)) {
        box_gpu_mesh_state(gpu, b, out);
        equal = equal && box_gpu_prepass_draws(b) && !out->transmissive;
        out->depth = equal ? BOX_GPU_DEPTH_EQUAL : BOX_GPU_DEPTH_GREATER;
        out->cutout = out->cutout && !equal;
    }

done:
    return result;
}

/** Check whether the forward pipeline of a state writes the depth.
 *
 * @param s The state (box_gpu_forward_state)
 * @return Whether it writes the depth: opaque, not transmissive and not after a depth prepass
 */
static bool box_gpu_forward_state_writes(
    const box_gpu_forward_state_t *s)
{
    return s->blend == Opaque && s->depth != BOX_GPU_DEPTH_EQUAL && !s->transmissive;
}

/** Create the forward pipeline of a state. The 2D shape shader draws over equal depths and lifts
 * the depth of a fragment by the rank of its instance, so coplanar shapes draw in order.
 *
 * @param gpu The backend
 * @param shader The shader module of the state
 * @param s The state (box_gpu_forward_state)
 * @return The held request of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_forward_create(
    box_gpu_t *gpu,
    WGPUShaderModule shader,
    const box_gpu_forward_state_t *s)
{
    uint32_t blend = (uint32_t)s->blend;
    bool shape2d = s->shader == BOX_RENDER_SHADER_SHAPE2D;
    bool terrain = s->terrain;
    bool equal = s->depth == BOX_GPU_DEPTH_EQUAL;
    bool layers = s->layers && !shape2d && (s->water || !s->transmissive);
    const char *entry = s->box_shadow ? (s->polygon ? "fs_shadow_polygon" : "fs_shadow") :
        s->polygon ? "fs_polygon" : s->slice ? "fs_slice" : "fs";
    if (s->impostor) {
        entry = equal ? "fs_impostor_equal" : "fs_impostor";
    }

    if (terrain) {
        entry = s->texture_blend ? "fs_terrain" : "fs_terrain_plain";
    }

    WGPUBlendState blend_state;
    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    if (s->pooled) {
        box_gpu_pool_vertex_layout(buffers);
    }

    box_gpu_blend_state(shape2d && blend == Opaque ? AlphaBlend : blend, &blend_state);
    WGPUColorTargetState target = {
        .format = (WGPUTextureFormat)s->format,
        .blend = (blend == Opaque && !shape2d) || s->transmissive ? NULL : &blend_state,
        .writeMask = WGPUColorWriteMask_All
    };
    WGPUConstantEntry constant = {
        .key = { .data = "blend_mode", .length = WGPU_STRLEN },
        .value = (double)blend
    };
    WGPUConstantEntry vertex_constant = {
        .key = { .data = "polygon", .length = WGPU_STRLEN },
        .value = s->polygon && !s->box_shadow ? 1.0 : 0.0
    };
    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = entry, .length = WGPU_STRLEN },
        .constantCount = shape2d ? 1 : 0,
        .constants = shape2d ? &constant : NULL,
        .targetCount = 1,
        .targets = &target
    };
    WGPUDepthStencilState depth = box_gpu_forward_depth(box_gpu_forward_state_writes(s), shape2d,
        equal, s->sea, s->portal);
    const box_gpu_layout_t *groups = layers
        ? box_gpu_layer_pipeline_layout(gpu, s->texture_blend)
        : s->texture_blend ? gpu->blend_mesh_layout : gpu->mesh_layout;
    WGPURenderPipelineDescriptor desc = {
        .vertex = {
            .module = shader,
            .entryPoint = {
                .data = terrain ? "vs_terrain" : s->impostor ? "vs_impostor" :
                    s->pooled ? "vs_pool" : "vs",
                .length = WGPU_STRLEN
            },
            .constantCount = shape2d ? 1 : 0,
            .constants = shape2d ? &vertex_constant : NULL,
            .bufferCount = s->pooled ? 1 : s->data ? 3 : 2,
            .buffers = buffers
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = s->mirrored ? WGPUFrontFace_CW : WGPUFrontFace_CCW,
            .cullMode = s->cull ? WGPUCullMode_Back : WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };

    return box_gpu_render_pipeline_hold(gpu, &desc, groups);
}

/** Fill the state of the depth prepass pipeline of a batch the prepass draws.
 *
 * Its vertex stage reads the per vertex data only for an alpha test or a WindSway; impostor
 * cards always read it and are not culled, terrain tiles never read it.
 *
 * @param gpu The backend
 * @param b The batch, box_gpu_prepass_draws
 * @param count Format of the overdraw count target, Undefined for a depth only prepass
 * @param out Receives the state
 */
static void box_gpu_prepass_state(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    box_gpu_forward_state_t *out)
{
    ecs_assert((uint32_t)count < (1u << 12), ECS_INTERNAL_ERROR, NULL);
    *out = (box_gpu_forward_state_t){
        .format = count,
        .depth = count != WGPUTextureFormat_Undefined
            ? BOX_GPU_DEPTH_COUNT : BOX_GPU_DEPTH_PREPASS,
        .blend = Opaque
    };
    box_gpu_mesh_state(gpu, b, out);
    out->data = out->data && (out->impostor || out->cutout || out->wind);
    out->shader = b->depth;
    out->transmissive = false;
    out->water = false;
    out->sea = false;
    out->surface = false;
    out->wind = false;
    if (count == WGPUTextureFormat_Undefined && out->cutout && b->clip_only &&
        !out->terrain && !out->impostor)
    {
        out->depth = BOX_GPU_DEPTH_CLIP;
    }

    out->cutout = count == WGPUTextureFormat_Undefined &&
        ((out->cutout && b->cutout) || (out->range && box_render_batch_ranged(b)));
    out->range = false;
}

/** Create a depth prepass pipeline of a state. It has no color target, writes the depth with
 * compare Greater as an unlit view does, and has the layout of the forward pass.
 *
 * fs_depth discards what the alpha test and the DrawRange of its module drop and fs_count
 * counts the fragments; impostor cards write the depth of their plane where they cover.
 *
 * fs_mask adds the blend constant of the draw to an outline mask without depth writes, over
 * everything (BOX_GPU_DEPTH_MASK) or in front of the depth (BOX_GPU_DEPTH_MASK_FRONT).
 *
 * @param gpu The backend
 * @param shader The depth module of the batch (box_render_batch_t.depth)
 * @param s The state (box_gpu_prepass_state)
 * @return The held request of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_prepass_create(
    box_gpu_t *gpu,
    WGPUShaderModule shader,
    const box_gpu_forward_state_t *s)
{
    bool counts = s->depth == BOX_GPU_DEPTH_COUNT;
    bool probe = s->depth == BOX_GPU_DEPTH_PROBE;
    bool front = s->depth == BOX_GPU_DEPTH_MASK_FRONT;
    bool mask = front || s->depth == BOX_GPU_DEPTH_MASK;
    const char *entry = counts ? "fs_count" : mask ? "fs_mask" : "fs_depth";
    const char *vertex = "vs_depth";
    if (s->impostor) {
        vertex = "vs_impostor";
        entry = counts ? "fs_impostor_count" : mask ? "fs_impostor_mask" : "fs_impostor_depth";
    }

    if (s->terrain) {
        vertex = "vs_terrain_depth";
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    if (s->pooled) {
        vertex = "vs_depth_pool";
        box_gpu_pool_vertex_layout(buffers);
    }

    if (s->depth == BOX_GPU_DEPTH_CLIP) {
        vertex = s->pooled ? "vs_clip_pool" : "vs_clip";
        entry = "fs_clip";
    }

    bool plain = s->depth == BOX_GPU_DEPTH_PREPASS && !s->cutout && !s->impostor;
    if (plain && s->cut) {
        entry = "fs_cut";
    }

    WGPUBlendState add = {
        .color = {
            .operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_One,
            .dstFactor = WGPUBlendFactor_One
        },
        .alpha = {
            .operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_One,
            .dstFactor = WGPUBlendFactor_One
        }
    };
    if (mask) {
        add.color.srcFactor = WGPUBlendFactor_Constant;
        add.alpha.srcFactor = WGPUBlendFactor_Constant;
    }

    WGPUColorTargetState target = {
        .format = (WGPUTextureFormat)s->format,
        .blend = probe ? NULL : &add,
        .writeMask = probe ? WGPUColorWriteMask_None : WGPUColorWriteMask_All
    };
    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = entry, .length = WGPU_STRLEN },
        .targetCount = counts || mask || probe ? 1 : 0,
        .targets = counts || mask || probe ? &target : NULL
    };
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = mask || probe ? WGPUOptionalBool_False : WGPUOptionalBool_True,
        .depthCompare = front ? WGPUCompareFunction_GreaterEqual
            : mask ? WGPUCompareFunction_Always : WGPUCompareFunction_Greater,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always },
        .depthBias = front ? BOX_GPU_OUTLINE_BIAS : 0,
        .depthBiasSlopeScale = front ? BOX_GPU_OUTLINE_SLOPE_BIAS : 0.0f
    };
    if (s->portal) {
        depth.stencilFront = box_gpu_portal_stencil_face();
        depth.stencilBack = box_gpu_portal_stencil_face();
        depth.stencilReadMask = BOX_RENDER_STENCIL_REGION;
        depth.stencilWriteMask = 0;
    }

    const box_gpu_layout_t *groups = s->layers
        ? box_gpu_layer_pipeline_layout(gpu, s->texture_blend)
        : s->texture_blend ? gpu->blend_mesh_layout : gpu->mesh_layout;
    WGPURenderPipelineDescriptor desc = {
        .vertex = {
            .module = shader,
            .entryPoint = { .data = vertex, .length = WGPU_STRLEN },
            .bufferCount = s->pooled ? 1 : s->data ? 3 : 2,
            .buffers = buffers
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = s->cull ? WGPUCullMode_Back : WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = plain && !s->cut ? NULL : &fragment
    };

    return box_gpu_render_pipeline_hold(gpu, &desc, groups);
}

/** Check whether a batch draws in the depth prepass of a lit view: an opaque mesh of a mesh
 * shader, plain or alpha tested. Its forward pipeline in such a view tests with Equal.
 *
 * @param b The batch
 * @return Whether the prepass draws it
 */
bool box_gpu_prepass_draws(
    const box_render_batch_t *b)
{
    return b->view == -1 && box_render_is_mesh(b->pipeline) && b->blend == Opaque;
}

/** Add the held entry of a key to the forward cache.
 *
 * @param gpu The backend
 * @param key Key of the pipeline in the cache
 * @param p The held entry of the pipeline
 * @return The entry
 */
static box_gpu_pipeline_t* box_gpu_forward_add(
    box_gpu_t *gpu,
    uint64_t key,
    box_gpu_pipeline_t *p)
{
    ecs_map_insert_ptr(&gpu->forward, key, p);

    return p;
}

/** Get the pipeline of an entry of the forward cache. Until it exists, or when it failed, a draw
 * of its key uses the pipeline of the module a recompile replaced, which is released once the
 * new one exists.
 *
 * @param gpu The backend
 * @param key Key of the entry
 * @param p The entry
 * @return The pipeline, else the previous one of its key, NULL without one
 */
static WGPURenderPipeline box_gpu_forward_settle(
    box_gpu_t *gpu,
    uint64_t key,
    box_gpu_pipeline_t *p)
{
    WGPURenderPipeline result = box_gpu_pipeline_render(p);
    box_gpu_pipeline_t *previous = ecs_map_count(&gpu->forward_previous)
        ? ecs_map_get_deref(&gpu->forward_previous, box_gpu_pipeline_t, key) : NULL;
    if (previous && result) {
        box_gpu_pipeline_release(previous);
        ecs_map_remove(&gpu->forward_previous, key);
    } else if (previous) {
        result = box_gpu_pipeline_render(previous);
    }

    return result;
}

uint32_t box_gpu_draw_kind(
    const box_render_batch_t *b,
    bool equal)
{
    uint32_t result = 0;
    bool cutout = b->cutout && !b->transmissive && !(equal && box_gpu_prepass_draws(b));
    if (b->pipeline == BOX_RENDER_SHADER_SHAPE2D) {
        goto done;
    }

    result = (b->blend & 15u) | (b->transmissive ? 16u : 0u) | (cutout ? 32u : 0u);
done:
    return result * BOX_GPU_DRAW_KIND_STRIDE;
}

WGPURenderPipeline box_gpu_forward_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal)
{
    return box_gpu_forward_pipeline_tested(gpu, format, b, equal, false, false);
}

WGPURenderPipeline box_gpu_forward_pipeline_mirrored(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal,
    bool mirrored)
{
    return box_gpu_forward_pipeline_tested(gpu, format, b, equal, mirrored, false);
}

WGPURenderPipeline box_gpu_forward_pipeline_tested(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal,
    bool mirrored,
    bool portal)
{
    box_gpu_batch_t *r = box_gpu_batch_get(gpu, b);
    box_gpu_batch_pipelines_t *p = r ? &r->pipelines : NULL;
    WGPURenderPipeline result = NULL;
    box_gpu_forward_state_t state;
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    if (box_gpu_terrain_unshaded(gpu, b)) {
        goto done;
    }

    if (p && p->format == format && p->forward[equal][mirrored][portal]) {
        result = p->forward[equal][mirrored][portal];
        goto done;
    }

    if (!box_gpu_forward_state(gpu, b, format, equal, mirrored, &state)) {
        goto done;
    }

    state.portal = portal;
    key = box_gpu_forward_key(&state);
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (!e) {
        shader = box_gpu_shader_get(gpu, b->pipeline);
        if (!shader) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, box_gpu_forward_create(gpu, shader, &state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
    if (p && result && result == box_gpu_pipeline_render(e)) {
        if (p->format != format) {
            ecs_os_memset(p->forward, 0, ECS_SIZEOF(p->forward));
            ecs_os_memset(p->pooled, 0, ECS_SIZEOF(p->pooled));
            p->format = format;
        }

        p->forward[equal][mirrored][portal] = result;
    }

done:
    return result;
}

bool box_gpu_forward_writes_depth(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool equal)
{
    box_gpu_forward_state_t state;

    return box_gpu_forward_state(gpu, b, BOX_GPU_HDR_FORMAT, equal, false, &state) &&
        box_gpu_forward_state_writes(&state);
}

WGPURenderPipeline box_gpu_terrain_bake_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    const box_gpu_layout_t *layout)
{
    WGPURenderPipeline result = NULL;
    bool layers = box_gpu_layered(b);
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    int32_t i;
    if (!box_render_is_terrain(b->pipeline) || !box_gpu_texture_blends(b) ||
        !b->surface || !layout)
    {
        goto done;
    }

    key = box_gpu_forward_key(&(box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
        .terrain = true,
        .depth = BOX_GPU_DEPTH_PREPASS,
        .texture_blend = true,
        .surface = true,
        .layers = layers,
        .terrain_bake = true
    });
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (e) {
        goto found;
    }

    shader = box_gpu_shader_get(gpu, b->pipeline);
    if (!shader) {
        goto done;
    }

    WGPUColorTargetState targets[BOX_GPU_TERRAIN_BAKE_LAYERS];
    for (i = 0; i < BOX_GPU_TERRAIN_BAKE_LAYERS; i ++) {
        targets[i] = (WGPUColorTargetState){
            .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
            .writeMask = WGPUColorWriteMask_All
        };
    }

    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = "fs_terrain_bake", .length = WGPU_STRLEN },
        .targetCount = BOX_GPU_TERRAIN_BAKE_LAYERS,
        .targets = targets
    };
    WGPURenderPipelineDescriptor desc = {
        .vertex = {
            .module = shader,
            .entryPoint = { .data = "vs_terrain_bake", .length = WGPU_STRLEN }
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };

    e = box_gpu_forward_add(gpu, key, box_gpu_render_pipeline_hold(gpu, &desc, layout));
found:
    result = box_gpu_forward_settle(gpu, key, e);
done:
    return result;
}

WGPURenderPipeline box_gpu_terrain_page_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    const box_gpu_layout_t *layout,
    int32_t kind)
{
    static const char *vertices[3] = { "vs_terrain_page", "vs_terrain_fill", "vs_terrain" };
    static const char *fragments[3] = {
        "fs_terrain_page", "fs_terrain_wind", "fs_terrain_feedback" };
    WGPURenderPipeline result = NULL;
    WGPUTextureFormat formats[BOX_GPU_TERRAIN_PAGE_LAYERS];
    uint32_t targets_count = BOX_GPU_TERRAIN_PAGE_LAYERS, i;
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    if (!box_render_is_terrain(b->pipeline) || !box_gpu_texture_blends(b) ||
        !b->surface || !layout || kind < 0 || kind > BoxGpuTerrainPassFeedback)
    {
        goto done;
    }

    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        formats[i] = box_gpu_terrain_page_format(BOX_RENDER_CODEC_NONE, i);
    }

    if (kind != BoxGpuTerrainPassPage) {
        formats[0] = kind == BoxGpuTerrainPassWind
            ? BOX_GPU_TERRAIN_WIND_FORMAT : BOX_GPU_TERRAIN_FEEDBACK_FORMAT;
        targets_count = 1;
    }

    key = box_gpu_forward_key(&(box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = formats[0],
        .terrain = true,
        .depth = BOX_GPU_DEPTH_PREPASS,
        .texture_blend = true,
        .surface = true,
        .layers = box_gpu_layered(b),
        .terrain_page = true
    });
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (e) {
        goto found;
    }

    shader = box_gpu_shader_get(gpu, b->pipeline);
    if (!shader) {
        goto done;
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    WGPUColorTargetState targets[BOX_GPU_TERRAIN_PAGE_LAYERS];
    for (i = 0; i < targets_count; i ++) {
        targets[i] = (WGPUColorTargetState){
            .format = formats[i],
            .writeMask = kind == BoxGpuTerrainPassFeedback
                ? WGPUColorWriteMask_None : WGPUColorWriteMask_All
        };
    }

    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = fragments[kind], .length = WGPU_STRLEN },
        .targetCount = targets_count,
        .targets = targets
    };
    WGPURenderPipelineDescriptor desc = {
        .vertex = {
            .module = shader,
            .entryPoint = { .data = vertices[kind], .length = WGPU_STRLEN },
            .bufferCount = kind == BoxGpuTerrainPassFeedback ? 2u : 0u,
            .buffers = buffers
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };

    e = box_gpu_forward_add(gpu, key, box_gpu_render_pipeline_hold(gpu, &desc, layout));
found:
    result = box_gpu_forward_settle(gpu, key, e);
done:
    return result;
}

/** Get the depth prepass pipeline of a batch the prepass draws, created on first use in the
 * forward cache from the mesh shader of the batch, so a recompiled or released mesh shader
 * empties it too.
 *
 * @param gpu The backend
 * @param b The batch, box_gpu_prepass_draws
 * @param count Format of the overdraw count target, Undefined for a depth only prepass
 * @param test BOX_GPU_PREPASS_* value
 * @return The pipeline, NULL without a mesh shader
 */
WGPURenderPipeline box_gpu_prepass_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    uint32_t test)
{
    box_gpu_batch_t *r = count == WGPUTextureFormat_Undefined
        ? box_gpu_batch_get(gpu, b) : NULL;
    WGPURenderPipeline result = r ? r->pipelines.prepass[test] : NULL;
    box_gpu_forward_state_t state;
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    if (result) {
        goto done;
    }

    box_gpu_prepass_state(gpu, b, count, &state);
    state.portal = test != BOX_GPU_PREPASS_PLAIN;
    state.cut = test == BOX_GPU_PREPASS_CUT;
    key = box_gpu_forward_key(&state);
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (!e) {
        shader = box_gpu_shader_get(gpu, b->depth);
        if (!shader) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, box_gpu_prepass_create(gpu, shader, &state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
    if (r && result && result == box_gpu_pipeline_render(e)) {
        r->pipelines.prepass[test] = result;
    }

done:
    return result;
}

bool box_gpu_poolable(
    box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    box_gpu_forward_state_t state = {0};
    bool result = false;
    if (b->view != -1 || b->blend != Opaque || b->transmissive || b->impostor ||
        !box_render_is_mesh(b->pipeline) || box_render_is_terrain(b->pipeline))
    {
        goto done;
    }

    box_gpu_mesh_state(gpu, b, &state);
    result = !state.impostor && !state.transmissive;
done:
    return result;
}

/** Get the pipeline of a state from the forward cache, creating it on first use.
 *
 * @param gpu The backend
 * @param state The state
 * @param shader Shader handle of its module
 * @param prepass Whether it is a depth prepass pipeline
 * @param settled Receives whether it is the pipeline of the current module, not one kept while
 * that one is created
 * @return The pipeline, NULL until it exists
 */
static WGPURenderPipeline box_gpu_forward_cached(
    box_gpu_t *gpu,
    const box_gpu_forward_state_t *state,
    uint32_t shader,
    bool prepass,
    bool *settled)
{
    uint64_t key = box_gpu_forward_key(state);
    WGPURenderPipeline result = NULL;
    box_gpu_pipeline_t *e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (!e) {
        WGPUShaderModule module = box_gpu_shader_get(gpu, shader);
        if (!module) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, prepass ? box_gpu_prepass_create(gpu, module, state)
            : box_gpu_forward_create(gpu, module, state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
    *settled = result && result == box_gpu_pipeline_render(e);
done:
    return result;
}

WGPURenderPipeline box_gpu_forward_pipeline_pooled(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal,
    bool portal)
{
    box_gpu_batch_t *r = box_gpu_batch_get(gpu, b);
    box_gpu_batch_pipelines_t *p = r && r->pipelines.format == format ? &r->pipelines : NULL;
    WGPURenderPipeline result = p ? p->pooled[equal][portal] : NULL;
    box_gpu_forward_state_t state;
    bool settled = false;
    if (!result && box_gpu_poolable(gpu, b) &&
        box_gpu_forward_state(gpu, b, format, equal, false, &state))
    {
        state.pooled = 1;
        state.portal = portal;
        result = box_gpu_forward_cached(gpu, &state, b->pipeline, false, &settled);
        if (p && settled) {
            p->pooled[equal][portal] = result;
        }
    }

    return result;
}

WGPURenderPipeline box_gpu_prepass_pipeline_pooled(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    uint32_t test)
{
    box_gpu_batch_t *r = count == WGPUTextureFormat_Undefined
        ? box_gpu_batch_get(gpu, b) : NULL;
    WGPURenderPipeline result = r ? r->pipelines.prepass_pooled[test] : NULL;
    box_gpu_forward_state_t state;
    bool settled = false;
    if (!result && box_gpu_poolable(gpu, b)) {
        box_gpu_prepass_state(gpu, b, count, &state);
        state.pooled = 1;
        state.portal = test != BOX_GPU_PREPASS_PLAIN;
        state.cut = test == BOX_GPU_PREPASS_CUT;
        result = box_gpu_forward_cached(gpu, &state, b->depth, true, &settled);
        if (r && settled) {
            r->pipelines.prepass_pooled[test] = result;
        }
    }

    return result;
}

WGPURenderPipeline box_gpu_probe_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b)
{
    box_gpu_forward_state_t state;
    box_gpu_prepass_state(gpu, b, format, &state);
    state.depth = BOX_GPU_DEPTH_PROBE;
    bool settled;

    return box_gpu_forward_cached(gpu, &state, b->depth, true, &settled);
}

WGPURenderPipeline box_gpu_outline_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool front)
{
    WGPURenderPipeline result = NULL;
    box_gpu_forward_state_t state;
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    box_gpu_prepass_state(gpu, b, BOX_GPU_OUTLINE_FORMAT, &state);
    state.depth = front ? BOX_GPU_DEPTH_MASK_FRONT : BOX_GPU_DEPTH_MASK;
    key = box_gpu_forward_key(&state);
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (!e) {
        shader = box_gpu_shader_get(gpu, b->depth);
        if (!shader) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, box_gpu_prepass_create(gpu, shader, &state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
done:
    return result;
}

/** Request the pipelines of the mesh shaders of the scene of a view, so they compile when the
 * view first renders and not when a shape first draws with them: the forward pipeline of each,
 * and for the opaque ones of a view with a depth prepass the Equal one and the prepass one.
 *
 * @param gpu The backend
 * @param format The format of the color target of the view
 * @param v The view
 * @param prepass Whether the view draws a depth prepass, so the opaque draws test Equal
 */
void box_gpu_draw_prewarm(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    bool prepass)
{
    int32_t i;
    bool outline = v->outline.width > 0.0f;
    uint32_t test = v->outer ? BOX_GPU_PREPASS_CUT : BOX_GPU_PREPASS_PLAIN;
    for (i = 0; i < v->shader_count; i ++) {
        const box_render_mesh_shader_t *m = &v->shaders[i];
        uint64_t key = ((uint64_t)m->shader << 52) | ((uint64_t)m->features << 20) |
            ((uint64_t)m->blend << 14) | ((uint64_t)format << 1) | (uint64_t)prepass |
            ((uint64_t)outline << 63) | ((uint64_t)(v->outer != 0) << 62);
        bool transmissive = m->features & BOX_RENDER_FEATURE_TRANSMISSIVE;
        bool water = m->features & BOX_RENDER_FEATURE_WATER;
        if (ecs_map_get(&gpu->forward_prewarmed, key)) {
            continue;
        }

        WGPUShaderModule shader = box_gpu_shader_get(gpu, m->shader);
        if (!shader) {
            continue;
        }

        ecs_map_insert(&gpu->forward_prewarmed, key, 1);
        box_render_batch_t b = {
            .view = -1,
            .scene = v->scene,
            .pipeline = m->shader,
            .depth = m->depth,
            .features = (v->scene_features & BOX_RENDER_FEATURE_SCENE) | m->features,
            .blend = transmissive ? AlphaBlend : m->blend,
            .back_face = m->features & BOX_RENDER_FEATURE_DOUBLE_SIDED
                ? BackFacePlain : BackFaceCull,
            .cutout = (m->features & BOX_RENDER_FEATURE_ALPHA_CUTOUT) && !transmissive,
            .texture_blend = (m->features & BOX_RENDER_FEATURE_TEXTURE_BLEND) != 0,
            .texture_layers = (m->features & BOX_RENDER_FEATURE_TEXTURE_LAYERS) != 0,
            .transmissive = transmissive,
            .water = water
        };
        box_gpu_forward_pipeline(gpu, format, &b, false);
        WGPUShaderModule depth = box_gpu_shader_get(gpu, m->depth);
        box_gpu_layout_use_t use = {0};
        const char *mask = b.features & BOX_RENDER_FEATURE_IMPOSTORS
            ? "fs_impostor_mask" : "fs_mask";
        if (outline && box_gpu_shader_use(gpu, depth,
            (WGPUStringView){ mask, WGPU_STRLEN }, &use))
        {
            box_gpu_outline_pipeline(gpu, &b, false);
            box_gpu_outline_pipeline(gpu, &b, true);
        }

        if (b.blend == Opaque) {
            if (box_gpu_shader_use(gpu, shader, (WGPUStringView){ "vs_pool", WGPU_STRLEN },
                &use))
            {
                box_gpu_forward_pipeline_pooled(gpu, format, &b, prepass, false);
            }

            if (prepass) {
                box_gpu_forward_pipeline(gpu, format, &b, true);
                bool pool = box_gpu_shader_use(gpu, depth,
                    (WGPUStringView){ "vs_depth_pool", WGPU_STRLEN }, &use);
                bool cutout = b.cutout;
                bool range = (b.features & BOX_RENDER_FEATURE_DRAW_RANGE) != 0;
                bool clip = cutout && !(b.features & BOX_RENDER_FEATURE_IMPOSTORS);
                int32_t states = clip ? 3 : cutout || range ? 2 : 1;
                for (int32_t j = 0; j < states; j ++) {
                    b.clip_only = j == 2;
                    b.cutout = cutout && j != 0;
                    b.range[1] = range && j != 0 ? 1.0f : 0.0f;
                    box_gpu_prepass_pipeline(gpu, &b, WGPUTextureFormat_Undefined, test);
                    if (pool) {
                        box_gpu_prepass_pipeline_pooled(gpu, &b, WGPUTextureFormat_Undefined,
                            test);
                    }
                }
            }
        }
    }
}

#endif
