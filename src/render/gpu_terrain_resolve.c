/**
 * @file render/gpu_terrain_resolve.c
 * @brief The resolve of the terrain tiles with a biome on the webgpu backend: render passes of
 * etc/shaders/terrain_resolve.wgsl that fold the rule images of a tile by its stack into the
 * weights of the palette slices, pin the corners of its cells, choose four ids per cell and write
 * the weights of the texels of its cells, at its level and at the next coarser one, into its
 * cell of the control atlas of its grid mesh, the same algorithm as src/terrain/resolve.c.
 *
 * The deficit of each cell of the tiles a packet resolved is read back without waiting and the
 * cells above BOX_TERRAIN_DEFICIT are counted for TerrainStatus.over_budget.
 */

#include "gpu.h"
#include "packet_terrain.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "../terrain/terrain.h"

#ifdef BOX_RENDER_WGPU

/** Bytes between the parameters of two passes, a multiple of the uniform offset alignment */
#define BOX_GPU_RESOLVE_STRIDE (768u)

/** Bindings of the stack passes: the parameters, the weights continued and the rule images */
#define BOX_GPU_RESOLVE_STACK_BINDINGS (2 + BOX_TERRAIN_STACK_IMAGES)

/** Slices of the palette a stack pass writes, 16 bytes of an rgba32uint texel */
#define BOX_GPU_RESOLVE_GROUP (16u)

/** Most tiles a packet resolves, the rest wait for the next packets */
#define BOX_GPU_RESOLVE_TILES (24)

/** Most passes the resolves of a packet that does not spread its work over frames record before
 * the rest of its tiles wait for the next packets, under the command buffers a backend keeps */
#define BOX_GPU_RESOLVE_DRAWS (1024)

/** Tiles along a row of the deficit image of a packet */
#define BOX_GPU_RESOLVE_DEFICIT_COLUMNS (32u)

/** Rows of tiles of the deficit image of a packet */
#define BOX_GPU_RESOLVE_DEFICIT_ROWS (32u)

/** The pipelines of the resolve, the variants of its pipeline set */
typedef enum box_gpu_resolve_pass_t {
    BOX_GPU_RESOLVE_STACK,          /**< fs_stack */
    BOX_GPU_RESOLVE_PINS,           /**< fs_pins */
    BOX_GPU_RESOLVE_PALETTE,        /**< fs_palette */
    BOX_GPU_RESOLVE_WEIGHTS,        /**< fs_weights */
    BOX_GPU_RESOLVE_DEFICIT,        /**< fs_deficit */
    BOX_GPU_RESOLVE_PASSES          /**< Number of pipelines */
} box_gpu_resolve_pass_t;

/** The Resolve uniforms of terrain_resolve.wgsl */
typedef struct box_gpu_resolve_params_t {
    uint32_t geo[4];                /**< Texels of the window, intervals of a cell, cells, slices */
    uint32_t run[4];                /**< Layer written, ops, 1 to continue, fallback slice */
    uint32_t out[4];                /**< Corner of the rectangle written, images, 1 for the last */
    uint32_t pad[4];                /**< Zero */
    uint32_t ops[BOX_RENDER_TERRAIN_OPS]; /**< The ops of the pass, weights from its first image */
    uint32_t keep[BOX_RENDER_TERRAIN_AREAS][2]; /**< Slices kept below each area, a bit each */
} box_gpu_resolve_params_t;

_Static_assert(sizeof(box_gpu_resolve_params_t) <= BOX_GPU_RESOLVE_STRIDE,
    "Resolve of terrain_resolve.wgsl fits a stride");

/** A tile whose deficits a packet copies, at its index in the deficit image */
typedef struct box_gpu_resolve_entry_t {
    ecs_entity_t tile;              /**< Texture entity of the heights of the tile */
    uint32_t cells;                 /**< Cells along an edge of the tile */
} box_gpu_resolve_entry_t;

/** A readback of the resolve in flight */
typedef struct box_gpu_resolve_read_t {
    box_gpu_readback_t rb;          /**< The copy */
    uint32_t stride;                /**< Bytes of a row of the copy */
    uint32_t cells;                 /**< Texels across the region of a tile in the deficits */
    ecs_vec_t entries;              /**< box_gpu_resolve_entry_t of the deficits, empty for a
                                     *   control */
    box_render_terrain_control_read_t control; /**< The control, without texels */
} box_gpu_resolve_read_t;

/** The resolve state of the backend */
typedef struct box_gpu_terrain_resolve_t {
    WGPUBindGroupLayout stack_layout; /**< Bindings of fs_stack */
    WGPUBindGroupLayout cells_layout; /**< Bindings of the passes over corners, cells, texels */
    WGPUPipelineLayout stack_pipeline_layout; /**< Pipeline layout of fs_stack */
    WGPUPipelineLayout cells_pipeline_layout; /**< Pipeline layout of the other passes */
    box_gpu_pipeline_set_t pipelines; /**< A pipeline per box_gpu_resolve_pass_t */
    WGPUTexture states[2];          /**< The weights of the slices, rgba32uint, 4 layers, the
                                     *   one written and the one continued */
    WGPUTextureView state_arrays[2]; /**< Array views of the states */
    WGPUTextureView state_layers[2][4]; /**< Attachment view of each layer of the states */
    uint32_t texels;                /**< Texels across the states */
    WGPUTexture pins;               /**< Pin of each corner, r32uint */
    WGPUTextureView pins_view;      /**< View of the pins */
    WGPUTexture ids;                /**< Ids of each cell of the window, rgba8unorm */
    WGPUTextureView ids_view;       /**< View of the ids */
    uint32_t cells;                 /**< Cells across the pins and the ids */
    WGPUTexture deficits;           /**< Deficits of the cells of the tiles of a packet, r8unorm */
    WGPUTextureView deficits_view;  /**< View of the deficits */
    uint32_t deficit_cells;         /**< Cells across the region of a tile in deficits */
    WGPUBuffer params;              /**< Parameters of the passes of a packet */
    uint64_t params_size;           /**< Bytes of params */
    uint64_t params_used;           /**< Bytes the passes of the packet took */
    ecs_vec_t entries;              /**< box_gpu_resolve_entry_t, the tiles the packet resolved */
    ecs_vec_t reads;                /**< box_gpu_resolve_read_t*, readbacks in flight */
    ecs_vec_t wanted;               /**< uint32_t, slots whose control the tests want */
    uint32_t serial;                /**< Serial of the last resolve */
    int32_t resolved;               /**< Tiles the packet resolved */
    int32_t draws;                  /**< Passes the packet recorded */
    ecs_vec_t budgets;              /**< box_render_terrain_budget_t delivered, under the lock */
    ecs_vec_t requests;             /**< uint32_t, slots requested, under the lock */
    ecs_vec_t controls;             /**< box_render_terrain_control_read_t delivered, under the
                                     *   lock */
    ecs_vec_t resolves;             /**< box_render_terrain_resolve_t delivered, under the lock */
} box_gpu_terrain_resolve_t;

