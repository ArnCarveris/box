/**
 * @file render/gpu_terrain.c
 * @brief The heights of the terrain tiles in the surface assets of their grid meshes: the WebGPU
 * backend copies the R32Float images of each tile into its slot, which the vertex stages read,
 * and the masks of a tile with masks into its cell of the mask atlas of the mesh, which the
 * fragment stages of a terrain TextureBlend read.
 *
 * The bindings of the terrains with TerrainSampled: per terrain the params and the cells of the
 * windows of its levels, bound with the heights and the mask atlas of its grid mesh, which the
 * compute and vertex stages read by world position (etc/shaders/include/terrain_sample.wgsl).
 *
 * The tiles with masks also bake the light and grass of their field into a cell of the bake atlas
 * of the mesh, which the fragments of a tile read; their material is in the material caches of
 * gpu_terrain_cache.c.
 */

#include "gpu.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "preprocess.h"
#include "../terrain/terrain.h"
#include "gpu_forward.h"
#include "gpu_material.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_graph.h"
#include "gpu_texture_blend.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Make a mesh hold the slots and atlases of a grid mesh of terrain tiles, on its first tile.
 *
 * @param m The mesh
 */
static void box_gpu_terrain_mesh_ensure(
    box_gpu_mesh_t *m)
{
    if (!m->terrain) {
        m->terrain = ecs_os_calloc_t(box_gpu_terrain_mesh_t);
    }
}

/** Get the texels across a cell of the bake atlas of a grid mesh: the bake of a tile and the
 * coarse bake right of it, which has half as many intervals.
 *
 * @param texels Texels along an edge of the bake of a tile
 * @return Texels across the cell
 */
static uint32_t box_gpu_terrain_bake_width(
    uint32_t texels)
{
    return texels + (texels + 1u) / 2u;
}

bool box_gpu_terrain_atlas_grow(
    box_gpu_t *gpu,
    uint32_t slot,
    uint32_t width,
    uint32_t height,
    uint32_t most_columns,
    const char *what,
    uint32_t *columns,
    uint32_t *rows)
{
    uint32_t limit = gpu->limits.maxTextureDimension2D;
    bool result = false;
    *columns = width ? limit / width : 0u;
    *columns = *columns > most_columns ? most_columns : *columns;
    if (!*columns || !height) {
        goto done;
    }

    uint32_t need = slot / *columns + 1u, most = limit / height;
    uint32_t grown = *rows * 2u > need ? *rows * 2u : need;
    grown = grown < 2u ? 2u : grown;
    grown = grown > most ? most : grown;
    if (grown < need) {
        ecs_err("terrain %s exceed device texture capacity", what);
        gpu->pending.errors ++;
        goto done;
    }

    *rows = grown;
    result = true;
done:
    return result;
}

/** Make the mask atlas of a terrain grid mesh hold the cell of a slot: an atlas of twice the
 * rows, at least the row of the slot, whose cells are all copied again, of a new version that
 * the blend groups bind again. An atlas of other masks is made again from the first row.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param slot The slot
 * @param texels Texels along an edge of the masks
 * @param format Format of the masks
 * @return Whether the atlas holds the cell
 */
static bool box_gpu_terrain_masks_grow(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    uint32_t slot,
    uint32_t texels,
    WGPUTextureFormat format)
{
    bool result = true;
    uint32_t rows = 0, columns;
    box_gpu_terrain_mesh_ensure(m);
    if (m->terrain->masks.texture && (m->terrain->masks.texels != texels ||
        m->terrain->mask_format != format))
    {
        rows = 0;
    } else if (m->terrain->masks.texture) {
        rows = m->terrain->masks.rows;
    }

    if (m->terrain->masks.texture && rows && slot / m->terrain->masks.columns < rows) {
        goto done;
    }

    if (!box_gpu_terrain_atlas_grow(gpu, slot, 2u * texels, texels,
        BOX_GPU_TERRAIN_MASK_COLUMNS, "masks", &columns, &rows))
    {
        result = false;
        goto done;
    }

    BOX_GPU_RELEASE(m->terrain->masks.view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(m->terrain->masks.texture, wgpuTextureRelease);

    m->terrain->masks.texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
        .dimension = WGPUTextureDimension_2D,
        .size = { columns * 2u * texels, rows * texels, 1 },
        .format = format,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    m->terrain->masks.view = wgpuTextureCreateView(m->terrain->masks.texture, NULL);
    m->terrain->masks.texels = texels;
    m->terrain->mask_format = format;
    m->terrain->masks.columns = columns;
    m->terrain->masks.rows = rows;
    m->terrain->masks.version = ++ gpu->texture_generation;
    ecs_os_free(m->terrain->mask_serials);
    m->terrain->mask_serials = ecs_os_calloc_n(uint32_t, (int32_t)(columns * rows * 2u));
done:
    return result;
}

/** Copy the masks of a tile into its cell of the mask atlas of its grid mesh when an image
 * changed since the last copy.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param h The tile
 * @param grow Make the atlas hold the cell instead of copying
 * @param encoder The encoder, made on first use
 */
static void box_gpu_terrain_masks(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    const box_render_terrain_height_t *h,
    bool grow,
    WGPUCommandEncoder *encoder)
{
    box_gpu_texture_t *fine = box_gpu_texture_get(gpu, h->masks);
    box_gpu_texture_t *coarse = h->coarse ? box_gpu_texture_get(gpu, h->coarse) : NULL;
    uint32_t sources[2] = { h->masks, h->coarse }, k;
    if (!fine || (h->coarse && !coarse)) {
        goto done;
    }

    WGPUTextureFormat format = fine->format;
    uint32_t texels = fine->width;
    if (fine->height != texels || (coarse && (coarse->format != format ||
        coarse->width > texels || coarse->height > texels)))
    {
        goto done;
    }

    if (grow) {
        box_gpu_terrain_masks_grow(gpu, m, h->slot, texels, format);
        goto done;
    }

    if (!m->terrain || !m->terrain->masks.texture || m->terrain->masks.texels != texels ||
        m->terrain->mask_format != format ||
        h->slot / m->terrain->masks.columns >= m->terrain->masks.rows)
    {
        goto done;
    }

    uint32_t x = (h->slot % m->terrain->masks.columns) * 2u * texels;
    uint32_t y = (h->slot / m->terrain->masks.columns) * texels;
    for (k = 0; k < (coarse ? 2u : 1u); k ++) {
        box_gpu_texture_t *src = k ? coarse : fine;
        uint32_t serial = box_gpu_texture_serial(gpu, sources[k]);
        uint32_t *copied = &m->terrain->mask_serials[h->slot * 2u + k];
        if (!serial || *copied == serial) {
            continue;
        }

        if (!*encoder) {
            *encoder = box_gpu_frame_encoder(gpu);
        }

        box_gpu_encoder_copy_texture(*encoder,
            &(WGPUTexelCopyTextureInfo){
                .texture = src->texture,
                .origin = { 0, 0, src->layer },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUTexelCopyTextureInfo){
                .texture = m->terrain->masks.texture,
                .origin = { x + k * texels, y, 0 },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUExtent3D){ src->width, src->height, 1 });
        *copied = serial;
    }

done:
    return;
}

/** Make the surface assets of a terrain grid mesh hold a slot: a buffer of twice the slots, at
 * least slot + 1, whose slots are all copied again; the instance groups that bound the old
 * buffer bind the new one at their next draw.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param slot The slot
 * @param slot_size Bytes of a slot
 * @return Whether the assets hold the slot
 */
static bool box_gpu_terrain_grow(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    uint32_t slot,
    uint64_t slot_size)
{
    bool result = true;
    box_gpu_terrain_mesh_ensure(m);
    if (m->terrain->slot_size != slot_size) {
        ecs_os_free(m->terrain->serials);
        m->terrain->serials = NULL;
        m->terrain->slots = 0;
        m->terrain->slot_size = slot_size;
    }

    if ((int64_t)slot < m->terrain->slots) {
        goto done;
    }

    int64_t slots = m->terrain->slots * 2 > (int64_t)slot + 1
        ? m->terrain->slots * 2 : (int64_t)slot + 1;
    slots = slots < 16 ? 16 : slots;
    const WGPULimits *limits = &gpu->limits;
    uint64_t limit = limits->maxStorageBufferBindingSize < limits->maxBufferSize
        ? limits->maxStorageBufferBindingSize : limits->maxBufferSize;
    if ((uint64_t)slots * slot_size > limit) {
        slots = (int64_t)(limit / slot_size);
    }

    if (slots <= (int64_t)slot) {
        ecs_err("terrain heights exceed device buffer capacity");
        gpu->pending.errors ++;
        result = false;
        goto done;
    }

    if (m->own_assets) {
        box_gpu_instance_groups_drop(gpu, m->surface_assets);
        wgpuBufferRelease(m->surface_assets);
    }

    m->surface_asset_size = (uint64_t)slots * slot_size;
    m->surface_assets = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = m->surface_asset_size
    });
    m->asset_base = 0;
    m->own_assets = true;
    m->assets = true;
    ecs_os_free(m->terrain->serials);
    m->terrain->serials = ecs_os_calloc_n(uint32_t, (int32_t)slots * 2);
    m->terrain->slots = (int32_t)slots;
