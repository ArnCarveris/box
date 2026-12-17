/**
 * @file render/gpu_shadow_cache.c
 * @brief The cascades of the views of the webgpu backend and the caches of their static casters.
 *
 * Each view with shadows keeps a cache of the static casters of each cascade, whose texels wrap
 * around its edges: a camera that moves renders only the strips its window moved onto, and a
 * caster that changes only the rectangle around where it was and where it is.
 *
 * A layer of the shadow map is drawn from its cache, then the dynamic casters and the grass over
 * it, in every packet that has them or that changed the cache or window; else it keeps its texels.
 */

#include "gpu_shadow.h"
#include "gpu_cull.h"
#include "gpu_grass.h"
#include "shadows.h"
#include <math.h>
#include <stdlib.h>

#ifdef BOX_RENDER_WGPU

/** Rectangles a cascade considers before it merges them down to BOX_GPU_CASCADE_RECTS; more
 * render the cascade whole */
#define BOX_GPU_CASCADE_CANDIDATES (64)

/** Cells along each axis of a cascade that the regions of its changed casters mark when there are
 * more than BOX_GPU_CASCADE_CANDIDATES of them, at most 32 */
#define BOX_GPU_CASCADE_CELLS (32)

void box_gpu_cascade_store_free(
    box_gpu_cascade_store_t *store)
{
    box_gpu_shadow_map_free(&store->map);
    box_gpu_shadow_map_free(&store->cache);
    box_gpu_group_release(&store->restore);
    ecs_vec_fini_t(NULL, &store->regions, box_render_shadow_region_t);
}

/** Get the hash of what the static casters of the caches of a view depend on other than the
 * windows of its cascades: the scene, the size and cascades of its maps, the casters its culling
 * leaves out and its levels of detail.
 *
 * @param v The view
 * @return The hash
 */
static uint64_t box_gpu_cascade_key(
    const box_render_view_t *v)
{
    const box_render_view_shadows_t *s = &v->shadows;
    int32_t ints[4] = { s->resolution, s->cascades, v->cull.enabled, 0 };
    uint64_t result = box_hash_bytes(BOX_HASH_SEED, ints, ECS_SIZEOF(ints));
    result = box_hash_bytes(result, &v->scene, ECS_SIZEOF(ecs_entity_t));
    result = box_hash_bytes(result, &s->min_texels, ECS_SIZEOF(float));

    return box_hash_bytes(result, &v->lod, ECS_SIZEOF(LodSettings));
}

/** Get the cascade store of a view, created on first use, with a shadow map and a cache at the
 * resolution and cascades of the view: both are created again when they change, which empties
 * the caches.
 *
 * @param gpu The backend
 * @param v The view
 * @param frame Frame of the packet
 * @return Index of the store in gpu->shadows->cascade_stores
 */
static int32_t box_gpu_cascade_store(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int64_t frame)
{
    const box_render_view_shadows_t *s = &v->shadows;
    box_gpu_cascade_store_t *store = NULL;
    int32_t i, count = ecs_vec_count(&gpu->shadows->cascade_stores), result = count;
    for (i = 0; i < count; i ++) {
        store = ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        if (store->view == v->view) {
            result = i;
            break;
        }
    }

    if (result == count) {
        store = ecs_vec_append_t(NULL, &gpu->shadows->cascade_stores, box_gpu_cascade_store_t);
        ecs_os_memset_t(store, 0, box_gpu_cascade_store_t);
        ecs_vec_init_t(NULL, &store->regions, box_render_shadow_region_t, 0);
        store->view = v->view;
    }

    box_gpu_shadow_map_ensure(gpu, &store->map, s->resolution, s->cascades);
    if (box_gpu_shadow_map_ensure(gpu, &store->cache, s->resolution, s->cascades)) {
        ecs_os_memset_n(store->layers, 0, box_gpu_cascade_cache_t, BOX_RENDER_SHADOW_CASCADES);
    }

    store->scene = v->scene;
    store->frame = frame;

    return result;
}

void box_gpu_shadow_begin(
    box_gpu_t *gpu,
    int64_t frame)
{
    int32_t i;
    ecs_vec_clear(&gpu->shadows->cascade_slots);
    gpu->shadows->cascade_block_count = 0;
    for (i = ecs_vec_count(&gpu->shadows->cascade_stores) - 1; i >= 0; i --) {
        box_gpu_cascade_store_t *store = ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        if (frame - store->frame > BOX_GPU_CASCADE_STORE_FRAMES || frame < store->frame) {
            box_gpu_cascade_store_free(store);
            ecs_vec_remove_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        }
    }
}

void box_gpu_shadow_regions(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, r, count = ecs_vec_count(&packet->shadow_regions);
    if (!packet->shadow_recorded) {
        box_gpu_shadow_invalidate(gpu);
        goto done;
    }

    for (i = 0; count && i < ecs_vec_count(&gpu->shadows->cascade_stores); i ++) {
        box_gpu_cascade_store_t *store = ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        for (r = 0; r < count && !store->overflow; r ++) {
            const box_render_shadow_region_t *region = ecs_vec_get_t(
                &packet->shadow_regions, box_render_shadow_region_t, r);
            if (region->scene != store->scene || region->dynamic) {
                continue;
            }

            if (ecs_vec_count(&store->regions) >= BOX_GPU_CASCADE_REGIONS) {
                store->overflow = true;
                ecs_vec_clear(&store->regions);
                continue;
            }

            *ecs_vec_append_t(NULL, &store->regions, box_render_shadow_region_t) = *region;
        }
    }

done:
    return;
}