/** What a resolve of one level of a tile reads and writes */
typedef struct box_gpu_resolve_level_t {
    const box_render_terrain_stack_t *stack; /**< The stack */
    uint32_t count;                 /**< Rule images */
    uint32_t cells;                 /**< Cells along an edge of the tile at the level */
    uint32_t cell;                  /**< Intervals along an edge of a cell */
    uint32_t texels;                /**< Texels across the window */
    WGPUTextureView atlas;          /**< Attachment view of the control atlas */
    uint32_t weights[2];            /**< Corner of the weights in the atlas */
    uint32_t ids[2];                /**< Corner of the ids in the atlas */
    WGPUTexture atlas_texture;      /**< The control atlas */
    int32_t deficit;                /**< Index of the tile in the deficit image, -1 for none */
} box_gpu_resolve_level_t;

void box_gpu_terrain_control_layout(
    uint32_t cells,
    uint32_t cell,
    box_gpu_terrain_control_layout_t *out)
{
    uint32_t side = cell + 1u, coarse = cells / 2u;
    uint32_t ids = cells + coarse;
    out->coarse[0] = side * cells;
    out->coarse[1] = 0;
    out->ids[0] = side * cells;
    out->ids[1] = side * coarse;
    out->coarse_ids[0] = side * cells + cells;
    out->coarse_ids[1] = side * coarse;
    out->width = side * cells + (side * coarse > ids ? side * coarse : ids);
    out->height = side * cells > side * coarse + cells ? side * cells : side * coarse + cells;
}

void box_gpu_terrain_resolve_init(
    box_gpu_t *gpu)
{
    box_gpu_terrain_resolve_t *r = ecs_os_calloc_t(box_gpu_terrain_resolve_t);
    ecs_vec_init_t(NULL, &r->entries, box_gpu_resolve_entry_t, 0);
    ecs_vec_init_t(NULL, &r->reads, box_gpu_resolve_read_t*, 0);
    ecs_vec_init_t(NULL, &r->wanted, uint32_t, 0);
    ecs_vec_init_t(NULL, &r->budgets, box_render_terrain_budget_t, 0);
    ecs_vec_init_t(NULL, &r->requests, uint32_t, 0);
    ecs_vec_init_t(NULL, &r->controls, box_render_terrain_control_read_t, 0);
    ecs_vec_init_t(NULL, &r->resolves, box_render_terrain_resolve_t, 0);
    ecs_os_mutex_lock(gpu->lock);
    gpu->terrain->resolve = r;
    ecs_os_mutex_unlock(gpu->lock);
}

/** Get the resolve state of the backend with its layouts, made on first use.
 *
 * @param gpu The backend
 * @return The state
 */
static box_gpu_terrain_resolve_t* box_gpu_resolve_get(
    box_gpu_t *gpu)
{
    box_gpu_terrain_resolve_t *r = gpu->terrain->resolve;
    WGPUShaderStage f = WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry stack[BOX_GPU_RESOLVE_STACK_BINDINGS], cells[4];
    int32_t i;
    if (r->stack_layout) {
        goto done;
    }

    cells[0] = stack[0] = box_gpu_entry_dynamic(0, f, sizeof(box_gpu_resolve_params_t));
    cells[1] = stack[1] = box_gpu_entry_texture(1, f, WGPUTextureSampleType_Uint,
        WGPUTextureViewDimension_2DArray);
    cells[2] = box_gpu_entry_texture(2, f, WGPUTextureSampleType_Uint,
        WGPUTextureViewDimension_2D);
    cells[3] = box_gpu_entry_texture(3, f, WGPUTextureSampleType_UnfilterableFloat,
        WGPUTextureViewDimension_2D);
    for (i = 0; i < BOX_TERRAIN_STACK_IMAGES; i ++) {
        stack[2 + i] = box_gpu_entry_texture((uint32_t)(4 + i), f,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
    }

    r->stack_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = BOX_GPU_RESOLVE_STACK_BINDINGS,
        .entries = stack
    });
    r->cells_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = 4,
        .entries = cells
    });
    r->stack_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->stack_layout);
    r->cells_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->cells_layout);
done:
    return r;
}

/** Get the pipeline of a pass of the resolve.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param pass The pass
 * @return The pipeline, NULL while the shader or the pipeline does not exist
 */
static WGPURenderPipeline box_gpu_resolve_pipeline(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    box_gpu_resolve_pass_t pass)
{
    static const char *entries[BOX_GPU_RESOLVE_PASSES] = { "fs_stack", "fs_pins",
        "fs_palette", "fs_weights", "fs_deficit" };
    static const WGPUTextureFormat formats[BOX_GPU_RESOLVE_PASSES] = {
        WGPUTextureFormat_RGBA32Uint, WGPUTextureFormat_R32Uint, WGPUTextureFormat_RGBA8Unorm,
        WGPUTextureFormat_RGBA8Unorm, WGPUTextureFormat_R8Unorm };

    return box_gpu_pipeline_set_get(gpu, &r->pipelines, (uint32_t)pass, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_TERRAIN_RESOLVE,
        .layout = pass == BOX_GPU_RESOLVE_STACK
            ? r->stack_pipeline_layout : r->cells_pipeline_layout,
        .fragment = entries[pass],
        .format = formats[pass]
    });
}

/** Release the scratch images of the resolve.
 *
 * @param r The resolve state
 */
