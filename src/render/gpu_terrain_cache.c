/**
 * @file render/gpu_terrain_cache.c
 * @brief The material caches of the terrains with a biome of the WebGPU backend: the layers of
 * the palette of a terrain baked in its frame into pages at levels of texels doubling in size,
 * which its fragments read at the level of their footprint through a page table.
 *
 * A page is wanted where the fragments of the feedback pass of a view showed it, and where the
 * tiles under it can show texels a few levels finer in a pixel of the camera; the coarsest levels
 * always. The pages nobody wants are taken by new ones, the least recently wanted first.
 *
 * A page bakes when first wanted and again when its tiles or the palette changed, coarse levels
 * first, within a budget of GPU time per packet that spreads its work (but for the pages the
 * pinned levels lack, so the tiles draw from the first packet), showing what it held until then.
 */

#include "gpu.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include "gpu_material.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_blend.h"
#include "../terrain/terrain.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Updates in a row the pool holds more than BOX_GPU_TERRAIN_POOL_SLACK times the pages it wants
 * before it gives the rest back */
#define BOX_GPU_TERRAIN_POOL_SHRINK (60)
#define BOX_GPU_TERRAIN_POOL_SLACK (1.25f)

/** Coarsest levels every page of which under a tile is wanted */
#define BOX_GPU_TERRAIN_PINNED (3)

/** Levels a page is wanted ahead of its footprint, so it is baked before it shows */
#define BOX_GPU_TERRAIN_PREFETCH (0.25f)

/** Levels coarser than the footprint the camera wants the pages it can see the tiles under,
 * which show until the fragments tell which pages they want */
#define BOX_GPU_TERRAIN_AHEAD (3.0f)

/** Step of the bias of the level of the footprint while the pool is full */
#define BOX_GPU_TERRAIN_BIAS_STEP (0.5f)

/** Terrains a view updates the caches of at most */
#define BOX_GPU_TERRAIN_CACHES (8)

/** Seconds a page baked after the first update of its cache fades in over (TERRAIN_FADE) */
#define BOX_GPU_TERRAIN_FADE (0.25f)

/** Bit of the dirty levels of a cache for the rows of the table with the times pages were born */
#define BOX_GPU_TERRAIN_BORN_DIRTY (1u << 31)

/** Rows of the page table after the windows with the time each page of the pool was born */
#define BOX_GPU_TERRAIN_BORN_ROWS \
    ((BOX_GPU_TERRAIN_POOL_COLUMNS * BOX_GPU_TERRAIN_POOL_ROWS + BOX_GPU_TERRAIN_WINDOW - 1) / \
        BOX_GPU_TERRAIN_WINDOW)

/** Bit of an entry of the page table whose page fades in (TERRAIN_PAGE_FADING) */
#define BOX_GPU_TERRAIN_PAGE_FADING (0x01000000u)

/** Bit of an entry of the page table with a resident page (TERRAIN_PAGE_VALID) */
#define BOX_GPU_TERRAIN_PAGE_VALID (0x80000000u)

/** A tile that draws as the wants of a cache see it */
typedef struct box_gpu_terrain_cache_tile_t {
    float min[2];           /**< Corner of the tile in the frame of the terrain, x and z */
    float max[2];           /**< Opposite corner */
    float low;              /**< Lowest height */
    float high;             /**< Highest height */
    float slope;            /**< Steepest slope it can have */
    uint64_t key;           /**< Level, column and row of the tile */
    uint64_t hash;          /**< Hash of its slot, of the heights and control in it and of its
                             *   morph where it changes the control */
} box_gpu_terrain_cache_tile_t;

/** A page a view wants */
typedef struct box_gpu_terrain_want_page_t {
    int32_t level;          /**< Level */
    int32_t x;              /**< Column */
    int32_t z;              /**< Row */
} box_gpu_terrain_want_page_t;

/** What the wants of a cache follow */
typedef struct box_gpu_terrain_want_t {
    const box_gpu_terrain_cache_t *cache; /**< The cache */
    const box_gpu_terrain_cache_tile_t *tiles; /**< The tiles that draw */
    int32_t tile_count;     /**< Tiles */
    int32_t *lists;         /**< Tiles under a page of each level, tile_count per level */
    float camera[3];        /**< Camera in the frame of the terrain */
    float planes[6][4];     /**< Frustum of the camera in the frame of the terrain */
    int32_t plane_count;    /**< Planes */
    float angle;            /**< Edge of a pixel per meter of distance, or in meters for an
                             *   orthographic camera */
    bool ortho;             /**< The camera is orthographic */
    float anisotropy;       /**< Anisotropic samples of the sampler */
    float bias;             /**< Bias of the level of the footprint */
    ecs_vec_t pages;        /**< box_gpu_terrain_want_page_t, coarse levels first */
} box_gpu_terrain_want_t;

/** The terrain of a cache a view updates, and its tiles */
typedef struct box_gpu_terrain_cache_job_t {
    box_gpu_blend_group_t *group; /**< The blend group of the terrain */
    const box_render_batch_t *batch; /**< A batch of its tiles */
    const box_render_terrain_bake_t *rep; /**< A tile whose frame the pages take */
    box_gpu_mesh_t *mesh;   /**< The grid mesh of its tiles */
    const box_render_terrain_index_t *index; /**< The terrain index */
    uint32_t base;          /**< Word offset of the terrain index in the index buffer */
    ecs_vec_t tiles;        /**< box_gpu_terrain_cache_tile_t */
    ecs_vec_t slots;        /**< box_gpu_visible_t of the tiles, for the feedback pass */
} box_gpu_terrain_cache_job_t;

/** Get the key of a page of a level.
 *
 * @param level The level
 * @param x Column of the page
 * @param z Row of the page
 * @return The key
 */
static uint64_t box_gpu_terrain_page_key(
    int32_t level,
    int32_t x,
    int32_t z)
{
    const uint64_t mask = (1u << 28) - 1u;
    uint64_t ux = (uint64_t)((uint32_t)x + (1u << 27)) & mask;
    uint64_t uz = (uint64_t)((uint32_t)z + (1u << 27)) & mask;

    return ((uint64_t)(level + 1) << 56) | (ux << 28) | uz;
}

/** Get the edge of a page of a level in meters.
 *
 * @param c The cache
 * @param level The level
 * @return Meters
 */
static double box_gpu_terrain_page_span(
    const box_gpu_terrain_cache_t *c,
    int32_t level)
{
    return ldexp((double)c->texel * (double)BOX_GPU_TERRAIN_PAGE, level);
}

/** Get the entry of the page table of a level for a page of the window of the level.
 *
 * @param c The cache
 * @param level The level
 * @param x Column of the page
 * @param z Row of the page
 * @return The entry, NULL outside the window
 */
static uint32_t* box_gpu_terrain_entry(
    box_gpu_terrain_cache_t *c,
    int32_t level,
    int32_t x,
    int32_t z)
{
    int32_t i = x - c->origins[level][0], j = z - c->origins[level][1];
    uint32_t *result = NULL;
    if (i >= 0 && j >= 0 && i < BOX_GPU_TERRAIN_WINDOW && j < BOX_GPU_TERRAIN_WINDOW) {
        result = &c->entries[((size_t)level * BOX_GPU_TERRAIN_WINDOW + (size_t)j) *
            BOX_GPU_TERRAIN_WINDOW + (size_t)i];
    }

    return result;
}

/** Get the entry of the page table of the finest baked page at or above a level over a page.
 *
 * @param c The cache
 * @param level The level
 * @param x Column of the page
 * @param z Row of the page
 * @return The entry, 0 where no level holds the page
 */
static uint32_t box_gpu_terrain_best(
    box_gpu_terrain_cache_t *c,
    int32_t level,
    int32_t x,
    int32_t z)
{
    uint32_t result = 0;
    int32_t l;
    for (l = level; l < c->levels; l ++) {
        int32_t px = x >> (l - level), pz = z >> (l - level);
        uint32_t *e = l > level ? box_gpu_terrain_entry(c, l, px, pz) : NULL;
        if (e) {
            result = *e;
            break;
        }

        ecs_map_val_t *v = ecs_map_get(&c->lookup, box_gpu_terrain_page_key(l, px, pz));
        if (v && c->pool[*v - 1].baked) {
            result = (uint32_t)(*v - 1) | ((uint32_t)l << 16) | BOX_GPU_TERRAIN_PAGE_VALID;
            break;
        }
    }

    return result;
}

/** Fill the window of a level of the page table from the baked pages, after the windows of the
 * coarser levels.
 *
 * @param c The cache
 * @param level The level
 */
static void box_gpu_terrain_window_fill(
    box_gpu_terrain_cache_t *c,
    int32_t level)
{
    int32_t i, j;
    for (j = 0; j < BOX_GPU_TERRAIN_WINDOW; j ++) {
        for (i = 0; i < BOX_GPU_TERRAIN_WINDOW; i ++) {
            int32_t x = c->origins[level][0] + i, z = c->origins[level][1] + j;
            *box_gpu_terrain_entry(c, level, x, z) = box_gpu_terrain_best(c, level, x, z);
        }
    }

    c->dirty |= 1u << level;
}

/** Point the page table at a page that baked, or away from a page that is taken, over the
 * pages of its level and the finer levels it covers.
 *
 * @param c The cache
 * @param index The page
 * @param resident Whether it baked, else it is taken
 */