done:
    return result;
}

/** Copy an R32Float image of a terrain tile into the surface assets of its grid mesh when it
 * changed since the last copy.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param tex The image
 * @param handle Handle of the texture of the image
 * @param offset Byte offset of the image in the assets
 * @param row Bytes of a row in the assets
 * @param copied Serial of the image last copied there
 * @param encoder The encoder, made on first use
 */
static void box_gpu_terrain_copy(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    box_gpu_texture_t *tex,
    uint32_t handle,
    uint64_t offset,
    uint32_t row,
    uint32_t *copied,
    WGPUCommandEncoder *encoder)
{
    uint32_t serial = box_gpu_texture_serial(gpu, handle);
    uint32_t width = tex->width;
    uint32_t height = tex->height;
    if (!serial || *copied == serial) {
        goto done;
    }

    if (!*encoder) {
        *encoder = box_gpu_frame_encoder(gpu);
    }

    box_gpu_encoder_copy_texture_to_buffer(*encoder,
        &(WGPUTexelCopyTextureInfo){
            .texture = tex->texture,
            .origin = { 0, 0, tex->layer },
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyBufferInfo){
            .layout = {
                .offset = offset,
                .bytesPerRow = row,
                .rowsPerImage = height
            },
            .buffer = m->surface_assets
        },
        &(WGPUExtent3D){ width, height, 1 });
    gpu->terrain->plan.work.uploads += (int32_t)(width * height * 4u);
    *copied = serial;
done:
    return;
}

/** Get the hash of the stacks of the terrain tiles of a packet.
 *
 * @param packet The packet
 * @return The hash
 */
static uint64_t box_gpu_terrain_stacks_hash(
    const box_render_packet_t *packet)
{
    const box_render_terrain_stack_t *stacks = ecs_vec_first(&packet->terrain_stacks);
    int32_t i, count = ecs_vec_count(&packet->terrain_stacks);
    uint64_t result = (uint64_t)count;
    for (i = 0; i < count; i ++) {
        result = result * 1099511628211ull ^ stacks[i].hash;
    }

    return result;
}

void box_gpu_terrain_heights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    const box_render_terrain_height_t *heights = ecs_vec_first(&packet->terrain_heights);
    int32_t i, count = ecs_vec_count(&packet->terrain_heights), pass;
    WGPUCommandEncoder encoder = NULL;
    uint64_t stacks = box_gpu_terrain_stacks_hash(packet);
    bool pending = false;
    int32_t next = 0;
    uint64_t start = ecs_os_now();
    box_terrain_plan_t *plan = &gpu->terrain->plan;
    int32_t backlog = plan->work.pending, waiting = 0;
    plan->work = packet->terrain_work;
    plan->work.render_left = box_terrain_left(packet->render_ms, plan->record_ms);
    plan->work.gpu_left = box_terrain_left(plan->gpu_base, 0);
    box_gpu_terrain_resolve_begin(gpu);
    box_gpu_terrain_t *t = gpu->terrain;
    bool changed = count != t->tile_count || (count &&
        ecs_os_memcmp(heights, t->tiles, count * ECS_SIZEOF(box_render_terrain_height_t)));
    if (!changed && !t->tiles_dirty && t->tile_stacks == stacks) {
        goto done;
    }

    gpu->pending.terrain_height_scans ++;
    if (changed) {
        ecs_map_clear(&t->tile_inputs);
        if (!count) {
            ecs_os_free(t->tiles);
            t->tiles = NULL;
        } else {
            if (count != t->tile_count) {
                t->tiles = ecs_os_realloc_n(t->tiles, box_render_terrain_height_t, count);
            }

            ecs_os_memcpy_n(t->tiles, heights, box_render_terrain_height_t, count);
        }

        t->tile_count = count;
    }

    for (pass = 0; pass < 2; pass ++) {
        if (pass) {
            plan->minimum = 1 + (waiting > backlog ? waiting : backlog) / 4;
        }

        for (i = 0; i < count; i ++) {
            int32_t index = pass && packet->spread ? (plan->cursor + i) % count : i;
            const box_render_terrain_height_t *h = &heights[index];
            if (changed && !pass) {
                ecs_map_t *inputs = &t->tile_inputs;
                ecs_map_ensure(inputs, BOX_GPU_TERRAIN_MESH_KEY | h->mesh);
                ecs_map_ensure(inputs, h->texture);
                ecs_map_ensure(inputs, h->rough);
                ecs_map_ensure(inputs, h->masks);
                ecs_map_ensure(inputs, h->coarse);
                for (uint32_t j = 0; j < h->rule_count; j ++) {
                    ecs_map_ensure(inputs, h->rules[j]);
                    ecs_map_ensure(inputs, h->coarse_rules[j]);
                }
            }

            box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, h->mesh);
            box_gpu_texture_t *tex = box_gpu_texture_get(gpu, h->texture);
            box_gpu_texture_t *rough = h->rough ? box_gpu_texture_get(gpu, h->rough) : NULL;
            if (!m || !tex || (h->rough && !rough) || tex->format != WGPUTextureFormat_R32Float ||
                (rough && rough->format != WGPUTextureFormat_R32Float))
            {
                continue;
            }

            uint32_t width = tex->width;
            uint32_t height = tex->height;
            uint32_t rows = rough ? rough->height : (height + 1u) / 2u;
            uint32_t row = (width * 4u + 255u) & ~255u;
            uint64_t slot_size = (uint64_t)row * (height + rows);
            if (rough && rough->width > width) {
                continue;
            }

            if (pass == 0) {
                box_gpu_terrain_grow(gpu, m, h->slot, slot_size);
                box_gpu_terrain_masks(gpu, m, h, true, &encoder);
                if (h->stack && m->terrain) {
                    m->terrain->texels = width;
                    box_gpu_terrain_resolve_tile(gpu, packet, m, h, true);
                    waiting += h->waits != 0;
                }

                continue;
            }

            if ((h->tile && !h->stack) ||
                !box_gpu_texture_graph_current(gpu, h->texture) ||
                (h->rough && !box_gpu_texture_graph_current(gpu, h->rough)) ||
                (h->masks && !box_gpu_texture_graph_current(gpu, h->masks)) ||
                (h->coarse && !box_gpu_texture_graph_current(gpu, h->coarse)) ||
                (h->stack && !box_gpu_terrain_resolve_tile(gpu, packet, m, h, false)))
            {
                if (!pending) {
                    next = index;
                }

                pending = true;
                plan->work.pending ++;
                continue;
            }

            if (!h->waits) {
                box_gpu_terrain_masks(gpu, m, h, false, &encoder);
            }

            if (h->waits || !m->terrain || m->terrain->slot_size != slot_size ||
                (int64_t)h->slot >= m->terrain->slots)
            {
                continue;
            }

            uint64_t offset = (uint64_t)h->slot * slot_size;
            box_gpu_terrain_copy(gpu, m, tex, h->texture, offset, row,
                &m->terrain->serials[h->slot * 2u], &encoder);
            if (rough) {
                box_gpu_terrain_copy(gpu, m, rough, h->rough, offset + (uint64_t)row * height,
                    row, &m->terrain->serials[h->slot * 2u + 1u], &encoder);
            }
        }
    }

    t->tile_stacks = stacks;
    plan->cursor = next;
    t->tiles_dirty = pending;
