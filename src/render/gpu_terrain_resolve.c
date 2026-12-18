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
#include "gpu_texture_graph.h"
#include "../terrain/terrain.h"

#ifdef BOX_RENDER_WGPU

/** Bindings of the stack passes: the parameters, the weights continued and the rule images */
#define BOX_GPU_RESOLVE_STACK_BINDINGS (2 + BOX_TERRAIN_STACK_IMAGES)

/** Most passes the resolves of a packet that does not spread its work over frames record before
 * the rest of its tiles wait for the next packets, under the command buffers a backend keeps */
#define BOX_GPU_RESOLVE_DRAWS (1024)

#define BOX_GPU_RESOLVE_BATCH (64u)
#define BOX_GPU_RESOLVE_WORDS (2u * 1024u * 1024u)
#define BOX_GPU_RESOLVE_CELLS (256u * 1024u)

/** Shader parameters for one terrain control window */
typedef struct box_gpu_resolve_window_t {
    uint32_t geo[4];            /**< Texels, cell size, count and material count */
    uint32_t offsets[4];        /**< Scratch offsets for intermediate results */
    uint32_t atlas[4];          /**< Atlas positions of weights and material ids */
    uint32_t run[4];            /**< Final pass, operation count, continuation and fallback */
    uint32_t ids[16];           /**< Packed palette ids for the material lanes */
} box_gpu_resolve_window_t;

/** Material stack and output window for a compute job */
typedef struct box_gpu_resolve_params_t {
    box_gpu_resolve_window_t job; /**< Output window and scratch layout */
    uint32_t ops[BOX_RENDER_TERRAIN_OPS]; /**< Encoded stack operations */
    uint32_t keep[BOX_RENDER_TERRAIN_AREAS][2]; /**< Masks of materials retained by each area */
} box_gpu_resolve_params_t;

_Static_assert(sizeof(box_gpu_resolve_window_t) == 128, "Window stride");
_Static_assert(sizeof(box_gpu_resolve_params_t) == 768, "Resolve stride");

/** Location of a tile in the control deficit readback */
typedef struct box_gpu_resolve_entry_t {
    ecs_entity_t tile;          /**< Terrain tile entity */
    uint32_t cells;             /**< Cells along one edge */
    uint32_t control;           /**< Control handle */
    uint32_t base;              /**< First cell in the readback */
} box_gpu_resolve_entry_t;

/** Pipelines, buffers and feedback for terrain control generation */
typedef struct box_gpu_terrain_resolve_t {
    WGPUBindGroupLayout stack_layout; /**< Bindings for material stack evaluation */
    WGPUBindGroupLayout cells_layout; /**< Bindings for cell resolution */
    WGPUPipelineLayout stack_pipeline_layout; /**< Pipeline layout of the stack pass */
    WGPUPipelineLayout cells_pipeline_layout; /**< Pipeline layout of the cell pass */
    box_gpu_compute_set_t pipelines; /**< Compute pipelines by entry point */
    box_gpu_resolve_window_t jobs[BOX_GPU_RESOLVE_BATCH]; /**< Windows awaiting dispatch */
    WGPUBuffer scratch;         /**< Temporary weights and pinned samples */
    WGPUBuffer deficits;        /**< Per cell weight deficits */
    WGPUTextureView atlas;      /**< Destination control atlas */
    uint32_t cells, count, words, deficit_cells; /**< Batch cell, job, scratch word and deficit
                                 *   counts */
    WGPUBuffer params;          /**< Parameter buffer */
    uint64_t params_size;       /**< Allocated bytes in the parameter buffer */
    uint64_t params_used;       /**< Parameter bytes written this frame */
    ecs_vec_t entries;          /**< Tile ranges for the next readback */
    ecs_vec_t reads;            /**< Readbacks in flight */
    ecs_vec_t wanted;           /**< Pending control handles to read */
    uint32_t serial;            /**< Sequence number of published controls */
    int32_t resolved;           /**< Tiles resolved in this packet */
    int32_t draws;              /**< Dispatches recorded in this packet */
    ecs_vec_t budgets;          /**< Completed deficit counts */
    ecs_vec_t requests;         /**< New requests for control data */
    ecs_vec_t controls;         /**< Completed control readbacks */
    ecs_vec_t resolves;         /**< Tiles whose control data is ready */
} box_gpu_terrain_resolve_t;