void box_gpu_shadow_invalidate(
    box_gpu_t *gpu)
{
    int32_t i, c;
    for (i = 0; i < ecs_vec_count(&gpu->shadows->cascade_stores); i ++) {
        box_gpu_cascade_store_t *store = ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        for (c = 0; c < BOX_RENDER_SHADOW_CASCADES; c ++) {
            store->layers[c].valid = false;
            store->layers[c].composed = false;
        }

        ecs_vec_clear(&store->regions);
        store->overflow = false;
    }
}

/** Get the cascade slot of a view of the target being drawn.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return The slot, NULL for one box_gpu_shadow_uniforms did not write
 */
static box_gpu_cascade_slot_t* box_gpu_cascade_slot(
    box_gpu_t *gpu,
    int32_t slot)
{
    return slot >= 0 && slot < ecs_vec_count(&gpu->shadows->cascade_slots)
        ? ecs_vec_get_t(&gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, slot)
        : NULL;
}

/** Get the cascade store of a slot.
 *
 * @param gpu The backend
 * @param cs The slot
 * @return The store, NULL for a slot without
 */
static box_gpu_cascade_store_t* box_gpu_cascade_slot_store(
    box_gpu_t *gpu,
    const box_gpu_cascade_slot_t *cs)
{
    return cs && cs->store >= 0
        ? ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store)
        : NULL;
}

const box_gpu_cascade_plan_t* box_gpu_shadow_plan(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade)
{
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);

    return cs && cascade >= 0 && cascade < cs->cascades ? &cs->plans[cascade] : NULL;
}

/** Take the next uniform block of the cascades of the target and write a matrix into it with
 * the render origin.
 *
 * @param gpu The backend
 * @param m The matrix, NULL for a block of other uniforms
 * @return Index of the block
 */
static int32_t box_gpu_cascade_block(
    box_gpu_t *gpu,
    mat4 m)
{
    int32_t result = gpu->shadows->cascade_block_count ++;
    uint8_t *block = box_gpu_shadow_block(&gpu->shadows->cascade_blocks, result);
    ecs_os_memset(block, 0, BOX_GPU_CASCADE_STRIDE);
    if (m) {
        ecs_os_memcpy(block, m, sizeof(mat4));
        box_gpu_shadow_origin(gpu->origin, block);
    }

    return result;
}

/** Pick the cascades whose cache renders again whole with a new light direction, by the refresh
 * budget of the view: every stale one without a budget, else the first one while the budget
 * allows another, then those rendered whole longest ago, the lower index first.
 *
 * @param store The store
 * @param s The shadows of the view
 * @return Mask of the cascades
 */
static uint32_t box_gpu_cascade_budget(
    const box_gpu_cascade_store_t *store,
    const box_render_view_shadows_t *s)
{
    uint32_t stale = 0, result = 0;
    int32_t i, n = s->cascades, budget = s->refresh_budget;
    for (i = 0; i < n; i ++) {
        const box_gpu_cascade_cache_t *l = &store->layers[i];
        if (l->valid && ecs_os_memcmp(l->direction, s->direction, sizeof(float) * 3)) {
            stale |= 1u << i;
        }
    }

    if (!budget || budget >= n) {
        result = stale;
        goto done;
    }

    if ((stale & 1u) && budget > 1) {
        result = 1u;
        budget --;
    }

    while (budget > 0 && (stale & ~result)) {
        int32_t pick = -1;
        for (i = 0; i < n; i ++) {
            if (((stale & ~result) >> i) & 1u) {
                if (pick < 0 || store->layers[i].refreshed < store->layers[pick].refreshed) {
                    pick = i;
                }
            }
        }

        result |= 1u << pick;
        budget --;
    }

done:
    return result;
}

/** Get the area of a rectangle.
 *
 * @param r The rectangle
 * @return Its texels
 */
static int64_t box_gpu_cascade_area(
    const box_gpu_cascade_rect_t *r)
{
    return (int64_t)(r->x1 - r->x0) * (int64_t)(r->y1 - r->y0);
}

/** Get the rectangle that holds two rectangles.
 *
 * @param a The first rectangle
 * @param b The second rectangle
 * @return Their union
 */
static box_gpu_cascade_rect_t box_gpu_cascade_union(
    const box_gpu_cascade_rect_t *a,
    const box_gpu_cascade_rect_t *b)
{
    return (box_gpu_cascade_rect_t){
        a->x0 < b->x0 ? a->x0 : b->x0, a->y0 < b->y0 ? a->y0 : b->y0,
        a->x1 > b->x1 ? a->x1 : b->x1, a->y1 > b->y1 ? a->y1 : b->y1
    };
}

/** Add the strips a window moved onto since the last packet to the rectangles of a cascade: the
 * columns at the side it moved to along light space x and the rows at the side it moved to along
 * light space y, whose rows grow down.
 *
 * @param n Edge of the cascade in texels
 * @param dx Texels the window moved along light space x
 * @param dy Texels the window moved along light space y
 * @param rects The rectangles
 * @param count Rectangles, which the strips raise
 */