static void box_gpu_terrain_table_page(
    box_gpu_terrain_cache_t *c,
    int32_t index,
    bool resident)
{
    const box_gpu_terrain_page_t *p = &c->pool[index];
    uint32_t entry = (uint32_t)index | ((uint32_t)p->level << 16) | BOX_GPU_TERRAIN_PAGE_VALID |
        (p->fading ? BOX_GPU_TERRAIN_PAGE_FADING : 0u);
    int32_t l;
    for (l = p->level; l >= 0; l --) {
        int32_t shift = p->level - l, x0, z0, x1, z1, x, z;
        x0 = p->x * (1 << shift);
        z0 = p->z * (1 << shift);
        x1 = x0 + (1 << shift);
        z1 = z0 + (1 << shift);
        x0 = x0 > c->origins[l][0] ? x0 : c->origins[l][0];
        z0 = z0 > c->origins[l][1] ? z0 : c->origins[l][1];
        x1 = x1 < c->origins[l][0] + BOX_GPU_TERRAIN_WINDOW
            ? x1 : c->origins[l][0] + BOX_GPU_TERRAIN_WINDOW;
        z1 = z1 < c->origins[l][1] + BOX_GPU_TERRAIN_WINDOW
            ? z1 : c->origins[l][1] + BOX_GPU_TERRAIN_WINDOW;
        for (z = z0; z < z1; z ++) {
            for (x = x0; x < x1; x ++) {
                uint32_t *e = box_gpu_terrain_entry(c, l, x, z);
                uint32_t had = (*e & BOX_GPU_TERRAIN_PAGE_VALID) ? (*e >> 16) & 0xFFu : 0xFFu;
                if (resident && had > (uint32_t)p->level) {
                    *e = entry;
                } else if (!resident && *e == entry) {
                    *e = box_gpu_terrain_best(c, p->level + 1, x >> shift >> 1,
                        z >> shift >> 1);
                }
            }
        }

        if (x0 < x1 && z0 < z1) {
            c->dirty |= 1u << l;
        }
    }
}

/** Take a page of the pool from its place, which leaves the table pointing at the pages above.
 *
 * @param c The cache
 * @param index The page
 */
static void box_gpu_terrain_page_drop(
    box_gpu_terrain_cache_t *c,
    int32_t index)
{
    box_gpu_terrain_page_t *p = &c->pool[index];
    if (p->level < 0) {
        goto done;
    }

    if (p->baked) {
        box_gpu_terrain_table_page(c, index, false);
    }

    ecs_map_remove(&c->lookup, box_gpu_terrain_page_key(p->level, p->x, p->z));
    p->level = -1;
    p->baked = false;
    p->stale = false;
done:
    return;
}

/** Release the textures and pages of a cache, keeping its maps, so it starts again empty.
 *
 * @param gpu The backend
 * @param c The cache
 */
static void box_gpu_terrain_cache_clear(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *c)
{
    int32_t i;
    gpu->gauge.terrain_cache_bytes -= box_gpu_terrain_pool_bytes(c);
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        BOX_GPU_RELEASE(c->views[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(c->maps[i], wgpuTextureRelease);
    }

    BOX_GPU_RELEASE(c->table_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(c->table, wgpuTextureRelease);
    ecs_os_free(c->pool);
    ecs_os_free(c->free);
    ecs_os_free(c->entries);
    c->pool = NULL;
    c->free = NULL;
    c->entries = NULL;
    c->capacity = 0;
    c->surplus = 0;
    c->free_count = 0;
    c->levels = 0;
    c->bias = 0.0f;
    c->requested_bias = 0.0f;
    c->dirty = 0;
    ecs_map_clear(&c->lookup);
    ecs_os_free(c->drawn);
    c->drawn = NULL;
    c->drawn_count = 0;
    c->requested_count = 0;
    c->epoch ++;
    c->version ++;
}

void box_gpu_terrain_cache_free(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *cache)
{
    int32_t i;
    if (!cache) {
        goto done;
    }

    box_gpu_terrain_cache_clear(gpu, cache);
    BOX_GPU_RELEASE(cache->wind_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(cache->wind, wgpuTextureRelease);
    BOX_GPU_RELEASE(cache->staging, wgpuBufferRelease);
    BOX_GPU_RELEASE(cache->params, wgpuBufferRelease);
    BOX_GPU_RELEASE(cache->wind_params, wgpuBufferRelease);
    BOX_GPU_RELEASE(cache->feedback, wgpuBufferRelease);
    BOX_GPU_RELEASE(cache->slots, wgpuBufferRelease);
    for (i = 0; i < BOX_GPU_TERRAIN_FEEDBACKS; i ++) {
        box_gpu_readback_fini(&cache->feedbacks[i].copy);
    }

    for (i = 0; gpu->terrain && i < gpu->terrain->cache_count; i ++) {
        if (gpu->terrain->caches[i] == cache) {
            gpu->terrain->caches[i] = NULL;
        }
    }

    ecs_os_free(cache->requested);
    ecs_map_fini(&cache->lookup);
    ecs_os_free(cache);
done:
    return;
}

void box_gpu_terrain_cache_fini(
    box_gpu_t *gpu)
{
    box_gpu_terrain_pages_fini(gpu);
    BOX_GPU_RELEASE(gpu->terrain->feedback_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(gpu->terrain->feedback_target, wgpuTextureRelease);
    BOX_GPU_RELEASE(gpu->terrain->feedback_layout, wgpuBindGroupLayoutRelease);
}

int32_t box_gpu_terrain_cache_entries(
    box_gpu_t *gpu,
    const box_gpu_terrain_cache_t *cache,
    WGPUBindGroupEntry *out)
{
    static const uint32_t bindings[BOX_GPU_TERRAIN_PAGE_LAYERS] = {
        BOX_GPU_BLEND_PAGES, BOX_GPU_BLEND_PAGE_NORMAL, BOX_GPU_BLEND_PAGE_ORMH };
    bool pages = cache && cache->views[0];
    int32_t i;
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        out[i] = (WGPUBindGroupEntry){
            .binding = bindings[i],
            .textureView = pages ? cache->views[i] : box_gpu_placeholder_view(gpu,
                &(box_gpu_placeholder_t){ .format = WGPUTextureFormat_RGBA8Unorm })
        };
    }

    out[i ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_PAGE_TABLE,
        .textureView = pages ? cache->table_view : box_gpu_placeholder_view(gpu,
            &(box_gpu_placeholder_t){ .format = WGPUTextureFormat_R32Uint })
    };
    out[i ++] = (WGPUBindGroupEntry){
        .binding = BOX_GPU_BLEND_WIND,
        .textureView = cache && cache->wind_view ? cache->wind_view
            : box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
                .format = BOX_GPU_TERRAIN_WIND_FORMAT })
    };

    return i;
}

/** Get the edge of a texel of level 0 of the cache of a terrain blend: half a texel of its
 * finest material, at most a decimeter and at least a millimeter.
 *
 * @param g The blend group
 * @return Meters
 */
static float box_gpu_terrain_cache_texel(
    const box_gpu_blend_group_t *g)
{
    const box_gpu_blend_array_t *a = g->arrays[BOX_RENDER_BLEND_ALBEDO];
    float width = a && a->texture ? (float)wgpuTextureGetWidth(a->texture) : 512.0f;
    float result = 0.1f;
    uint32_t s;
    for (s = 0; s < g->blend.count && s < BOX_RENDER_BLEND_SLICES; s ++) {
        float scale = g->blend.materials[s].scale;
        if (isfinite(scale) && scale > 0.0f) {
            float texel = 0.5f / (scale * width);
            result = texel < result ? texel : result;
        }
    }

    return result < 0.001f ? 0.001f : result;
}

/** A page of a pool a shrink may move a page beyond it into, free pages first, then the least
 * recently wanted */
typedef struct box_gpu_terrain_place_t {
    int64_t used;           /**< Frame it was last wanted, INT64_MIN when free */
    int32_t index;          /**< The page */
} box_gpu_terrain_place_t;

/** Order the places of a shrink, free pages first, then the least recently wanted.
 *
 * @param a A place
 * @param b A place
 * @return Order
 */
static int box_gpu_terrain_place_cmp(
    const void *a,
    const void *b)
{
    int64_t ua = ((const box_gpu_terrain_place_t*)a)->used;
    int64_t ub = ((const box_gpu_terrain_place_t*)b)->used;

    return (ua > ub) - (ua < ub);
}

/** Move the pages of a pool beyond a capacity into the free and least recently wanted pages
 * below it, which the move drops, and copy them into the maps that hold that capacity.
 *
 * @param c The cache
 * @param encoder The encoder of the frame
 * @param made The maps of the capacity
 * @param capacity Pages that stay
 */
static void box_gpu_terrain_pool_compact(
    box_gpu_terrain_cache_t *c,
    WGPUCommandEncoder encoder,
    WGPUTexture *made,
    int32_t capacity)
{
    box_gpu_terrain_place_t *order = ecs_os_malloc_n(box_gpu_terrain_place_t, capacity);
    int32_t i, next = 0;
    for (i = 0; i < capacity; i ++) {
        order[i] = (box_gpu_terrain_place_t){
            .used = c->pool[i].level < 0 ? INT64_MIN : c->pool[i].used, .index = i };
    }

    qsort(order, (size_t)capacity, sizeof(box_gpu_terrain_place_t), box_gpu_terrain_place_cmp);
    for (i = capacity; i < c->capacity; i ++) {
        box_gpu_terrain_page_t page = c->pool[i];
        if (page.level < 0) {
            continue;
        }

        int32_t to = next < capacity ? order[next ++].index : -1;
        bool keep = page.baked && to >= 0 &&
            (c->pool[to].level < 0 || c->pool[to].used < page.used);
        box_gpu_terrain_page_drop(c, i);
        if (!keep) {
            next -= to >= 0 ? 1 : 0;
            continue;
        }

        box_gpu_terrain_page_drop(c, to);
        c->pool[to] = page;
        ecs_map_insert(&c->lookup, box_gpu_terrain_page_key(page.level, page.x, page.z),
            (ecs_map_val_t)to + 1u);
        box_gpu_terrain_table_page(c, to, true);
        box_gpu_terrain_page_copy(encoder, c->maps, made, i, to);
        c->dirty |= BOX_GPU_TERRAIN_BORN_DIRTY;
    }

    ecs_os_free(order);
}

/** Make the maps of a cache hold a number of pages, keeping the pages it holds, those beyond a
 * smaller number moved into the free and least recently wanted pages below it.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param c The cache
 * @param capacity Pages, a whole number of rows
 */
static void box_gpu_terrain_cache_resize(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_terrain_cache_t *c,
    int32_t capacity)
{
    const uint32_t texels = BOX_GPU_TERRAIN_PAGE_TEXELS;
    uint32_t width = BOX_GPU_TERRAIN_POOL_COLUMNS * texels;
    uint32_t rows = (uint32_t)capacity / BOX_GPU_TERRAIN_POOL_COLUMNS;
    uint32_t kept = (uint32_t)(capacity < c->capacity ? capacity : c->capacity) /
        BOX_GPU_TERRAIN_POOL_COLUMNS;
    WGPUTexture made[BOX_GPU_TERRAIN_PAGE_LAYERS];
    int32_t i;
    gpu->gauge.terrain_cache_bytes -= box_gpu_terrain_pool_bytes(c);
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        made[i] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
                WGPUTextureUsage_CopySrc,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, rows * texels, 1 },
            .format = box_gpu_terrain_page_format(c->codec, (uint32_t)i),
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        if (c->maps[i] && kept) {
            box_gpu_encoder_copy_texture(encoder,
                &(WGPUTexelCopyTextureInfo){ .texture = c->maps[i],
                    .aspect = WGPUTextureAspect_All },
                &(WGPUTexelCopyTextureInfo){ .texture = made[i], .aspect = WGPUTextureAspect_All },
                &(WGPUExtent3D){ width, kept * texels, 1 });
        }
    }

    if (capacity < c->capacity) {
        box_gpu_terrain_pool_compact(c, encoder, made, capacity);
    }

    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        BOX_GPU_RELEASE(c->views[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(c->maps[i], wgpuTextureRelease);
        c->maps[i] = made[i];
        c->views[i] = wgpuTextureCreateView(made[i], NULL);
    }

    c->pool = ecs_os_realloc_n(c->pool, box_gpu_terrain_page_t, capacity);
    c->free = ecs_os_realloc_n(c->free, int32_t, capacity);
    for (i = c->capacity; i < capacity; i ++) {
        c->pool[i] = (box_gpu_terrain_page_t){ .level = -1 };
    }

    c->capacity = capacity;
    c->free_count = 0;
    for (i = capacity - 1; i >= 0; i --) {
        if (c->pool[i].level < 0) {
            c->free[c->free_count ++] = i;
        }
    }

    c->surplus = 0;
    c->version ++;
    gpu->gauge.terrain_cache_bytes += box_gpu_terrain_pool_bytes(c);
    gpu->gauge.terrain_cache_codec = (box_render_texture_codec_t)c->codec;
}