/** Layout of a terrain control level in the atlas */
typedef struct box_gpu_resolve_level_t {
    const box_render_terrain_stack_t *stack; /**< Material stack for the level */
    uint32_t cells;             /**< Cells along one edge */
    uint32_t cell;              /**< Texels along a cell edge */
    uint32_t texels;            /**< Texels along the level edge */
    WGPUTextureView atlas;      /**< Destination atlas view */
    uint32_t weights[2];        /**< Atlas origin of the weights */
    uint32_t ids[2];            /**< Atlas origin of the material ids */
    int32_t deficit;            /**< First deficit cell or a negative value to skip */
} box_gpu_resolve_level_t;

/** A readback of the resolve in flight */
typedef struct box_gpu_resolve_read_t {
    box_gpu_readback_t rb;          /**< The copy */
    uint32_t stride;                /**< Bytes of a row of the copy */
    ecs_vec_t entries;              /**< box_gpu_resolve_entry_t of the deficits, empty for a
                                     *   control */
    box_render_terrain_control_read_t control; /**< The control, without texels */
} box_gpu_resolve_read_t;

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

/** Check whether terrain resolve pipelines are ready.
 *
 * @param gpu GPU backend
 * @param r Terrain resolve state
 * @return Whether work can be submitted
 */
static bool box_gpu_resolve_ready(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r)
{
    WGPUShaderStage c = WGPUShaderStage_Compute;
    if (!r->stack_layout) {
        WGPUBindGroupLayoutEntry stack[BOX_GPU_RESOLVE_STACK_BINDINGS] = {
            box_gpu_entry_dynamic(0, c, sizeof(box_gpu_resolve_params_t)),
            box_gpu_entry_storage(1, c)
        };
        for (uint32_t i = 0; i < BOX_TERRAIN_STACK_IMAGES; i ++) {
            stack[2 + i] = box_gpu_entry_texture(4 + i, c,
                WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
        }

        WGPUBindGroupLayoutEntry cells[] = {
            box_gpu_entry_storage(1, c),
            box_gpu_entry_storage(2, c),
            box_gpu_entry_storage_texture(3, c, WGPUStorageTextureAccess_WriteOnly,
                WGPUTextureFormat_RGBA8Unorm, WGPUTextureViewDimension_2D),
            box_gpu_entry_readonly(18, c, sizeof(box_gpu_resolve_window_t))
        };
        r->stack_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_RESOLVE_STACK_BINDINGS, .entries = stack });
        r->cells_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = 4, .entries = cells });
        r->stack_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->stack_layout);
        r->cells_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->cells_layout);
        r->scratch = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .size = BOX_GPU_RESOLVE_WORDS * 4u, .usage = WGPUBufferUsage_Storage });
        r->deficits = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .size = BOX_GPU_RESOLVE_CELLS * 4u,
            .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc });
    }

    box_gpu_compute_entry_t set[] = {
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_pins" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_palette" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_weights" },
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack4" },
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack16" }
    };

    return box_gpu_compute_set_update(gpu, &r->pipelines, BOX_RENDER_SHADER_TERRAIN_RESOLVE,
        set, 6);
}

/** Upload terrain resolve data into the parameter buffer.
 *
 * @param gpu GPU backend
 * @param r Terrain resolve state
 * @param data Parameter bytes to upload
 * @param bytes Size of the upload in bytes
 * @return Buffer offset
 */
static uint32_t box_gpu_resolve_upload(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    const void *data,
    uint64_t bytes)
{
    uint64_t size = (bytes + 255u) & ~255ull;
    if (r->params_used + size > r->params_size) {
        BOX_GPU_RELEASE(r->params, wgpuBufferRelease);
        r->params_size = r->params_size ? r->params_size * 2u : 65536u;
        r->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
            .size = r->params_size });
        r->params_used = 0;
    }

    uint32_t offset = (uint32_t)r->params_used;
    box_gpu_queue_write_buffer(gpu->queue, r->params, offset, data, bytes);
    r->params_used += size;

    return offset;
}