static void box_gpu_resolve_scratch_free(
    box_gpu_terrain_resolve_t *r)
{
    int32_t i, k;
    for (i = 0; i < 2; i ++) {
        for (k = 0; k < 4; k ++) {
            BOX_GPU_RELEASE(r->state_layers[i][k], wgpuTextureViewRelease);
        }

        BOX_GPU_RELEASE(r->state_arrays[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(r->states[i], wgpuTextureRelease);
    }

    BOX_GPU_RELEASE(r->pins_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->pins, wgpuTextureRelease);
    BOX_GPU_RELEASE(r->ids_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->ids, wgpuTextureRelease);
    BOX_GPU_RELEASE(r->deficits_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->deficits, wgpuTextureRelease);
    r->texels = 0;
    r->cells = 0;
    r->deficit_cells = 0;
}

/** Create a 2D image of the resolve.
 *
 * @param gpu The backend
 * @param width Width
 * @param height Height
 * @param layers Array layers
 * @param format Format
 * @param view Receives a view of the first layer, or of every layer for more than one
 * @return The image
 */
static WGPUTexture box_gpu_resolve_image(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    uint32_t layers,
    WGPUTextureFormat format,
    WGPUTextureView *view)
{
    WGPUTexture result = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment |
            WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, layers },
        .format = format,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    desc.format = format;
    desc.dimension = layers > 1 ? WGPUTextureViewDimension_2DArray : WGPUTextureViewDimension_2D;
    desc.mipLevelCount = 1;
    desc.arrayLayerCount = layers;
    *view = wgpuTextureCreateView(result, &desc);

    return result;
}

/** Make the scratch images of the resolve hold the windows of a tile of a number of cells.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param cells Cells along an edge of the tile
 * @param cell Intervals along an edge of a cell
 */
static void box_gpu_resolve_scratch(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    uint32_t cells,
    uint32_t cell)
{
    uint32_t texels = (uint32_t)box_terrain_resolve_texels((int32_t)cells, (int32_t)cell);
    int32_t i, k;
    if (r->states[0] && r->texels >= texels && r->cells >= cells + 3u &&
        r->deficit_cells >= cells)
    {
        goto done;
    }

    texels = texels > r->texels ? texels : r->texels;
    cells = cells > r->deficit_cells ? cells : r->deficit_cells;
    box_gpu_resolve_scratch_free(r);
    ecs_vec_clear(&r->entries);
    for (i = 0; i < 2; i ++) {
        r->states[i] = box_gpu_resolve_image(gpu, texels, texels, 4,
            WGPUTextureFormat_RGBA32Uint, &r->state_arrays[i]);
        for (k = 0; k < 4; k ++) {
            r->state_layers[i][k] = box_gpu_texture_level_view(r->states[i],
                WGPUTextureFormat_RGBA32Uint, 0, 1, (uint32_t)k);
        }
    }

    r->pins = box_gpu_resolve_image(gpu, cells + 3u, cells + 3u, 1,
        WGPUTextureFormat_R32Uint, &r->pins_view);
    r->ids = box_gpu_resolve_image(gpu, cells + 2u, cells + 2u, 1,
        WGPUTextureFormat_RGBA8Unorm, &r->ids_view);
    r->deficits = box_gpu_resolve_image(gpu, cells * BOX_GPU_RESOLVE_DEFICIT_COLUMNS,
        cells * BOX_GPU_RESOLVE_DEFICIT_ROWS, 1, WGPUTextureFormat_R8Unorm, &r->deficits_view);
    r->texels = texels;
    r->cells = cells + 3u;
    r->deficit_cells = cells;
done:
    return;
}

/** Take the parameters of a pass from the uniform buffer of the packet, made larger when it is
 * full; the passes recorded before keep the buffer they bound.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param params The parameters
 * @return Offset of the parameters in r->params
 */
static uint32_t box_gpu_resolve_params(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    const box_gpu_resolve_params_t *params)
{
    if (r->params_used + BOX_GPU_RESOLVE_STRIDE > r->params_size) {
        BOX_GPU_RELEASE(r->params, wgpuBufferRelease);
        r->params_size = r->params_size ? r->params_size * 2u : BOX_GPU_RESOLVE_STRIDE * 64u;
        r->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = r->params_size
        });
        r->params_used = 0;
    }

    uint32_t result = (uint32_t)r->params_used;
    box_gpu_queue_write_buffer(gpu->queue, r->params, result, params, sizeof(*params));
    r->params_used += BOX_GPU_RESOLVE_STRIDE;

    return result;
}

/** Record a pass of the resolve: a rectangle of its target drawn with a bind group.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param pipeline The pipeline
 * @param target The attachment view
 * @param group The bind group, released after
 * @param offset Offset of the parameters
 * @param rect Corner and size of the rectangle
 */
static void box_gpu_resolve_draw(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    WGPUTextureView target,
    WGPUBindGroup group,
    uint32_t offset,
    const uint32_t *rect)
{
    WGPURenderPassColorAttachment attachment = {
        .view = target,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, "terrain resolve");
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetViewport(pass, (float)rect[0], (float)rect[1], (float)rect[2],
        (float)rect[3], 0.0f, 1.0f);
    wgpuRenderPassEncoderSetScissorRect(pass, rect[0], rect[1], rect[2], rect[3]);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
    gpu->terrain->resolve->draws ++;
}

/** Create the bind group of a pass of the resolve.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param layout The layout, of the stack or of the other passes
 * @param state The weights continued or read
 * @param pins The pins, or the views of the rule images of a stack pass
 * @param ids The ids, unused by a stack pass
 * @return The group
 */
static WGPUBindGroup box_gpu_resolve_group(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    WGPUBindGroupLayout layout,
    WGPUTextureView state,
    const WGPUTextureView *pins,
    WGPUTextureView ids)
{
    WGPUBindGroupEntry entries[BOX_GPU_RESOLVE_STACK_BINDINGS];
    bool stack = layout == r->stack_layout;
    uint32_t i, count = stack ? BOX_GPU_RESOLVE_STACK_BINDINGS : 4u;
    entries[0] = (WGPUBindGroupEntry){
        .binding = 0,
        .buffer = r->params,
        .size = sizeof(box_gpu_resolve_params_t)
    };
    entries[1] = (WGPUBindGroupEntry){ .binding = 1, .textureView = state };
    for (i = 2; i < count; i ++) {
        entries[i] = (WGPUBindGroupEntry){
            .binding = stack ? i + 2u : i,
            .textureView = stack ? pins[i - 2u] : (i == 2u ? pins[0] : ids)
        };
    }

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layout,
        .entryCount = count,
        .entries = entries
    });
}