/** Start a cache over for a texel and levels: no pages, an empty table.
 *
 * @param gpu The backend
 * @param c The cache
 * @param texel Edge of a texel of level 0
 * @param levels Levels
 * @param codec Codec of the maps
 */
static void box_gpu_terrain_cache_reset(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *c,
    float texel,
    int32_t levels,
    uint32_t codec)
{
    box_gpu_terrain_cache_clear(gpu, c);
    c->texel = texel;
    c->levels = levels;
    c->codec = codec;
    c->fades = false;
    c->ready = false;
    c->entries = ecs_os_calloc_n(uint32_t,
        levels * BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_WINDOW);
    c->table = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
        .dimension = WGPUTextureDimension_2D,
        .size = { BOX_GPU_TERRAIN_WINDOW,
            (uint32_t)(levels * BOX_GPU_TERRAIN_WINDOW + BOX_GPU_TERRAIN_BORN_ROWS), 1 },
        .format = WGPUTextureFormat_R32Uint,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    c->table_view = wgpuTextureCreateView(c->table, NULL);
    ecs_os_memset_n(c->origins, 0x7F, int32_t, BOX_GPU_TERRAIN_CACHE_LEVELS * 2);
}

/** Check whether a box in the frame of the terrain is in front of every plane of the frustum.
 *
 * @param w The wants
 * @param min Lowest corner
 * @param max Highest corner
 * @return Whether it may be seen
 */
static bool box_gpu_terrain_want_sees(
    const box_gpu_terrain_want_t *w,
    const float *min,
    const float *max)
{
    bool result = true;
    int32_t i;
    for (i = 0; i < w->plane_count && result; i ++) {
        const float *p = w->planes[i];
        float x = p[0] >= 0.0f ? max[0] : min[0];
        float y = p[1] >= 0.0f ? max[1] : min[1];
        float z = p[2] >= 0.0f ? max[2] : min[2];
        result = p[0] * x + p[1] * y + p[2] * z + p[3] >= 0.0f;
    }

    return result;
}

/** Get the lowest level of the footprint of a pixel on a box under the tiles of a page: the
 * pixel at the nearest point of the box to the camera, seen at the steepest angle the ground
 * of its tiles allows.
 *
 * @param w The wants
 * @param min Lowest corner of the box
 * @param max Highest corner
 * @param slope Steepest slope of its tiles
 * @return The level, before the bias
 */
static float box_gpu_terrain_want_level(
    const box_gpu_terrain_want_t *w,
    const float *min,
    const float *max,
    float slope)
{
    float d2 = 0.0f, dy, d, facing, footprint;
    int32_t k;
    for (k = 0; k < 3; k ++) {
        float c = w->camera[k];
        float e = c < min[k] ? min[k] - c : c > max[k] ? c - max[k] : 0.0f;
        d2 += e * e;
    }

    d = sqrtf(d2);
    d = d > 1e-3f ? d : 1e-3f;
    dy = fabsf(w->camera[1] - min[1]) > fabsf(w->camera[1] - max[1])
        ? fabsf(w->camera[1] - min[1]) : fabsf(w->camera[1] - max[1]);
    facing = dy / d + slope;
    facing = facing < 1.0f ? facing : 1.0f;
    footprint = 1.0f / (w->anisotropy * (facing > 1e-4f ? facing : 1e-4f));
    footprint = footprint > 1.0f / sqrtf(1.0f + slope * slope)
        ? footprint : 1.0f / sqrtf(1.0f + slope * slope);
    footprint *= w->ortho ? w->angle : d * w->angle;

    return log2f(footprint / w->cache->texel);
}

/** Want a page and the pages under it the camera needs, from the tiles of the page above it.
 *
 * @param w The wants
 * @param level Level of the page
 * @param x Column of the page
 * @param z Row of the page
 * @param parent Tiles under the page above it
 * @param count Tiles in parent
 */
static void box_gpu_terrain_want_page(
    box_gpu_terrain_want_t *w,
    int32_t level,
    int32_t x,
    int32_t z,
    const int32_t *parent,
    int32_t count)
{
    const box_gpu_terrain_cache_t *c = w->cache;
    double span = box_gpu_terrain_page_span(c, level);
    float min[3] = { (float)(x * span), 1e30f, (float)(z * span) };
    float max[3] = { (float)((x + 1) * span), -1e30f, (float)((z + 1) * span) };
    float slope = 0.0f;
    int32_t *list = &w->lists[level * w->tile_count], n = 0, i, k;
    for (i = 0; i < count; i ++) {
        const box_gpu_terrain_cache_tile_t *t = &w->tiles[parent[i]];
        if (t->max[0] <= min[0] || t->min[0] >= max[0] || t->max[1] <= min[2] ||
            t->min[1] >= max[2])
        {
            continue;
        }

        list[n ++] = parent[i];
        min[1] = t->low < min[1] ? t->low : min[1];
        max[1] = t->high > max[1] ? t->high : max[1];
        slope = t->slope > slope ? t->slope : slope;
    }

    bool pinned = level >= c->levels - BOX_GPU_TERRAIN_PINNED;
    bool seen = n && box_gpu_terrain_want_sees(w, min, max);
    if (!n || (!seen && !pinned)) {
        goto done;
    }

    float lambda = box_gpu_terrain_want_level(w, min, max, slope) + w->bias;
    int32_t ox = x - c->origins[level][0], oz = z - c->origins[level][1];
    bool inside = ox >= 0 && oz >= 0 && ox < BOX_GPU_TERRAIN_WINDOW &&
        oz < BOX_GPU_TERRAIN_WINDOW;
    if (inside && (pinned || lambda < (float)level + 1.0f + BOX_GPU_TERRAIN_PREFETCH)) {
        *ecs_vec_append_t(NULL, &w->pages, box_gpu_terrain_want_page_t) =
            (box_gpu_terrain_want_page_t){ .level = level, .x = x, .z = z };
    }

    if (!level || !seen || lambda >= (float)level + BOX_GPU_TERRAIN_PREFETCH) {
        goto done;
    }

    for (k = 0; k < 4; k ++) {
        box_gpu_terrain_want_page(w, level - 1, x * 2 + (k & 1), z * 2 + (k >> 1), list, n);
    }

done:
    return;
}

/** Collect the pages a camera wants of a cache, coarse levels first.
 *
 * @param w The wants, with the cache, tiles, camera and frustum
 * @param bounds Corners of the tiles, min x, min z, max x, max z
 */
