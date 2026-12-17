/**
 * @file render/gpu_grass_cache.c
 * @brief Caches of the grass blades of the webgpu backend: the blades of a Grass around the camera
 * of a view in the patches of a window around it, made once when a patch comes into range or what
 * it grows from changes, and culled into the lists the draws of a frame read
 * (grass_place.wgsl).
 *
 * The pages of the blades of a cache hold the most blades its patches can hold wherever the
 * camera is in its patch, so a patch never runs out of them. The update of a cache records
 * nothing while the camera, the config of the Grass and the tiles of its terrain stay the same.
 */

#include "gpu.h"
#include "wind.h"
#include "gpu_grass.h"
#include "packet_terrain.h"
#include "gpu_terrain.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Most pages of the blades of a cache, the blades the storage binding limit of WebGPU holds */
#define BOX_GPU_GRASS_POOL_MAX ((128u << 20) / (BOX_GPU_GRASS_PAGE * 32u))

/** Fold bytes into a hash, FNV-1a over words of 4 bytes.
 *
 * @param h The hash so far
 * @param data The bytes
 * @param size Bytes
 * @return The hash
 */
static uint64_t box_gpu_grass_hash(
    uint64_t h,
    const void *data,
    size_t size)
{
    const uint8_t *bytes = data;
    size_t i;
    for (i = 0; i + 4 <= size; i += 4) {
        uint32_t word;
        ecs_os_memcpy(&word, &bytes[i], 4);
        h = (h ^ word) * 1099511628211ull;
    }

    for (; i < size; i ++) {
        h = (h ^ bytes[i]) * 1099511628211ull;
    }

    return h;
}

uint32_t box_gpu_grass_capacity(
    const box_render_grass_t *g)
{
    double r0 = g->lod[0] > 1.0f ? g->lod[0] : 1.0;
    double r1 = g->lod[1] > r0 ? g->lod[1] : r0;
    double r2 = g->lod[2] > r1 ? g->lod[2] : r1;
    double rho = g->density, pi = 3.14159265358979;
    double near_ = pi * r0 * r0 * rho;
    double mid = 2.0 * pi * rho * r0 * r0 * log(r1 / r0);
    double far_ = 2.0 * pi * rho * r0 * r0 * log(r2 / r1);
    double most = near_ > mid ? near_ : mid;
    most = most > far_ ? most : far_;
    double blades = most * 1.25 + 1024.0;
    uint32_t result = blades > (double)BOX_GPU_GRASS_CAPACITY_MAX
        ? BOX_GPU_GRASS_CAPACITY_MAX : (uint32_t)blades;
    result = result < BOX_GPU_GRASS_CAPACITY_MIN ? BOX_GPU_GRASS_CAPACITY_MIN : result;

    return (result + BOX_GPU_GRASS_GROUP - 1u) / BOX_GPU_GRASS_GROUP * BOX_GPU_GRASS_GROUP;
}

/** Get the cells along an edge of a patch of a Grass, a blade per cell at full density.
 *
 * @param g The Grass
 * @return The cells, 1 to BOX_GPU_GRASS_CELLS_MAX
 */
static uint32_t box_gpu_grass_cells(
    const box_render_grass_t *g)
{
    int32_t cells = (int32_t)lround(BOX_GPU_GRASS_PATCH * sqrt((double)g->density));
    cells = cells < 1 ? 1 : cells > BOX_GPU_GRASS_CELLS_MAX ? BOX_GPU_GRASS_CELLS_MAX : cells;

    return (uint32_t)cells;
}

/** Get the size of the cache of a Grass: the patches along an edge of its window out to where
 * the blades end, the cells of a patch, the pages a patch holds at most and the pages of the
 * cache.
 *
 * A patch at a level holds at most a blade per block of the level that covers it, the level that
 * of its nearest point to a camera anywhere in the patch at the center of the window.
 *
 * @param g The Grass
 * @param out Receives the patches, cells, pages of a patch and pages of the cache
 */
