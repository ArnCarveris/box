/**
 * @file render/gpu_texture_graph_cache.c
 * @brief The value cache and the intermediate pool of the texture graphs of the webgpu backend.
 *
 * A node value is cached by its content hash and shared by the graphs that compute the same
 * value; the values no graph holds stay in an LRU list until the cache is over its budget.
 *
 * Intermediates live in a pool of storage images by size and format, reused across graphs and
 * released when no evaluation used them for BOX_GPU_TG_POOL_KEEP packets.
 */

#include "gpu_texture_graph.h"
#include "gpu_texture_blend.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_tg_lru_remove(
    box_gpu_texgraphs_t *tg,
    box_gpu_tg_entry_t *e)
{
    if (e->prev) {
        e->prev->next = e->next;
    } else {
        tg->lru_first = e->next;
    }

    if (e->next) {
        e->next->prev = e->prev;
    } else {
        tg->lru_last = e->prev;
    }

    e->prev = NULL;
    e->next = NULL;
    e->listed = false;
}

box_gpu_tg_entry_t* box_gpu_tg_cache_take(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    const box_gpu_tg_graph_t *graph,
    int32_t node,
    WGPUTextureFormat format,
    bool *computed)
{
    uint64_t hash = graph->hashes[node];
    uint32_t w, h;
    box_gpu_tg_entry_t *held = node < graph->entry_count ? graph->entries[node] : NULL;
    box_gpu_tg_entry_t *result = held;
    box_gpu_tg_grid(&graph->desc, &w, &h);
    *computed = true;
    if (result && result->hash == hash) {
        goto done;
    }

    result = ecs_map_get_deref(&tg->cache, box_gpu_tg_entry_t, hash);
    if (result) {
        gpu->pending.texture_graph_hits ++;
        goto done;
    }

    if (held && held->sampling && graph->sampling[node] && held->refs == 1 &&
        held->value.width == w && held->value.height == h && held->value.format == format)
    {
        ecs_map_remove(&tg->cache, held->hash);
        held->hash = hash;
        ecs_map_insert_ptr(&tg->cache, hash, held);
        gpu->pending.texture_graph_misses ++;
        *computed = false;
        result = held;
        goto done;
    }

    result = ecs_os_calloc_t(box_gpu_tg_entry_t);
    result->hash = hash;
    result->sampling = graph->sampling[node];
    result->bytes = box_gpu_tg_pooled_init(gpu, &result->value, w, h, format);
    ecs_map_insert_ptr(&tg->cache, hash, result);
    gpu->texture_graph_cached_bytes += result->bytes;
    gpu->gauge.texture_graph_cached ++;
    gpu->pending.texture_graph_misses ++;
    *computed = false;
done:
    if (result->listed) {
        box_gpu_tg_lru_remove(tg, result);
    }

    result->refs ++;

    return result;
}

/** Drop a reference to a cached value; the last one puts it at the end of the LRU list, or
 * frees a value that depends on a sampled image, which a later image makes stale.
 *
 * @param gpu The backend
 * @param tg The graph state
 * @param e The entry, may be NULL
 */
static void box_gpu_tg_cache_release(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    box_gpu_tg_entry_t *e)
{
    if (!e || -- e->refs > 0) {
        goto done;
    }

    if (e->sampling) {
        box_gpu_tg_entry_free(gpu, tg, e);
        goto done;
    }

    e->prev = tg->lru_last;
    e->next = NULL;
    if (tg->lru_last) {
        tg->lru_last->next = e;
    } else {
        tg->lru_first = e;
    }

    tg->lru_last = e;
    e->listed = true;
done:
    return;
}

void box_gpu_tg_entry_free(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    box_gpu_tg_entry_t *e)
{
    ecs_map_remove(&tg->cache, e->hash);
    box_gpu_tg_pooled_fini(gpu, &e->value);
    gpu->texture_graph_cached_bytes -= e->bytes;
    gpu->gauge.texture_graph_cached --;
    ecs_os_free(e);
}

void box_gpu_tg_cache_evict(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    while (tg->lru_first && gpu->texture_graph_cached_bytes > tg->budget) {
        box_gpu_tg_entry_t *e = tg->lru_first;
        box_gpu_tg_lru_remove(tg, e);
        box_gpu_tg_entry_free(gpu, tg, e);
        gpu->pending.texture_graph_evictions ++;
    }
}