static void box_gpu_terrain_want(
    box_gpu_terrain_want_t *w,
    const float *bounds)
{
    const box_gpu_terrain_cache_t *c = w->cache;
    int32_t top = c->levels - 1, x, z, i;
    double span = box_gpu_terrain_page_span(c, top);
    int32_t *all = ecs_os_malloc_n(int32_t, w->tile_count);
    for (i = 0; i < w->tile_count; i ++) {
        all[i] = i;
    }

    ecs_vec_clear(&w->pages);
    for (z = (int32_t)floor(bounds[1] / span); z <= (int32_t)floor(bounds[3] / span); z ++) {
        for (x = (int32_t)floor(bounds[0] / span); x <= (int32_t)floor(bounds[2] / span); x ++) {
            box_gpu_terrain_want_page(w, top, x, z, all, w->tile_count);
        }
    }

    ecs_os_free(all);
}

/** Set up the camera of the wants of a job from a view: its position and frustum in the frame
 * of the terrain and the edge of a pixel.
 *
 * @param w The wants
 * @param v The view
 * @param frame Origin of the frame of the terrain relative to the render origin
 * @param width Width the view renders at
 * @param height Height the view renders at
 */
static void box_gpu_terrain_want_camera(
    box_gpu_terrain_want_t *w,
    const box_render_view_t *v,
    const float *frame,
    uint32_t width,
    uint32_t height)
{
    const Camera *cam = &v->camera_data;
    mat4 proj, m;
    int32_t i, j, k;
    box_camera_projection(cam, (float)width, (float)height, proj);
    glm_mat4_mul(proj, ECS_CONST_CAST(vec4*, v->view_matrix), m);
    for (k = 0; k < 3; k ++) {
        w->camera[k] = v->camera_transform[3][k] - frame[k];
    }

    w->ortho = cam->ortho;
    w->angle = 2.0f / (fabsf(proj[1][1]) * (float)(height ? height : 1u));
    w->plane_count = 0;
    for (i = cam->ortho ? 4 : 0; i < 6; i ++) {
        float plane[4];
        for (j = 0; j < 4; j ++) {
            if (i < 4) {
                plane[j] = m[j][3] + ((i & 1) ? -1.0f : 1.0f) * m[j][i / 2];
            } else {
                plane[j] = i == 4 ? m[j][3] - m[j][2] : m[j][2];
            }
        }

        float len = sqrtf(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        if (len <= 1e-12f) {
            continue;
        }

        float *out = w->planes[w->plane_count ++];
        for (j = 0; j < 4; j ++) {
            out[j] = plane[j] / len;
        }

        out[3] += out[0] * frame[0] + out[1] * frame[1] + out[2] * frame[2];
    }
}

/** Order tiles by key.
 *
 * @param a The first tile
 * @param b The second tile
 * @return Negative when a comes first
 */
static int box_gpu_terrain_tile_cmp(
    const void *a,
    const void *b)
{
    const box_gpu_terrain_cache_tile_t *ta = a, *tb = b;

    return (ta->key > tb->key) - (ta->key < tb->key);
}

/** Mark the baked pages under the tiles that changed since the last update stale: a tile whose
 * slot, heights or control changed, a tile that draws for the first time and one that no longer
 * draws. The cache keeps the tiles for the next update.
 *
 * @param c The cache
 * @param tiles The tiles that draw, sorted by key
 * @param count Tiles
 */
static void box_gpu_terrain_cache_changes(
    box_gpu_terrain_cache_t *c,
    const box_gpu_terrain_cache_tile_t *tiles,
    int32_t count)
{
    ecs_vec_t rects;
    const box_gpu_terrain_cache_tile_t *last = c->drawn;
    int32_t i = 0, j = 0, k, p;
    ecs_vec_init_t(NULL, &rects, vec4, 0);
    while (i < count || j < c->drawn_count) {
        const box_gpu_terrain_cache_tile_t *changed = NULL;
        if (j == c->drawn_count || (i < count && tiles[i].key < last[j].key)) {
            changed = &tiles[i ++];
        } else if (i == count || last[j].key < tiles[i].key) {
            changed = &last[j ++];
        } else {
            changed = tiles[i].hash != last[j].hash ? &tiles[i] : NULL;
            i ++;
            j ++;
        }

        if (changed) {
            float *r = *ecs_vec_append_t(NULL, &rects, vec4);
            r[0] = changed->min[0];
            r[1] = changed->min[1];
            r[2] = changed->max[0];
            r[3] = changed->max[1];
        }
    }

    const float *list = ecs_vec_first(&rects);
    for (p = 0; p < c->capacity && ecs_vec_count(&rects); p ++) {
        box_gpu_terrain_page_t *page = &c->pool[p];
        if (page->level < 0 || !page->baked) {
            continue;
        }

        double span = box_gpu_terrain_page_span(c, page->level);
        float x0 = (float)(page->x * span), z0 = (float)(page->z * span);
        float x1 = (float)((page->x + 1) * span), z1 = (float)((page->z + 1) * span);
        for (k = 0; k < ecs_vec_count(&rects) && !page->stale; k ++) {
            const float *r = &list[k * 4];
            page->stale = r[0] < x1 && r[2] > x0 && r[1] < z1 && r[3] > z0;
        }
    }

    ecs_vec_fini_t(NULL, &rects, vec4);
    c->drawn = ecs_os_realloc_n(c->drawn, box_gpu_terrain_cache_tile_t, count ? count : 1);
    ecs_os_memcpy_n(c->drawn, tiles, box_gpu_terrain_cache_tile_t, count);
    c->drawn_count = count;
}

/** Take a page of the pool for a wanted page: a free one, else the one wanted least recently
 * that the packet does not want.
 *
 * @param c The cache
 * @param frame Frame of the packet
 * @return The page, -1 when every page is wanted
 */
static int32_t box_gpu_terrain_page_take(
    box_gpu_terrain_cache_t *c,
    int64_t frame)
{
    int32_t result = -1, i;
    int64_t oldest = frame;
    if (c->free_count) {
        result = c->free[-- c->free_count];
        goto done;
    }

    for (i = 0; i < c->capacity; i ++) {
        if (c->pool[i].used < oldest) {
            oldest = c->pool[i].used;
            result = i;
        }
    }

    if (result >= 0) {
        box_gpu_terrain_page_drop(c, result);
    }

done:
    return result;
}

bool box_gpu_terrain_cache_bind(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    box_gpu_mesh_t *m,
    WGPUBindGroup group,
    uint32_t view_offset,
    int32_t kind)
{
    const box_gpu_layout_t *const *layouts = kind == BoxGpuTerrainPassFeedback
        ? gpu->terrain->feedback_layouts : gpu->terrain->bake_layouts;
    WGPURenderPipeline pipeline = box_gpu_terrain_page_pipeline(gpu, b,
        layouts[box_gpu_layered(b) ? 1 : 0], kind);
    WGPUBindGroup instances = box_gpu_instance_group(gpu, b->instances, m, true);
    WGPUBindGroup material = box_gpu_forward_group(gpu, packet, b);
    uint32_t draw = box_gpu_draw_kind(b, false);
    bool result = pipeline && instances && material;
    if (result) {
        box_gpu_pass_bind_pipeline(pass, pipeline);
        box_gpu_pass_bind_group(pass, 0, group, 1, &view_offset);
        box_gpu_pass_bind_group(pass, 1, material, 1, &draw);
        box_gpu_pass_bind_group(pass, 2, instances, 0, NULL);
    }

    return result;
}

/** Fill the parameters of a page bake (fs_terrain_page).
 *
 * Cell is the pixel of the corner of the page with its border in the scratch, tile the first
 * texel of the page in meters, the edge of a texel and the border, grid the heights of a slot of
 * the grid mesh and info the terrain index and the instance slot of the tile of the frame.
 *
 * @param c The cache
 * @param job The job
 * @param page The page
 * @param at Place of the page in the scratch
 * @param out Receives the parameters
 */
static void box_gpu_terrain_page_params(
    const box_gpu_terrain_cache_t *c,
    const box_gpu_terrain_cache_job_t *job,
    const box_gpu_terrain_page_t *page,
    uint32_t at,
    box_gpu_terrain_bake_params_t *out)
{
    uint32_t w = box_gpu_terrain_tile_texels(job->mesh);
    double span = box_gpu_terrain_page_span(c, page->level);
    ecs_os_memset_t(out, 0, box_gpu_terrain_bake_params_t);
    out->cell[0] = (float)((at % BOX_GPU_TERRAIN_SCRATCH_COLUMNS) * BOX_GPU_TERRAIN_PAGE_TEXELS);
    out->cell[1] = (float)((at / BOX_GPU_TERRAIN_SCRATCH_COLUMNS) * BOX_GPU_TERRAIN_PAGE_TEXELS);
    out->cell[2] = (float)BOX_GPU_TERRAIN_PAGE_TEXELS;
    out->cell[3] = (float)page->level;
    out->tile[0] = (float)(page->x * span);
    out->tile[1] = (float)(page->z * span);
    out->tile[2] = (float)ldexp((double)c->texel, page->level);
    out->tile[3] = (float)BOX_GPU_TERRAIN_PAGE_BORDER;
    out->grid[1] = (float)(((w * 4u + 255u) & ~255u) / 4u);
    out->grid[2] = (float)w;
    out->grid[3] = (float)(w - 2u * BOX_TERRAIN_BORDER);
    out->info[0] = job->base;
    out->info[1] = job->rep->instance;
}

/** Bake pages of a cache into its pool, a pass into the scratch images of as many rows as its
 * pages take per BOX_GPU_TERRAIN_SCRATCH_PAGES pages copied into the pool after it, and point
 * the page table at the pages baked for the first time.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param job The job
 * @param group The bind group of the view
 * @param view_offset Dynamic offset of the view in it
 * @param list The pages
 * @param count Pages in list
 * @param timing Read back of the timestamps of the bakes, -1 for none, only with pages of one
 *               pass
 * @return Pages baked
 */
static int32_t box_gpu_terrain_cache_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_gpu_terrain_cache_job_t *job,
    WGPUBindGroup group,
    uint32_t view_offset,
    const int32_t *list,
    int32_t count,
    int32_t timing)
{
    box_gpu_terrain_cache_t *c = job->group->cache;
    const uint32_t texels = BOX_GPU_TERRAIN_PAGE_TEXELS;
    const int32_t across = (int32_t)BOX_GPU_TERRAIN_SCRATCH_COLUMNS;
    uint32_t i, a;
    int32_t start, result = 0;
    uint8_t *params = NULL;
    if (!box_gpu_terrain_page_scratch(gpu, c->codec, 1)) {
        goto done;
    }

    params = ecs_os_calloc((ecs_size_t)((size_t)count * BOX_GPU_TERRAIN_BAKE_STRIDE));
    for (i = 0; i < (uint32_t)count; i ++) {
        box_gpu_terrain_page_params(c, job, &c->pool[list[i]],
            i % BOX_GPU_TERRAIN_SCRATCH_PAGES, (box_gpu_terrain_bake_params_t*)(void*)
            (params + (size_t)i * BOX_GPU_TERRAIN_BAKE_STRIDE));
    }

    box_gpu_buffer_reserve(gpu, &c->params, &c->params_size,
        (uint64_t)count * BOX_GPU_TERRAIN_BAKE_STRIDE, WGPUBufferUsage_Uniform, 256);
    box_gpu_queue_write_buffer(gpu->queue, c->params, 0, params,
        (size_t)count * BOX_GPU_TERRAIN_BAKE_STRIDE);
    WGPUBindGroup bake_group = box_gpu_terrain_bake_group(gpu, job->mesh, c->params);
    for (start = 0; start < count; start += (int32_t)BOX_GPU_TERRAIN_SCRATCH_PAGES) {
        int32_t end = start + (int32_t)BOX_GPU_TERRAIN_SCRATCH_PAGES, k;
        end = end < count ? end : count;
        uint32_t rows = (uint32_t)((end - start + across - 1) / across);
        box_gpu_terrain_page_scratch(gpu, c->codec, rows);
        WGPURenderPassColorAttachment attachments[BOX_GPU_TERRAIN_PAGE_LAYERS];
        for (a = 0; a < BOX_GPU_TERRAIN_PAGE_LAYERS; a ++) {
            attachments[a] = (WGPURenderPassColorAttachment){
                .view = gpu->terrain->page_targets[rows - 1u][a],
                .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
                .loadOp = WGPULoadOp_Clear,
                .storeOp = WGPUStoreOp_Store
            };
        }

        WGPUPassTimestampWrites writes;
        WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
            &(WGPURenderPassDescriptor){
                .timestampWrites = box_gpu_terrain_timing_writes(timing, 0, &writes, gpu),
                .colorAttachmentCount = BOX_GPU_TERRAIN_PAGE_LAYERS,
                .colorAttachments = attachments
            }, "terrain cache");
        bool ready = box_gpu_terrain_cache_bind(gpu, pass, packet, job->batch, job->mesh,
            group, view_offset, BoxGpuTerrainPassPage);
        for (k = start; ready && k < end; k ++) {
            const box_gpu_terrain_bake_params_t *p = (const box_gpu_terrain_bake_params_t*)
                (const void*)(params + (size_t)k * BOX_GPU_TERRAIN_BAKE_STRIDE);
            uint32_t offset = (uint32_t)k * BOX_GPU_TERRAIN_BAKE_STRIDE;
            box_gpu_pass_bind_group(pass, 3, bake_group, 1, &offset);
            wgpuRenderPassEncoderSetViewport(pass, p->cell[0], p->cell[1], p->cell[2],
                p->cell[2], 0.0f, 1.0f);
            wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)p->cell[0],
                (uint32_t)p->cell[1], texels, texels);
            box_gpu_pass_draw(pass, 3, 1, 0, 0);
        }

        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        if (ready && c->codec != BOX_RENDER_CODEC_NONE) {
            box_gpu_terrain_page_encode(gpu, encoder, c->codec, (uint32_t)(end - start),
                timing);
        }

        for (k = start; ready && k < end; k ++) {
            int32_t index = list[k];
            const box_gpu_terrain_bake_params_t *p = (const box_gpu_terrain_bake_params_t*)
                (const void*)(params + (size_t)k * BOX_GPU_TERRAIN_BAKE_STRIDE);
            box_gpu_terrain_page_store(gpu, encoder, c, rows, (uint32_t)p->cell[0],
                (uint32_t)p->cell[1], index);
            box_gpu_terrain_page_t *page = &c->pool[index];
            bool fresh = !page->baked;
            page->baked = true;
            page->stale = false;
            if (fresh) {
                page->born = c->fades ? c->now : -BOX_GPU_TERRAIN_FADE;
                page->fading = c->fades;
                c->dirty |= BOX_GPU_TERRAIN_BORN_DIRTY;
                box_gpu_terrain_table_page(c, index, true);
            }

            result ++;
        }
    }

    wgpuBindGroupRelease(bake_group);
    ecs_os_free(params);