/** Dispatch the accumulated terrain resolve jobs.
 *
 * @param gpu GPU backend
 * @param r Terrain resolve state
 */
static void box_gpu_resolve_flush(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r)
{
    if (!r->count) {
        goto done;
    }

    uint64_t size = r->count * sizeof(box_gpu_resolve_window_t);
    uint32_t offset = box_gpu_resolve_upload(gpu, r, r->jobs, size);
    WGPUBindGroupEntry bindings[] = {
        { .binding = 1, .buffer = r->scratch, .size = BOX_GPU_RESOLVE_WORDS * 4u },
        { .binding = 2, .buffer = r->deficits, .size = BOX_GPU_RESOLVE_CELLS * 4u },
        { .binding = 3, .textureView = r->atlas },
        { .binding = 18, .buffer = r->params, .offset = offset, .size = size }
    };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = r->cells_layout, .entryCount = 4, .entries = bindings });
    WGPUCommandEncoder encoder = box_gpu_frame_encoder(gpu);
    const char *labels[] = { "terrain pins", "terrain palette", "terrain weights" };
    uint32_t n = r->cells;
    uint32_t groups[] = { (n + 10u) / 8u, n + 2u, n };
    for (int i = r->words ? 0 : 2; i < 3; i ++) {
        WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, labels[i]);
        box_gpu_compute_bind_pipeline(pass, box_gpu_compute_set_pipeline(&r->pipelines, i + 1));
        box_gpu_compute_bind_group(pass, 0, group, 0, NULL);
        box_gpu_compute_dispatch(pass, groups[i], groups[i], r->count);
        box_gpu_compute_pass_end(pass);
        r->draws ++;
    }

    wgpuBindGroupRelease(group);
    r->count = r->words = r->cells = 0;
    r->atlas = NULL;
done:
    return;
}

/** Record a terrain level for the next compute dispatch.
 *
 * @param gpu GPU backend
 * @param r Terrain resolve state
 * @param lv Level to resolve
 * @param rules Texture inputs of the material stack
 */