static void box_gpu_cascade_strips(
    int32_t n,
    int32_t dx,
    int32_t dy,
    box_gpu_cascade_rect_t *rects,
    int32_t *count)
{
    if (dx) {
        rects[(*count) ++] = dx > 0
            ? (box_gpu_cascade_rect_t){ n - dx, 0, n, n }
            : (box_gpu_cascade_rect_t){ 0, 0, -dx, n };
    }

    if (dy) {
        rects[(*count) ++] = dy > 0
            ? (box_gpu_cascade_rect_t){ 0, 0, n, dy }
            : (box_gpu_cascade_rect_t){ 0, n + dy, n, n };
    }
}

/** Get the texels of a cascade a region of a changed caster covers, a texel beyond on each side,
 * when its depth overlaps that of the cache and the cache keeps the change: the calm reach of the
 * cascade is in the reach of the region.
 *
 * @param m World to the clip space of the window with the depth of the cache
 * @param n Edge of the cascade in texels
 * @param calm Calm reach of the cascade (box_gpu_shadow_dynamic)
 * @param region The region
 * @param out Receives the texels
 * @return Whether the region covers a texel of the cascade
 */
static bool box_gpu_cascade_region(
    mat4 m,
    int32_t n,
    float calm,
    const box_render_shadow_region_t *region,
    box_gpu_cascade_rect_t *out)
{
    float c[3], e[3], lo[3], hi[3];
    int32_t i, k;
    bool result = false;
    if (calm < region->reach[0] || calm >= region->reach[1]) {
        goto done;
    }

    for (k = 0; k < 3; k ++) {
        c[k] = 0.5f * (region->min[k] + region->max[k]);
        e[k] = 0.5f * (region->max[k] - region->min[k]);
    }

    for (i = 0; i < 3; i ++) {
        float mid = m[3][i], reach = 0.0f;
        for (k = 0; k < 3; k ++) {
            mid += m[k][i] * c[k];
            reach += fabsf(m[k][i]) * e[k];
        }

        lo[i] = mid - reach;
        hi[i] = mid + reach;
    }

    float size = (float)n;
    out->x0 = (int32_t)glm_clamp(floorf((lo[0] * 0.5f + 0.5f) * size) - 1.0f, 0.0f, size);
    out->x1 = (int32_t)glm_clamp(ceilf((hi[0] * 0.5f + 0.5f) * size) + 1.0f, 0.0f, size);
    out->y0 = (int32_t)glm_clamp(floorf((0.5f - hi[1] * 0.5f) * size) - 1.0f, 0.0f, size);
    out->y1 = (int32_t)glm_clamp(ceilf((0.5f - lo[1] * 0.5f) * size) + 1.0f, 0.0f, size);
    result = out->x0 < out->x1 && out->y0 < out->y1 && hi[2] >= 0.0f && lo[2] <= 1.0f;
done:
    return result;
}

/** Reduce the rectangles of a cascade to BOX_GPU_CASCADE_RECTS: drop those another holds, then
 * merge the two whose union adds the fewest texels until few enough remain.
 *
 * @param rects The rectangles
 * @param count Rectangles, lowered by the merges
 * @return Texels the rectangles cover, overlaps counted twice
 */
static int64_t box_gpu_cascade_merge(
    box_gpu_cascade_rect_t *rects,
    int32_t *count)
{
    int32_t i, j, n = *count;
    int64_t result = 0;
    for (i = n - 1; i >= 0; i --) {
        for (j = 0; j < n; j ++) {
            box_gpu_cascade_rect_t u = box_gpu_cascade_union(&rects[i], &rects[j]);
            if (i != j && !ecs_os_memcmp_t(&u, &rects[j], box_gpu_cascade_rect_t)) {
                rects[i] = rects[-- n];
                break;
            }
        }
    }

    while (n > BOX_GPU_CASCADE_RECTS) {
        int32_t a = 0, b = 1;
        int64_t best = INT64_MAX;
        for (i = 0; i < n; i ++) {
            for (j = i + 1; j < n; j ++) {
                box_gpu_cascade_rect_t u = box_gpu_cascade_union(&rects[i], &rects[j]);
                int64_t added = box_gpu_cascade_area(&u) - box_gpu_cascade_area(&rects[i]) -
                    box_gpu_cascade_area(&rects[j]);
                if (added < best) {
                    best = added;
                    a = i;
                    b = j;
                }
            }
        }

        rects[a] = box_gpu_cascade_union(&rects[a], &rects[b]);
        rects[b] = rects[-- n];
    }

    for (i = 0; i < n; i ++) {
        result += box_gpu_cascade_area(&rects[i]);
    }

    *count = n;

    return result;
}

/** Get the matrix of a rectangle of a cascade: the clip space of the window with the depth of
 * the cache, scaled so the rectangle spans it, whose planes cull the casters of the rectangle.
 *
 * @param m World to the clip space of the window with the depth of the cache
 * @param n Edge of the cascade in texels
 * @param r The rectangle
 * @param out Receives the matrix
 */