done:
    return result;
}

/** Make the gust bands of a cache for the direction of the wind of the first far field of a
 * Grass on its terrain when it changed.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param job The job
 * @param group The bind group of the view
 * @param view_offset Dynamic offset of the view in it
 */
static void box_gpu_terrain_cache_wind(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_gpu_terrain_cache_job_t *job,
    WGPUBindGroup group,
    uint32_t view_offset)
{
    box_gpu_terrain_cache_t *c = job->group->cache;
    const box_render_grass_far_t *far = &job->group->grass[0];
    const uint32_t size = BOX_GPU_TERRAIN_WIND_SIZE;
    if (!far->config[1] || far->wind_strength[0] <= 0.0f ||
        (c->wind_view && c->wind_dir[0] == far->wind_field[0] &&
            c->wind_dir[1] == far->wind_field[1]))
    {
        goto done;
    }

    if (!c->wind) {
        c->wind = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { size, size, 1 },
            .format = BOX_GPU_TERRAIN_WIND_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
    }

    box_gpu_terrain_bake_params_t p = {
        .sun = { far->wind_field[0], 0.0f, far->wind_field[1], 0.0f }
    };
    if (!c->wind_params) {
        c->wind_params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = BOX_GPU_TERRAIN_BAKE_STRIDE
        });
    }

    box_gpu_queue_write_buffer(gpu->queue, c->wind_params, 0, &p, sizeof(p));
    WGPUBindGroup bake_group = box_gpu_terrain_bake_group(gpu, job->mesh, c->wind_params);
    WGPUTextureView target = wgpuTextureCreateView(c->wind, NULL);
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &(WGPURenderPassColorAttachment){
                .view = target,
                .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
                .loadOp = WGPULoadOp_Clear,
                .storeOp = WGPUStoreOp_Store
            }
        }, "terrain wind");
    bool ready = box_gpu_terrain_cache_bind(gpu, pass, packet, job->batch, job->mesh, group,
        view_offset, BoxGpuTerrainPassWind);
    if (ready) {
        uint32_t offset = 0;
        box_gpu_pass_bind_group(pass, 3, bake_group, 1, &offset);
        box_gpu_pass_draw(pass, 3, 1, 0, 0);
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(bake_group);
    if (ready) {
        if (!c->wind_view) {
            c->wind_view = target;
            c->version ++;
        } else {
            wgpuTextureViewRelease(target);
        }

        c->wind_dir[0] = far->wind_field[0];
        c->wind_dir[1] = far->wind_field[1];
    } else {
        wgpuTextureViewRelease(target);
    }

done:
    return;
}

/** Copy the uniforms of a cache into the BlendUniforms of its blend group and the rows of the
 * page table that changed into the table, in the order of the encoder, through its staging
 * buffer.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param g The blend group
 * @param anisotropy Anisotropic samples of the sampler
 */