done:
    box_gpu_terrain_resolve_end(gpu);
    plan->work.record_ms = plan->record_ms = (double)(ecs_os_now() - start) * 1e-6;
    if (plan->work.tiles) {
        plan->render_rate = box_terrain_estimate(plan->render_rate,
            plan->record_ms / (double)plan->work.tiles);
    }
}

/** Bindings of the bind group of a sampled terrain (terrain_sample.wgsl) */
#define BOX_GPU_TERRAIN_SAMPLE_BINDINGS (5)

_Static_assert(sizeof(box_gpu_terrain_sample_level_t) == 32,
    "TerrainSampleLevel of terrain_sample.wgsl");
_Static_assert(sizeof(box_gpu_terrain_sample_params_t) == 640,
    "TerrainSampleParams of terrain_sample.wgsl");

void box_gpu_terrain_init(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = ecs_os_calloc_t(box_gpu_terrain_t);
    ecs_os_mutex_lock(gpu->lock);
    gpu->terrain = t;
    ecs_os_mutex_unlock(gpu->lock);
    WGPUShaderStage stages = WGPUShaderStage_Compute | WGPUShaderStage_Vertex |
        WGPUShaderStage_Fragment;
    WGPUBindGroupLayoutEntry entries[BOX_GPU_TERRAIN_SAMPLE_BINDINGS] = {
        box_gpu_entry_uniform(0, stages, sizeof(box_gpu_terrain_sample_params_t)),
        box_gpu_entry_readonly(1, stages, 0),
        box_gpu_entry_readonly(2, stages, 0),
        box_gpu_entry_texture(3, stages, WGPUTextureSampleType_UnfilterableFloat,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(4, stages, WGPUTextureSampleType_UnfilterableFloat,
            WGPUTextureViewDimension_2D)
    };
    t->sample_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_TERRAIN_SAMPLE_BINDINGS,
            .entries = entries
        });
    ecs_map_init(&t->samples, NULL);
    ecs_map_init(&t->tile_inputs, NULL);
    t->tile_count = -1;
    box_gpu_terrain_resolve_init(gpu);
    t->bake_empty_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
        .dimension = WGPUTextureViewDimension_2DArray,
        .layers = BOX_GPU_TERRAIN_BAKE_LAYERS
    });
}

/** Release the bindings of a sampled terrain.
 *
 * @param ptr The box_gpu_terrain_sample_t, freed
 */
static void box_gpu_terrain_sample_free(
    void *ptr)
{
    box_gpu_terrain_sample_t *ts = ptr;
    box_gpu_group_release(&ts->group);
    BOX_GPU_RELEASE(ts->params, wgpuBufferRelease);
    BOX_GPU_RELEASE(ts->grid, wgpuBufferRelease);

    ecs_os_free(ts->cells);
    ecs_os_free(ts);
}