/** Record the stack passes of a level: each pass folds the ops of up to 14 rule images into the
 * weights of the pass before, a draw per layer of 16 slices.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param encoder The encoder
 * @param pipeline The fs_stack pipeline
 * @param lv The level
 * @param views 2D views of the rule images of the level
 * @param blank View the bindings without a rule image bind
 * @return The state that holds the weights
 */
static int32_t box_gpu_resolve_stack(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    const box_gpu_resolve_level_t *lv,
    const WGPUTextureView *views,
    WGPUTextureView blank)
{
    const box_render_terrain_stack_t *st = lv->stack;
    uint32_t images = BOX_TERRAIN_STACK_IMAGES;
    uint32_t passes = st->passes, layers, p, g, k;
    uint32_t rect[4] = { 0, 0, lv->texels, lv->texels };
    WGPUTextureView bound[BOX_TERRAIN_STACK_IMAGES];
    int32_t src = 0;
    passes = passes < 1u ? 1u : passes > BOX_RENDER_TERRAIN_PASSES
        ? BOX_RENDER_TERRAIN_PASSES : passes;
    layers = (st->materials + BOX_GPU_RESOLVE_GROUP - 1u) / BOX_GPU_RESOLVE_GROUP;
    layers = layers < 1u ? 1u : layers > 4u ? 4u : layers;
    for (p = 0; p < passes; p ++) {
        box_gpu_resolve_params_t params = {
            .geo = { lv->texels, lv->cell, lv->cells, st->materials },
            .run = { 0, 0, p > 0, st->fallback },
            .out = { 0, 0, 0, p + 1u == passes }
        };
        uint32_t first = st->first[p], end = st->first[p + 1];
        end = end < lv->count ? end : lv->count;
        for (k = 0; k < images; k ++) {
            uint32_t image = first + k;
            bound[k] = image < end ? views[image] : blank;
            params.out[2] += image < end;
        }

        for (k = 0; k < st->count && k < BOX_RENDER_TERRAIN_OPS; k ++) {
            uint32_t op = st->ops[k], input = op & BOX_TERRAIN_OP_INPUT;
            if (input / 4u >= first && input / 4u < end) {
                params.ops[params.run[1] ++] = (op & ~BOX_TERRAIN_OP_INPUT) |
                    (input - first * 4u);
            }
        }

        ecs_os_memcpy(params.keep, st->keep, ECS_SIZEOF(params.keep));

        for (g = 0; g < layers; g ++) {
            params.run[0] = g;
            uint32_t offset = box_gpu_resolve_params(gpu, r, &params);
            WGPUBindGroup group = box_gpu_resolve_group(gpu, r, r->stack_layout,
                r->state_arrays[src], bound, NULL);
            box_gpu_resolve_draw(gpu, encoder, pipeline, r->state_layers[1 - src][g], group,
                offset, rect);
        }

        src = 1 - src;
    }

    return src;
}

/** Record the passes of a level after its stack: the pins, the ids, copied into the control
 * atlas, the weights of the texels of its cells and the deficits of its cells.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param encoder The encoder
 * @param pipelines The pipelines
 * @param lv The level
 * @param state The state that holds the weights
 */
static void box_gpu_resolve_cells(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline *pipelines,
    const box_gpu_resolve_level_t *lv,
    int32_t state)
{
    uint32_t n = lv->cells, side = lv->cell + 1u, stride = r->deficit_cells;
    box_gpu_resolve_params_t params = {
        .geo = { lv->texels, lv->cell, n, lv->stack->materials },
        .run = { 0, 0, 0, lv->stack->fallback }
    };
    WGPUTextureView pins_blank = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_R32Uint
    });
    WGPUTextureView ids_blank = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_RGBA8Unorm
    });
    WGPUTextureView view = r->state_arrays[state];
    uint32_t rect[4] = { 0, 0, n + 3u, n + 3u };
    uint32_t offset = box_gpu_resolve_params(gpu, r, &params);
    box_gpu_resolve_draw(gpu, encoder, pipelines[BOX_GPU_RESOLVE_PINS], r->pins_view,
        box_gpu_resolve_group(gpu, r, r->cells_layout, view, &pins_blank, ids_blank),
        offset, rect);
    rect[2] = rect[3] = n + 2u;
    box_gpu_resolve_draw(gpu, encoder, pipelines[BOX_GPU_RESOLVE_PALETTE], r->ids_view,
        box_gpu_resolve_group(gpu, r, r->cells_layout, view, &r->pins_view, ids_blank),
        offset, rect);
    box_gpu_encoder_copy_texture(encoder,
        &(WGPUTexelCopyTextureInfo){
            .texture = r->ids,
            .origin = { 1, 1, 0 },
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyTextureInfo){
            .texture = lv->atlas_texture,
            .origin = { lv->ids[0], lv->ids[1], 0 },
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUExtent3D){ n, n, 1 });
    params.out[0] = rect[0] = lv->weights[0];
    params.out[1] = rect[1] = lv->weights[1];
    rect[2] = rect[3] = side * n;
    offset = box_gpu_resolve_params(gpu, r, &params);
    box_gpu_resolve_draw(gpu, encoder, pipelines[BOX_GPU_RESOLVE_WEIGHTS], lv->atlas,
        box_gpu_resolve_group(gpu, r, r->cells_layout, view, &r->pins_view, r->ids_view),
        offset, rect);
    if (lv->deficit < 0) {
        goto done;
    }

    params.out[0] = rect[0] = ((uint32_t)lv->deficit % BOX_GPU_RESOLVE_DEFICIT_COLUMNS) * stride;
    params.out[1] = rect[1] = ((uint32_t)lv->deficit / BOX_GPU_RESOLVE_DEFICIT_COLUMNS) * stride;
    rect[2] = rect[3] = n;
    offset = box_gpu_resolve_params(gpu, r, &params);
    box_gpu_resolve_draw(gpu, encoder, pipelines[BOX_GPU_RESOLVE_DEFICIT], r->deficits_view,
        box_gpu_resolve_group(gpu, r, r->cells_layout, view, &r->pins_view, r->ids_view),
        offset, rect);