static void box_gpu_cascade_frustum(
    mat4 m,
    int32_t n,
    const box_gpu_cascade_rect_t *r,
    mat4 out)
{
    float size = (float)n;
    float x0 = 2.0f * (float)r->x0 / size - 1.0f, x1 = 2.0f * (float)r->x1 / size - 1.0f;
    float y0 = 1.0f - 2.0f * (float)r->y1 / size, y1 = 1.0f - 2.0f * (float)r->y0 / size;
    float cx = 0.5f * (x0 + x1), hx = 0.5f * (x1 - x0);
    float cy = 0.5f * (y0 + y1), hy = 0.5f * (y1 - y0);
    int32_t k;
    glm_mat4_copy(m, out);
    for (k = 0; k < 4; k ++) {
        out[k][0] = (m[k][0] - cx * m[k][3]) / hx;
        out[k][1] = (m[k][1] - cy * m[k][3]) / hy;
    }
}

/** Split the rectangles of a cascade into the pieces of the cache they land on, each with a
 * uniform block of the matrix that moves the window onto the piece.
 *
 * @param gpu The backend
 * @param plan The plan, with its rectangles
 * @param m World to the clip space of the window with the depth of the cache
 * @param n Edge of the cascade in texels
 * @param ox Column of the cache that holds column 0 of the window
 * @param oy Row of the cache that holds row 0 of the window
 */
static void box_gpu_cascade_pieces(
    box_gpu_t *gpu,
    box_gpu_cascade_plan_t *plan,
    mat4 m,
    int32_t n,
    int32_t ox,
    int32_t oy)
{
    int32_t r, i, j;
    plan->pieces = 0;
    for (r = 0; r < plan->rects; r ++) {
        const box_gpu_cascade_rect_t *rect = &plan->rect[r];
        int32_t xs[2][3], ys[2][3], nx = 1, ny = 1;
        int32_t sx = (rect->x0 + ox) % n, sy = (rect->y0 + oy) % n;
        int32_t w = rect->x1 - rect->x0, h = rect->y1 - rect->y0;
        xs[0][0] = sx;
        xs[0][1] = sx + w < n ? sx + w : n;
        xs[0][2] = sx - rect->x0;
        if (sx + w > n) {
            xs[1][0] = 0;
            xs[1][1] = sx + w - n;
            xs[1][2] = sx - rect->x0 - n;
            nx = 2;
        }

        ys[0][0] = sy;
        ys[0][1] = sy + h < n ? sy + h : n;
        ys[0][2] = sy - rect->y0;
        if (sy + h > n) {
            ys[1][0] = 0;
            ys[1][1] = sy + h - n;
            ys[1][2] = sy - rect->y0 - n;
            ny = 2;
        }

        for (j = 0; j < ny; j ++) {
            for (i = 0; i < nx; i ++) {
                box_gpu_cascade_piece_t *p = &plan->piece[plan->pieces ++];
                mat4 shifted;
                glm_mat4_copy(m, shifted);
                shifted[3][0] += 2.0f * (float)xs[i][2] / (float)n;
                shifted[3][1] -= 2.0f * (float)ys[j][2] / (float)n;
                p->rect = r;
                p->block = box_gpu_cascade_block(gpu, shifted);
                p->texels = (box_gpu_cascade_rect_t){ xs[i][0], ys[j][0], xs[i][1], ys[j][1] };
            }
        }
    }
}

/** Check whether a dynamic caster of a scene can cast into the window of a cascade: its batch
 * bounds, grown by the reach of its wind, overlap the window, or it has no bounds.
 *
 * @param packet The packet
 * @param scene The scene of the view
 * @param m World to the clip space of the window
 * @param calm Calm reach of the cascade
 * @return Whether one can
 */
static bool box_gpu_cascade_dynamic(
    const box_render_packet_t *packet,
    const box_render_view_t *scene,
    mat4 m,
    float calm)
{
    const Camera *camera = box_render_view_cull_camera(scene);
    float height = camera->ortho ? camera->ortho_height : 0.0f;
    bool result = false;
    int32_t b, i, k;
    for (b = 0; b < ecs_vec_count(&packet->batches) && !result; b ++) {
        const box_render_batch_t *batch = ecs_vec_get_t(&packet->batches, box_render_batch_t, b);
        bool inside = true;
        if (batch->scene != scene->scene || batch->view != -1 || batch->blend != Opaque ||
            !batch->shadow || !batch->instance_count || !box_render_is_mesh(batch->pipeline) ||
            !box_gpu_shadow_dynamic(batch, calm, height))
        {
            continue;
        }

        for (i = 0; batch->bounds && i < 3 && inside; i ++) {
            float mid = m[3][i], reach = 0.0f;
            for (k = 0; k < 3; k ++) {
                float c = 0.5f * (batch->min[k] + batch->max[k]);
                float e = 0.5f * (batch->max[k] - batch->min[k]) + batch->wind_reach;
                mid += m[k][i] * c;
                reach += fabsf(m[k][i]) * e;
            }

            inside = i < 2 ? (mid - reach <= 1.0f && mid + reach >= -1.0f)
                : (mid - reach <= 1.0f && mid + reach >= 0.0f);
        }

        result = inside;
    }

    return result;
}