void box_gpu_terrain_fini(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = gpu->terrain;
    if (!t) {
        goto done;
    }

    WGPUBuffer *buffers[3] = { &t->bake_params, &t->bake_index, &t->bake_slots };
    int32_t i;
    ecs_map_iter_t it = ecs_map_iter(&t->samples);
    while (ecs_map_next(&it)) {
        box_gpu_terrain_sample_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&t->samples);
    ecs_map_fini(&t->tile_inputs);
    box_gpu_terrain_resolve_fini(gpu);
    ecs_os_free(t->tiles);
    BOX_GPU_RELEASE(t->sample_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(t->none, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(t->none_params, wgpuBufferRelease);
    BOX_GPU_RELEASE(t->none_grid, wgpuBufferRelease);

    for (i = 0; i < 2; i ++) {
        t->bake_layouts[i] = NULL;
    }

    BOX_GPU_RELEASE(t->bake_layout, wgpuBindGroupLayoutRelease);

    for (i = 0; i < 3; i ++) {
        BOX_GPU_RELEASE(*buffers[i], wgpuBufferRelease);
    }

    for (i = 0; i < BOX_GPU_TERRAIN_BAKE_LAYERS; i ++) {
        BOX_GPU_RELEASE(t->scratch_layers[i], wgpuTextureViewRelease);
    }

    BOX_GPU_RELEASE(t->scratch, wgpuTextureRelease);
    box_gpu_terrain_cache_fini(gpu);
    ecs_os_mutex_lock(gpu->lock);
    gpu->terrain = NULL;
    ecs_os_mutex_unlock(gpu->lock);
    ecs_os_free(t);
done:
    return;
}

/** Split an absolute coordinate into whole meters and the rest of a meter.
 *
 * @param v The coordinate
 * @param whole Receives the whole meters, clamped to int32_t
 * @param rest Receives the rest, 0 to 1
 */
static void box_gpu_terrain_split(
    double v,
    int32_t *whole,
    float *rest)
{
    double w = floor(v);
    w = w < (double)INT32_MIN ? (double)INT32_MIN : w > (double)INT32_MAX ? (double)INT32_MAX : w;
    *whole = (int32_t)w;
    *rest = (float)(v - w);
}

/** Fill the params of a sampled terrain.
 *
 * @param packet The packet
 * @param s The terrain
 * @param m Its grid mesh, NULL before a tile draws
 * @param out Receives the params
 */
static void box_gpu_terrain_params(
    const box_render_packet_t *packet,
    const box_render_terrain_sample_t *s,
    const box_gpu_mesh_t *m,
    box_gpu_terrain_sample_params_t *out)
{
    int32_t levels = s->levels > BOX_RENDER_TERRAIN_LEVELS
        ? BOX_RENDER_TERRAIN_LEVELS : s->levels, foci, i;
    uint32_t texels = (uint32_t)s->resolution + 4u;
    foci = s->focus_count > BOX_RENDER_TERRAIN_FOCI ? BOX_RENDER_TERRAIN_FOCI : s->focus_count;
    ecs_os_memset_t(out, 0, box_gpu_terrain_sample_params_t);
    if (!m || !m->terrain || !m->terrain->slots || levels <= 0 || s->resolution <= 0) {
        levels = 0;
    }

    out->counts[0] = (uint32_t)levels;
    out->counts[1] = (uint32_t)s->cells;
    out->counts[2] = (uint32_t)s->resolution;
    out->counts[3] = (uint32_t)foci;
    if (levels) {
        out->layout[0] = (uint32_t)(m->terrain->slot_size /
            box_gpu_terrain_bake_width(texels) / 4u);
        out->layout[1] = (uint32_t)(m->terrain->slot_size / 4u);
        if (s->masks && m->terrain->masks.view && m->terrain->masks.texels == texels) {
            out->layout[2] = m->terrain->masks.texels;
            out->layout[3] = m->terrain->masks.columns;
        }

        if (m->terrain->control.view && m->terrain->control_serials) {
            out->controls = (int32_t)(m->terrain->control_cells |
                (m->terrain->control_cell << 9) | (m->terrain->control.columns << 16));
        }
    }

    box_gpu_terrain_split(s->origin[0], &out->origin_whole[0], &out->origin[0]);
    box_gpu_terrain_split(s->origin[2], &out->origin_whole[1], &out->origin[1]);
    out->extent_z = (float)s->extent_z;
    out->origin[2] = (float)s->extent;
    out->origin[3] = (float)(s->origin[1] - packet->origin[1]);
    double corner[2] = {
        (double)s->first[0][0] * s->tile_size,
        (double)s->first[0][1] * s->tile_size
    };
    for (i = 0; i < foci; i ++) {
        out->foci[i / 2][(i % 2) * 2] = (float)(s->foci[i][0] - corner[0]);
        out->foci[i / 2][(i % 2) * 2 + 1] = (float)(s->foci[i][1] - corner[1]);
    }

    for (i = 0; i < levels; i ++) {
        box_gpu_terrain_sample_level_t *l = &out->levels[i];
        double size = ldexp(s->tile_size, i);
        box_gpu_terrain_split(s->origin[0] + (double)s->first[i][0] * size, &l->whole[0],
            &l->rest[0]);
        box_gpu_terrain_split(s->origin[2] + (double)s->first[i][1] * size, &l->whole[1],
            &l->rest[1]);
        l->size = (float)size;
        l->morph[0] = s->morph[i][0];
        l->morph[1] = s->morph[i][1];
        l->first = (uint32_t)(i * s->cells * s->cells);
    }
}

/** Write the params and the cells of a sampled terrain when they changed and make its bind
 * group again when what it binds changed.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param s The terrain
 */
static void box_gpu_terrain_sample(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_terrain_sample_t *s)
{
    box_gpu_terrain_sample_t *ts = ecs_map_get_deref(&gpu->terrain->samples,
        box_gpu_terrain_sample_t, s->terrain);
    box_gpu_mesh_t *m = s->mesh
        ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, s->mesh) : NULL;
    box_gpu_terrain_sample_params_t params;
    int32_t i;
    if (!ts) {
        ts = ecs_os_calloc_t(box_gpu_terrain_sample_t);
        ecs_map_insert_ptr(&gpu->terrain->samples, s->terrain, ts);
    }

    ts->frame = packet->frame;
    box_gpu_terrain_params(packet, s, m, &params);
    int32_t count = params.counts[0] ? (int32_t)params.counts[0] * s->cells * s->cells : 0;
    uint64_t bytes = (uint64_t)count * sizeof(uint32_t);
    bytes = bytes < BOX_GPU_TERRAIN_SAMPLE_EMPTY ? BOX_GPU_TERRAIN_SAMPLE_EMPTY : bytes;
    if (!ts->params) {
        ts->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = sizeof(box_gpu_terrain_sample_params_t)
        });
        ecs_os_memset_t(&ts->written, 0, box_gpu_terrain_sample_params_t);
        box_gpu_queue_write_buffer(gpu->queue, ts->params, 0, &params, sizeof(params));
        ts->written = params;
    } else if (ecs_os_memcmp(&ts->written, &params, ECS_SIZEOF(params))) {
        box_gpu_queue_write_buffer(gpu->queue, ts->params, 0, &params, sizeof(params));
        ts->written = params;
    }

    if (!ts->grid || ts->grid_size < bytes) {
        BOX_GPU_RELEASE(ts->grid, wgpuBufferRelease);

        ts->grid = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
            .size = bytes
        });
        ts->grid_size = bytes;
        ecs_os_free(ts->cells);
        ts->cells = NULL;
        ts->cell_count = 0;
    }

    if (count) {
        const uint32_t *cells = box_render_packet_data(packet, s->grid);
        uint32_t *valid = ecs_os_malloc_n(uint32_t, count);
        for (i = 0; i < count; i ++) {
            uint32_t v = cells[i], slot = (v & ~BOX_RENDER_TERRAIN_SAMPLE_RESIDENT) - 1u;
            if (v && ((int64_t)slot >= m->terrain->slots || !m->terrain->serials ||
                !m->terrain->serials[slot * 2u]))
            {
                v = 0;
            }

            if (v && params.controls && (slot >= m->terrain->control.columns *
                m->terrain->control.rows || !m->terrain->control_serials[slot]))
            {
                v = 0;
            }

            valid[i] = v;
        }

        if (ts->cell_count != count ||
            ecs_os_memcmp(ts->cells, valid, count * ECS_SIZEOF(uint32_t)))
        {
            box_gpu_queue_write_buffer(gpu->queue, ts->grid, 0, valid,
                (size_t)count * sizeof(uint32_t));
            ecs_os_free(ts->cells);
            ts->cells = valid;
            ts->cell_count = count;
        } else {
            ecs_os_free(valid);
        }
    }

    WGPUBuffer heights = m && m->own_assets ? m->surface_assets : gpu->no_assets;
    WGPUTextureView masks = m && m->terrain && m->terrain->masks.view
        ? m->terrain->masks.view : gpu->white->linear;
    WGPUTextureView control = m && m->terrain && m->terrain->control.view
        ? m->terrain->control.view : gpu->white->linear;
    WGPUBindGroupEntry entries[BOX_GPU_TERRAIN_SAMPLE_BINDINGS] = {
        {
            .binding = 0,
            .buffer = ts->params,
            .size = sizeof(box_gpu_terrain_sample_params_t)
        },
        { .binding = 1, .buffer = ts->grid, .size = ts->grid_size },
        { .binding = 2, .buffer = heights, .size = WGPU_WHOLE_SIZE },
        { .binding = 3, .textureView = masks },
        { .binding = 4, .textureView = control }
    };
    box_gpu_group_get(gpu, &ts->group, gpu->terrain->sample_layout, entries,
        BOX_GPU_TERRAIN_SAMPLE_BINDINGS);
}

void box_gpu_terrain_samples(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, count = ecs_vec_count(&packet->terrain_samples);
    for (i = 0; i < count; i ++) {
        box_gpu_terrain_sample(gpu, packet, ecs_vec_get_t(&packet->terrain_samples,
            box_render_terrain_sample_t, i));
    }

    box_gpu_map_sweep(&gpu->terrain->samples, packet->frame,
        offsetof(box_gpu_terrain_sample_t, frame), box_gpu_terrain_sample_free);
}

/** Get the bind group of no sampled terrain, created on first use: zero params and an empty
 * grid, so terrain_sample.wgsl samples a plane.
 *
 * @param gpu The backend
 * @return The group
 */
static WGPUBindGroup box_gpu_terrain_none(
    box_gpu_t *gpu)
{
    if (gpu->terrain->none) {
        goto done;
    }

    gpu->terrain->none_params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform,
        .size = (sizeof(box_gpu_terrain_sample_params_t) + 15) & ~(uint64_t)15
    });
    gpu->terrain->none_grid = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = 16
    });
    WGPUBindGroupEntry entries[BOX_GPU_TERRAIN_SAMPLE_BINDINGS] = {
        {
            .binding = 0,
            .buffer = gpu->terrain->none_params,
            .size = sizeof(box_gpu_terrain_sample_params_t)
        },
        { .binding = 1, .buffer = gpu->terrain->none_grid, .size = 16 },
        { .binding = 2, .buffer = gpu->no_assets, .size = WGPU_WHOLE_SIZE },
        { .binding = 3, .textureView = gpu->white->linear },
        { .binding = 4, .textureView = gpu->white->linear }
    };
    gpu->terrain->none = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->terrain->sample_layout,
        .entryCount = BOX_GPU_TERRAIN_SAMPLE_BINDINGS,
        .entries = entries
    });