static void box_gpu_terrain_cache_upload(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_blend_group_t *g,
    uint32_t anisotropy)
{
    box_gpu_terrain_cache_t *c = g->cache;
    const uint64_t level_bytes = (uint64_t)BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_WINDOW * 4u;
    box_gpu_terrain_cache_uniforms_t u = {0};
    int32_t l, levels = 0, ready = 0, i;
    uint64_t offset = 256;
    for (l = 0; l < c->levels; l ++) {
        u.origins[l / 2][(l & 1) * 2] = c->origins[l][0];
        u.origins[l / 2][(l & 1) * 2 + 1] = c->origins[l][1];
        levels += (c->dirty >> l) & 1u;
    }

    for (i = 0; i < c->capacity && !ready; i ++) {
        ready = c->pool[i].baked;
    }

    u.params[0] = c->texel;
    u.params[1] = c->bias;
    u.params[2] = (float)(anisotropy ? anisotropy : 1u);
    u.params[3] = (float)c->levels;
    u.layout[0] = BOX_GPU_TERRAIN_PAGE_BORDER;
    u.layout[1] = BOX_GPU_TERRAIN_POOL_COLUMNS;
    u.layout[2] = c->direct ? 2u : (uint32_t)ready;
    u.layout[3] = c->codec == BOX_RENDER_CODEC_ASTC ? 1u : 0u;
    u.wind[0] = c->wind_dir[0];
    u.wind[1] = c->wind_dir[1];
    u.wind[2] = c->wind_view ? 1.0f : 0.0f;
    u.wind[3] = c->fades ? c->now : 0.0f;
    bool uniforms = ecs_os_memcmp_t(&u, &c->written, box_gpu_terrain_cache_uniforms_t);
    bool born = (c->dirty & BOX_GPU_TERRAIN_BORN_DIRTY) != 0;
    if ((!uniforms && !levels && !born) || !g->uniforms) {
        goto done;
    }

    uint64_t born_bytes = (uint64_t)BOX_GPU_TERRAIN_BORN_ROWS * BOX_GPU_TERRAIN_WINDOW * 4u;
    box_gpu_buffer_reserve(gpu, &c->staging, &c->staging_size,
        256u + (uint64_t)levels * level_bytes + born_bytes, WGPUBufferUsage_CopySrc, 256);
    box_gpu_queue_write_buffer(gpu->queue, c->staging, 0, &u, sizeof(u));
    box_gpu_encoder_copy_buffer(encoder, c->staging, 0, g->uniforms,
        offsetof(box_gpu_blend_uniforms_t, cache), sizeof(u));
    c->written = u;
    for (l = 0; l < c->levels; l ++) {
        if (!((c->dirty >> l) & 1u)) {
            continue;
        }

        box_gpu_queue_write_buffer(gpu->queue, c->staging, offset,
            &c->entries[(size_t)l * BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_WINDOW],
            (size_t)level_bytes);
        box_gpu_encoder_copy_buffer_to_texture(encoder,
            &(WGPUTexelCopyBufferInfo){
                .layout = {
                    .offset = offset,
                    .bytesPerRow = BOX_GPU_TERRAIN_WINDOW * 4u,
                    .rowsPerImage = BOX_GPU_TERRAIN_WINDOW
                },
                .buffer = c->staging
            },
            &(WGPUTexelCopyTextureInfo){
                .texture = c->table,
                .origin = { 0, (uint32_t)(l * BOX_GPU_TERRAIN_WINDOW), 0 },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUExtent3D){ BOX_GPU_TERRAIN_WINDOW, BOX_GPU_TERRAIN_WINDOW, 1 });
        offset += level_bytes;
    }

    if (born) {
        float *times = ecs_os_calloc_n(float, BOX_GPU_TERRAIN_BORN_ROWS * BOX_GPU_TERRAIN_WINDOW);
        for (i = 0; i < c->capacity; i ++) {
            times[i] = c->pool[i].born;
        }

        box_gpu_queue_write_buffer(gpu->queue, c->staging, offset, times, (size_t)born_bytes);
        box_gpu_encoder_copy_buffer_to_texture(encoder,
            &(WGPUTexelCopyBufferInfo){
                .layout = {
                    .offset = offset,
                    .bytesPerRow = BOX_GPU_TERRAIN_WINDOW * 4u,
                    .rowsPerImage = BOX_GPU_TERRAIN_BORN_ROWS
                },
                .buffer = c->staging
            },
            &(WGPUTexelCopyTextureInfo){
                .texture = c->table,
                .origin = { 0, (uint32_t)(c->levels * BOX_GPU_TERRAIN_WINDOW), 0 },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUExtent3D){ BOX_GPU_TERRAIN_WINDOW, BOX_GPU_TERRAIN_BORN_ROWS, 1 });
        ecs_os_free(times);
    }

    c->dirty = 0;
done:
    return;
}

/** Get the levels of a cache over the tiles of a terrain: until a page of the coarsest level is
 * as wide as the tiles, at least the pinned levels.
 *
 * @param texel Edge of a texel of level 0
 * @param bounds Corners of the tiles, min x, min z, max x, max z
 * @return Levels
 */
static int32_t box_gpu_terrain_cache_levels(
    float texel,
    const float *bounds)
{
    double extent = fmax(bounds[2] - bounds[0], bounds[3] - bounds[1]);
    double page = (double)texel * BOX_GPU_TERRAIN_PAGE;
    int32_t result = (int32_t)ceil(log2(fmax(extent / page, 1.0))) + 1;
    result = result < BOX_GPU_TERRAIN_PINNED ? BOX_GPU_TERRAIN_PINNED : result;

    return result > BOX_GPU_TERRAIN_CACHE_LEVELS ? BOX_GPU_TERRAIN_CACHE_LEVELS : result;
}

/** Move the window of each level of a cache to the page of the camera, filling the windows that
 * moved again from the coarsest down.
 *
 * @param c The cache
 * @param camera Camera in the frame of the terrain
 */
static void box_gpu_terrain_cache_windows(
    box_gpu_terrain_cache_t *c,
    const float *camera)
{
    int32_t l;
    for (l = c->levels - 1; l >= 0; l --) {
        double span = box_gpu_terrain_page_span(c, l);
        int32_t x = (int32_t)floor(camera[0] / span) - BOX_GPU_TERRAIN_WINDOW / 2;
        int32_t z = (int32_t)floor(camera[2] / span) - BOX_GPU_TERRAIN_WINDOW / 2;
        if (x != c->origins[l][0] || z != c->origins[l][1]) {
            c->origins[l][0] = x;
            c->origins[l][1] = z;
            box_gpu_terrain_window_fill(c, l);
        }
    }
}

/** Order wanted pages by level, coarse first, then row and column.
 *
 * @param a The first page
 * @param b The second page
 * @return Negative when a comes first
 */
static int box_gpu_terrain_want_order(
    const void *a,
    const void *b)
{
    const box_gpu_terrain_want_page_t *pa = a, *pb = b;
    int result = (pb->level > pa->level) - (pb->level < pa->level);
    result = result ? result : (pa->z > pb->z) - (pa->z < pb->z);

    return result ? result : (pa->x > pb->x) - (pa->x < pb->x);
}

/** Collect the pages a job wants: those the fragments of the view wanted, in the windows, and
 * those the camera can see the tiles under BOX_GPU_TERRAIN_AHEAD levels coarser than the
 * footprint, which show where the fragments did not tell yet, with the coarsest levels.
 *
 * @param w The wants, with the camera
 * @param c The cache
 * @param bounds Corners of the tiles
 */
static void box_gpu_terrain_cache_wants(
    box_gpu_terrain_want_t *w,
    box_gpu_terrain_cache_t *c,
    const float *bounds)
{
    int32_t i, count = 0;
    w->bias = BOX_GPU_TERRAIN_AHEAD + c->bias;
    box_gpu_terrain_want(w, bounds);
    for (i = 0; i < c->requested_count; i ++) {
        const int32_t *r = &c->requested[i * 3];
        if (r[0] < c->levels && box_gpu_terrain_entry(c, r[0], r[1], r[2])) {
            *ecs_vec_append_t(NULL, &w->pages, box_gpu_terrain_want_page_t) =
                (box_gpu_terrain_want_page_t){ .level = r[0], .x = r[1], .z = r[2] };
        }
    }

    box_gpu_terrain_want_page_t *pages = ecs_vec_first(&w->pages);
    qsort(pages, (size_t)ecs_vec_count(&w->pages), sizeof(box_gpu_terrain_want_page_t),
        box_gpu_terrain_want_order);
    for (i = 0; i < ecs_vec_count(&w->pages); i ++) {
        if (!count || box_gpu_terrain_want_order(&pages[count - 1], &pages[i])) {
            pages[count ++] = pages[i];
        }
    }

    ecs_vec_set_count_t(NULL, &w->pages, box_gpu_terrain_want_page_t, count);
    int32_t limit = box_gpu_terrain_pool_limit(c->codec);
    if (c->requested_bias == c->bias) {
        int32_t child_pages = count * 4;
        if (count > limit && c->bias < (float)(c->levels - 1)) {
            c->bias += BOX_GPU_TERRAIN_BIAS_STEP;
        } else if (c->bias > 0.0f && child_pages < limit) {
            c->bias -= BOX_GPU_TERRAIN_BIAS_STEP;
        }
    }
}

/** Make the pool of a cache hold the pages it wants and an eighth more for those it will want
 * next, in whole rows, at most box_gpu_terrain_pool_limit.
 *
 * It gives back what it holds beyond BOX_GPU_TERRAIN_POOL_SLACK times that once it held it for
 * BOX_GPU_TERRAIN_POOL_SHRINK updates.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param c The cache
 * @param wanted Pages it wants
 */
static void box_gpu_terrain_cache_fit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_terrain_cache_t *c,
    int32_t wanted)
{
    const int32_t columns = BOX_GPU_TERRAIN_POOL_COLUMNS;
    int32_t limit = box_gpu_terrain_pool_limit(c->codec) / columns;
    int32_t rows = c->capacity / columns, need = (wanted + wanted / 8 + columns - 1) / columns;
    need = need < limit ? need : limit;
    need = need > 1 ? need : 1;
    if (need > rows) {
        box_gpu_terrain_cache_resize(gpu, encoder, c, need * columns);
    } else if ((float)rows > (float)need * BOX_GPU_TERRAIN_POOL_SLACK) {
        if (++ c->surplus >= BOX_GPU_TERRAIN_POOL_SHRINK) {
            box_gpu_terrain_cache_resize(gpu, encoder, c, need * columns);
        }
    } else {
        c->surplus = 0;
    }
}

/** Get the pages the bakes of a cache take in a packet that spreads its work: those that fit in
 * what the caches updated before it in the packet left of the budget, after the time the bakes
 * take besides their pages and the margin, at most the pages of one bake pass.
 *
 * The first cache of a packet bakes one page at least.
 *
 * @param gpu The backend
 * @return Pages
 */
static int32_t box_gpu_terrain_cache_budget(
    box_gpu_t *gpu)
{
    const box_gpu_terrain_t *t = gpu->terrain;
    float left = (t->budget_ms - t->fixed_ms - t->margin_ms) / t->page_ms;
    int32_t result = left < (float)BOX_GPU_TERRAIN_SCRATCH_PAGES
        ? (int32_t)floorf(left) : (int32_t)BOX_GPU_TERRAIN_SCRATCH_PAGES;
    int32_t least = gpu->gauge.terrain_cache_baked == 0 ? 1 : 0;

    return result > least ? result : least;
}