/** Add the rectangles of the cells of a cascade that the regions of its changed casters cover,
 * a rectangle per run of cells along a row, joined with the same run of the rows below it.
 *
 * @param store The store
 * @param m World to the clip space of the window with the depth of the cache
 * @param n Edge of the cascade in texels
 * @param calm Calm reach of the cascade
 * @param rects The rectangles, appended to
 * @param count Rectangles, raised by those added
 * @return Whether the runs fit in BOX_GPU_CASCADE_CANDIDATES rectangles
 */
static bool box_gpu_cascade_cells(
    const box_gpu_cascade_store_t *store,
    mat4 m,
    int32_t n,
    float calm,
    box_gpu_cascade_rect_t *rects,
    int32_t *count)
{
    uint32_t rows[BOX_GPU_CASCADE_CELLS] = {0};
    int32_t i, x, y, first = *count;
    bool result = true;
    for (i = 0; i < ecs_vec_count(&store->regions); i ++) {
        box_gpu_cascade_rect_t r;
        if (!box_gpu_cascade_region(m, n, calm, ecs_vec_get_t(&store->regions,
            box_render_shadow_region_t, i), &r))
        {
            continue;
        }

        int32_t x0 = r.x0 * BOX_GPU_CASCADE_CELLS / n, x1 = (r.x1 - 1) * BOX_GPU_CASCADE_CELLS / n;
        int32_t y0 = r.y0 * BOX_GPU_CASCADE_CELLS / n, y1 = (r.y1 - 1) * BOX_GPU_CASCADE_CELLS / n;
        uint32_t bits = (uint32_t)((2ull << x1) - (1ull << x0));
        for (y = y0; y <= y1; y ++) {
            rows[y] |= bits;
        }
    }

    for (y = 0; y < BOX_GPU_CASCADE_CELLS; y ++) {
        for (x = 0; x < BOX_GPU_CASCADE_CELLS; x ++) {
            if (!((rows[y] >> x) & 1u) || (x && ((rows[y] >> (x - 1)) & 1u))) {
                continue;
            }

            int32_t end = x;
            while (end < BOX_GPU_CASCADE_CELLS && ((rows[y] >> end) & 1u)) {
                end ++;
            }

            box_gpu_cascade_rect_t run = { x * n / BOX_GPU_CASCADE_CELLS,
                y * n / BOX_GPU_CASCADE_CELLS, end * n / BOX_GPU_CASCADE_CELLS,
                (y + 1) * n / BOX_GPU_CASCADE_CELLS };
            int32_t k = first;
            while (k < *count && (rects[k].x0 != run.x0 || rects[k].x1 != run.x1 ||
                rects[k].y1 != run.y0))
            {
                k ++;
            }

            if (k < *count) {
                rects[k].y1 = run.y1;
            } else if (*count < BOX_GPU_CASCADE_CANDIDATES) {
                rects[(*count) ++] = run;
            } else {
                result = false;
                goto done;
            }
        }
    }

done:
    return result;
}

/** Plan the rectangles a cascade renders into its cache that keeps its anchor: the strips the
 * window moved onto and the regions of the changed casters, merged; more regions than
 * BOX_GPU_CASCADE_CANDIDATES mark cells (box_gpu_cascade_cells) instead.
 *
 * @param store The store
 * @param plan The plan of the cascade with its calm reach, which receives the rectangles
 * @param m World to the clip space of the window with the depth of the cache
 * @param n Edge of the cascade in texels
 * @param dx Texels the window moved along light space x since the last packet
 * @param dy Texels the window moved along light space y
 * @return Whether the cache renders whole instead: the rectangles cover more than half its
 * texels, or the cells of the changed casters are too scattered to merge
 */
static bool box_gpu_cascade_rects(
    const box_gpu_cascade_store_t *store,
    box_gpu_cascade_plan_t *plan,
    mat4 m,
    int32_t n,
    int32_t dx,
    int32_t dy)
{
    box_gpu_cascade_rect_t rects[BOX_GPU_CASCADE_CANDIDATES + 2];
    int32_t i, count = 0, regions = ecs_vec_count(&store->regions);
    bool result = true;
    box_gpu_cascade_strips(n, dx, dy, rects, &count);
    if (regions > BOX_GPU_CASCADE_CANDIDATES) {
        if (!box_gpu_cascade_cells(store, m, n, plan->calm, rects, &count)) {
            goto done;
        }
    } else {
        for (i = 0; i < regions; i ++) {
            count += box_gpu_cascade_region(m, n, plan->calm, ecs_vec_get_t(&store->regions,
                box_render_shadow_region_t, i), &rects[count]) ? 1 : 0;
        }
    }

    if (box_gpu_cascade_merge(rects, &count) * 2 > (int64_t)n * n) {
        goto done;
    }

    plan->rects = count;
    ecs_os_memcpy_n(plan->rect, rects, box_gpu_cascade_rect_t, count);
    result = false;
done:
    return result;
}

/** Get the matrix of the static casters of a cascade: world to the clip space of its window,
 * with the depth of its cache.
 *
 * @param l The cache of the cascade
 * @param fit The window of the cascade
 * @param out Receives the matrix
 */