done:
    return gpu->terrain->none;
}

WGPUBindGroup box_gpu_terrain_sample_group(
    box_gpu_t *gpu,
    ecs_entity_t terrain)
{
    box_gpu_terrain_sample_t *ts = terrain && gpu->terrain
        ? ecs_map_get_deref(&gpu->terrain->samples, box_gpu_terrain_sample_t, terrain)
        : NULL;
    WGPUBindGroup result = ts ? ts->group.group : NULL;
    if (!terrain && gpu->terrain) {
        result = box_gpu_terrain_none(gpu);
    }

    return result;
}

/** Texels of the bake of a tile per interval of its heights */
#define BOX_GPU_TERRAIN_BAKE_DENSITY (2u)

/** Tiles baked per packet at most; new tiles first, the others again for a changed material
 * or sun */
#define BOX_GPU_TERRAIN_BAKE_TILES (64)

/** Cells across the bake atlas at most */
#define BOX_GPU_TERRAIN_BAKE_COLUMNS (64u)

/** Binding of the parameters of a bake in its group (TerrainBakeParams of terrain_bake.wgsl) */
#define BOX_GPU_TERRAIN_BAKE_PARAMS_BINDING (30)

/** Binding of the terrain indices in the group of a bake */
#define BOX_GPU_TERRAIN_BAKE_INDEX_BINDING (31)

/** Binding of the surface assets of the grid mesh in the group of a bake, the heights its
 * fragment stage reads */
#define BOX_GPU_TERRAIN_BAKE_HEIGHTS_BINDING (32)

/** A draw of a bake of a packet */
typedef struct box_gpu_terrain_bake_draw_t {
    const box_render_terrain_bake_t *bake; /**< The bake */
    box_gpu_mesh_t *mesh;   /**< Its grid mesh */
    bool coarse;            /**< The cell of the next coarser level */
} box_gpu_terrain_bake_draw_t;

/** Release the bake atlas of a terrain grid mesh.
 *
 * @param m The mesh
 */
static void box_gpu_terrain_bake_free(
    box_gpu_mesh_t *m)
{
    BOX_GPU_RELEASE(m->terrain->bake.view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(m->terrain->bake.texture, wgpuTextureRelease);

    ecs_os_free(m->terrain->bake_keys);
    m->terrain->bake_keys = NULL;
}

void box_gpu_terrain_mesh_free(
    box_gpu_mesh_t *m)
{
    if (!m->terrain) {
        goto done;
    }

    ecs_os_free(m->terrain->serials);
    ecs_os_free(m->terrain->mask_serials);
    ecs_os_free(m->terrain->control_keys);
    ecs_os_free(m->terrain->control_reported);
    ecs_os_free(m->terrain->control_serials);
    BOX_GPU_RELEASE(m->terrain->masks.view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(m->terrain->masks.texture, wgpuTextureRelease);
    BOX_GPU_RELEASE(m->terrain->control.view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(m->terrain->control.texture, wgpuTextureRelease);
    box_gpu_terrain_bake_free(m);
    ecs_os_free(m->terrain);
    m->terrain = NULL;
done:
    return;
}

uint32_t box_gpu_terrain_tile_texels(
    const box_gpu_mesh_t *m)
{
    uint32_t result = 0;
    if (m->terrain && m->terrain->masks.texture) {
        result = m->terrain->masks.texels;
    } else if (m->terrain && m->terrain->control.texture) {
        result = m->terrain->texels;
    }

    return result;
}

/** Get the texels along the edge of the bake of a tile of a grid mesh,
 * BOX_GPU_TERRAIN_BAKE_DENSITY per interval of its heights, from the texels of its masks.
 *
 * @param m The mesh
 * @return Texels, 0 without a mask or control atlas
 */
static uint32_t box_gpu_terrain_bake_texels(
    const box_gpu_mesh_t *m)
{
    uint32_t texels = box_gpu_terrain_tile_texels(m);
    uint32_t steps = texels > 2u * BOX_TERRAIN_BORDER + 1u
        ? texels - 1u - 2u * BOX_TERRAIN_BORDER : 0u;

    return steps ? steps * BOX_GPU_TERRAIN_BAKE_DENSITY + 1u : 0u;
}

/** Grow the bake atlas of a grid mesh to hold a slot, made again when the texels of its bakes
 * change; a new atlas bakes every cell again.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param slot The slot
 * @return Whether the atlas holds the slot
 */
static bool box_gpu_terrain_bake_grow(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    uint32_t slot)
{
    bool result = true;
    uint32_t texels = box_gpu_terrain_bake_texels(m), rows = 0, columns;
    uint32_t width = box_gpu_terrain_bake_width(texels);
    if (!texels) {
        result = false;
        goto done;
    }

    if (m->terrain->bake.texture && m->terrain->bake.texels == texels) {
        rows = m->terrain->bake.rows;
        if (slot / m->terrain->bake.columns < rows) {
            goto done;
        }
    }

    if (!box_gpu_terrain_atlas_grow(gpu, slot, width, texels, BOX_GPU_TERRAIN_BAKE_COLUMNS,
        "bakes", &columns, &rows))
    {
        result = false;
        goto done;
    }

    WGPUTexture old = NULL;
    box_gpu_terrain_bake_key_t *keys = NULL;
    uint32_t kept = 0;
    if (m->terrain->bake.texture && m->terrain->bake.texels == texels &&
        m->terrain->bake.columns == columns)
    {
        old = m->terrain->bake.texture;
        wgpuTextureAddRef(old);
        kept = m->terrain->bake.rows;
        keys = m->terrain->bake_keys;
        m->terrain->bake_keys = NULL;
    }

    box_gpu_terrain_bake_free(m);
    m->terrain->bake.texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
            WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { columns * width, rows * texels, BOX_GPU_TERRAIN_BAKE_LAYERS },
        .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    if (old) {
        WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
        box_gpu_encoder_copy_texture(encoder,
            &(WGPUTexelCopyTextureInfo){ .texture = old, .aspect = WGPUTextureAspect_All },
            &(WGPUTexelCopyTextureInfo){
                .texture = m->terrain->bake.texture, .aspect = WGPUTextureAspect_All },
            &(WGPUExtent3D){ columns * width, kept * texels, BOX_GPU_TERRAIN_BAKE_LAYERS });
        box_gpu_submit(gpu, encoder);
        wgpuTextureRelease(old);
    }

    m->terrain->bake.view = wgpuTextureCreateView(m->terrain->bake.texture,
        &(WGPUTextureViewDescriptor){
            .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
            .dimension = WGPUTextureViewDimension_2DArray,
            .baseMipLevel = 0,
            .mipLevelCount = 1,
            .baseArrayLayer = 0,
            .arrayLayerCount = BOX_GPU_TERRAIN_BAKE_LAYERS,
            .aspect = WGPUTextureAspect_All
        });
    m->terrain->bake.texels = texels;
    m->terrain->bake.columns = columns;
    m->terrain->bake.rows = rows;
    m->terrain->bake.version = ++ gpu->texture_generation;
    m->terrain->bake_keys = ecs_os_calloc_n(box_gpu_terrain_bake_key_t,
        (int32_t)(columns * rows));
    if (keys) {
        ecs_os_memcpy_n(m->terrain->bake_keys, keys, box_gpu_terrain_bake_key_t,
            (int32_t)(columns * kept));
        ecs_os_free(keys);
    }

done:
    return result;
}

WGPUTextureView box_gpu_terrain_bake_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend,
    uint32_t *layout,
    uint32_t *version)
{
    WGPUTextureView result;
    box_gpu_mesh_t *m = blend->terrain
        ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, blend->terrain) : NULL;
    *layout = 0;
    *version = 0;
    if (m && m->terrain && m->terrain->bake.view) {
        *layout = m->terrain->bake.texels | (m->terrain->bake.columns << 16);
        *version = m->terrain->bake.version;
        result = m->terrain->bake.view;
        goto done;
    }

    result = gpu->terrain->bake_empty_view;
done:
    return result;
}

void box_gpu_terrain_bake_layouts(
    box_gpu_t *gpu)
{
    if (gpu->terrain->bake_layout) {
        goto done;
    }

    WGPUBindGroupLayoutEntry entries[3] = {
        box_gpu_entry_dynamic(BOX_GPU_TERRAIN_BAKE_PARAMS_BINDING,
            WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            sizeof(box_gpu_terrain_bake_params_t)),
        box_gpu_entry_readonly(BOX_GPU_TERRAIN_BAKE_INDEX_BINDING, WGPUShaderStage_Fragment,
            4 * sizeof(uint32_t)),
        box_gpu_entry_readonly(BOX_GPU_TERRAIN_BAKE_HEIGHTS_BINDING, WGPUShaderStage_Fragment,
            4 * sizeof(float))
    };
    gpu->terrain->bake_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = 3,
            .entries = entries
        });
    WGPUBindGroupLayout groups[4] = {
        gpu->view_layout, gpu->blend_layout, gpu->instance_layout, gpu->terrain->bake_layout
    };
    gpu->terrain->bake_layouts[0] = box_gpu_layout_get(gpu, groups, 4);
    box_gpu_layer_pipeline_layout(gpu, true);
    groups[1] = gpu->blend_layer_layout;
    gpu->terrain->bake_layouts[1] = box_gpu_layout_get(gpu, groups, 4);