/** Take the GPU time of the bakes of a cache from the budget of the packet and count them in
 * the gauges.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param c The cache
 * @param wanted Pages it wanted
 * @param budget Pages the budget allowed
 * @param absent Pages of its pinned levels that were not resident, baked whatever the budget
 */
static void box_gpu_terrain_cache_spend(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_terrain_cache_t *c,
    int32_t wanted,
    int32_t budget,
    int32_t absent)
{
    box_gpu_terrain_t *t = gpu->terrain;
    if (packet->spread && c->baked) {
        t->budget_ms -= t->fixed_ms + t->page_ms * (float)c->baked;
    }

    gpu->gauge.terrain_cache_wanted += wanted;
    gpu->gauge.terrain_cache_baked += c->baked;
    gpu->gauge.terrain_cache_budget += budget;
    gpu->gauge.terrain_cache_pinned += absent;
    gpu->gauge.terrain_cache_page_ms = t->page_ms;
    gpu->gauge.terrain_cache_fixed_ms = t->fixed_ms;
}

/** Take pages of the pool for the wanted pages that have none and list them with the wanted
 * pages that are stale, coarse levels first, at most a budget.
 *
 * @param c The cache
 * @param pages The wanted pages, coarse levels first
 * @param wanted Pages in pages
 * @param frame Frame of the packet
 * @param budget Pages to list at most
 * @param list Receives the pages of the pool
 * @param missing Receives how many of the listed pages were taken
 * @return Pages listed
 */
static int32_t box_gpu_terrain_cache_take(
    box_gpu_terrain_cache_t *c,
    const box_gpu_terrain_want_page_t *pages,
    int32_t wanted,
    int64_t frame,
    int32_t budget,
    int32_t *list,
    int32_t *missing)
{
    int32_t i, taken = 0;
    for (i = 0; i < wanted && taken < budget; i ++) {
        uint64_t key = box_gpu_terrain_page_key(pages[i].level, pages[i].x, pages[i].z);
        if (ecs_map_get(&c->lookup, key)) {
            continue;
        }

        int32_t index = box_gpu_terrain_page_take(c, frame);
        if (index < 0) {
            break;
        }

        c->pool[index] = (box_gpu_terrain_page_t){
            .x = pages[i].x, .z = pages[i].z, .level = pages[i].level, .used = frame };
        ecs_map_insert(&c->lookup, key, (ecs_map_val_t)index + 1u);
        list[taken ++] = index;
    }

    *missing = taken;
    for (i = 0; i < wanted && taken < budget; i ++) {
        ecs_map_val_t *e = ecs_map_get(&c->lookup,
            box_gpu_terrain_page_key(pages[i].level, pages[i].x, pages[i].z));
        if (e && c->pool[*e - 1].stale) {
            c->pool[*e - 1].stale = false;
            list[taken ++] = (int32_t)*e - 1;
        }
    }

    return taken;
}

/** Update the cache of a job: its texel, levels and textures, the pages under the tiles that
 * changed, the windows, the pages the view wants and the bakes of those missing or stale.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param job The job
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param size Width and height the view renders at
 */
static void box_gpu_terrain_cache_run(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    box_gpu_terrain_cache_job_t *job,
    WGPUBindGroup group,
    int32_t slot,
    const uint32_t *size)
{
    box_gpu_blend_group_t *g = job->group;
    box_gpu_terrain_cache_t *c = g->cache;
    box_gpu_terrain_cache_tile_t *tiles = ecs_vec_first(&job->tiles);
    uint32_t view_offset = (uint32_t)slot * BOX_GPU_VIEW_STRIDE;
    int32_t count = ecs_vec_count(&job->tiles), i, missing = 0, budget, taken = 0;
    uint32_t version = c->version, codec = box_render_texture_codec_select(
        gpu->options.palette_codec, gpu->texture_bc, gpu->texture_astc);
    if (c->direct) {
        if (c->entries) {
            box_gpu_terrain_cache_clear(gpu, c);
        }

        c->ready = true;
        goto done;
    }

    float bounds[4] = { 1e30f, 1e30f, -1e30f, -1e30f };
    box_gpu_terrain_want_t w = { .cache = c, .tiles = tiles, .tile_count = count };
    ecs_vec_init_t(NULL, &w.pages, box_gpu_terrain_want_page_t, 0);
    for (i = 0; i < count; i ++) {
        bounds[0] = tiles[i].min[0] < bounds[0] ? tiles[i].min[0] : bounds[0];
        bounds[1] = tiles[i].min[1] < bounds[1] ? tiles[i].min[1] : bounds[1];
        bounds[2] = tiles[i].max[0] > bounds[2] ? tiles[i].max[0] : bounds[2];
        bounds[3] = tiles[i].max[1] > bounds[3] ? tiles[i].max[1] : bounds[3];
    }

    float texel = box_gpu_terrain_cache_texel(g);
    int32_t levels = box_gpu_terrain_cache_levels(texel, bounds);
    uint64_t content = box_hash_bytes(BOX_HASH_SEED, &g->blend, ECS_SIZEOF(g->blend));
    content = box_hash_bytes(content, g->versions, ECS_SIZEOF(g->versions));
    for (i = 0; i < BOX_RENDER_BLEND_SOURCES; i ++) {
        const box_gpu_blend_array_t *a = g->arrays[i];
        if (a) {
            content = box_hash_bytes(content, a->serials, ECS_SIZEOF(a->serials));
            content = box_hash_bytes(content, a->height_serials, ECS_SIZEOF(a->height_serials));
        }
    }

    if (!c->entries || c->texel != texel || levels > c->levels || c->codec != codec) {
        box_gpu_terrain_cache_reset(gpu, c, texel, levels > c->levels ? levels : c->levels,
            codec);
        c->content = content;
        c->start = packet->time;
    }

    c->now = (float)(packet->time - c->start);

    if (c->content != content) {
        for (i = 0; i < c->capacity; i ++) {
            c->pool[i].stale = c->pool[i].baked;
        }

        c->content = content;
    }

    qsort(tiles, (size_t)count, sizeof(box_gpu_terrain_cache_tile_t), box_gpu_terrain_tile_cmp);
    box_gpu_terrain_cache_changes(c, tiles, count);
    box_gpu_terrain_feedback_read(gpu, c, packet);
    box_gpu_terrain_want_camera(&w, v, job->index->frame, size[0], size[1]);
    w.anisotropy = (float)(packet->anisotropy ? packet->anisotropy : 1u);
    w.lists = ecs_os_malloc_n(int32_t, c->levels * (count ? count : 1));
    box_gpu_terrain_cache_windows(c, w.camera);
    box_gpu_terrain_cache_wants(&w, c, bounds);
    ecs_os_free(w.lists);

    const box_gpu_terrain_want_page_t *pages = ecs_vec_first(&w.pages);
    int32_t wanted = ecs_vec_count(&w.pages);
    for (i = 0; i < wanted; i ++) {
        ecs_map_val_t *e = ecs_map_get(&c->lookup,
            box_gpu_terrain_page_key(pages[i].level, pages[i].x, pages[i].z));
        if (e) {
            c->pool[*e - 1].used = packet->frame;
        }
    }

    int32_t working_set = wanted;
    for (i = 0; i < c->capacity; i ++) {
        const box_gpu_terrain_page_t *page = &c->pool[i];
        if (page->baked && page->used < packet->frame &&
            page->used >= packet->frame - BOX_GPU_TERRAIN_POOL_SHRINK)
        {
            working_set ++;
        }
    }

    box_gpu_terrain_cache_fit(gpu, encoder, c, working_set);
    for (i = 0; i < c->capacity; i ++) {
        box_gpu_terrain_page_t *page = &c->pool[i];
        if (page->fading && page->baked && c->now - page->born >= BOX_GPU_TERRAIN_FADE) {
            box_gpu_terrain_table_page(c, i, false);
            page->fading = false;
            box_gpu_terrain_table_page(c, i, true);
        }
    }

    int32_t pinned = 0, absent = 0;
    while (pinned < wanted && pages[pinned].level >= c->levels - BOX_GPU_TERRAIN_PINNED) {
        ecs_map_val_t *e = ecs_map_get(&c->lookup, box_gpu_terrain_page_key(
            pages[pinned].level, pages[pinned].x, pages[pinned].z));
        absent += !e || !c->pool[*e - 1].baked;
        pinned ++;
    }

    budget = packet->spread ? box_gpu_terrain_cache_budget(gpu) : wanted + c->capacity;
    int32_t *list = ecs_os_malloc_n(int32_t, wanted + c->capacity);
    taken = box_gpu_terrain_cache_take(c, pages, wanted, packet->frame,
        budget > absent ? budget : absent, list, &missing);
    c->wanted = wanted;

    int32_t timing = taken && taken <= (int32_t)BOX_GPU_TERRAIN_SCRATCH_PAGES
        ? box_gpu_terrain_timing_begin(gpu) : -1;
    c->baked = taken ? box_gpu_terrain_cache_bake(gpu, encoder, packet, job, group,
        view_offset, list, taken, timing) : 0;
    if (timing >= 0) {
        box_gpu_terrain_timing_end(gpu, packet, timing, c->baked,
            c->codec != BOX_RENDER_CODEC_NONE);
    }

    box_gpu_terrain_cache_spend(gpu, packet, c, wanted, budget, absent);

    for (i = 0; i < missing; i ++) {
        if (!c->pool[list[i]].baked) {
            box_gpu_terrain_page_drop(c, list[i]);
            c->free[c->free_count ++] = list[i];
        }
    }

    for (i = missing; i < taken; i ++) {
        c->pool[list[i]].stale |= c->baked == 0;
    }

    c->fades |= c->baked != 0 && packet->spread;
    c->ready = true;
    for (i = 0; i < pinned && c->ready; i ++) {
        ecs_map_val_t *e = ecs_map_get(&c->lookup,
            box_gpu_terrain_page_key(pages[i].level, pages[i].x, pages[i].z));
        c->ready = e && c->pool[*e - 1].baked;
    }

    ecs_os_free(list);
    ecs_vec_fini_t(NULL, &w.pages, box_gpu_terrain_want_page_t);
    c->view = slot;
    c->batch = job->rep->batch;
    c->mesh = job->rep->mesh;
    c->slot_count = (uint32_t)ecs_vec_count(&job->slots);
    box_gpu_buffer_reserve(gpu, &c->slots, &c->slots_size,
        (uint64_t)c->slot_count * sizeof(box_gpu_visible_t), WGPUBufferUsage_Vertex, 256);
    box_gpu_queue_write_buffer(gpu->queue, c->slots, 0, ecs_vec_first(&job->slots),
        (size_t)c->slot_count * sizeof(box_gpu_visible_t));
    if (gpu->terrain->cache_count < BOX_GPU_TERRAIN_FEEDBACK_CACHES) {
        gpu->terrain->caches[gpu->terrain->cache_count ++] = c;
    }

done:
    c->frame = packet->frame;
    box_gpu_terrain_cache_wind(gpu, encoder, packet, job, group, view_offset);
    box_gpu_terrain_cache_upload(gpu, encoder, g, packet->anisotropy);
    if (c->version != version) {
        box_gpu_blend_group_rebind(gpu, g);
    }
}