static void box_gpu_cascade_static(
    const box_gpu_cascade_cache_t *l,
    const box_render_cascade_t *fit,
    mat4 out)
{
    int32_t k;
    glm_mat4_copy(ECS_CONST_CAST(vec4*, fit->matrix), out);
    for (k = 0; k < 3; k ++) {
        out[k][2] = fit->matrix[k][2] * fit->depth_range / l->range;
    }

    out[3][2] = l->far_ / l->range;
}

/** Write the restore uniforms of a cascade into a block: where its layer reads the cache and the
 * depth of the window per depth of the cache.
 *
 * @param gpu The backend
 * @param l The cache of the cascade
 * @param fit The window of the cascade
 * @param cascade The cascade
 * @param n Edge of the cascade in texels
 * @return Index of the block
 */
static int32_t box_gpu_cascade_restore(
    box_gpu_t *gpu,
    const box_gpu_cascade_cache_t *l,
    const box_render_cascade_t *fit,
    int32_t cascade,
    int32_t n)
{
    int32_t result = box_gpu_cascade_block(gpu, NULL);
    int32_t ox = (fit->center[0] - l->anchor[0]) % n;
    int32_t oy = (l->anchor[1] - fit->center[1]) % n;
    box_gpu_shadow_restore_t restore = {
        .offset = { (uint32_t)(ox < 0 ? ox + n : ox), (uint32_t)(oy < 0 ? oy + n : oy) },
        .layer = (uint32_t)cascade,
        .resolution = (uint32_t)n,
        .scale = l->range / fit->depth_range,
        .bias = (fit->far_ - l->far_) / fit->depth_range
    };
    ecs_os_memcpy(box_gpu_shadow_block(&gpu->shadows->cascade_blocks, result), &restore,
        ECS_SIZEOF(restore));

    return result;
}

/** Plan a cascade of a view: fit its window with the direction of its cache, unless the cache
 * renders whole, decide what renders into the cache and whether its layer of the shadow map is
 * drawn again, and write its uniforms.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param proj Projection of the camera the view culls with
 * @param store The store of the view
 * @param cascade The cascade
 * @param whole Whether the cache renders whole: the view reset its caches or the budget picked
 * it for a new light direction
 * @param grass Whether the grass casts into the cascade
 * @param plan Receives the plan
 * @param fit Receives the window
 */
static void box_gpu_cascade_plan(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    mat4 proj,
    box_gpu_cascade_store_t *store,
    int32_t cascade,
    bool whole,
    bool grass,
    box_gpu_cascade_plan_t *plan,
    box_render_cascade_t *fit)
{
    const box_render_view_shadows_t *s = &v->shadows;
    box_gpu_cascade_cache_t *l = &store->layers[cascade];
    int32_t n = s->resolution, k;
    float near_ = cascade ? s->splits[cascade - 1] : s->near_;
    float distance = s->splits[s->cascades - 1];
    vec4 *camera = box_render_view_cull_transform(v);
    whole = whole || !l->valid;
    bool current = whole || !ecs_os_memcmp(l->direction, s->direction, sizeof(float) * 3);
    box_render_shadow_cascade(camera, proj, near_, s->splits[cascade],
        whole ? s->direction : l->direction, n, distance, fit);
    int32_t dx = fit->center[0] - l->center[0], dy = fit->center[1] - l->center[1];
    bool moved = dx || dy || fit->far_ != l->window_far;
    mat4 m;
    plan->rects = 0;
    whole = whole || fit->texel != l->texel || fit->far_ > l->far_ ||
        fit->far_ - fit->depth_range < l->far_ - l->range || abs(dx) >= n || abs(dy) >= n;
    plan->calm = BOX_GPU_CASCADE_CALM * fit->texel;
    if (!whole) {
        box_gpu_cascade_static(l, fit, m);
        whole = box_gpu_cascade_rects(store, plan, m, n, dx, dy);
    }

    if (whole) {
        if (!current) {
            box_render_shadow_cascade(camera, proj, near_, s->splits[cascade], s->direction,
                n, distance, fit);
            plan->calm = BOX_GPU_CASCADE_CALM * fit->texel;
        }

        glm_vec3_copy(ECS_CONST_CAST(float*, s->direction), l->direction);
        l->texel = fit->texel;
        l->anchor[0] = fit->center[0];
        l->anchor[1] = fit->center[1];
        l->far_ = fit->far_ + 0.5f * fit->depth_range;
        l->range = 2.0f * fit->depth_range;
        l->refreshed = packet->frame;
        l->valid = true;
        plan->rects = 1;
        plan->rect[0] = (box_gpu_cascade_rect_t){ 0, 0, n, n };
        box_gpu_cascade_static(l, fit, m);
    }

    for (k = 0; k < plan->rects; k ++) {
        box_gpu_cascade_frustum(m, n, &plan->rect[k], plan->frustum[k]);
    }

    plan->whole = whole;
    plan->lod = glm_max(near_, 1e-3f);
    plan->pixels = 0.5f * (float)n / glm_max(0.5f * fit->texel * (float)n, 1e-6f);
    box_gpu_cascade_pieces(gpu, plan, m, n, ((fit->center[0] - l->anchor[0]) % n + n) % n,
        ((l->anchor[1] - fit->center[1]) % n + n) % n);
    plan->dynamic = box_gpu_cascade_dynamic(packet, v, fit->matrix, plan->calm);
    plan->grass = grass;
    plan->compose = !l->composed || plan->rects || moved || plan->dynamic || grass ||
        l->dynamic || l->partial;
    plan->mask = 0;
    plan->window = box_gpu_cascade_block(gpu, fit->matrix);
    plan->restore = box_gpu_cascade_restore(gpu, l, fit, cascade, n);
    l->center[0] = fit->center[0];
    l->center[1] = fit->center[1];
    l->window_far = fit->far_;
}