done:
    return;
}

/** Get the key of the sun of a view: its direction quantized, 0 without a directional light.
 *
 * @param v The view
 * @return The key
 */
static uint32_t box_gpu_terrain_bake_sun(
    const box_render_view_t *v)
{
    uint32_t result = 0, k;
    if (!v->lights.directional) {
        goto done;
    }

    for (k = 0; k < 3; k ++) {
        float c = v->lights.sun[k];
        c = c < -1.0f ? -1.0f : c > 1.0f ? 1.0f : c;
        result = result * 1024u + (uint32_t)((c * 0.5f + 0.5f) * 1023.0f + 0.5f);
    }

    result |= 0x80000000u;
done:
    return result;
}

/** Clear the bake of a cell whose tile changed and that does not bake in this packet, so its
 * fragments shade their material in full until it bakes, once per change.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param slot The slot of the cell
 */
static void box_gpu_terrain_bake_clear(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    uint32_t slot)
{
    uint32_t texels = m->terrain->bake.texels, width = box_gpu_terrain_bake_width(texels);
    box_gpu_terrain_bake_key_t *key = &m->terrain->bake_keys[slot];
    if (!key->baked) {
        goto done;
    }

    void *zero = ecs_os_calloc((ecs_size_t)(width * texels * 4u));
    box_gpu_queue_write_texture(gpu->queue,
        &(WGPUTexelCopyTextureInfo){
            .texture = m->terrain->bake.texture,
            .origin = { (slot % m->terrain->bake.columns) * width,
                (slot / m->terrain->bake.columns) * texels, 0 },
            .aspect = WGPUTextureAspect_All
        },
        zero, (size_t)width * texels * 4u,
        &(WGPUTexelCopyBufferLayout){ .bytesPerRow = width * 4u, .rowsPerImage = texels },
        &(WGPUExtent3D){ width, texels, 1 });
    ecs_os_free(zero);
    ecs_os_memset_t(key, 0, box_gpu_terrain_bake_key_t);
done:
    return;
}

/** Collect the bakes of a packet in the scene of a view whose tile changed since it was baked,
 * up to BOX_GPU_TERRAIN_BAKE_TILES: first the new tiles, then those whose material or sun
 * changed, each in packet order. A new tile beyond them clears its cell.
 *
 * One walk fills the new tiles from the front and the others from the back, where a new tile
 * takes the place of the last other one when they meet. The mesh and the material of a bake are
 * looked up when they differ from those of the bake before.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param list Receives two draws per bake, the tile and its coarser level, room for
 * BOX_GPU_TERRAIN_BAKE_TILES bakes
 * @param keys Receives the key of each bake
 * @return Draws in list
 */
static int32_t box_gpu_terrain_bake_collect(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    box_gpu_terrain_bake_draw_t *list,
    box_gpu_terrain_bake_key_t *keys)
{
    const box_render_terrain_bake_t *bakes = ecs_vec_first(&packet->terrain_bakes);
    int32_t count = ecs_vec_count(&packet->terrain_bakes), i, fresh = 0, stale = 0;
    const int32_t tiles = BOX_GPU_TERRAIN_BAKE_TILES;
    uint32_t sun = box_gpu_terrain_bake_sun(v), handle = 0;
    int32_t batch = -1;
    box_gpu_mesh_t *m = NULL;
    WGPUBindGroup material = NULL;
    uint64_t content = 0;
    for (i = 0; i < count; i ++) {
        const box_render_terrain_bake_t *k = &bakes[i];
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t,
            k->batch);
        if (b->scene != v->scene) {
            continue;
        }

        if (k->mesh != handle || !m) {
            handle = k->mesh;
            m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, k->mesh);
        }

        if (!m || !m->terrain || !m->terrain->serials ||
            (!m->terrain->mask_serials && !m->terrain->control_serials) ||
            (int64_t)k->slot >= m->terrain->slots ||
            !box_gpu_terrain_bake_grow(gpu, m, k->slot))
        {
            continue;
        }

        if (k->batch != batch) {
            batch = k->batch;
            material = box_gpu_forward_group(gpu, packet, b);
            content = box_gpu_forward_content(gpu, packet, b);
            content = box_hash_bytes(content, box_gpu_blend_group_get(gpu, packet, b)->shares,
                ECS_SIZEOF(uint32_t) * BOX_RENDER_BLEND_SLICES);
        }

        const uint32_t *control = m->terrain->control_serials;
        bool resolved = control && k->slot < m->terrain->control.columns *
            m->terrain->control.rows;
        if (!resolved && !m->terrain->mask_serials) {
            continue;
        }

        box_gpu_terrain_bake_key_t key = {
            .serials = {
                m->terrain->serials[k->slot * 2u], m->terrain->serials[k->slot * 2u + 1u],
                resolved ? control[k->slot] : m->terrain->mask_serials[k->slot * 2u],
                resolved ? control[k->slot] : m->terrain->mask_serials[k->slot * 2u + 1u]
            },
            .material = content,
            .sun = sun,
            .baked = 1
        };
        const box_gpu_terrain_bake_key_t *old = &m->terrain->bake_keys[k->slot];
        if (!key.serials[0] || !key.serials[1] || !key.serials[2] || !key.serials[3] ||
            !material || !ecs_os_memcmp(old, &key, ECS_SIZEOF(key)))
        {
            continue;
        }

        bool renew = !old->baked ||
            ecs_os_memcmp(old->serials, key.serials, ECS_SIZEOF(key.serials));
        int32_t index;
        if (renew && fresh == tiles) {
            box_gpu_terrain_bake_clear(gpu, m, k->slot);
            continue;
        }

        if (!renew && fresh + stale == tiles) {
            continue;
        }

        if (renew && fresh + stale == tiles) {
            stale --;
        }

        if (renew) {
            index = fresh ++;
        } else {
            index = tiles - 1 - stale ++;
        }

        keys[index] = key;
        list[index * 2] = (box_gpu_terrain_bake_draw_t){ .bake = k, .mesh = m, .coarse = false };
        list[index * 2 + 1] = (box_gpu_terrain_bake_draw_t){
            .bake = k, .mesh = m, .coarse = true };
    }

    for (i = 0; i < stale; i ++) {
        int32_t from = tiles - 1 - i;
        keys[fresh + i] = keys[from];
        list[(fresh + i) * 2] = list[from * 2];
        list[(fresh + i) * 2 + 1] = list[from * 2 + 1];
    }

    return (fresh + stale) * 2;
}