done:
    return;
}

/** Make the control atlas of a terrain grid mesh hold the cell of a slot: an atlas of twice the
 * rows, at least the row of the slot, of a new version that the blend groups bind again. The
 * cells resolved before are copied into it; for cells of another size it starts empty.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param slot The slot
 * @param cells Cells along an edge of a tile
 * @param cell Intervals along an edge of a cell
 */
static void box_gpu_resolve_atlas_grow(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    uint32_t slot,
    uint32_t cells,
    uint32_t cell)
{
    box_gpu_terrain_mesh_t *t = m->terrain;
    box_gpu_terrain_control_layout_t layout;
    uint32_t rows = 0, columns, kept = 0;
    box_gpu_terrain_control_layout(cells, cell, &layout);
    if (t->control.texture && t->control_cells == cells && t->control_cell == cell) {
        rows = t->control.rows;
    }

    if (rows && slot / t->control.columns < rows) {
        goto done;
    }

    if (!box_gpu_terrain_atlas_grow(gpu, slot, layout.width, layout.height,
        BOX_GPU_TERRAIN_MASK_COLUMNS, "controls", &columns, &rows))
    {
        goto done;
    }

    WGPUTexture texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment |
            WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { columns * layout.width, rows * layout.height, 1 },
        .format = WGPUTextureFormat_RGBA8Unorm,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    if (t->control.texture && t->control_cells == cells && t->control_cell == cell &&
        t->control.columns == columns)
    {
        kept = t->control.rows;
        box_gpu_encoder_copy_texture(box_gpu_frame_encoder(gpu),
            &(WGPUTexelCopyTextureInfo){
                .texture = t->control.texture,
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUTexelCopyTextureInfo){
                .texture = texture,
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUExtent3D){ columns * layout.width, kept * layout.height, 1 });
    }

    BOX_GPU_RELEASE(t->control.view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(t->control.texture, wgpuTextureRelease);
    t->control.texture = texture;
    t->control.view = wgpuTextureCreateView(texture, NULL);
    t->control.texels = layout.height;
    t->control.version = ++ gpu->texture_generation;
    t->control_cells = cells;
    t->control_cell = cell;
    uint64_t *keys = ecs_os_calloc_n(uint64_t, (int32_t)(columns * rows));
    uint64_t *reported = ecs_os_calloc_n(uint64_t, (int32_t)(columns * rows));
    uint32_t *serials = ecs_os_calloc_n(uint32_t, (int32_t)(columns * rows));
    if (kept) {
        ecs_os_memcpy_n(keys, t->control_keys, uint64_t, (int32_t)(columns * kept));
        ecs_os_memcpy_n(reported, t->control_reported, uint64_t, (int32_t)(columns * kept));
        ecs_os_memcpy_n(serials, t->control_serials, uint32_t, (int32_t)(columns * kept));
    }

    ecs_os_free(t->control_keys);
    ecs_os_free(t->control_reported);
    ecs_os_free(t->control_serials);
    t->control_keys = keys;
    t->control_reported = reported;
    t->control_serials = serials;
    t->control.columns = columns;
    t->control.rows = rows;
done:
    return;
}

/** Get the rule images of a level of a tile, each the size of the window of the level.
 *
 * @param gpu The backend
 * @param handles Handles of the rule images
 * @param count Rule images
 * @param texels Texels across the window
 * @param out Receives the images
 * @param key Receives the serials of the images, hashed into it
 * @return Whether every image exists with an image of the size of the window
 */
static bool box_gpu_resolve_rules(
    box_gpu_t *gpu,
    const uint32_t *handles,
    uint32_t count,
    uint32_t texels,
    box_gpu_texture_t **out,
    uint64_t *key)
{
    bool result = true;
    uint32_t i;
    for (i = 0; i < count && result; i ++) {
        uint32_t serial = box_gpu_texture_serial(gpu, handles[i]);
        out[i] = box_gpu_texture_get(gpu, handles[i]);
        result = serial && out[i] && out[i]->width == texels && out[i]->height == texels;
        *key = *key * 1099511628211ull ^ serial;
    }

    return result;
}

/** Record the copy of the cell of a slot of a control atlas for the tests that requested it.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param m The mesh
 * @param slot The slot
 */
static void box_gpu_resolve_control_copy(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    box_gpu_mesh_t *m,
    uint32_t slot)
{
    box_gpu_terrain_mesh_t *t = m->terrain;
    box_gpu_terrain_control_layout_t layout;
    uint32_t *wanted = ecs_vec_first_t(&r->wanted, uint32_t);
    int32_t i = 0, count = ecs_vec_count(&r->wanted);
    while (i < count && wanted[i] != slot) {
        i ++;
    }

    if (i == count) {
        goto done;
    }

    ecs_vec_remove_t(&r->wanted, uint32_t, i);
    box_gpu_terrain_control_layout(t->control_cells, t->control_cell, &layout);
    box_gpu_resolve_read_t *read = ecs_os_calloc_t(box_gpu_resolve_read_t);
    read->stride = (layout.width * 4u + BOX_GPU_ROW_ALIGN - 1u) & ~(BOX_GPU_ROW_ALIGN - 1u);
    read->control = (box_render_terrain_control_read_t){
        .slot = slot,
        .cells = (int32_t)t->control_cells,
        .cell = (int32_t)t->control_cell,
        .width = (int32_t)layout.width,
        .height = (int32_t)layout.height
    };
    box_gpu_readback_reserve(gpu, &read->rb, (uint64_t)read->stride * layout.height);
    box_gpu_encoder_copy_texture_to_buffer(box_gpu_frame_encoder(gpu),
        &(WGPUTexelCopyTextureInfo){
            .texture = t->control.texture,
            .origin = { (slot % t->control.columns) * layout.width,
                (slot / t->control.columns) * layout.height, 0 },
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyBufferInfo){
            .layout = { .bytesPerRow = read->stride, .rowsPerImage = layout.height },
            .buffer = read->rb.buffer
        },
        &(WGPUExtent3D){ layout.width, layout.height, 1 });
    box_gpu_readback_copied(&read->rb, (uint64_t)read->stride * layout.height, 0);
    ecs_vec_append_t(NULL, &r->reads, box_gpu_resolve_read_t*)[0] = read;
done:
    return;
}

/** Record the resolve of the levels of a tile into its cell of the control atlas.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param pipelines The pipelines
 * @param lv The levels
 * @param rules The rule images of both levels
 * @param levels Levels resolved: 2, or 1 for a tile without its coarse level
 */
static void box_gpu_resolve_record(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    WGPURenderPipeline *pipelines,
    box_gpu_resolve_level_t *lv,
    box_gpu_texture_t *rules[2][BOX_RENDER_TERRAIN_RULES],
    int32_t levels)
{
    WGPUCommandEncoder encoder = box_gpu_frame_encoder(gpu);
    WGPUTextureView views[BOX_RENDER_TERRAIN_RULES];
    WGPUTextureView blank = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_RGBA8Unorm
    });
    uint32_t i;
    int32_t k;
    for (k = 0; k < levels; k ++) {
        for (i = 0; i < lv[k].count; i ++) {
            box_gpu_texture_t *tex = rules[k][i];
            views[i] = box_gpu_texture_level_view(tex->texture, tex->format, 0, 1, tex->layer);
        }

        int32_t state = box_gpu_resolve_stack(gpu, r, encoder,
            pipelines[BOX_GPU_RESOLVE_STACK], &lv[k], views, blank);
        box_gpu_resolve_cells(gpu, r, encoder, pipelines, &lv[k], state);
        for (i = 0; i < lv[k].count; i ++) {
            wgpuTextureViewRelease(views[i]);
        }
    }
}