void box_gpu_shadow_uniforms(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    mat4 proj,
    int32_t slot,
    uint32_t grass,
    box_gpu_view_uniforms_t *u)
{
    const box_render_view_shadows_t *s = &v->shadows;
    box_render_cascade_t fit;
    int32_t i, n = s->cascades;
    if (ecs_vec_count(&gpu->shadows->cascade_slots) <= slot) {
        ecs_vec_set_count_t(NULL, &gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, slot + 1);
    }

    box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);
    ecs_os_memset_t(cs, 0, box_gpu_cascade_slot_t);
    cs->store = -1;
    if (!s->enabled || n < 1 || n > BOX_RENDER_SHADOW_CASCADES || !v->view) {
        goto done;
    }

    box_gpu_shadow_pipeline(gpu);
    cs->store = box_gpu_cascade_store(gpu, v, packet->frame);
    cs->cascades = n;
    box_gpu_cascade_store_t *store = box_gpu_cascade_slot_store(gpu, cs);
    uint64_t key = box_gpu_cascade_key(v);
    const Camera *camera = box_render_view_cull_camera(v);
    if (camera->ortho) {
        float threshold = 0.0f;
        for (i = 0; i < ecs_vec_count(&packet->batches); i ++) {
            const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
            if (b->scene == v->scene && b->shadow && b->view_height > camera->ortho_height &&
                (!threshold || b->view_height < threshold))
            {
                threshold = b->view_height;
            }
        }

        key = box_hash_bytes(key, &threshold, ECS_SIZEOF(float));
    }

    bool reset = store->key != key || store->overflow ||
        store->revision != gpu->shadows->revision;
    uint32_t refresh = reset ? (1u << n) - 1u : box_gpu_cascade_budget(store, s);
    store->key = key;
    store->revision = gpu->shadows->revision;
    for (i = 0; i < n; i ++) {
        box_gpu_cascade_plan(gpu, packet, v, proj, store, i, (refresh >> i) & 1u,
            (grass >> i) & 1u, &cs->plans[i], &fit);
        box_gpu_shadow_cascade_uniforms(u, i, &fit, s->depth_bias, s->normal_offset,
            s->resolution);
    }

    ecs_vec_clear(&store->regions);
    store->overflow = false;
    float distance = s->splits[n - 1];
    float last = n > 1 ? s->splits[n - 2] : s->near_;
    u->shadow_params[0] = distance - s->fade * (distance - last);
    u->shadow_params[1] = distance;
    box_gpu_shadow_filter_uniforms(u, n, s->filter_size, s->normal_offset, s->blend,
        s->resolution);
done:
    return;
}

void box_gpu_shadow_mask(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade,
    uint32_t mask)
{
    box_gpu_cascade_plan_t *plan = &box_gpu_cascade_slot(gpu, slot)->plans[cascade];
    box_gpu_shadow_restore_t *restore = (box_gpu_shadow_restore_t*)box_gpu_shadow_block(
        &gpu->shadows->cascade_blocks, plan->restore);
    plan->mask = mask;
    restore->mask = mask;
}

void box_gpu_shadow_upload(
    box_gpu_t *gpu)
{
    if (gpu->shadows->cascade_block_count) {
        box_gpu_shadow_blocks_upload(gpu, &gpu->shadows->cascade_blocks,
            gpu->shadows->cascade_block_count, 16 * BOX_RENDER_SHADOW_CASCADES);
    }
}

/** Render the static casters of the rectangles a cascade plans into its cache: whole into a
 * cleared layer, else each piece cleared and drawn into a loaded one, scissored to the piece.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param store The store
 * @param plan The plan of the cascade
 * @param slot Slot of the view in the view buffer
 * @param cascade The cascade
 * @return Whether every static caster drew
 */
static bool box_gpu_cascade_refresh(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    box_gpu_cascade_store_t *store,
    const box_gpu_cascade_plan_t *plan,
    int32_t slot,
    int32_t cascade)
{
    WGPUBindGroup group = gpu->shadows->cascade_blocks.group.group;
    WGPURenderPipeline clear = box_gpu_pipeline_render(gpu->shadows->clear);
    bool result = true;
    int32_t i;
    WGPURenderPassDepthStencilAttachment depth = {
        .view = store->cache.layers[cascade],
        .depthLoadOp = plan->whole ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "shadow cache");
    for (i = 0; i < plan->pieces; i ++) {
        const box_gpu_cascade_piece_t *p = &plan->piece[i];
        const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot,
            BOX_GPU_CASCADE_STATIC(cascade, p->rect));
        uint32_t offset = (uint32_t)(p->block * BOX_GPU_CASCADE_STRIDE);
        wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)p->texels.x0,
            (uint32_t)p->texels.y0, (uint32_t)(p->texels.x1 - p->texels.x0),
            (uint32_t)(p->texels.y1 - p->texels.y0));
        if (!plan->whole) {
            box_gpu_pass_bind_pipeline(pass, clear);
            box_gpu_pass_draw(pass, 3, 1, 0, 0);
        }

        result = result && cv && !cv->unready;
        if (cv) {
            box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
            result = box_gpu_shadow_draw(gpu, pass, packet, cv, false, true) && result;
        }
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    return result;
}