/** Make the scratch image hold the cells of a number of bakes of meshes with bakes of some
 * texels, made again for other texels.
 *
 * @param gpu The backend
 * @param texels Texels of the bakes of a cell
 * @param tiles Cells it holds
 * @return Whether it holds them
 */
static bool box_gpu_terrain_bake_scratch(
    box_gpu_t *gpu,
    uint32_t texels,
    uint32_t tiles)
{
    uint32_t limit = gpu->limits.maxTextureDimension2D;
    uint32_t width = box_gpu_terrain_bake_width(texels), columns, rows, i;
    bool result = true;
    if (gpu->terrain->scratch && gpu->terrain->scratch_texels == texels) {
        goto done;
    }

    columns = limit / width;
    columns = columns > tiles ? tiles : columns;
    rows = columns ? (tiles + columns - 1u) / columns : 0u;
    if (!columns || rows * texels > limit) {
        result = false;
        goto done;
    }

    for (i = 0; i < BOX_GPU_TERRAIN_BAKE_LAYERS; i ++) {
        BOX_GPU_RELEASE(gpu->terrain->scratch_layers[i], wgpuTextureViewRelease);
    }

    BOX_GPU_RELEASE(gpu->terrain->scratch, wgpuTextureRelease);

    gpu->terrain->scratch = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { columns * width, rows * texels, BOX_GPU_TERRAIN_BAKE_LAYERS },
        .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    for (i = 0; i < BOX_GPU_TERRAIN_BAKE_LAYERS; i ++) {
        gpu->terrain->scratch_layers[i] = wgpuTextureCreateView(gpu->terrain->scratch,
            &(WGPUTextureViewDescriptor){
                .format = BOX_GPU_TERRAIN_BAKE_FORMAT,
                .dimension = WGPUTextureViewDimension_2D,
                .baseMipLevel = 0,
                .mipLevelCount = 1,
                .baseArrayLayer = i,
                .arrayLayerCount = 1,
                .aspect = WGPUTextureAspect_All
            });
    }

    gpu->terrain->scratch_texels = texels;
    gpu->terrain->scratch_columns = columns;
done:
    return result;
}

/** Get the pixel of the cell of the nth bake of a packet in the scratch image.
 *
 * @param gpu The backend
 * @param tile The bake
 * @param x Receives the column
 * @param y Receives the row
 */
static void box_gpu_terrain_bake_cell(
    const box_gpu_t *gpu,
    uint32_t tile,
    uint32_t *x,
    uint32_t *y)
{
    uint32_t texels = gpu->terrain->scratch_texels;
    *x = (tile % gpu->terrain->scratch_columns) * box_gpu_terrain_bake_width(texels);
    *y = (tile / gpu->terrain->scratch_columns) * texels;
}

/** Fill the parameters of the draws of the bakes of a packet, which render into the scratch
 * image.
 *
 * @param gpu The backend
 * @param v The view
 * @param list The draws
 * @param draws Number of draws
 * @param bases Word offset of each terrain index in the index buffer
 * @param params Receives the parameters of each draw, BOX_GPU_TERRAIN_BAKE_STRIDE apart
 * @param slots Receives the visible entry of each draw, its instance slot with the surface assets
 * of its mesh, whose vertices it binds at their offset
 */
static void box_gpu_terrain_bake_params(
    const box_gpu_t *gpu,
    const box_render_view_t *v,
    const box_gpu_terrain_bake_draw_t *list,
    int32_t draws,
    const uint32_t *bases,
    uint8_t *params,
    box_gpu_visible_t *slots)
{
    int32_t i;
    for (i = 0; i < draws; i ++) {
        const box_render_terrain_bake_t *k = list[i].bake;
        const box_gpu_mesh_t *m = list[i].mesh;
        box_gpu_terrain_bake_params_t *p = (box_gpu_terrain_bake_params_t*)(void*)
            (params + (size_t)i * BOX_GPU_TERRAIN_BAKE_STRIDE);
        uint32_t texels = m->terrain->bake.texels, coarse = (texels + 1u) / 2u, x, y;
        uint32_t bake = list[i].coarse ? coarse : texels;
        float span = ldexpf(1.0f, k->level);
        uint32_t w = box_gpu_terrain_tile_texels(m);
        float steps = (float)(w - 1u - 2u * BOX_TERRAIN_BORDER);
        box_gpu_terrain_bake_cell(gpu, (uint32_t)i / 2u, &x, &y);
        p->cell[0] = (float)(x + (list[i].coarse ? texels : 0u));
        p->cell[1] = (float)y;
        p->cell[2] = (float)bake;
        p->cell[3] = list[i].coarse ? 1.0f : 0.0f;
        p->tile[0] = (float)k->ix * span;
        p->tile[1] = (float)k->iz * span;
        p->tile[2] = span;
        p->tile[3] = 0.5f * steps / (float)(bake - 1u);
        p->sun[0] = v->lights.sun[0];
        p->sun[1] = v->lights.sun[1];
        p->sun[2] = v->lights.sun[2];
        p->sun[3] = v->lights.directional ? 1.0f : 0.0f;
        p->grid[0] = (float)k->slot;
        p->grid[1] = (float)(((w * 4u + 255u) & ~255u) / 4u);
        p->grid[2] = (float)w;
        p->grid[3] = steps + 1.0f;
        p->info[0] = bases[k->index];
        slots[i] = (box_gpu_visible_t){ .slot = k->instance, .asset_base = m->asset_base };
    }
}

/** Record the draws of the bakes of one grid mesh in a render pass into the scratch image, copy
 * the cells that baked into the bake atlas of the mesh and keep their keys.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param group The bind group of the view
 * @param view_offset Dynamic offset of the view in it
 * @param list The draws, those of the mesh from start to end
 * @param keys The key of each bake, one per two draws
 * @param params The parameters of the draws
 * @param start First draw of the mesh
 * @param end Draw after the last one of the mesh
 */
