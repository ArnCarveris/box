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

/** Set the overrides of the scene features of a mesh pipeline.
 *
 * @param overrides The overrides that are true (box_render_mesh_overrides)
 * @param out Receives BOX_RENDER_MESH_OVERRIDES constants, the first
 * BOX_RENDER_MESH_OVERRIDES_PLAIN those of the mesh shader
 */
static void box_gpu_feature_constants(
    uint32_t overrides,
    WGPUConstantEntry *out)
{
    int32_t i;
    for (i = 0; i < BOX_RENDER_MESH_OVERRIDES; i ++) {
        out[i] = (WGPUConstantEntry){
            .key = { .data = box_render_mesh_override_key(i), .length = WGPU_STRLEN },
            .value = overrides & (1u << i) ? 1.0 : 0.0
        };
    }
}

/** Fill the override constants of the fragment stage of the terrain shader: those of the mesh
 * shader and material_triplanar.
 *
 * @param overrides The overrides that are true (box_render_mesh_overrides)
 * @param out Receives the constants, at least BOX_RENDER_MESH_OVERRIDES_PLAIN + 1
 * @return The number of constants
 */
static size_t box_gpu_terrain_constants(
    uint32_t overrides,
    WGPUConstantEntry *out)
{
    WGPUConstantEntry all[BOX_RENDER_MESH_OVERRIDES];
    box_gpu_feature_constants(overrides, all);
    ecs_os_memcpy_n(out, all, WGPUConstantEntry, BOX_RENDER_MESH_OVERRIDES_PLAIN);
    out[BOX_RENDER_MESH_OVERRIDES_PLAIN] = all[12];

    return BOX_RENDER_MESH_OVERRIDES_PLAIN + 1;
}

/** The depth and stencil state of a forward pipeline.
 *
 * @param blend The blend mode; only opaque pipelines write depth
 * @param shape2d Whether the pipeline draws 2D shapes, which pass on equal depth
 * @param equal Whether the pipeline draws after a depth prepass, which passes on equal depth only
 * @param transmissive Whether the pipeline draws transmissive surfaces, which write no depth
 * @param water Whether the pipeline draws water, which only draws where the stencil is dry
 * @param portal Whether the pipeline draws only where the stencil holds the portal region of
 * the reference (box_gpu_portal_stencil_test); water also only where it is dry
 * @return The depth and stencil state
 */
static WGPUDepthStencilState box_gpu_forward_depth(
    uint32_t blend,
    bool shape2d,
    bool equal,
    bool transmissive,
    bool water,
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
        .depthWriteEnabled = blend == Opaque && !equal && !transmissive
            ? WGPUOptionalBool_True : WGPUOptionalBool_False,
        .depthCompare = compare,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };

    if (water) {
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
        depth.stencilReadMask = water
            ? BOX_RENDER_STENCIL_REGION | BOX_RENDER_STENCIL_DRY : BOX_RENDER_STENCIL_REGION;
        depth.stencilWriteMask = 0;
    }

    return depth;
}

/** Append the material_emissive_map and material_orm_map constants of the fragment stage of the
 * mesh shaders, which skip the samples of the maps a batch does not bind.
 *
 * @param emissive_map Whether the batch binds an emissive map
 * @param orm_map Whether the batch binds an ORM map
 * @param out The constants, with room for two more
 * @param count The number of constants in out
 * @return The number of constants with the two appended
 */
static size_t box_gpu_map_constants(
    bool emissive_map,
    bool orm_map,
    WGPUConstantEntry *out,
    size_t count)
{
    out[count] = (WGPUConstantEntry){
        .key = { .data = "material_emissive_map", .length = WGPU_STRLEN },
        .value = emissive_map ? 1.0 : 0.0
    };
    out[count + 1] = (WGPUConstantEntry){
        .key = { .data = "material_orm_map", .length = WGPU_STRLEN },
        .value = orm_map ? 1.0 : 0.0
    };

    return count + 2;
}

/** Depth state of a pipeline of the forward cache */
typedef enum box_gpu_depth_mode_t {
    BOX_GPU_DEPTH_GREATER,          /**< Forward, compare Greater, opaque draws write depth */
    BOX_GPU_DEPTH_EQUAL,            /**< Forward after a depth prepass, compare Equal */
    BOX_GPU_DEPTH_PREPASS,          /**< Depth prepass, no color target */
    BOX_GPU_DEPTH_COUNT             /**< Depth prepass counting the overdraw of a view */
} box_gpu_depth_mode_t;