/** Draw the layer of a cascade of the shadow map: the cache with the depth of the window, whole
 * or in the tiles its receiver mask marks, then the dynamic casters and the grass over it.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param store The store
 * @param plan The plan of the cascade
 * @param slot Slot of the view in the view buffer
 * @param cascade The cascade
 * @param partial Whether only the tiles its receiver mask marks restore
 * @return Whether the dynamic casters or the grass drew into it
 */
static bool box_gpu_cascade_compose(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    box_gpu_cascade_store_t *store,
    const box_gpu_cascade_plan_t *plan,
    int32_t slot,
    int32_t cascade,
    bool partial)
{
    box_gpu_shadow_blocks_t *blocks = &gpu->shadows->cascade_blocks;
    uint32_t window = (uint32_t)(plan->window * BOX_GPU_CASCADE_STRIDE);
    uint32_t restore = (uint32_t)(plan->restore * BOX_GPU_CASCADE_STRIDE);
    uint32_t tiles = BOX_GPU_SHADOW_RESTORE_TILES * BOX_GPU_SHADOW_RESTORE_TILES;
    bool result = false;
    WGPUBindGroupEntry entries[3] = {
        { .binding = 1, .buffer = blocks->buffer, .size = sizeof(box_gpu_shadow_restore_t) },
        { .binding = 2, .textureView = store->cache.array },
        { .binding = 3, .textureView = gpu->cull->receivers.view }
    };
    WGPURenderPassDepthStencilAttachment depth = {
        .view = store->map.layers[cascade],
        .depthLoadOp = WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "shadow atlas");
    box_gpu_pass_bind_pipeline(pass, box_gpu_pipeline_render(gpu->shadows->restore));
    box_gpu_pass_bind_group(pass, 0, box_gpu_group_get(gpu, &store->restore,
        gpu->shadows->restore_layout, entries, 3), 1, &restore);
    if (partial) {
        box_gpu_pass_draw(pass, 6, tiles, 0, 0);
    } else {
        box_gpu_pass_draw(pass, 3, 1, 0, tiles);
    }

    const box_gpu_cull_view_t *cv = plan->dynamic ? box_gpu_cull_view(gpu, slot, cascade) : NULL;
    if (cv) {
        box_gpu_pass_bind_group(pass, 0, blocks->group.group, 1, &window);
        box_gpu_shadow_draw(gpu, pass, packet, cv, false, true);
        result = cv->draw_count > 0;
    }

    if (plan->grass) {
        result = box_gpu_grass_shadow(gpu, pass, v, cascade, (const float*)ecs_vec_get_t(
            &blocks->data, uint8_t, plan->window * BOX_GPU_CASCADE_STRIDE)) || result;
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    return result;
}

void box_gpu_shadow_render(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    bool masked)
{
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);
    box_gpu_cascade_store_t *store = box_gpu_cascade_slot_store(gpu, cs);
    int32_t i;
    if (!store || !box_gpu_shadow_pipeline(gpu) || !gpu->shadows->cascade_blocks.buffer ||
        !box_gpu_pipeline_render(gpu->shadows->restore) ||
        !box_gpu_pipeline_render(gpu->shadows->clear))
    {
        for (i = 0; store && i < BOX_RENDER_SHADOW_CASCADES; i ++) {
            store->layers[i].valid = false;
            store->layers[i].composed = false;
        }

        goto done;
    }

    bool revised = store->revision != gpu->shadows->revision;
    for (i = 0; i < cs->cascades; i ++) {
        const box_gpu_cascade_plan_t *plan = &cs->plans[i];
        box_gpu_cascade_cache_t *l = &store->layers[i];
        if (plan->rects && !box_gpu_cascade_refresh(gpu, encoder, packet, store, plan, slot, i)) {
            l->valid = false;
        }

        l->valid = l->valid && !revised;
        if (plan->compose) {
            l->partial = masked && plan->mask && plan->dynamic;
            l->dynamic = box_gpu_cascade_compose(gpu, encoder, packet, v, store, plan, slot, i,
                l->partial);
            l->composed = true;
        }

        if (plan->whole) {
            gpu->pending.shadow_cascades ++;
        } else {
            gpu->pending.shadow_cascades_kept ++;
        }
    }

done:
    return;
}

WGPUTextureView box_gpu_shadow_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    WGPUTextureView result = gpu->shadows->empty_view;
    int32_t i;
    if (!v->shadows.enabled || v->shadows.cascades < 1 ||
        v->shadows.cascades > BOX_RENDER_SHADOW_CASCADES)
    {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&gpu->shadows->cascade_stores); i ++) {
        const box_gpu_cascade_store_t *store = ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        if (store->view == v->view && store->map.array) {
            result = store->map.array;
            break;
        }
    }

done:
    return result;
}

#endif