void box_gpu_tg_cache_hold(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    box_gpu_tg_graph_t *graph,
    box_gpu_tg_entry_t **entries,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < graph->entry_count; i ++) {
        box_gpu_tg_cache_release(gpu, tg, graph->entries[i]);
    }

    count = entries ? count : 0;
    if (count != graph->entry_count) {
        ecs_os_free(graph->entries);
        graph->entries = count ? ecs_os_malloc_n(box_gpu_tg_entry_t*, count) : NULL;
        graph->entry_count = count;
    }

    if (count) {
        ecs_os_memcpy_n(graph->entries, entries, box_gpu_tg_entry_t*, count);
    }
}

uint64_t box_gpu_tg_pooled_init(
    box_gpu_t *gpu,
    box_gpu_tg_pooled_t *p,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format)
{
    WGPUTextureUsage usage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding |
        WGPUTextureUsage_CopySrc;
    p->width = width;
    p->height = height;
    p->format = format;
    p->page = NULL;
    p->layer = 0;
    if (width <= BOX_GPU_TEXTURE_PAGE_SIZE && height <= BOX_GPU_TEXTURE_PAGE_SIZE) {
        p->page = box_gpu_texture_page_take(gpu, width, height, format, 1, usage, &p->layer);
        p->texture = p->page->texture;
    } else {
        p->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = usage,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, 1 },
            .format = format,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
    }

    p->view = box_gpu_texture_level_view(p->texture, format, 0, 1, p->layer);

    return (uint64_t)width * height * box_gpu_tg_texel_size(format);
}

uint64_t box_gpu_tg_pooled_fini(
    box_gpu_t *gpu,
    box_gpu_tg_pooled_t *p)
{
    uint64_t result = 0;
    if (p->texture) {
        result = (uint64_t)p->width * p->height * box_gpu_tg_texel_size(p->format);
        BOX_GPU_RELEASE(p->blit_group, wgpuBindGroupRelease);
        BOX_GPU_RELEASE(p->view, wgpuTextureViewRelease);
        if (p->page) {
            box_gpu_texture_page_give(gpu, p->page, p->layer);
            p->page = NULL;
            p->texture = NULL;
        } else {
            BOX_GPU_RELEASE(p->texture, wgpuTextureRelease);
        }
    }

    return result;
}

WGPUBindGroup box_gpu_tg_pooled_blit_group(
    box_gpu_t *gpu,
    box_gpu_tg_pooled_t *p)
{
    if (!p->blit_group) {
        p->blit_group = box_gpu_texture_blit_group(gpu, p->view);
    }

    return p->blit_group;
}

box_gpu_tg_pooled_t* box_gpu_tg_pool_take(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format)
{
    box_gpu_tg_pooled_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&tg->pool) && !result; i ++) {
        box_gpu_tg_pooled_t *p = *ecs_vec_get_t(&tg->pool, box_gpu_tg_pooled_t*, i);
        if (!p->used && p->width == width && p->height == height && p->format == format) {
            result = p;
        }
    }

    if (!result) {
        result = ecs_os_calloc_t(box_gpu_tg_pooled_t);
        gpu->gauge.texture_graph_pool_bytes += (int64_t)box_gpu_tg_pooled_init(gpu, result,
            width, height, format);
        *ecs_vec_append_t(NULL, &tg->pool, box_gpu_tg_pooled_t*) = result;
    }

    result->used = true;
    result->last = tg->frame;

    return result;
}

void box_gpu_tg_pool_put(
    box_gpu_tg_pooled_t *p)
{
    if (p) {
        p->used = false;
    }
}

void box_gpu_tg_pool_sweep(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    bool all)
{
    int32_t i, kept = 0, count = ecs_vec_count(&tg->pool);
    for (i = 0; i < count; i ++) {
        box_gpu_tg_pooled_t *p = *ecs_vec_get_t(&tg->pool, box_gpu_tg_pooled_t*, i);
        if (!p->used && (all || tg->frame - p->last > BOX_GPU_TG_POOL_KEEP)) {
            gpu->gauge.texture_graph_pool_bytes -= (int64_t)box_gpu_tg_pooled_fini(gpu, p);
            ecs_os_free(p);
            continue;
        }

        *ecs_vec_get_t(&tg->pool, box_gpu_tg_pooled_t*, kept ++) = p;
    }

    ecs_vec_set_count_t(NULL, &tg->pool, box_gpu_tg_pooled_t*, kept);
}

#endif