static void box_gpu_terrain_bake_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    WGPUBindGroup group,
    uint32_t view_offset,
    const box_gpu_terrain_bake_draw_t *list,
    const box_gpu_terrain_bake_key_t *keys,
    const uint8_t *params,
    int32_t start,
    int32_t end)
{
    box_gpu_mesh_t *m = list[start].mesh;
    WGPURenderPassColorAttachment attachments[BOX_GPU_TERRAIN_BAKE_LAYERS];
    int32_t a, i, batch = -1;
    bool ready = false, *baked = ecs_os_calloc_n(bool, end - start);
    WGPUBindGroup bake_group = box_gpu_terrain_bake_group(gpu, m, gpu->terrain->bake_params);
    for (a = 0; a < BOX_GPU_TERRAIN_BAKE_LAYERS; a ++) {
        attachments[a] = (WGPURenderPassColorAttachment){
            .view = gpu->terrain->scratch_layers[a],
            .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
            .loadOp = WGPULoadOp_Clear,
            .storeOp = WGPUStoreOp_Store
        };
    }

    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = BOX_GPU_TERRAIN_BAKE_LAYERS,
            .colorAttachments = attachments
        }, "terrain bake");
    box_gpu_pass_bind_group(pass, 0, group, 1, &view_offset);
    box_gpu_pass_bind_vertices(pass, 0, m->buffer, m->offset, m->vertex_size);
    box_gpu_pass_bind_indices(pass, m->buffer, WGPUIndexFormat_Uint32,
        m->index_offset, m->index_size);
    for (i = start; i < end; i ++) {
        const box_render_terrain_bake_t *k = list[i].bake;
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t,
            k->batch);
        const box_gpu_terrain_bake_params_t *p = (const box_gpu_terrain_bake_params_t*)
            (const void*)(params + (size_t)i * BOX_GPU_TERRAIN_BAKE_STRIDE);
        if (k->batch != batch) {
            batch = k->batch;
            WGPURenderPipeline pipeline = box_gpu_terrain_bake_pipeline(gpu, b,
                gpu->terrain->bake_layouts[box_gpu_layered(b) ? 1 : 0]);
            WGPUBindGroup instances = box_gpu_instance_group(gpu, b->instances, m, true);
            WGPUBindGroup material = box_gpu_forward_group(gpu, packet, b);
            uint32_t kind = box_gpu_draw_kind(b, false);
            ready = pipeline && instances && material;
            if (ready) {
                box_gpu_pass_bind_pipeline(pass, pipeline);
                box_gpu_pass_bind_group(pass, 1, material, 1, &kind);
                box_gpu_pass_bind_group(pass, 2, instances, 0, NULL);
            }
        }

        if (!ready) {
            continue;
        }

        uint32_t offset = (uint32_t)i * BOX_GPU_TERRAIN_BAKE_STRIDE;
        box_gpu_pass_bind_group(pass, 3, bake_group, 1, &offset);
        box_gpu_pass_bind_vertices(pass, 1, gpu->terrain->bake_slots,
            (uint64_t)i * sizeof(box_gpu_visible_t), sizeof(box_gpu_visible_t));
        wgpuRenderPassEncoderSetViewport(pass, p->cell[0], p->cell[1], p->cell[2], p->cell[2],
            0.0f, 1.0f);
        wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)p->cell[0], (uint32_t)p->cell[1],
            (uint32_t)p->cell[2], (uint32_t)p->cell[2]);
        box_gpu_pass_draw_indexed(pass, m->index_count, 1, 0, 0, 0);
        baked[i - start] = true;
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(bake_group);

    uint32_t texels = m->terrain->bake.texels, width = box_gpu_terrain_bake_width(texels);
    for (i = start; i + 1 < end; i += 2) {
        uint32_t slot = list[i].bake->slot, x, y;
        if (!baked[i - start] || !baked[i + 1 - start]) {
            continue;
        }

        box_gpu_terrain_bake_cell(gpu, (uint32_t)i / 2u, &x, &y);
        box_gpu_encoder_copy_texture(encoder,
            &(WGPUTexelCopyTextureInfo){
                .texture = gpu->terrain->scratch,
                .origin = { x, y, 0 },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUTexelCopyTextureInfo){
                .texture = m->terrain->bake.texture,
                .origin = { (slot % m->terrain->bake.columns) * width,
                    (slot / m->terrain->bake.columns) * texels, 0 },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUExtent3D){ width, texels, BOX_GPU_TERRAIN_BAKE_LAYERS });
        m->terrain->bake_keys[slot] = keys[i / 2];
    }

    ecs_os_free(baked);
}

WGPUBindGroup box_gpu_terrain_bake_group(
    box_gpu_t *gpu,
    const box_gpu_mesh_t *m,
    WGPUBuffer params)
{
    WGPUBindGroupEntry entries[3] = {
        {
            .binding = BOX_GPU_TERRAIN_BAKE_PARAMS_BINDING,
            .buffer = params,
            .size = sizeof(box_gpu_terrain_bake_params_t)
        },
        {
            .binding = BOX_GPU_TERRAIN_BAKE_INDEX_BINDING,
            .buffer = gpu->terrain->bake_index,
            .size = gpu->terrain->bake_index_size
        },
        {
            .binding = BOX_GPU_TERRAIN_BAKE_HEIGHTS_BINDING,
            .buffer = m->surface_assets,
            .size = m->surface_asset_size
        }
    };

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->terrain->bake_layout,
        .entryCount = 3,
        .entries = entries
    });
}

void box_gpu_terrain_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    uint32_t width,
    uint32_t height)
{
    const box_render_terrain_index_t *indices = ecs_vec_first(&packet->terrain_indices);
    int32_t count = ecs_vec_count(&packet->terrain_bakes), i, draws, start, end;
    int32_t index_count = ecs_vec_count(&packet->terrain_indices);
    uint32_t words = 0, texels = 0, *bases = NULL;
    box_gpu_visible_t *slots = NULL;
    box_gpu_terrain_bake_draw_t list[BOX_GPU_TERRAIN_BAKE_TILES * 2];
    box_gpu_terrain_bake_key_t keys[BOX_GPU_TERRAIN_BAKE_TILES];
    uint8_t *params = NULL;
    if (!count || !index_count) {
        goto done;
    }

    box_gpu_terrain_bake_layouts(gpu);
    bases = ecs_os_malloc_n(uint32_t, index_count);
    for (i = 0; i < index_count; i ++) {
        bases[i] = words;
        words += indices[i].count;
    }

    box_gpu_buffer_reserve(gpu, &gpu->terrain->bake_index, &gpu->terrain->bake_index_size,
        (uint64_t)words * sizeof(uint32_t), WGPUBufferUsage_Storage, 256);
    for (i = 0; i < index_count; i ++) {
        box_gpu_queue_write_buffer(gpu->queue, gpu->terrain->bake_index,
            (uint64_t)bases[i] * sizeof(uint32_t),
            box_render_packet_data(packet, indices[i].data),
            (size_t)indices[i].count * sizeof(uint32_t));
    }

    box_gpu_terrain_cache_update(gpu, encoder, packet, v, group, slot, bases, width, height);
    if (!v->lights.enabled) {
        goto done;
    }

    draws = box_gpu_terrain_bake_collect(gpu, packet, v, list, keys);
    for (i = 0; i < draws; i ++) {
        texels = list[i].mesh->terrain->bake.texels > texels
            ? list[i].mesh->terrain->bake.texels : texels;
    }

    if (!draws || !box_gpu_terrain_bake_scratch(gpu, texels, BOX_GPU_TERRAIN_BAKE_TILES)) {
        goto done;
    }

    params = ecs_os_calloc((ecs_size_t)((size_t)draws * BOX_GPU_TERRAIN_BAKE_STRIDE));
    slots = ecs_os_malloc_n(box_gpu_visible_t, draws);
    box_gpu_terrain_bake_params(gpu, v, list, draws, bases, params, slots);
    box_gpu_buffer_reserve(gpu, &gpu->terrain->bake_params, &gpu->terrain->bake_params_size,
        (uint64_t)draws * BOX_GPU_TERRAIN_BAKE_STRIDE, WGPUBufferUsage_Uniform, 256);
    box_gpu_buffer_reserve(gpu, &gpu->terrain->bake_slots, &gpu->terrain->bake_slots_size,
        (uint64_t)draws * sizeof(box_gpu_visible_t), WGPUBufferUsage_Vertex, 256);
    box_gpu_queue_write_buffer(gpu->queue, gpu->terrain->bake_params, 0, params,
        (size_t)draws * BOX_GPU_TERRAIN_BAKE_STRIDE);
    box_gpu_queue_write_buffer(gpu->queue, gpu->terrain->bake_slots, 0, slots,
        (size_t)draws * sizeof(box_gpu_visible_t));
    for (start = 0; start < draws; start = end) {
        for (end = start; end < draws && list[end].mesh == list[start].mesh; end ++) { }
        box_gpu_terrain_bake_pass(gpu, encoder, packet, group,
            (uint32_t)slot * BOX_GPU_VIEW_STRIDE, list, keys, params, start, end);
    }

done:
    ecs_os_free(bases);
    ecs_os_free(params);
    ecs_os_free(slots);
}

#endif