/** Hand the control of a tile to the main thread once per tile and revision of its slot.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param t The terrain of the mesh, NULL when the control cannot be resolved
 * @param h The tile
 */
static void box_gpu_resolve_report(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    box_gpu_terrain_mesh_t *t,
    const box_render_terrain_height_t *h)
{
    uint64_t mark = (h->tile * 1099511628211ull) ^ h->control;
    mark = mark ? mark : 1u;
    if (t && t->control_reported[h->slot] == mark) {
        goto done;
    }

    if (t) {
        t->control_reported[h->slot] = mark;
    }

    ecs_os_mutex_lock(gpu->lock);
    ecs_vec_append_t(NULL, &r->resolves, box_render_terrain_resolve_t)[0] =
        (box_render_terrain_resolve_t){ .tile = h->tile, .control = h->control };
    ecs_os_mutex_unlock(gpu->lock);
done:
    return;
}

bool box_gpu_terrain_resolve_tile(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    box_gpu_mesh_t *m,
    const box_render_terrain_height_t *h,
    bool grow)
{
    box_gpu_terrain_resolve_t *r = box_gpu_resolve_get(gpu);
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, h->texture);
    box_gpu_texture_t *rules[2][BOX_RENDER_TERRAIN_RULES];
    WGPURenderPipeline pipelines[BOX_GPU_RESOLVE_PASSES];
    box_gpu_terrain_control_layout_t layout;
    bool result = false;
    int32_t i, stacks = ecs_vec_count(&packet->terrain_stacks);
    if (!tex || !m->terrain || !h->stack || (int32_t)h->stack > stacks ||
        h->rule_count > BOX_RENDER_TERRAIN_RULES)
    {
        goto done;
    }

    const box_render_terrain_stack_t *st = ecs_vec_get_t(&packet->terrain_stacks,
        box_render_terrain_stack_t, (int32_t)h->stack - 1);
    uint32_t res = tex->width > 2u * BOX_TERRAIN_BORDER ? tex->width - 2u * BOX_TERRAIN_BORDER : 0u;
    uint32_t cell = res > 1u ? (uint32_t)box_terrain_cell_intervals((int32_t)res) : 0u;
    uint32_t cells = cell ? (res - 1u) / cell : 0u;
    if (cells < 2u) {
        result = !grow;
        if (result) {
            box_gpu_resolve_report(gpu, r, NULL, h);
        }

        goto done;
    }

    if (grow) {
        box_gpu_resolve_atlas_grow(gpu, m, h->slot, cells, cell);
        goto done;
    }

    box_gpu_terrain_mesh_t *t = m->terrain;
    if (!t->control.texture || t->control_cells != cells || t->control_cell != cell ||
        h->slot / t->control.columns >= t->control.rows)
    {
        goto done;
    }

    uint64_t key = ((uint64_t)st->hash << 32) | (cells << 8) | cell;
    uint32_t fine = (uint32_t)box_terrain_resolve_texels((int32_t)cells, (int32_t)cell);
    uint32_t coarse = (uint32_t)box_terrain_resolve_texels((int32_t)cells / 2, (int32_t)cell);
    int32_t levels = h->rule_count && !h->coarse_rules[0] ? 1 : 2;
    if (!box_gpu_resolve_rules(gpu, h->rules, h->rule_count, fine, rules[0], &key) ||
        (levels > 1 &&
            !box_gpu_resolve_rules(gpu, h->coarse_rules, h->rule_count, coarse, rules[1], &key)))
    {
        goto done;
    }

    key ^= (uint64_t)levels << 7;

    key = key ? key : 1u;
    result = t->control_keys[h->slot] == key;
    if (!result && (packet->spread ? r->resolved >= BOX_GPU_RESOLVE_TILES
        : r->draws >= BOX_GPU_RESOLVE_DRAWS))
    {
        goto done;
    }

    for (i = 0; i < BOX_GPU_RESOLVE_PASSES && !result; i ++) {
        pipelines[i] = box_gpu_resolve_pipeline(gpu, r, (box_gpu_resolve_pass_t)i);
        if (!pipelines[i]) {
            goto done;
        }
    }

    if (!result) {
        box_gpu_terrain_control_layout(cells, cell, &layout);
        uint32_t x = (h->slot % t->control.columns) * layout.width;
        uint32_t y = (h->slot / t->control.columns) * layout.height;
        box_gpu_resolve_scratch(gpu, r, cells, cell);
        int32_t deficit = ecs_vec_count(&r->entries);
        if (deficit < (int32_t)(BOX_GPU_RESOLVE_DEFICIT_COLUMNS * BOX_GPU_RESOLVE_DEFICIT_ROWS)) {
            ecs_vec_append_t(NULL, &r->entries, box_gpu_resolve_entry_t)[0] =
                (box_gpu_resolve_entry_t){ .tile = h->tile, .cells = cells };
        } else {
            deficit = -1;
        }

        box_gpu_resolve_level_t lv[2] = {
            { .stack = st, .count = h->rule_count, .cells = cells, .cell = cell,
              .texels = fine, .atlas = t->control.view, .atlas_texture = t->control.texture,
              .weights = { x, y },
              .ids = { x + layout.ids[0], y + layout.ids[1] }, .deficit = deficit },
            { .stack = st, .count = h->rule_count, .cells = cells / 2u, .cell = cell,
              .texels = coarse, .atlas = t->control.view, .atlas_texture = t->control.texture,
              .weights = { x + layout.coarse[0], y + layout.coarse[1] },
              .ids = { x + layout.coarse_ids[0], y + layout.coarse_ids[1] }, .deficit = -1 }
        };
        box_gpu_resolve_record(gpu, r, pipelines, lv, rules, levels);
        r->resolved ++;
        t->control_keys[h->slot] = key;
        t->control_serials[h->slot] = ++ r->serial ? r->serial : ++ r->serial;
        result = true;
    }

    box_gpu_resolve_report(gpu, r, t, h);
    box_gpu_resolve_control_copy(gpu, r, m, h->slot);