/** The state a forward, depth prepass or terrain bake pipeline is created for, with the
 * exclusions between its variants applied (box_gpu_forward_state). Distinct states are distinct
 * pipelines; box_gpu_forward_key packs it into the key of the forward cache. */
typedef struct box_gpu_forward_state_t {
    uint64_t shader : 11;           /**< Shader handle */
    uint64_t format : 12;           /**< Format of the color target, Undefined for a depth
                                     *   prepass, the count format for an overdraw count, the
                                     *   bake format for a terrain bake */
    uint64_t features : 15;         /**< BOX_RENDER_OVERRIDE_SCENE overrides of the mesh shaders
                                     *   (box_render_mesh_overrides) */
    uint64_t depth : 2;             /**< box_gpu_depth_mode_t */
    uint64_t blend : 4;             /**< BlendMode, Opaque writes depth and does not blend */
    uint64_t cull : 1;              /**< The back faces are culled (BackFaceCull) */
    uint64_t cutout : 1;            /**< The fragment stage of a mesh shader alpha tests */
    uint64_t transmissive : 1;      /**< The fragments of a mesh shader sample the opaque
                                     *   snapshot: no blending, no depth writes */
    uint64_t water : 1;             /**< The transmissive fragments of the extended mesh shader
                                     *   are of Water shapes (the water override) */
    uint64_t distortion : 1;        /**< The transmissive fragments of the extended mesh shader
                                     *   offset the snapshot (the material_distortion override) */
    uint64_t texture_blend : 1;     /**< The fragments blend the layers of a TextureBlend with
                                     *   the blend group (blend_mesh_layout) */
    uint64_t surface : 1;           /**< The instances are parametric surfaces (vs_surface) */
    uint64_t mirrored : 1;          /**< The front faces wind clockwise, for a planar
                                     *   reflection */
    uint64_t wind : 1;              /**< The vertex stage moves the vertices by their WindSway
                                     *   (the material_wind override) */
    uint64_t layers : 1;            /**< The batch has TextureLayers: the layers module of the
                                     *   shader, applied unless transmissive without water, or
                                     *   for a depth prepass the layers layouts */
    uint64_t data : 1;              /**< The vertex stage reads the per vertex data stream
                                     *   (box_gpu_vertex_data) */
    uint64_t range : 1;             /**< The instances dither their DrawRange (the draw_range
                                     *   override) */
    uint64_t impostor : 1;          /**< The instances are impostor cards (the _impostor entry
                                     *   points), opaque and not culled */
    uint64_t emissive_map : 1;      /**< The fragment stage samples the emissive map
                                     *   (material_emissive_map), set where it has no constant */
    uint64_t orm_map : 1;           /**< The fragment stage samples the ORM map
                                     *   (material_orm_map), set where it has no constant */
    uint64_t box_shadow : 1;        /**< The fragments of the 2D shape shader are shadows
                                     *   (fs_shadow) */
    uint64_t slice : 1;             /**< The 2D shapes are Rects with an ImageSlice (fs_slice) */
    uint64_t polygon : 1;           /**< The 2D shapes are polygons (Polygon2D) */
    uint64_t terrain_bake : 1;      /**< The pipeline bakes the layers of terrain tiles
                                     *   (box_gpu_terrain_bake_pipeline) */
    uint64_t portal : 1;            /**< The fragments draw only where the stencil holds the
                                     *   portal region of the reference
                                     *   (box_gpu_portal_stencil_test) */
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
        ((uint64_t)s->features << 25) | ((uint64_t)s->depth << 23) |
        ((uint64_t)s->blend << 19) | ((uint64_t)s->cull << 18) | ((uint64_t)s->cutout << 17) |
        ((uint64_t)s->transmissive << 16) | ((uint64_t)s->water << 15) |
        ((uint64_t)s->distortion << 14) | ((uint64_t)s->texture_blend << 13) |
        ((uint64_t)s->surface << 12) | ((uint64_t)s->mirrored << 11) |
        ((uint64_t)s->wind << 10) | ((uint64_t)s->layers << 9) | ((uint64_t)s->data << 8) |
        ((uint64_t)s->range << 7) | ((uint64_t)s->impostor << 6) |
        ((uint64_t)s->emissive_map << 5) | ((uint64_t)s->orm_map << 4) |
        ((uint64_t)s->box_shadow << 3) | ((uint64_t)s->slice << 2) |
        ((uint64_t)s->polygon << 1) | (uint64_t)s->terrain_bake | ((uint64_t)s->portal << 63);
}