static void box_gpu_grass_cache_size(
    const box_render_grass_t *g,
    uint32_t out[4])
{
    double reach = ceil((double)g->lod[2] / BOX_GPU_GRASS_PATCH);
    int32_t n = (int32_t)reach * 2 + 1, half, x, z, k;
    n = n > BOX_GPU_GRASS_PATCHES_MAX ? BOX_GPU_GRASS_PATCHES_MAX : n;
    half = n / 2;
    uint32_t cells = box_gpu_grass_cells(g), pool = 0;
    uint32_t most = cells * cells;
    double start = g->lod[0] > 1e-3f ? (double)g->lod[0] : 1e-3;
    for (z = -half; z <= half; z ++) {
        for (x = -half; x <= half; x ++) {
            double dx = (double)((x < 0 ? -x : x) - 1) * BOX_GPU_GRASS_PATCH;
            double dz = (double)((z < 0 ? -z : z) - 1) * BOX_GPU_GRASS_PATCH;
            dx = dx > 0.0 ? dx : 0.0;
            dz = dz > 0.0 ? dz : 0.0;
            double d = sqrt(dx * dx + dz * dz);
            if (d >= (double)g->lod[2]) {
                continue;
            }

            k = (int32_t)floor(log2((d > start ? d : start) / start));
            k = k < 0 ? 0 : k > BOX_GPU_GRASS_THIN_LEVELS ? BOX_GPU_GRASS_THIN_LEVELS : k;
            uint32_t span = ((cells + (1u << k) - 1u) >> k) + 1u;
            uint32_t blades = span * span < most ? span * span : most;
            pool += (blades + BOX_GPU_GRASS_PAGE - 1u) / BOX_GPU_GRASS_PAGE;
        }
    }

    out[0] = (uint32_t)n;
    out[1] = cells;
    out[2] = (most + BOX_GPU_GRASS_PAGE - 1u) / BOX_GPU_GRASS_PAGE;
    out[3] = pool;
    out[3] = out[3] ? out[3] : 1u;
}

void box_gpu_grass_cache_free(
    box_gpu_grass_cache_t *c)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_GRASS_PASSES; i ++) {
        box_gpu_group_release(&c->groups[i]);
    }

    box_gpu_group_release(&c->draw_group);
    BOX_GPU_RELEASE(c->config, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->slots, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->table, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->blades, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->state, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->work, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->instances, wgpuBufferRelease);
    ecs_os_free(c);
}

/** Create the buffers of a cache of a size, its slots empty and every page on the free stack.
 *
 * @param gpu The backend
 * @param c The cache, its size and lists set
 */