done:
    return result;
}

/** Count the cells over budget of the tiles of a deficit readback and hand them to the main
 * thread.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param read The readback
 * @param data Its mapped bytes
 */
static void box_gpu_resolve_deficits(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    const box_gpu_resolve_read_t *read,
    const uint8_t *data)
{
    const box_gpu_resolve_entry_t *entries = ecs_vec_first(&read->entries);
    int32_t i, count = ecs_vec_count(&read->entries);
    uint32_t x, z;
    ecs_os_mutex_lock(gpu->lock);
    for (i = 0; i < count; i ++) {
        uint32_t cx = ((uint32_t)i % BOX_GPU_RESOLVE_DEFICIT_COLUMNS) * read->cells;
        uint32_t cz = ((uint32_t)i / BOX_GPU_RESOLVE_DEFICIT_COLUMNS) * read->cells;
        int32_t over = 0;
        for (z = 0; z < entries[i].cells; z ++) {
            for (x = 0; x < entries[i].cells; x ++) {
                uint8_t d = data[(cz + z) * read->stride + cx + x];
                over += (float)d / 255.0f > BOX_TERRAIN_DEFICIT;
            }
        }

        ecs_vec_append_t(NULL, &r->budgets, box_render_terrain_budget_t)[0] =
            (box_render_terrain_budget_t){ .tile = entries[i].tile, .cells = over };
    }

    ecs_os_mutex_unlock(gpu->lock);
}

/** Hand a control readback to the main thread.
 *
 * @param gpu The backend
 * @param r The resolve state
 * @param read The readback
 * @param data Its mapped bytes
 */
static void box_gpu_resolve_control(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    const box_gpu_resolve_read_t *read,
    const uint8_t *data)
{
    box_render_terrain_control_read_t c = read->control;
    size_t row = (size_t)c.width * 4u;
    int32_t y;
    c.texels = ecs_os_malloc((ecs_size_t)(row * (size_t)c.height));
    for (y = 0; y < c.height; y ++) {
        ecs_os_memcpy(c.texels + row * (size_t)y, data + (size_t)read->stride * (size_t)y,
            (ecs_size_t)row);
    }

    ecs_os_mutex_lock(gpu->lock);
    ecs_vec_append_t(NULL, &r->controls, box_render_terrain_control_read_t)[0] = c;
    ecs_os_mutex_unlock(gpu->lock);
}

void box_gpu_terrain_resolve_begin(
    box_gpu_t *gpu)
{
    box_gpu_terrain_resolve_t *r = gpu->terrain->resolve;
    int32_t i, k;
    r->params_used = 0;
    r->resolved = 0;
    r->draws = 0;
    ecs_vec_clear(&r->entries);
    ecs_os_mutex_lock(gpu->lock);
    for (i = 0; i < ecs_vec_count(&r->requests); i ++) {
        ecs_vec_append_t(NULL, &r->wanted, uint32_t)[0] =
            ecs_vec_first_t(&r->requests, uint32_t)[i];
    }

    ecs_vec_clear(&r->requests);
    ecs_os_mutex_unlock(gpu->lock);
    if (ecs_vec_count(&r->wanted)) {
        gpu->terrain->tiles_dirty = true;
    }

    for (k = 0; k < ecs_vec_count(&r->reads); k ++) {
        box_gpu_resolve_read_t *read = ecs_vec_first_t(&r->reads, box_gpu_resolve_read_t*)[k];
        const uint8_t *data = box_gpu_readback_poll(gpu, &read->rb);
        if (data && ecs_vec_count(&read->entries)) {
            box_gpu_resolve_deficits(gpu, r, read, data);
        } else if (data) {
            box_gpu_resolve_control(gpu, r, read, data);
        }

        if (data || read->rb.state == BOX_GPU_READBACK_FREE) {
            box_gpu_readback_fini(&read->rb);
            ecs_vec_fini_t(NULL, &read->entries, box_gpu_resolve_entry_t);
            ecs_os_free(read);
            ecs_vec_remove_ordered_t(&r->reads, box_gpu_resolve_read_t*, k --);
        }
    }
}