/** Fill the state of the forward pipeline of a batch, applying the exclusions between the
 * variants once.
 *
 * The 2D shape shader blends its edges in the opaque pass too and is never alpha tested,
 * transmissive, layered or Equal. Water and distortion need the transmissive extended mesh
 * shader.
 *
 * A transmissive pipeline does not alpha test and does not draw after the prepass. Impostor
 * cards read the per vertex data and are not culled.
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
    bool mesh = box_render_is_mesh(b->pipeline);
    bool extended = b->pipeline == BOX_RENDER_SHADER_MESH_EXTENDED;
    bool terrain = b->pipeline == BOX_RENDER_SHADER_TERRAIN;
    bool layered = box_gpu_layered(b);
    bool transmissive = b->transmissive && !shape2d;
    bool water = b->water && transmissive && extended;
    bool texture_blend = box_gpu_texture_blends(b) && !water && !shape2d;
    bool impostor = b->impostor && b->pipeline == BOX_RENDER_SHADER_MESH && !layered;
    bool maps = !mesh || impostor || terrain;
    bool box_shadow = shape2d && b->box_shadow;
    bool slice = shape2d && b->slice && !box_shadow;
    bool result = b->blend <= Max;
    if (!result) {
        goto done;
    }

    ecs_assert(b->pipeline < (1u << 11), ECS_INTERNAL_ERROR, NULL);
    ecs_assert((uint32_t)format < (1u << 12), ECS_INTERNAL_ERROR, NULL);
    equal = equal && box_gpu_prepass_draws(b) && !transmissive;
    *out = (box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = format,
        .features = box_render_mesh_overrides(b->pipeline, b->features, false, false) &
            BOX_RENDER_OVERRIDE_SCENE,
        .depth = equal ? BOX_GPU_DEPTH_EQUAL : BOX_GPU_DEPTH_GREATER,
        .blend = b->blend,
        .cull = b->back_face == BackFaceCull && !impostor,
        .cutout = mesh && b->cutout && !transmissive && !equal,
        .transmissive = transmissive,
        .water = water,
        .distortion = transmissive && extended && (b->features & BOX_RENDER_FEATURE_DISTORTION),
        .texture_blend = texture_blend,
        .surface = mesh && b->surface,
        .mirrored = mirrored,
        .wind = mesh && b->wind,
        .layers = layered,
        .data = !terrain && (impostor || (mesh && box_gpu_vertex_data(gpu, b))),
        .range = mesh && box_render_batch_ranged(b),
        .impostor = impostor,
        .emissive_map = maps || b->textures[1],
        .orm_map = maps || texture_blend || b->textures[2],
        .box_shadow = box_shadow,
        .slice = slice,
        .polygon = shape2d && b->polygon && !slice
    };
done:
    return result;
}

/** Create the forward pipeline of a state. The 2D shape shader draws over equal depths and lifts
 * the depth of a fragment by the rank of its instance, so coplanar shapes draw in order.
 *
 * With an Equal depth test only the vertex stage of a mesh pipeline gets the draw_range
 * override: the test already rejects what the prepass dithered out, and a fragment stage that
 * can discard loses early depth.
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
    bool extended = s->shader == BOX_RENDER_SHADER_MESH_EXTENDED;
    bool terrain = s->shader == BOX_RENDER_SHADER_TERRAIN;
    bool mesh = box_render_is_mesh((uint32_t)s->shader);
    bool equal = s->depth == BOX_GPU_DEPTH_EQUAL;
    bool layers = s->layers && !shape2d && (s->water || !s->transmissive);
    const char *entry = s->box_shadow ? (s->polygon ? "fs_shadow_polygon" : "fs_shadow") :
        s->polygon ? "fs_polygon" : s->slice ? "fs_slice" : s->cutout ? "fs_cutout" : "fs";
    if (s->texture_blend) {
        entry = s->cutout ? "fs_blend_cutout" : "fs_blend";
    }

    if (layers) {
        entry = s->texture_blend
            ? (s->cutout ? "fs_blend_cutout_layers" : "fs_blend_layers")
            : (s->cutout ? "fs_cutout_layers" : "fs_layers");
        entry = s->water ? "fs_water_layers" : entry;
    }

    if (s->impostor) {
        entry = equal ? "fs_impostor_equal" : "fs_impostor";
    }

    if (terrain) {
        entry = s->texture_blend ? "fs_terrain" : "fs_terrain_plain";
    }

    WGPUBlendState blend_state;
    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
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
    uint32_t overrides = (uint32_t)s->features |
        (s->water ? BOX_RENDER_OVERRIDE_WATER : 0u) |
        (s->distortion ? BOX_RENDER_OVERRIDE_DISTORTION : 0u);
    WGPUConstantEntry vertex_constants[BOX_GPU_MESH_VERTEX_CONSTANTS];
    size_t vertex_count = box_gpu_mesh_vertex_constants(overrides,
        extended ? BOX_GPU_MESH_VERTEX_SCENE : BOX_GPU_MESH_VERTEX_PLAIN, s->wind, s->range,
        vertex_constants);
    WGPUConstantEntry constants[BOX_RENDER_MESH_OVERRIDES + 3];
    box_gpu_feature_constants(overrides |
        (s->transmissive && extended ? BOX_RENDER_OVERRIDE_TRANSMISSIVE : 0u), constants);
    size_t fragment_count = shape2d ? 1 : extended ? BOX_RENDER_MESH_OVERRIDES :
        mesh ? BOX_RENDER_MESH_OVERRIDES_PLAIN : 0;
    if (terrain) {
        fragment_count = box_gpu_terrain_constants((uint32_t)s->features, constants);
    }

    if (s->range && !equal) {
        constants[fragment_count ++] = box_gpu_draw_range;
    }

    if (mesh && !terrain && !s->impostor) {
        fragment_count = box_gpu_map_constants(s->emissive_map, s->orm_map, constants,
            fragment_count);
    }

    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = entry, .length = WGPU_STRLEN },
        .constantCount = fragment_count,
        .constants = shape2d ? &constant : mesh ? constants : NULL,
        .targetCount = 1,
        .targets = &target
    };
    WGPUDepthStencilState depth = box_gpu_forward_depth(blend, shape2d, equal, s->transmissive,
        s->water, s->portal);
    WGPURenderPipelineDescriptor desc = {
        .layout = layers ? box_gpu_layer_pipeline_layout(gpu, s->texture_blend)
            : s->texture_blend ? gpu->blend_mesh_layout : gpu->mesh_layout,
        .vertex = {
            .module = shader,
            .entryPoint = {
                .data = terrain ? "vs_terrain" : s->impostor ? "vs_impostor" : s->surface
                    ? (s->data ? "vs_surface_data" : "vs_surface")
                    : (s->data ? "vs_data" : "vs"),
                .length = WGPU_STRLEN
            },
            .constantCount = shape2d ? 1 : mesh ? vertex_count : 0,
            .constants = shape2d ? &vertex_constant : mesh ? vertex_constants : NULL,
            .bufferCount = s->data ? 3 : 2,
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

    return box_gpu_render_pipeline_hold(gpu, &desc);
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
    bool layers = box_gpu_layered(b);
    bool impostor = b->impostor && b->pipeline == BOX_RENDER_SHADER_MESH && !layers;
    bool terrain = b->pipeline == BOX_RENDER_SHADER_TERRAIN;
    ecs_assert(b->pipeline < (1u << 11), ECS_INTERNAL_ERROR, NULL);
    ecs_assert((uint32_t)count < (1u << 12), ECS_INTERNAL_ERROR, NULL);
    *out = (box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = count,
        .depth = count != WGPUTextureFormat_Undefined
            ? BOX_GPU_DEPTH_COUNT : BOX_GPU_DEPTH_PREPASS,
        .blend = Opaque,
        .cull = b->back_face == BackFaceCull && !impostor,
        .cutout = b->cutout,
        .texture_blend = box_gpu_texture_blends(b),
        .surface = b->surface,
        .wind = b->wind,
        .layers = layers,
        .data = !terrain && (impostor ||
            ((b->cutout || b->wind) && box_gpu_vertex_data(gpu, b))),
        .range = box_render_batch_ranged(b),
        .impostor = impostor,
        .emissive_map = true,
        .orm_map = true
    };
}

/** Create a depth prepass pipeline of a state. It has no color target, writes the depth with
 * compare Greater as an unlit view does, and has the layout of the forward pass.
 *
 * fs_depth writes nothing, fs_depth_cutout and fs_depth_cutout_blend discard as fs_cutout and
 * fs_blend_cutout do, fs_depth_range dithers a DrawRange and the fs_count entry points count the
 * fragments; impostor cards write the depth of their plane where they cover.
 *
 * @param gpu The backend
 * @param shader The module of the mesh shader of the batch
 * @param s The state (box_gpu_prepass_state)
 * @return The held request of the pipeline
 */