/** Add the morph of a tile to the hash of a tile of a cache: nothing where none of the tile
 * morphs, 1 where all of it does, else its focus and morph, which the fragments of a page morph
 * the control of the tile by.
 *
 * @param hash The hash
 * @param k The tile
 * @return The hash
 */
static uint64_t box_gpu_terrain_morph_hash(
    uint64_t hash,
    const box_render_terrain_bake_t *k)
{
    float fx = fabsf(k->focus[0]), fz = fabsf(k->focus[1]);
    float nx = fx > 0.5f ? fx - 0.5f : 0.0f, nz = fz > 0.5f ? fz - 0.5f : 0.0f;
    float far = sqrtf((fx + 0.5f) * (fx + 0.5f) + (fz + 0.5f) * (fz + 0.5f));
    float near = sqrtf(nx * nx + nz * nz);
    uint32_t all = 1;
    if (far <= k->morph[0]) {
        goto done;
    }

    if (near >= k->morph[1]) {
        hash = box_hash_bytes(hash, &all, ECS_SIZEOF(uint32_t));
        goto done;
    }

    hash = box_hash_bytes(hash, k->focus, ECS_SIZEOF(k->focus));
    hash = box_hash_bytes(hash, k->morph, ECS_SIZEOF(k->morph));
done:
    return hash;
}

/** Get the job of the blend group of a batch among the jobs of an update, added when missing:
 * the terrain of a batch whose cache did not update in the packet yet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param k A tile of the batch
 * @param jobs The jobs
 * @param count Jobs, updated
 * @param bases Word offset of each terrain index
 * @return The job, NULL for a batch without a cache or whose cache updated
 */
static box_gpu_terrain_cache_job_t* box_gpu_terrain_cache_job(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_terrain_bake_t *k,
    box_gpu_terrain_cache_job_t *jobs,
    int32_t *count,
    const uint32_t *bases)
{
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t,
        k->batch);
    box_gpu_terrain_cache_job_t *result = NULL;
    box_gpu_blend_group_t *g = box_gpu_texture_blends(b)
        ? box_gpu_blend_group_get(gpu, packet, b) : NULL;
    box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, k->mesh);
    int32_t i;
    if (!g || !g->group || !g->blend.palette || !g->blend.terrain || !m || !m->terrain ||
        !box_gpu_terrain_tile_texels(m))
    {
        goto done;
    }

    for (i = 0; i < *count; i ++) {
        if (jobs[i].group == g) {
            result = &jobs[i];
            goto done;
        }
    }

    if (*count == BOX_GPU_TERRAIN_CACHES || (g->cache && g->cache->frame == packet->frame)) {
        goto done;
    }

    if (!g->cache) {
        g->cache = ecs_os_calloc_t(box_gpu_terrain_cache_t);
        ecs_map_init(&g->cache->lookup, NULL);
    }

    g->cache->direct = g->blend.count == 1 && !g->blend.materials[0].flags &&
        !g->blend.materials[0].variation && g->blend.layers[0][BOX_RENDER_BLEND_ALBEDO];
    result = &jobs[(*count) ++];
    *result = (box_gpu_terrain_cache_job_t){
        .group = g,
        .batch = b,
        .rep = k,
        .mesh = m,
        .index = ecs_vec_get_t(&packet->terrain_indices, box_render_terrain_index_t, k->index),
        .base = bases[k->index]
    };
    ecs_vec_init_t(NULL, &result->tiles, box_gpu_terrain_cache_tile_t, 0);
    ecs_vec_init_t(NULL, &result->slots, box_gpu_visible_t, 0);
done:
    return result;
}

bool box_gpu_terrain_unshaded(
    box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    const box_gpu_terrain_cache_t *c = NULL;
    if (box_render_is_terrain(b->pipeline) && box_gpu_texture_blends(b)) {
        c = box_gpu_batch_binding(gpu, b)->blend.cache;
    }

    return c && !c->ready;
}

void box_gpu_terrain_cache_update(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    const uint32_t *bases,
    uint32_t width,
    uint32_t height)
{
    const box_render_terrain_bake_t *bakes = ecs_vec_first(&packet->terrain_bakes);
    int32_t count = ecs_vec_count(&packet->terrain_bakes), i, jobs = 0;
    box_gpu_terrain_cache_job_t list[BOX_GPU_TERRAIN_CACHES];
    uint32_t size[2] = { width, height };
    if (gpu->terrain->cache_frame != packet->frame) {
        gpu->terrain->cache_frame = packet->frame;
        gpu->terrain->cache_count = 0;
        box_terrain_work_t *work = &gpu->terrain->plan.work;
        gpu->terrain->budget_ms = fminf(gpu->options.terrain_bake_ms,
            (float)fmin(work->render_left, work->gpu_left));
        gpu->gauge.terrain_cache_wanted = 0;
        gpu->gauge.terrain_cache_baked = 0;
        gpu->gauge.terrain_cache_budget = 0;
        gpu->gauge.terrain_cache_pinned = 0;
        box_gpu_terrain_timing_read(gpu, encoder, packet);
    }

    if (!box_camera_has_depth(&v->camera_data) || !width || !height) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        const box_render_terrain_bake_t *k = &bakes[i];
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t,
            k->batch);
        if (b->scene != v->scene) {
            continue;
        }

        box_gpu_terrain_cache_job_t *job = box_gpu_terrain_cache_job(gpu, packet, k, list,
            &jobs, bases);
        if (!job || job->group->cache->direct || job->index->terrain !=
            ecs_vec_get_t(&packet->terrain_indices, box_render_terrain_index_t, k->index)->terrain)
        {
            continue;
        }

        const box_gpu_terrain_mesh_t *tm = job->mesh->terrain;
        const uint32_t *records = box_render_packet_data(packet, job->index->data);
        float edge;
        ecs_os_memcpy(&edge, &records[1], ECS_SIZEOF(float));
        double span = ldexp((double)edge, k->level);
        uint32_t heights[2] = { 0, 0 }, control = 0;
        if ((int64_t)k->slot < tm->slots && tm->serials) {
            heights[0] = tm->serials[k->slot * 2u];
            heights[1] = tm->serials[k->slot * 2u + 1u];
        }

        if (tm->control_serials && k->slot < tm->control.columns * tm->control.rows) {
            control = tm->control_serials[k->slot];
        }

        uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &k->slot, ECS_SIZEOF(uint32_t));
        hash = box_hash_bytes(hash, heights, ECS_SIZEOF(heights));
        hash = box_hash_bytes(hash, &control, ECS_SIZEOF(uint32_t));
        hash = box_gpu_terrain_morph_hash(hash, k);
        float low = k->low < k->high ? k->low : k->high;
        float high = k->low < k->high ? k->high : k->low;
        *ecs_vec_append_t(NULL, &job->tiles, box_gpu_terrain_cache_tile_t) =
            (box_gpu_terrain_cache_tile_t){
                .min = { (float)(k->ix * span), (float)(k->iz * span) },
                .max = { (float)((k->ix + 1) * span), (float)((k->iz + 1) * span) },
                .low = low,
                .high = high,
                .slope = glm_clamp((high - low) / (float)span, 0.02f, 2.0f),
                .key = box_gpu_terrain_page_key(k->level, k->ix, k->iz),
                .hash = hash
            };
        if (k->batch == job->rep->batch) {
            *ecs_vec_append_t(NULL, &job->slots, box_gpu_visible_t) = (box_gpu_visible_t){
                .slot = k->instance, .asset_base = job->mesh->asset_base };
        }
    }

    for (i = 0; i < jobs; i ++) {
        if (list[i].group->cache->direct || ecs_vec_count(&list[i].tiles)) {
            box_gpu_terrain_cache_run(gpu, encoder, packet, v, &list[i], group, slot, size);
        }

        ecs_vec_fini_t(NULL, &list[i].tiles, box_gpu_terrain_cache_tile_t);
        ecs_vec_fini_t(NULL, &list[i].slots, box_gpu_visible_t);
    }

done:
    return;
}

#endif