static void box_gpu_resolve_record(
    box_gpu_t *gpu,
    box_gpu_terrain_resolve_t *r,
    const box_gpu_resolve_level_t *lv,
    box_gpu_texture_t **rules)
{
    const box_render_terrain_stack_t *st = lv->stack;
    uint32_t n = lv->cells;
    uint32_t weights = lv->texels * lv->texels * ((st->materials + 3u) / 4u);
    uint32_t pins = (n + 3u) * (n + 3u);
    uint32_t words = st->materials == 1 ? 0 : weights + pins + (n + 2u) * (n + 2u);
    if (r->count == BOX_GPU_RESOLVE_BATCH || r->words + words > BOX_GPU_RESOLVE_WORDS ||
        (r->count && r->atlas != lv->atlas))
    {
        box_gpu_resolve_flush(gpu, r);
    }

    box_gpu_resolve_window_t *job = &r->jobs[r->count ++];
    *job = (box_gpu_resolve_window_t){
        .geo = { lv->texels, lv->cell, n, st->materials },
        .offsets = { r->words, r->words + weights, r->words + weights + pins,
            (uint32_t)lv->deficit },
        .atlas = { lv->weights[0], lv->weights[1], lv->ids[0], lv->ids[1] },
        .run = { 0, 0, 0, st->fallback }
    };
    ecs_os_memcpy(job->ids, st->ids, ECS_SIZEOF(job->ids));
    r->words += words;
    box_terrain_work_t *work = &gpu->terrain->plan.work;
    if ((int32_t)r->words > work->peak_words) {
        work->peak_words = (int32_t)r->words;
    }

    r->atlas = lv->atlas;
    r->cells = n > r->cells ? n : r->cells;
    if (!words) {
        goto done;
    }

    WGPUTextureView blank = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_RGBA8Unorm });
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, box_gpu_frame_encoder(gpu),
        NULL, "terrain stack");
    int32_t pipeline = st->materials <= 4 ? 4 : st->materials <= 16 ? 5 : 0;
    box_gpu_compute_bind_pipeline(pass, box_gpu_compute_set_pipeline(&r->pipelines, pipeline));
    for (uint32_t p = 0; p < st->passes; p ++) {
        box_gpu_resolve_params_t params = { .job = *job };
        params.job.run[0] = p + 1u == st->passes;
        params.job.run[2] = p > 0;
        uint32_t first = st->first[p], end = st->first[p + 1];
        for (uint32_t k = 0; k < st->count; k ++) {
            uint32_t op = st->ops[k], input = op & BOX_TERRAIN_OP_INPUT;
            if (input / 4u >= first && input / 4u < end) {
                params.ops[params.job.run[1] ++] = op - first * 4u;
            }
        }

        ecs_os_memcpy(params.keep, st->keep, ECS_SIZEOF(params.keep));
        uint32_t offset = box_gpu_resolve_upload(gpu, r, &params, sizeof(params));
        WGPUBindGroupEntry bindings[BOX_GPU_RESOLVE_STACK_BINDINGS] = {
            { .binding = 0, .buffer = r->params, .size = sizeof(params) },
            { .binding = 1, .buffer = r->scratch, .size = BOX_GPU_RESOLVE_WORDS * 4u }
        };
        for (uint32_t i = 0; i < BOX_TERRAIN_STACK_IMAGES; i ++) {
            box_gpu_texture_t *tex = first + i < end ? rules[first + i] : NULL;
            bindings[i + 2u] = (WGPUBindGroupEntry){ .binding = i + 4u,
                .textureView = tex ? box_gpu_texture_level_view(tex->texture, tex->format,
                    0, 1, tex->layer) : blank };
        }

        WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = r->stack_layout, .entryCount = BOX_GPU_RESOLVE_STACK_BINDINGS,
            .entries = bindings });
        box_gpu_compute_bind_group(pass, 0, group, 1, &offset);
        uint32_t height = pipeline ? 8u : 4u;
        box_gpu_compute_dispatch(pass, (lv->texels + 7u) / 8u,
            (lv->texels + height - 1u) / height, 1);
        wgpuBindGroupRelease(group);
        for (uint32_t i = first; i < end; i ++) {
            wgpuTextureViewRelease(bindings[2u + i - first].textureView);
        }

        r->draws ++;
    }

    box_gpu_compute_pass_end(pass);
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
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding |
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
        result = serial && out[i] && out[i]->width == texels && out[i]->height == texels &&
            box_gpu_texture_graph_current(gpu, handles[i]);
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

    box_gpu_resolve_flush(gpu, r);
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
    box_gpu_terrain_resolve_t *r = gpu->terrain->resolve;
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, h->texture);
    box_gpu_texture_t *rules[2][BOX_RENDER_TERRAIN_RULES];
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
    if (st->materials > 1 &&
        (!box_gpu_resolve_rules(gpu, h->rules, h->rule_count, fine, rules[0], &key) ||
        (levels > 1 &&
            !box_gpu_resolve_rules(gpu, h->coarse_rules, h->rule_count, coarse, rules[1], &key))))
    {
        goto done;
    }

    key ^= (uint64_t)levels << 7;
    key = key * 1099511628211ull ^ h->tile;

    key = key ? key : 1u;
    result = t->control_keys[h->slot] == key;
    box_terrain_plan_t *plan = &gpu->terrain->plan;
    box_terrain_work_t *work = &plan->work;
    work->cached += result;
    uint32_t samples = fine * fine + (levels == 2 ? coarse * coarse : 0u);
    double units = box_terrain_units(samples, st->materials);
    double gpu_ms = box_terrain_control_ms(units, st->materials);
    double render_ms = plan->render_rate ? plan->render_rate : .03;
    bool fits = gpu_ms <= work->gpu_left && render_ms <= work->render_left;
    if (!result && (packet->spread ? r->resolved >= BOX_TERRAIN_REFRESH_TILES
        || (r->resolved >= plan->minimum && !fits) : r->draws >= BOX_GPU_RESOLVE_DRAWS))
    {
        goto done;
    }

    if (!result && (r->deficit_cells + cells * cells > BOX_GPU_RESOLVE_CELLS ||
        ecs_vec_count(&r->reads) >= 16 || !box_gpu_resolve_ready(gpu, r)))
    {
        goto done;
    }

    if (!result) {
        box_gpu_terrain_control_layout(cells, cell, &layout);
        uint32_t x = (h->slot % t->control.columns) * layout.width;
        uint32_t y = (h->slot / t->control.columns) * layout.height;
        int32_t deficit = (int32_t)r->deficit_cells;
        r->deficit_cells += cells * cells;
        ecs_vec_append_t(NULL, &r->entries, box_gpu_resolve_entry_t)[0] =
            (box_gpu_resolve_entry_t){ .tile = h->tile, .cells = cells,
                .control = h->control, .base = (uint32_t)deficit };
        box_gpu_resolve_level_t lv[2] = {
            { .stack = st, .cells = cells, .cell = cell,
              .texels = fine, .atlas = t->control.view,
              .weights = { x, y },
              .ids = { x + layout.ids[0], y + layout.ids[1] }, .deficit = deficit },
            { .stack = st, .cells = cells / 2u, .cell = cell,
              .texels = coarse, .atlas = t->control.view,
              .weights = { x + layout.coarse[0], y + layout.coarse[1] },
              .ids = { x + layout.coarse_ids[0], y + layout.coarse_ids[1] }, .deficit = -1 }
        };
        for (i = 0; i < levels; i ++) {
            box_gpu_resolve_record(gpu, r, &lv[i], rules[i]);
        }

        work->units += units;
        work->tiles ++;
        work->levels += levels;
        work->lanes += (int32_t)st->materials;
        work->cells += (int32_t)(cells * cells * (levels == 2 ? 5u : 4u) / 4u);
        work->samples += (int32_t)samples;
        work->render_left = fmax(0, work->render_left - render_ms);
        work->gpu_left = fmax(0, work->gpu_left - gpu_ms);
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
        int32_t over = 0;
        for (z = 0; z < entries[i].cells; z ++) {
            for (x = 0; x < entries[i].cells; x ++) {
                uint32_t d = ((const uint32_t*)data)[entries[i].base + z * entries[i].cells + x];
                over += (float)d / 255.0f > BOX_TERRAIN_DEFICIT;
            }
        }

        ecs_vec_append_t(NULL, &r->budgets, box_render_terrain_budget_t)[0] =
            (box_render_terrain_budget_t){ .tile = entries[i].tile, .cells = over,
                .control = entries[i].control };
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
    r->deficit_cells = 0;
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

    box_gpu_resolve_flush(gpu, r);
    uint64_t bytes = (uint64_t)r->deficit_cells * 4u;
    box_gpu_resolve_read_t *read = ecs_os_calloc_t(box_gpu_resolve_read_t);
    read->entries = ecs_vec_copy_t(NULL, &r->entries, box_gpu_resolve_entry_t);
    box_gpu_readback_reserve(gpu, &read->rb, bytes);
    box_gpu_encoder_copy_buffer(box_gpu_frame_encoder(gpu), r->deficits, 0,
        read->rb.buffer, 0, bytes);
    box_gpu_readback_copied(&read->rb, bytes, 0);
    ecs_vec_append_t(NULL, &r->reads, box_gpu_resolve_read_t*)[0] = read;
    ecs_vec_clear(&r->entries);
done:
    gpu->terrain->plan.work.readbacks = ecs_vec_count(&r->reads);
    gpu->terrain->plan.work.dispatches = r->draws;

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

    BOX_GPU_RELEASE(r->scratch, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->deficits, wgpuBufferRelease);
    box_gpu_compute_set_release(&r->pipelines);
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