static box_gpu_pipeline_t* box_gpu_prepass_create(
    box_gpu_t *gpu,
    WGPUShaderModule shader,
    const box_gpu_forward_state_t *s)
{
    WGPUConstantEntry vertex_constants[BOX_GPU_MESH_VERTEX_CONSTANTS];
    size_t vertex_count = box_gpu_mesh_vertex_constants(0, 0, s->wind, s->range,
        vertex_constants);
    bool counts = s->depth == BOX_GPU_DEPTH_COUNT;
    const char *entry = !s->cutout && s->range
        ? (counts ? "fs_count_range" : "fs_depth_range")
        : !s->cutout ? (counts ? "fs_count" : "fs_depth")
        : s->texture_blend ? (counts ? "fs_count_cutout_blend" : "fs_depth_cutout_blend")
        : (counts ? "fs_count_cutout" : "fs_depth_cutout");
    const char *vertex = s->cutout ? (s->surface ? "vs_cutout_surface" : "vs_cutout")
        : (s->surface ? "vs_depth_surface" : "vs_depth");
    if (s->data) {
        vertex = s->cutout ? (s->surface ? "vs_cutout_surface_data" : "vs_cutout_data")
            : (s->surface ? "vs_depth_surface_data" : "vs_depth_data");
    }

    if (s->impostor) {
        vertex = "vs_impostor";
        entry = counts ? "fs_impostor_count" : "fs_impostor_depth";
    }

    if (s->shader == BOX_RENDER_SHADER_TERRAIN) {
        vertex = "vs_terrain_depth";
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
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
    WGPUColorTargetState target = {
        .format = (WGPUTextureFormat)s->format,
        .blend = &add,
        .writeMask = WGPUColorWriteMask_All
    };
    WGPUFragmentState fragment = {
        .module = shader,
        .entryPoint = { .data = entry, .length = WGPU_STRLEN },
        .constantCount = s->range ? 1 : 0,
        .constants = s->range ? &box_gpu_draw_range : NULL,
        .targetCount = counts ? 1 : 0,
        .targets = counts ? &target : NULL
    };
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = WGPUOptionalBool_True,
        .depthCompare = WGPUCompareFunction_Greater,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };
    if (s->portal) {
        depth.stencilFront = box_gpu_portal_stencil_face();
        depth.stencilBack = box_gpu_portal_stencil_face();
        depth.stencilReadMask = BOX_RENDER_STENCIL_REGION;
        depth.stencilWriteMask = 0;
    }

    WGPURenderPipelineDescriptor desc = {
        .layout = s->layers ? box_gpu_layer_pipeline_layout(gpu, s->texture_blend)
            : s->texture_blend ? gpu->blend_mesh_layout : gpu->mesh_layout,
        .vertex = {
            .module = shader,
            .entryPoint = { .data = vertex, .length = WGPU_STRLEN },
            .constantCount = vertex_count,
            .constants = vertex_count ? vertex_constants : NULL,
            .bufferCount = s->data ? 3 : 2,
            .buffers = buffers
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = s->cull ? WGPUCullMode_Back : WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };

    return box_gpu_render_pipeline_hold(gpu, &desc);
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
        shader = box_gpu_shader_get(gpu,
            state.layers ? box_render_mesh_layers(b->pipeline) : b->pipeline);
        if (!shader) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, box_gpu_forward_create(gpu, shader, &state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
    if (p && result && result == box_gpu_pipeline_render(e)) {
        if (p->format != format) {
            ecs_os_memset(p->forward, 0, ECS_SIZEOF(p->forward));
            p->format = format;
        }

        p->forward[equal][mirrored][portal] = result;
    }

done:
    return result;
}

WGPURenderPipeline box_gpu_terrain_bake_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUPipelineLayout layout)
{
    WGPURenderPipeline result = NULL;
    uint32_t features = box_render_mesh_overrides(b->pipeline, b->features, false, false) &
        BOX_RENDER_OVERRIDE_SCENE;
    bool layers = box_gpu_layered(b);
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    int32_t i;
    if (b->pipeline != BOX_RENDER_SHADER_TERRAIN || !box_gpu_texture_blends(b) ||
        !b->surface || !layout)
    {
        goto done;
    }

    key = box_gpu_forward_key(&(box_gpu_forward_state_t){
        .shader = b->pipeline,
        .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
        .features = features,
        .depth = BOX_GPU_DEPTH_PREPASS,
        .texture_blend = true,
        .surface = true,
        .layers = layers,
        .emissive_map = true,
        .orm_map = true,
        .terrain_bake = true
    });
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (e) {
        goto found;
    }

    shader = box_gpu_shader_get(gpu, layers ? box_render_mesh_layers(b->pipeline) : b->pipeline);
    if (!shader) {
        goto done;
    }

    WGPUVertexBufferLayout buffers[3];
    box_gpu_mesh_vertex_layout(buffers);
    WGPUConstantEntry vertex_constants[BOX_GPU_MESH_VERTEX_CONSTANTS];
    size_t vertex_count = box_gpu_mesh_vertex_constants(features, BOX_GPU_MESH_VERTEX_SCENE,
        false, false, vertex_constants);

    WGPUConstantEntry constants[BOX_RENDER_MESH_OVERRIDES_PLAIN + 1];
    size_t constant_count = box_gpu_terrain_constants(features, constants);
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
        .constantCount = constant_count,
        .constants = constants,
        .targetCount = BOX_GPU_TERRAIN_BAKE_LAYERS,
        .targets = targets
    };
    WGPURenderPipelineDescriptor desc = {
        .layout = layout,
        .vertex = {
            .module = shader,
            .entryPoint = { .data = "vs_terrain_bake", .length = WGPU_STRLEN },
            .constantCount = vertex_count,
            .constants = vertex_constants,
            .bufferCount = 2,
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

    e = box_gpu_forward_add(gpu, key, box_gpu_render_pipeline_hold(gpu, &desc));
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
 * @param portal Whether it draws only where the stencil holds the portal region of the
 * reference (box_gpu_portal_stencil_test)
 * @return The pipeline, NULL without a mesh shader
 */
WGPURenderPipeline box_gpu_prepass_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    bool portal)
{
    box_gpu_batch_t *r = count == WGPUTextureFormat_Undefined
        ? box_gpu_batch_get(gpu, b) : NULL;
    WGPURenderPipeline result = r ? r->pipelines.prepass[portal] : NULL;
    box_gpu_forward_state_t state;
    box_gpu_pipeline_t *e;
    WGPUShaderModule shader;
    uint64_t key;
    if (result) {
        goto done;
    }

    box_gpu_prepass_state(gpu, b, count, &state);
    state.portal = portal;
    key = box_gpu_forward_key(&state);
    e = ecs_map_get_deref(&gpu->forward, box_gpu_pipeline_t, key);
    if (!e) {
        shader = box_gpu_shader_get(gpu, b->pipeline);
        if (!shader) {
            goto done;
        }

        e = box_gpu_forward_add(gpu, key, box_gpu_prepass_create(gpu, shader, &state));
    }

    result = box_gpu_forward_settle(gpu, key, e);
    if (r && result && result == box_gpu_pipeline_render(e)) {
        r->pipelines.prepass[portal] = result;
    }

done:
    return result;
}

/** Request the pipelines of the mesh shaders a view draws its alpha tested, blended and material
 * feature shapes with, so they compile before the first shape needs them; other blend modes
 * than AlphaBlend and the parametric surfaces compile on first use.
 *
 * Those are the alpha tested, TextureBlend and alpha blended ones of the mesh shader, and the
 * opaque, alpha tested, alpha blended and transmissive ones of the extended mesh shader, of both
 * back face modes with the depth states of the view, each when its scene enables it.
 *
 * Scene.water adds the culled water pipeline of the extended mesh shader (and its layers variant
 * with Scene.texture_layers), Scene.distortion the transmissive ones without Scene.transmission,
 * Scene.wind and Scene.texture_layers the opaque and alpha tested wind and layers mesh pipelines.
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
    const uint32_t shading = BOX_RENDER_FEATURE_MATERIALS &
        ~(BOX_RENDER_FEATURE_TEXTURE_BLEND | BOX_RENDER_FEATURE_TRANSMISSION |
            BOX_RENDER_FEATURE_DISTORTION);
    uint32_t f = v->scene_features;
    uint64_t key = ((uint64_t)f << 32) | ((uint64_t)format << 1) | (uint64_t)prepass;
    int32_t face, kind;
    if (ecs_map_get(&gpu->forward_prewarmed, key)) {
        goto done;
    }

    ecs_map_insert(&gpu->forward_prewarmed, key, 1);
    for (face = 0; face < 2; face ++) {
        for (kind = 0; kind < 8; kind ++) {
            bool extended = kind >= 2 && kind != 4 && kind != 5;
            box_render_batch_t b = {
                .view = -1,
                .scene = v->scene,
                .pipeline = extended
                    ? BOX_RENDER_SHADER_MESH_EXTENDED : BOX_RENDER_SHADER_MESH,
                .features = f,
                .blend = kind == 1 || kind == 6 || kind == 7 ? AlphaBlend : Opaque,
                .back_face = face ? BackFacePlain : BackFaceCull,
                .cutout = kind == 0 || kind == 3 || kind == 5,
                .texture_blend = kind == 4 || kind == 5,
                .transmissive = kind == 7
            };
            if ((b.cutout && !(f & BOX_RENDER_FEATURE_ALPHA_CUTOUT)) ||
                (b.texture_blend && !(f & BOX_RENDER_FEATURE_TEXTURE_BLEND)) ||
                ((kind == 1 || kind == 6) && !(f & BOX_RENDER_FEATURE_BLEND_MODES)) ||
                (b.transmissive &&
                    !(f & (BOX_RENDER_FEATURE_TRANSMISSION | BOX_RENDER_FEATURE_DISTORTION))) ||
                (extended && !b.transmissive && !(f & shading)))
            {
                continue;
            }

            box_gpu_forward_pipeline(gpu, format, &b, false);
            if (prepass && b.blend == Opaque) {
                box_gpu_forward_pipeline(gpu, format, &b, true);
                box_gpu_prepass_pipeline(gpu, &b, WGPUTextureFormat_Undefined, false);
            }
        }
    }

    for (face = 0; (f & BOX_RENDER_FEATURE_WIND) && face < 2; face ++) {
        for (kind = 0; kind < 2; kind ++) {
            box_render_batch_t b = {
                .view = -1,
                .scene = v->scene,
                .pipeline = BOX_RENDER_SHADER_MESH,
                .features = f,
                .blend = Opaque,
                .back_face = face ? BackFacePlain : BackFaceCull,
                .cutout = kind == 1,
                .wind = true
            };
            if (b.cutout && !(f & BOX_RENDER_FEATURE_ALPHA_CUTOUT)) {
                continue;
            }

            box_gpu_forward_pipeline(gpu, format, &b, false);
            if (prepass) {
                box_gpu_forward_pipeline(gpu, format, &b, true);
                box_gpu_prepass_pipeline(gpu, &b, WGPUTextureFormat_Undefined, false);
            }
        }
    }

    for (face = 0; (f & BOX_RENDER_FEATURE_TEXTURE_LAYERS) && face < 2; face ++) {
        for (kind = 0; kind < 2; kind ++) {
            box_render_batch_t b = {
                .view = -1,
                .scene = v->scene,
                .pipeline = BOX_RENDER_SHADER_MESH,
                .features = f,
                .blend = Opaque,
                .back_face = face ? BackFacePlain : BackFaceCull,
                .cutout = kind == 1,
                .texture_layers = true
            };
            if (b.cutout && !(f & BOX_RENDER_FEATURE_ALPHA_CUTOUT)) {
                continue;
            }

            box_gpu_forward_pipeline(gpu, format, &b, false);
            if (prepass) {
                box_gpu_forward_pipeline(gpu, format, &b, true);
                box_gpu_prepass_pipeline(gpu, &b, WGPUTextureFormat_Undefined, false);
            }
        }
    }

    if (f & BOX_RENDER_FEATURE_WATER) {
        box_render_batch_t b = {
            .view = -1,
            .scene = v->scene,
            .pipeline = BOX_RENDER_SHADER_MESH_EXTENDED,
            .features = f,
            .blend = AlphaBlend,
            .back_face = BackFaceCull,
            .transmissive = true,
            .water = true
        };
        box_gpu_forward_pipeline(gpu, format, &b, false);
        if (f & BOX_RENDER_FEATURE_TEXTURE_LAYERS) {
            b.texture_layers = true;
            box_gpu_forward_pipeline(gpu, format, &b, false);
        }
    }

done:
    return;
}

#endif