static void box_gpu_grass_cache_buffers(
    box_gpu_t *gpu,
    box_gpu_grass_cache_t *c)
{
    uint64_t slots = (uint64_t)c->n * c->n;
    uint64_t instances = 0;
    uint32_t i, top[BOX_GPU_GRASS_STACK - BOX_GPU_GRASS_TOP] = { c->pool };
    for (i = 0; i < BOX_GPU_GRASS_MODES; i ++) {
        instances += (uint64_t)c->caps[i] * BOX_GRASS_LODS;
    }

    c->sizes[0] = (uint64_t)c->pool * BOX_GPU_GRASS_PAGE * sizeof(box_gpu_grass_blade_t);
    c->sizes[1] = (BOX_GPU_GRASS_WORK_QUEUE + slots +
        (uint64_t)c->pool * BOX_GPU_GRASS_MODES) * sizeof(uint32_t);
    c->sizes[2] = (instances ? instances : 1u) * 4u * sizeof(uint32_t);
    c->config = box_gpu_grass_buffer(gpu, sizeof(box_gpu_grass_config_t),
        WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    c->slots = box_gpu_grass_buffer(gpu, slots * sizeof(box_gpu_grass_slot_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
    c->table = box_gpu_grass_buffer(gpu, slots * c->pages * sizeof(uint32_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
    c->blades = box_gpu_grass_buffer(gpu, c->sizes[0],
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
    c->state = box_gpu_grass_buffer(gpu,
        (BOX_GPU_GRASS_STACK + (uint64_t)c->pool) * sizeof(uint32_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopyDst |
        WGPUBufferUsage_CopySrc);
    c->work = box_gpu_grass_buffer(gpu, c->sizes[1],
        WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopyDst);
    c->instances = box_gpu_grass_buffer(gpu, c->sizes[2],
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
    uint32_t *stack = ecs_os_malloc_n(uint32_t, (int32_t)c->pool);
    for (i = 0; i < c->pool; i ++) {
        stack[i] = i;
    }

    box_gpu_queue_write_buffer(gpu->queue, c->state, BOX_GPU_GRASS_TOP * sizeof(uint32_t),
        top, sizeof(top));
    box_gpu_queue_write_buffer(gpu->queue, c->state, BOX_GPU_GRASS_STACK * sizeof(uint32_t),
        stack, (size_t)c->pool * sizeof(uint32_t));
    ecs_os_free(stack);
    ecs_os_memset_t(&c->written, 0, box_gpu_grass_config_t);
    c->key = 0;
}

/** Make the bind groups of a cache again when what they bind changed.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param c The cache
 * @param signatures The signatures of the tiles of the terrain of its Grass
 */
static void box_gpu_grass_cache_groups(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    box_gpu_grass_cache_t *c,
    WGPUBuffer signatures)
{
    uint64_t slots = (uint64_t)c->n * c->n;
    WGPUBindGroupEntry all[11] = {
        { .binding = 0, .buffer = c->config, .size = sizeof(box_gpu_grass_config_t) },
        { .binding = 1, .buffer = s->frames, .size = sizeof(box_gpu_grass_frame_t) },
        { .binding = 2, .buffer = c->slots, .size = slots * sizeof(box_gpu_grass_slot_t) },
        { .binding = 3, .buffer = c->table, .size = slots * c->pages * sizeof(uint32_t) },
        { .binding = 4, .buffer = c->blades, .size = c->sizes[0] },
        { .binding = 5, .buffer = c->state, .size = WGPU_WHOLE_SIZE },
        { .binding = 6, .buffer = c->work, .size = c->sizes[1] },
        { .binding = 7, .buffer = c->work, .size = c->sizes[1] },
        { .binding = 8, .buffer = signatures, .size = WGPU_WHOLE_SIZE },
        { .binding = 9, .buffer = c->instances, .size = c->sizes[2] },
        { .binding = 10, .buffer = s->stats, .size = BOX_GPU_GRASS_STATS }
    };
    WGPUBindGroupEntry validate[7] = { all[0], all[1], all[2], all[3], all[5], all[6], all[8] };
    WGPUBindGroupEntry generate[8] = {
        all[0], all[1], all[2], all[3], all[4], all[5], all[7], all[10]
    };
    WGPUBindGroupEntry patches[6] = { all[0], all[1], all[2], all[3], all[6], all[10] };
    WGPUBindGroupEntry cull[7] = { all[0], all[1], all[4], all[5], all[7], all[9], all[10] };
    WGPUBindGroupEntry draw[4] = {
        all[0], all[1],
        { .binding = 2, .buffer = c->blades, .size = c->sizes[0] },
        { .binding = 3, .buffer = c->instances, .size = c->sizes[2] }
    };
    box_gpu_group_get(gpu, &c->groups[BOX_GPU_GRASS_VALIDATE],
        s->layouts[BOX_GPU_GRASS_VALIDATE], validate, 7);
    box_gpu_group_get(gpu, &c->groups[BOX_GPU_GRASS_GENERATE],
        s->layouts[BOX_GPU_GRASS_GENERATE], generate, 8);
    box_gpu_group_get(gpu, &c->groups[BOX_GPU_GRASS_PATCHES],
        s->layouts[BOX_GPU_GRASS_PATCHES], patches, 6);
    box_gpu_group_get(gpu, &c->groups[BOX_GPU_GRASS_CULL], s->layouts[BOX_GPU_GRASS_CULL],
        cull, 7);
    box_gpu_group_get(gpu, &c->groups[BOX_GPU_GRASS_COUNT_VISIBLE],
        s->layouts[BOX_GPU_GRASS_COUNT_VISIBLE], cull, 7);
    box_gpu_group_get(gpu, &c->draw_group, s->draw_layout, draw, 4);
}

box_gpu_grass_cache_t* box_gpu_grass_cache_find(
    const box_gpu_grass_entity_t *e,
    ecs_entity_t view)
{
    box_gpu_grass_cache_t *result = NULL;
    int32_t i, count = ecs_vec_count(&e->caches);
    for (i = 0; i < count && !result; i ++) {
        box_gpu_grass_cache_t *c = *ecs_vec_get_t(&e->caches, box_gpu_grass_cache_t*, i);
        result = c->view == view ? c : NULL;
    }

    return result;
}

box_gpu_grass_cache_t* box_gpu_grass_cache(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    box_gpu_grass_entity_t *e,
    ecs_entity_t view)
{
    const box_render_grass_t *g = &e->grass;
    box_gpu_grass_cache_t *c = box_gpu_grass_cache_find(e, view);
    box_gpu_grass_terrain_t *t = g->terrain ? ecs_map_get_deref(&s->terrains,
        box_gpu_grass_terrain_t, g->terrain) : NULL;
    uint32_t size[4], caps[BOX_GPU_GRASS_MODES], i, list = 0;
    uint32_t shadow = g->shadow > 0.0f ? box_gpu_grass_shadow_capacity(g) : 0u;
    const box_gpu_terrain_sample_t *ts = g->terrain ? ecs_map_get_deref(
        &gpu->terrain->samples, box_gpu_terrain_sample_t, g->terrain) : NULL;
    box_render_grass_t field = *g;
    uint32_t max_pages = BOX_GPU_GRASS_POOL_MAX < 65535u ? BOX_GPU_GRASS_POOL_MAX : 65535u;
    for (;;) {
        box_gpu_grass_cache_size(&field, size);
        if (ts && ts->written.origin[2] > 0 && ts->written.extent_z > 0) {
            double nx = 1 + ceil(2.0 * ts->written.origin[2] / BOX_GPU_GRASS_PATCH);
            double nz = 1 + ceil(2.0 * ts->written.extent_z / BOX_GPU_GRASS_PATCH);
            double bounded = nx * nz * size[2];
            size[3] = bounded < size[3] ? (uint32_t)bounded : size[3];
        }

        if (size[3] <= max_pages) {
            break;
        }

        double cells = floor(size[1] * sqrt((double)max_pages / size[3]));
        double density = fmax(1, cells) / BOX_GPU_GRASS_PATCH;
        field.density = (float)(density * density);
    }

    caps[BOX_GPU_GRASS_VIEW] = box_gpu_grass_capacity(g);
    caps[BOX_GPU_GRASS_CASTERS] = shadow;
    caps[BOX_GPU_GRASS_LIGHTS] = g->shadow_lights ? shadow : 0u;
    if (!c) {
        c = ecs_os_calloc_t(box_gpu_grass_cache_t);
        c->view = view;
        *ecs_vec_append_t(NULL, &e->caches, box_gpu_grass_cache_t*) = c;
    }

    c->frame = e->frame;
    if (c->blades && c->n == size[0] && c->cells == size[1] && c->pages == size[2] &&
        c->pool == size[3] && !ecs_os_memcmp(c->caps, caps, ECS_SIZEOF(caps)))
    {
        goto groups;
    }

    for (i = 0; i < BOX_GPU_GRASS_PASSES; i ++) {
        box_gpu_group_release(&c->groups[i]);
    }

    box_gpu_group_release(&c->draw_group);
    BOX_GPU_RELEASE(c->config, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->slots, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->table, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->blades, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->state, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->work, wgpuBufferRelease);
    BOX_GPU_RELEASE(c->instances, wgpuBufferRelease);
    c->n = size[0];
    c->cells = size[1];
    c->pages = size[2];
    c->pool = size[3];
    for (i = 0; i < BOX_GPU_GRASS_MODES; i ++) {
        c->caps[i] = caps[i];
        c->lists[i] = list;
        list += caps[i] * BOX_GRASS_LODS;
    }

    box_gpu_grass_cache_buffers(gpu, c);
groups:
    box_gpu_grass_cache_groups(gpu, s, c, t && t->buffer ? t->buffer : s->no_signatures);

    return c;
}

void box_gpu_grass_cache_sweep(
    box_gpu_grass_entity_t *e,
    int64_t frame)
{
    int32_t i;
    for (i = ecs_vec_count(&e->caches) - 1; i >= 0; i --) {
        box_gpu_grass_cache_t *c = *ecs_vec_get_t(&e->caches, box_gpu_grass_cache_t*, i);
        if (c->frame >= frame) {
            continue;
        }

        if (e->last == c) {
            e->last = NULL;
        }

        box_gpu_grass_cache_free(c);
        ecs_vec_remove_t(&e->caches, box_gpu_grass_cache_t*, i);
    }
}

/** Get the signatures of the slots of the tiles of a sampled terrain: a hash of the serials of
 * the heights, the masks and the control each slot holds, so a patch whose tiles change in place
 * is made again.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param terrain The terrain entity
 * @param out Receives a uint32_t per slot, cleared first
 */
static void box_gpu_grass_terrain_signatures(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t terrain,
    ecs_vec_t *out)
{
    const box_render_terrain_sample_t *ts = NULL;
    int32_t i, count = ecs_vec_count(&packet->terrain_samples);
    ecs_vec_clear(out);
    for (i = 0; i < count && !ts; i ++) {
        ts = ecs_vec_get_t(&packet->terrain_samples, box_render_terrain_sample_t, i);
        ts = ts->terrain == terrain ? ts : NULL;
    }

    const box_gpu_mesh_t *m = ts && ts->mesh
        ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, ts->mesh) : NULL;
    const box_gpu_terrain_mesh_t *t = m ? m->terrain : NULL;
    if (!t || !t->serials) {
        goto done;
    }

    uint32_t masks = t->mask_serials ? t->masks.columns * t->masks.rows : 0u;
    uint32_t controls = t->control_serials ? t->control.columns * t->control.rows : 0u;
    for (i = 0; i < t->slots; i ++) {
        uint32_t slot = (uint32_t)i, words[5] = {
            t->serials[slot * 2u], t->serials[slot * 2u + 1u],
            slot < masks ? t->mask_serials[slot * 2u] : 0u,
            slot < masks ? t->mask_serials[slot * 2u + 1u] : 0u,
            slot < controls ? t->control_serials[slot] : 0u
        };
        uint64_t h = box_gpu_grass_hash(14695981039346656037ull, words, sizeof(words));
        *ecs_vec_append_t(NULL, out, uint32_t) = (uint32_t)(h ^ (h >> 32));
    }

done:
    return;
}

/** Release the signatures of a terrain.
 *
 * @param ptr The box_gpu_grass_terrain_t
 */
static void box_gpu_grass_terrain_free(
    void *ptr)
{
    box_gpu_grass_terrain_t *t = ptr;
    BOX_GPU_RELEASE(t->buffer, wgpuBufferRelease);
    ecs_os_free(t->written);
    ecs_os_free(t);
}

void box_gpu_grass_signatures(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const box_render_packet_t *packet)
{
    ecs_vec_t signatures;
    int32_t i, count = ecs_vec_count(&packet->grasses);
    ecs_vec_init_t(NULL, &signatures, uint32_t, 0);
    for (i = 0; i < count; i ++) {
        const box_render_grass_t *g = ecs_vec_get_t(&packet->grasses, box_render_grass_t, i);
        box_gpu_grass_terrain_t *t = g->terrain ? ecs_map_get_deref(&s->terrains,
            box_gpu_grass_terrain_t, g->terrain) : NULL;
        if (!g->terrain || (t && t->frame == packet->frame)) {
            continue;
        }

        if (!t) {
            t = ecs_os_calloc_t(box_gpu_grass_terrain_t);
            ecs_map_insert_ptr(&s->terrains, g->terrain, t);
        }

        t->frame = packet->frame;
        box_gpu_grass_terrain_signatures(gpu, packet, g->terrain, &signatures);
        int32_t n = ecs_vec_count(&signatures);
        const uint32_t *data = ecs_vec_first_t(&signatures, uint32_t);
        if (t->buffer && n == t->count &&
            (!n || !ecs_os_memcmp(t->written, data, n * ECS_SIZEOF(uint32_t))))
        {
            continue;
        }

        if (!t->buffer || n > t->count) {
            BOX_GPU_RELEASE(t->buffer, wgpuBufferRelease);
            t->buffer = box_gpu_grass_buffer(gpu, (uint64_t)(n > 4 ? n : 4) * sizeof(uint32_t),
                WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
        }

        ecs_os_free(t->written);
        t->written = n ? ecs_os_memdup_n(data, uint32_t, n) : NULL;
        t->count = n;
        t->hash = box_gpu_grass_hash(14695981039346656037ull, data,
            (size_t)n * sizeof(uint32_t));
        if (n) {
            box_gpu_queue_write_buffer(gpu->queue, t->buffer, 0, data,
                (size_t)n * sizeof(uint32_t));
        }
    }

    ecs_vec_fini_t(NULL, &signatures, uint32_t);
    box_gpu_map_sweep(&s->terrains, packet->frame, offsetof(box_gpu_grass_terrain_t, frame),
        box_gpu_grass_terrain_free);
}

/** Fill the config of a Grass in a cache: what its blades grow from, the size of the cache and
 * its lists, and the salt of the keys of its patches, a hash of the rest of the config, the
 * render origin and the frame of its sampled terrain, so a change of any makes every patch again.
 *
 * @param packet The packet
 * @param e The Grass
 * @param c Its cache
 * @param ts Its sampled terrain, NULL for none
 * @param out Receives the config
 */
static void box_gpu_grass_config(
    const box_render_packet_t *packet,
    const box_gpu_grass_entity_t *e,
    const box_gpu_grass_cache_t *c,
    const box_gpu_terrain_sample_t *ts,
    box_gpu_grass_config_t *out)
{
    const box_render_grass_t *g = &e->grass;
    int32_t i;
    ecs_os_memset_t(out, 0, box_gpu_grass_config_t);
    out->blade[0] = g->height[0];
    out->blade[1] = g->height[1];
    out->blade[2] = g->width[0];
    out->blade[3] = g->width[1];
    ecs_os_memcpy_n(out->base, g->base, float, 3);
    ecs_os_memcpy_n(out->tip, g->tip, float, 3);
    out->base[3] = g->roughness;
    out->config[0] = g->field >= 0 ? (uint32_t)g->field + 1u : 0u;
    out->config[1] = g->terrain ? 1u : 0u;
    out->config[2] = g->seed;
    out->config[3] = c->cells;
    out->shape[0] = g->clump[0];
    out->shape[1] = g->clump[1];
    out->shape[2] = g->variation;
    out->shape[3] = g->fold;
    out->ground[0] = g->ground[0];
    out->ground[1] = g->ground[1];
    out->ground[2] = g->plane;
    out->lod[0] = g->lod[0];
    out->lod[1] = g->lod[2];
    out->lod[2] = (float)g->field_pixels;
    ecs_os_memcpy_n(out->slope, g->slope, float, 4);
    ecs_os_memcpy_n(out->altitude, g->altitude, float, 4);
    out->slope[3] = g->terrain ? out->slope[3] : 0.0f;
    out->altitude[3] = g->terrain ? out->altitude[3] : 0.0f;
    out->growth[0] = g->terrain && g->materials ? 1u : 0u;
    ecs_os_memcpy(out->table, g->table, ECS_SIZEOF(out->table));
    out->cache[0] = c->n;
    out->cache[1] = c->pages;
    out->cache[2] = c->pool;
    for (i = 0; i < BOX_GPU_GRASS_MODES; i ++) {
        out->lists[i] = c->lists[i];
        out->caps[i] = c->caps[i];
    }

    uint64_t h = box_gpu_grass_hash(14695981039346656037ull, out, sizeof(*out));
    h = box_gpu_grass_hash(h, packet->origin, sizeof(packet->origin));
    if (ts) {
        h = box_gpu_grass_hash(h, ts->written.counts, sizeof(ts->written.counts));
        h = box_gpu_grass_hash(h, ts->written.layout, sizeof(ts->written.layout));
        h = box_gpu_grass_hash(h, ts->written.origin_whole, sizeof(ts->written.origin_whole));
        h = box_gpu_grass_hash(h, &ts->written.extent_z, sizeof(ts->written.extent_z));
        h = box_gpu_grass_hash(h, &ts->written.controls, sizeof(ts->written.controls));
        h = box_gpu_grass_hash(h, ts->written.origin, sizeof(ts->written.origin));
    }

    out->growth[1] = (uint32_t)(h ^ (h >> 32));
}

/** Split an absolute coordinate into a patch.
 *
 * @param v The coordinate
 * @return The patch, clamped to int32_t
 */
static int32_t box_gpu_grass_patch(
    double v)
{
    double p = floor(v / (double)BOX_GPU_GRASS_PATCH);
    p = p < (double)INT32_MIN ? (double)INT32_MIN : p > (double)INT32_MAX ? (double)INT32_MAX : p;

    return (int32_t)p;
}

void box_gpu_grass_frame(
    const box_render_packet_t *packet,
    const box_gpu_grass_entity_t *e,
    const box_gpu_grass_cache_t *c,
    float distance,
    int32_t mode,
    box_gpu_grass_frame_t *out)
{
    const box_render_grass_t *g = &e->grass;
    ecs_os_memset_t(out, 0, box_gpu_grass_frame_t);
    ecs_os_memcpy_n(out->camera, c->camera, float, 3);
    out->camera[3] = distance;
    out->window[0] = c->window[0];
    out->window[1] = c->window[1];
    out->window[2] = mode;
    out->corner[0] = c->corner[0];
    out->corner[1] = c->corner[1];
    out->lod[0] = g->lod[0];
    out->lod[1] = g->lod[1];
    out->lod[2] = g->lod[0];
    out->lod[3] = g->lod[2] * 0.85f;
    box_render_grass_wind(&packet->wind, out->wind_field, out->wind_strength, out->wind_time);
}

bool box_gpu_grass_frame_write(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const box_gpu_grass_frame_t *frame,
    uint32_t *offset)
{
    bool result = false;
    if (s->frames_used >= s->frames_capacity) {
        goto done;
    }

    *offset = s->frames_used * BOX_GPU_GRASS_FRAME_STRIDE;
    s->frames_used ++;
    box_gpu_queue_write_buffer(gpu->queue, s->frames, *offset, frame, sizeof(*frame));
    result = true;
done:
    return result;
}

/** Place the window of a cache around a camera: the patches out to where the blades end around
 * the patch of the camera.
 *
 * @param packet The packet
 * @param c The cache
 * @param camera Local position of the camera
 */
static void box_gpu_grass_window(
    const box_render_packet_t *packet,
    box_gpu_grass_cache_t *c,
    const float camera[3])
{
    int32_t half = (int32_t)c->n / 2;
    int32_t px = box_gpu_grass_patch(packet->origin[0] + (double)camera[0]) - half;
    int32_t pz = box_gpu_grass_patch(packet->origin[2] + (double)camera[2]) - half;
    ecs_os_memcpy_n(c->camera, camera, float, 3);
    c->window[0] = px;
    c->window[1] = pz;
    c->corner[0] = (float)((double)px * BOX_GPU_GRASS_PATCH - packet->origin[0]);
    c->corner[1] = (float)((double)pz * BOX_GPU_GRASS_PATCH - packet->origin[2]);
}

bool box_gpu_grass_update(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_grass_entity_t *e,
    box_gpu_grass_cache_t *c,
    const float camera[3])
{
    static const uint32_t dispatch[4] = { 0, 1, 1, 0 };
    const box_render_grass_t *g = &e->grass;
    const box_gpu_terrain_sample_t *ts = g->terrain ? ecs_map_get_deref(
        &gpu->terrain->samples, box_gpu_terrain_sample_t, g->terrain) : NULL;
    const box_gpu_grass_terrain_t *t = g->terrain ? ecs_map_get_deref(&s->terrains,
        box_gpu_grass_terrain_t, g->terrain) : NULL;
    WGPUBindGroup terrain = box_gpu_terrain_sample_group(gpu, g->terrain);
    box_gpu_grass_config_t config;
    box_gpu_grass_frame_t frame;
    bool result = false;
    uint32_t offset;
    if (!terrain || !c->groups[BOX_GPU_GRASS_VALIDATE].group) {
        goto done;
    }

    box_gpu_grass_window(packet, c, camera);
    box_gpu_grass_config(packet, e, c, ts, &config);
    if (ecs_os_memcmp(&config, &c->written, ECS_SIZEOF(config))) {
        box_gpu_queue_write_buffer(gpu->queue, c->config, 0, &config, sizeof(config));
        c->written = config;
    }

    uint64_t key = box_gpu_grass_hash(14695981039346656037ull, c->camera, sizeof(c->camera));
    key = box_gpu_grass_hash(key, c->window, sizeof(c->window));
    key = box_gpu_grass_hash(key, &config.growth[1], sizeof(uint32_t));
    if (ts) {
        key = box_gpu_grass_hash(key, &ts->written, sizeof(ts->written));
        key = box_gpu_grass_hash(key, ts->cells, (size_t)ts->cell_count * sizeof(uint32_t));
    }

    if (t) {
        key = box_gpu_grass_hash(key, &t->hash, sizeof(t->hash));
    }

    key = key ? key : 1u;
    if (key == c->key) {
        result = true;
        goto done;
    }

    box_gpu_grass_frame(packet, e, c, g->lod[2], BOX_GPU_GRASS_VIEW, &frame);
    if (!box_gpu_grass_frame_write(gpu, s, &frame, &offset)) {
        goto done;
    }

    uint32_t slots = c->n * c->n;
    box_gpu_queue_write_buffer(gpu->queue, c->work, 0, dispatch, sizeof(dispatch));
    box_gpu_compute_bind_group(pass, 0, terrain, 0, NULL);
    box_gpu_compute_bind_group(pass, 1, c->groups[BOX_GPU_GRASS_VALIDATE].group, 1, &offset);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&s->passes, BOX_GPU_GRASS_VALIDATE));
    box_gpu_compute_dispatch(pass,
        (slots + BOX_GPU_GRASS_SLOT_GROUP - 1u) / BOX_GPU_GRASS_SLOT_GROUP, 1, 1);
    box_gpu_compute_bind_group(pass, 1, c->groups[BOX_GPU_GRASS_GENERATE].group, 1, &offset);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&s->passes, BOX_GPU_GRASS_GENERATE));
    box_gpu_compute_dispatch_indirect(pass, c->work, 0);
    c->key = key;
    result = true;
done:
    return result;
}

bool box_gpu_grass_cull(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    box_gpu_grass_cache_t *c,
    const box_gpu_grass_frame_t *frame,
    uint32_t *offset)
{
    static const uint32_t dispatch[4] = { 0, 1, 1, 0 };
    uint32_t mode = (uint32_t)frame->window[2], l;
    uint32_t draws[BOX_GPU_GRASS_MODE_WORDS] = {0};
    uint32_t visible[BOX_GRASS_LODS] = {0};
    bool result = false;
    if (mode >= BOX_GPU_GRASS_MODES || !c->groups[BOX_GPU_GRASS_CULL].group ||
        !box_gpu_grass_frame_write(gpu, s, frame, offset))
    {
        goto done;
    }

    for (l = 0; l < BOX_GRASS_LODS; l ++) {
        draws[l * 4u] = 2u * (l == 0 ? 7u : l == 1 ? 3u : 1u) + 1u;
        draws[l * 4u + 2u] = l * BOX_GPU_GRASS_LOD_VERTICES;
    }

    box_gpu_queue_write_buffer(gpu->queue, c->state,
        (BOX_GPU_GRASS_TOP + 1u + mode * BOX_GRASS_LODS) * sizeof(uint32_t),
        visible, sizeof(visible));
    draws[BOX_GRASS_LODS * 4u] = c->lists[mode];
    draws[BOX_GRASS_LODS * 4u + 1u] = c->caps[mode];
    box_gpu_queue_write_buffer(gpu->queue, c->state,
        (uint64_t)mode * BOX_GPU_GRASS_MODE_WORDS * sizeof(uint32_t), draws, sizeof(draws));
    box_gpu_queue_write_buffer(gpu->queue, c->work,
        (BOX_GPU_GRASS_WORK_CULL + (uint64_t)mode * 4u) * sizeof(uint32_t), dispatch,
        sizeof(dispatch));
    uint32_t slots = c->n * c->n;
    box_gpu_compute_bind_group(pass, 0, s->empty_group, 0, NULL);
    box_gpu_compute_bind_group(pass, 1, c->groups[BOX_GPU_GRASS_PATCHES].group, 1, offset);
    box_gpu_compute_bind_group(pass, 2, s->hiz ? s->hiz : s->no_hiz, 0, NULL);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&s->passes, BOX_GPU_GRASS_PATCHES));
    box_gpu_compute_dispatch(pass,
        (slots + BOX_GPU_GRASS_SLOT_GROUP - 1u) / BOX_GPU_GRASS_SLOT_GROUP, 1, 1);
    if (c->pool * BOX_GPU_GRASS_PAGE > c->caps[mode]) {
        box_gpu_compute_bind_group(pass, 1, c->groups[BOX_GPU_GRASS_COUNT_VISIBLE].group,
            1, offset);
        box_gpu_compute_bind_pipeline(pass,
            box_gpu_compute_set_pipeline(&s->passes, BOX_GPU_GRASS_COUNT_VISIBLE));
        box_gpu_compute_dispatch_indirect(pass, c->work,
            (BOX_GPU_GRASS_WORK_CULL + (uint64_t)mode * 4u) * sizeof(uint32_t));
    }

    box_gpu_compute_bind_group(pass, 1, c->groups[BOX_GPU_GRASS_CULL].group, 1, offset);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&s->passes, BOX_GPU_GRASS_CULL));
    box_gpu_compute_dispatch_indirect(pass, c->work,
        (BOX_GPU_GRASS_WORK_CULL + (uint64_t)mode * 4u) * sizeof(uint32_t));
    result = true;
done:
    return result;
}

int32_t box_gpu_grass_draws(
    WGPURenderPassEncoder pass,
    const box_gpu_grass_cache_t *c,
    int32_t mode,
    uint32_t offset)
{
    uint32_t l;
    box_gpu_pass_bind_group(pass, 1, c->draw_group.group, 1, &offset);
    for (l = 0; l < BOX_GRASS_LODS; l ++) {
        box_gpu_pass_draw_indirect(pass, c->state,
            ((uint64_t)mode * BOX_GPU_GRASS_MODE_WORDS + l * 4u) * sizeof(uint32_t));
    }

    return BOX_GRASS_LODS;
}

#endif