void box_gpu_terrain_resolve_end(
    box_gpu_t *gpu)
{
    box_gpu_terrain_resolve_t *r = gpu->terrain->resolve;
    uint32_t count = (uint32_t)ecs_vec_count(&r->entries);
    if (!count) {
        goto done;
    }

    uint32_t columns = count < BOX_GPU_RESOLVE_DEFICIT_COLUMNS
        ? count : BOX_GPU_RESOLVE_DEFICIT_COLUMNS;
    uint32_t width = columns * r->deficit_cells;
    uint32_t height = (count + BOX_GPU_RESOLVE_DEFICIT_COLUMNS - 1u) /
        BOX_GPU_RESOLVE_DEFICIT_COLUMNS * r->deficit_cells;
    box_gpu_resolve_read_t *read = ecs_os_calloc_t(box_gpu_resolve_read_t);
    read->stride = (width + BOX_GPU_ROW_ALIGN - 1u) & ~(BOX_GPU_ROW_ALIGN - 1u);
    read->cells = r->deficit_cells;
    read->entries = ecs_vec_copy_t(NULL, &r->entries, box_gpu_resolve_entry_t);
    box_gpu_readback_reserve(gpu, &read->rb, (uint64_t)read->stride * height);
    box_gpu_encoder_copy_texture_to_buffer(box_gpu_frame_encoder(gpu),
        &(WGPUTexelCopyTextureInfo){
            .texture = r->deficits,
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyBufferInfo){
            .layout = { .bytesPerRow = read->stride, .rowsPerImage = height },
            .buffer = read->rb.buffer
        },
        &(WGPUExtent3D){ width, height, 1 });
    box_gpu_readback_copied(&read->rb, (uint64_t)read->stride * height, 0);
    ecs_vec_append_t(NULL, &r->reads, box_gpu_resolve_read_t*)[0] = read;
    ecs_vec_clear(&r->entries);
done:
    return;
}

void box_gpu_terrain_resolve_fini(
    box_gpu_t *gpu)
{
    box_gpu_terrain_resolve_t *r = gpu->terrain ? gpu->terrain->resolve : NULL;
    int32_t i;
    if (!r) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&r->reads); i ++) {
        box_gpu_resolve_read_t *read = ecs_vec_first_t(&r->reads, box_gpu_resolve_read_t*)[i];
        box_gpu_readback_fini(&read->rb);
        ecs_vec_fini_t(NULL, &read->entries, box_gpu_resolve_entry_t);
        ecs_os_free(read);
    }

    for (i = 0; i < ecs_vec_count(&r->controls); i ++) {
        ecs_os_free(ecs_vec_get_t(&r->controls, box_render_terrain_control_read_t, i)->texels);
    }

    box_gpu_resolve_scratch_free(r);
    box_gpu_pipeline_set_fini(&r->pipelines);
    BOX_GPU_RELEASE(r->params, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->stack_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(r->cells_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(r->stack_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(r->cells_layout, wgpuBindGroupLayoutRelease);
    ecs_vec_fini_t(NULL, &r->reads, box_gpu_resolve_read_t*);
    ecs_vec_fini_t(NULL, &r->entries, box_gpu_resolve_entry_t);
    ecs_vec_fini_t(NULL, &r->wanted, uint32_t);
    ecs_vec_fini_t(NULL, &r->budgets, box_render_terrain_budget_t);
    ecs_vec_fini_t(NULL, &r->requests, uint32_t);
    ecs_vec_fini_t(NULL, &r->controls, box_render_terrain_control_read_t);
    ecs_vec_fini_t(NULL, &r->resolves, box_render_terrain_resolve_t);
    ecs_os_mutex_lock(gpu->lock);
    gpu->terrain->resolve = NULL;
    ecs_os_mutex_unlock(gpu->lock);
    ecs_os_free(r);
done:
    return;
}

bool box_render_gpu_terrain_budgets(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu != NULL;
    ecs_vec_clear(out);
    if (!result) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_terrain_resolve_t *r = gpu->terrain ? gpu->terrain->resolve : NULL;
    int32_t count = r ? ecs_vec_count(&r->budgets) : 0;
    if (count) {
        ecs_vec_set_count_t(NULL, out, box_render_terrain_budget_t, count);
        ecs_os_memcpy_n(ecs_vec_first(out), ecs_vec_first(&r->budgets),
            box_render_terrain_budget_t, count);
        ecs_vec_clear(&r->budgets);
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

bool box_render_gpu_terrain_control_read(
    ecs_world_t *world,
    uint32_t slot)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu != NULL;
    if (!result) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_terrain_resolve_t *r = gpu->terrain ? gpu->terrain->resolve : NULL;
    if (r) {
        ecs_vec_append_t(NULL, &r->requests, uint32_t)[0] = slot;
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

bool box_render_gpu_terrain_control_reads(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu != NULL;
    ecs_vec_clear(out);
    if (!result) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_terrain_resolve_t *r = gpu->terrain ? gpu->terrain->resolve : NULL;
    int32_t count = r ? ecs_vec_count(&r->controls) : 0;
    if (count) {
        ecs_vec_set_count_t(NULL, out, box_render_terrain_control_read_t, count);
        ecs_os_memcpy_n(ecs_vec_first(out), ecs_vec_first(&r->controls),
            box_render_terrain_control_read_t, count);
        ecs_vec_clear(&r->controls);
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

bool box_render_gpu_terrain_resolves(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu != NULL;
    ecs_vec_clear(out);
    if (!result) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_terrain_resolve_t *r = gpu->terrain ? gpu->terrain->resolve : NULL;
    int32_t count = r ? ecs_vec_count(&r->resolves) : 0;
    if (count) {
        ecs_vec_set_count_t(NULL, out, box_render_terrain_resolve_t, count);
        ecs_os_memcpy_n(ecs_vec_first(out), ecs_vec_first(&r->resolves),
            box_render_terrain_resolve_t, count);
        ecs_vec_clear(&r->resolves);
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

#else

bool box_render_gpu_terrain_resolves(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    ecs_vec_clear(out);

    return false;
}

bool box_render_gpu_terrain_budgets(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    ecs_vec_clear(out);

    return false;
}

bool box_render_gpu_terrain_control_read(
    ecs_world_t *world,
    uint32_t slot)
{
    (void)world;
    (void)slot;

    return false;
}

bool box_render_gpu_terrain_control_reads(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    ecs_vec_clear(out);

    return false;
}

#endif
