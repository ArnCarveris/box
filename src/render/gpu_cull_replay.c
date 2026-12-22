/**
 * @file render/gpu_cull_replay.c
 * @brief The retained builds of the cull: each source of cull views (a target, the shadow
 * atlases) keeps the draws, jobs, dispatches and arguments it built, and the next build of the
 * source replays a cull group it adds from the same input at the same point instead of adding
 * it again: it keeps what the group added and writes again only its uniforms and the wind of its
 * jobs.
 *
 * The input of a group is the packet as the cull draws it (box_gpu_cull_packet), its frustums
 * but their planes, which batches each draws and skips, its history and the state of the cull.
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include <stddef.h>

#ifdef BOX_RENDER_WGPU

/** Bytes of a resolved batch the cull draws from: its meshes, page, levels and readiness */
#define BOX_GPU_CULL_RECORD_BYTES (offsetof(box_gpu_batch_t, ready) + sizeof(bool))

/** Exchange two vectors.
 *
 * @param a The first vector
 * @param b The second vector
 */
static void box_gpu_cull_vec_swap(
    ecs_vec_t *a,
    ecs_vec_t *b)
{
    ecs_vec_t t = *a;
    *a = *b;
    *b = t;
}

/** Exchange the vectors of the source being added with those of a build.
 *
 * @param c The cull state
 * @param b The build
 */
static void box_gpu_cull_build_swap(
    box_gpu_cull_t *c,
    box_gpu_cull_build_t *b)
{
    int32_t pages = c->page_count;
    box_gpu_cull_vec_swap(&c->views, &b->views);
    box_gpu_cull_vec_swap(&c->draws, &b->draws);
    box_gpu_cull_vec_swap(&c->dispatches, &b->dispatches);
    box_gpu_cull_vec_swap(&c->uniform_data, &b->uniform_data);
    box_gpu_cull_vec_swap(&c->job_data, &b->job_data);
    box_gpu_cull_vec_swap(&c->arg_data, &b->arg_data);
    box_gpu_cull_vec_swap(&c->groups, &b->groups);
    box_gpu_cull_vec_swap(&c->entries, &b->entries);
    box_gpu_cull_vec_swap(&c->pages, &b->pages);
    box_gpu_cull_vec_swap(&c->lod_jobs, &b->lod_jobs);
    box_gpu_cull_vec_swap(&c->lods, &b->lods);
    box_gpu_cull_vec_swap(&c->pools, &b->pools);
    box_gpu_cull_vec_swap(&c->pool_jobs, &b->pool_jobs);
    box_gpu_cull_vec_swap(&c->pool_runs, &b->pool_runs);
    box_gpu_cull_vec_swap(&c->seen, &b->seen);
    box_gpu_cull_vec_swap(&c->reach, &b->reach);
    uint64_t serial = c->jobs_serial;
    c->jobs_serial = b->jobs_serial;
    b->jobs_serial = serial;
    box_gpu_cull_vec_swap(&c->tables, &b->tables);
    box_gpu_cull_vec_swap(&c->runs, &b->runs);
    box_gpu_cull_tabled_t tabled = c->tabled;
    c->tabled = b->tabled;
    b->tabled = tabled;
    c->page_count = b->page_count;
    b->page_count = pages;
}

void box_gpu_cull_build_init(
    box_gpu_cull_build_t *b)
{
    ecs_os_memset_t(b, 0, box_gpu_cull_build_t);
    ecs_vec_init_t(NULL, &b->views, box_gpu_cull_view_t, 0);
    ecs_vec_init_t(NULL, &b->draws, box_gpu_cull_draw_t, 0);
    ecs_vec_init_t(NULL, &b->dispatches, box_gpu_cull_dispatch_t, 0);
    ecs_vec_init_t(NULL, &b->uniform_data, uint8_t, 0);
    ecs_vec_init_t(NULL, &b->job_data, box_gpu_cull_job_t, 0);
    ecs_vec_init_t(NULL, &b->arg_data, uint32_t, 0);
    ecs_vec_init_t(NULL, &b->groups, box_gpu_cull_group_t, 0);
    ecs_vec_init_t(NULL, &b->entries, int32_t, 0);
    ecs_vec_init_t(NULL, &b->pages, box_gpu_cull_page_t, 0);
    ecs_vec_init_t(NULL, &b->lod_jobs, box_gpu_cull_lod_job_t, 0);
    ecs_vec_init_t(NULL, &b->lods, box_gpu_cull_lod_t, 0);
    ecs_vec_init_t(NULL, &b->pools, box_gpu_cull_pool_t, 0);
    ecs_vec_init_t(NULL, &b->pool_jobs, box_gpu_cull_lod_job_t, 0);
    ecs_vec_init_t(NULL, &b->pool_runs, box_gpu_cull_lod_t, 0);
    ecs_vec_init_t(NULL, &b->seen, box_gpu_cull_seen_t, 0);
    ecs_vec_init_t(NULL, &b->reach, box_gpu_cull_reach_t, 0);
    ecs_vec_init_t(NULL, &b->tables, box_gpu_cull_table_t, 0);
    ecs_vec_init_t(NULL, &b->runs, box_gpu_cull_run_t, 0);
    ecs_vec_init_t(NULL, &b->replays, box_gpu_cull_replay_t, 0);
    ecs_vec_init_t(NULL, &b->replay_pages, box_gpu_cull_page_mark_t, 0);
    ecs_vec_init_t(NULL, &b->replay_masks, uint32_t, 0);
}

void box_gpu_cull_pages_fini(
    ecs_vec_t *pages)
{
    int32_t i, p;
    for (i = 0; i < ecs_vec_count(pages); i ++) {
        box_gpu_cull_page_t *pg = ecs_vec_get_t(pages, box_gpu_cull_page_t, i);
        BOX_GPU_RELEASE(pg->visible, wgpuBufferRelease);
        ecs_vec_fini_t(NULL, &pg->list_data, uint32_t);
        ecs_vec_fini_t(NULL, &pg->table_data, uint32_t);
        for (p = 0; p < BOX_GPU_CULL_PLANS; p ++) {
            box_gpu_cull_page_plan_t *pp = &pg->plans[p];
            box_gpu_group_release(&pp->group);
            BOX_GPU_RELEASE(pp->lists, wgpuBufferRelease);
            BOX_GPU_RELEASE(pp->scan, wgpuBufferRelease);
            box_gpu_written_free(&pp->list_written);
            box_gpu_written_free(&pp->table_written);
        }
    }

    ecs_vec_fini_t(NULL, pages, box_gpu_cull_page_t);
}

void box_gpu_cull_build_fini(
    box_gpu_cull_build_t *b)
{
    box_gpu_cull_pages_fini(&b->pages);
    ecs_vec_fini_t(NULL, &b->views, box_gpu_cull_view_t);
    ecs_vec_fini_t(NULL, &b->draws, box_gpu_cull_draw_t);
    ecs_vec_fini_t(NULL, &b->dispatches, box_gpu_cull_dispatch_t);
    ecs_vec_fini_t(NULL, &b->uniform_data, uint8_t);
    ecs_vec_fini_t(NULL, &b->job_data, box_gpu_cull_job_t);
    ecs_vec_fini_t(NULL, &b->arg_data, uint32_t);
    ecs_vec_fini_t(NULL, &b->groups, box_gpu_cull_group_t);
    ecs_vec_fini_t(NULL, &b->entries, int32_t);
    ecs_vec_fini_t(NULL, &b->lod_jobs, box_gpu_cull_lod_job_t);
    ecs_vec_fini_t(NULL, &b->lods, box_gpu_cull_lod_t);
    ecs_vec_fini_t(NULL, &b->pools, box_gpu_cull_pool_t);
    ecs_vec_fini_t(NULL, &b->pool_jobs, box_gpu_cull_lod_job_t);
    ecs_vec_fini_t(NULL, &b->pool_runs, box_gpu_cull_lod_t);
    ecs_vec_fini_t(NULL, &b->seen, box_gpu_cull_seen_t);
    ecs_vec_fini_t(NULL, &b->reach, box_gpu_cull_reach_t);
    ecs_vec_fini_t(NULL, &b->tables, box_gpu_cull_table_t);
    ecs_vec_fini_t(NULL, &b->runs, box_gpu_cull_run_t);
    ecs_vec_fini_t(NULL, &b->replays, box_gpu_cull_replay_t);
    ecs_vec_fini_t(NULL, &b->replay_pages, box_gpu_cull_page_mark_t);
    ecs_vec_fini_t(NULL, &b->replay_masks, uint32_t);
}

void box_gpu_cull_build_keep(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    if (c->build >= 0) {
        box_gpu_cull_build_t *b = &c->builds[c->build];
        box_gpu_cull_build_swap(c, b);
        box_gpu_cull_vec_swap(&c->replays_next, &b->replays);
        box_gpu_cull_vec_swap(&c->replay_pages_next, &b->replay_pages);
        box_gpu_cull_vec_swap(&c->replay_masks_next, &b->replay_masks);
        c->build = -1;
    }
}

/** Make the build of the source being added whose first group has the input of the first group
 * being added the one the groups are added to; without one, the build used least recently.
 *
 * @param gpu The backend
 * @param key Hash of the input of the first group
 */
static void box_gpu_cull_build_pick(
    box_gpu_t *gpu,
    uint64_t key)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, found = -1, oldest = 0;
    for (i = 0; i < BOX_GPU_CULL_BUILDS && found < 0; i ++) {
        const box_gpu_cull_build_t *b = &c->builds[i];
        found = b->source == c->source && b->key == key ? i : -1;
        oldest = b->used < c->builds[oldest].used ? i : oldest;
    }

    box_gpu_cull_build_t *b = &c->builds[found >= 0 ? found : oldest];
    if (found < 0) {
        b->source = c->source;
        b->key = key;
        b->tabled.valid = false;
        ecs_vec_clear(&b->replays);
        ecs_vec_clear(&b->replay_pages);
        ecs_vec_clear(&b->replay_masks);
    }

    box_gpu_cull_build_swap(c, b);
    box_gpu_cull_vec_swap(&c->replays, &b->replays);
    box_gpu_cull_vec_swap(&c->replay_pages, &b->replay_pages);
    box_gpu_cull_vec_swap(&c->replay_masks, &b->replay_masks);
    ecs_vec_clear(&c->replays_next);
    ecs_vec_clear(&c->replay_pages_next);
    ecs_vec_clear(&c->replay_masks_next);
    b->used = ++ c->builds_used;
    c->build = (int32_t)(b - c->builds);
    c->rebuilt = false;
    box_gpu_cull_clear(gpu);
}

/** Check whether the cull draws two batches the same: all but the wind reach, which a replay
 * writes again, the data offset of the slot list and the world bounds, which only the masks and
 * skips of a group read.
 *
 * @param a The first batch
 * @param b The second batch
 * @return Whether the cull draws them the same
 */
static bool box_gpu_cull_batch_same(
    const box_render_batch_t *a,
    const box_render_batch_t *b)
{
    size_t range = offsetof(box_render_batch_t, range);
    size_t bounds = offsetof(box_render_batch_t, bounds);

    return !ecs_os_memcmp(a, b, (ecs_size_t)offsetof(box_render_batch_t, wind_reach)) &&
        !ecs_os_memcmp(&a->range, &b->range,
            (ecs_size_t)(offsetof(box_render_batch_t, slots) - range)) &&
        !ecs_os_memcmp(&a->bounds, &b->bounds,
            (ecs_size_t)(offsetof(box_render_batch_t, min) - bounds));
}

/** Check whether the cull draws the packet the same as the packet compared before: the same
 * batches, slot lists, runs, meshes and resolved batches.
 *
 * @param gpu The backend
 * @param packet The packet
 * @return Whether it does
 */
static bool box_gpu_cull_packet_same(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = gpu->cull;
    const uint8_t *records = ecs_vec_first(&gpu->batches->records);
    const uint8_t *kept = ecs_vec_first(&c->packet_records);
    const uint32_t *slots = ecs_vec_first(&c->packet_slots);
    int32_t i, listed = 0, count = ecs_vec_count(&packet->batches);
    int32_t runs = ecs_vec_count(&packet->runs);
    bool result = count == ecs_vec_count(&c->packet_batches) &&
        gpu->mesh_serial == c->packet_meshes && runs == ecs_vec_count(&c->packet_runs) &&
        (!runs || !ecs_os_memcmp(ecs_vec_first(&packet->runs), ecs_vec_first(&c->packet_runs),
            runs * ECS_SIZEOF(box_render_run_t)));
    for (i = 0; i < count && result; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        result = box_gpu_cull_batch_same(b,
            ecs_vec_get_t(&c->packet_batches, box_render_batch_t, i)) &&
            !ecs_os_memcmp(records + (size_t)i * sizeof(box_gpu_batch_t),
                kept + (size_t)i * BOX_GPU_CULL_RECORD_BYTES,
                (ecs_size_t)BOX_GPU_CULL_RECORD_BYTES);
        if (result && b->listed) {
            result = listed + (int32_t)b->instance_count <= ecs_vec_count(&c->packet_slots) &&
                !ecs_os_memcmp(&slots[listed], box_render_packet_data(packet, b->slots),
                    (ecs_size_t)b->instance_count * ECS_SIZEOF(uint32_t));
            listed += (int32_t)b->instance_count;
        }
    }

    return result && listed == ecs_vec_count(&c->packet_slots);
}

/** Keep the packet as the one the next packet is compared with, and find which of its batches
 * are poolable.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_cull_packet_keep(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = gpu->cull;
    const uint8_t *records = ecs_vec_first(&gpu->batches->records);
    int32_t i, count = ecs_vec_count(&packet->batches), runs = ecs_vec_count(&packet->runs);
    ecs_vec_set_count_t(NULL, &c->packet_batches, box_render_batch_t, count);
    ecs_vec_set_count_t(NULL, &c->packet_records, uint8_t,
        count * (int32_t)BOX_GPU_CULL_RECORD_BYTES);
    ecs_vec_set_count_t(NULL, &c->packet_runs, box_render_run_t, runs);
    ecs_vec_set_count_t(NULL, &c->poolable, bool, count);
    ecs_vec_clear(&c->packet_slots);
    if (count) {
        ecs_os_memcpy_n(ecs_vec_first(&c->packet_batches), ecs_vec_first(&packet->batches),
            box_render_batch_t, count);
    }

    if (runs) {
        ecs_os_memcpy_n(ecs_vec_first(&c->packet_runs), ecs_vec_first(&packet->runs),
            box_render_run_t, runs);
    }

    uint8_t *kept = ecs_vec_first(&c->packet_records);
    bool *poolable = ecs_vec_first(&c->poolable);
    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        ecs_os_memcpy(kept + (size_t)i * BOX_GPU_CULL_RECORD_BYTES,
            records + (size_t)i * sizeof(box_gpu_batch_t), (ecs_size_t)BOX_GPU_CULL_RECORD_BYTES);
        poolable[i] = box_gpu_poolable(gpu, b);
        if (b->listed && b->instance_count) {
            ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &c->packet_slots, uint32_t,
                (int32_t)b->instance_count), box_render_packet_data(packet, b->slots), uint32_t,
                (int32_t)b->instance_count);
        }
    }

    c->packet_meshes = gpu->mesh_serial;
    c->packet_serial ++;
}

void box_gpu_cull_packet(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_batch_t *records = ecs_vec_first(&gpu->batches->records);
    int32_t i, count = ecs_vec_count(&packet->batches), had = ecs_vec_count(&c->dormant);
    bool changed = false;
    if (c->packet_mark == gpu->batches->mark) {
        goto done;
    }

    c->packet_mark = gpu->batches->mark;
    if (!box_gpu_cull_packet_same(gpu, packet)) {
        box_gpu_cull_packet_keep(gpu, packet);
        for (i = 0; i < count; i ++) {
            ecs_os_memset_n(records[i].resolved, 0, const void*, 4);
        }

        changed = true;
    }

    ecs_vec_set_count_t(NULL, &c->dormant, bool, count);
    const bool *poolable = ecs_vec_first(&c->poolable);
    bool *dormant = ecs_vec_first(&c->dormant);
    if (count > had) {
        ecs_os_memset_n(&dormant[had], 0, bool, count - had);
    }

    for (i = 0; i < count; i ++) {
        box_gpu_batch_t *r = &records[i];
        bool flapping = !dormant[i] && r->slept && r->woke - r->slept <= BOX_GPU_CULL_HOLD;
        bool d = r->ready && r->classified && poolable[i] &&
            (flapping ? c->stamp - r->seen > BOX_GPU_CULL_HOLD : !r->kept);
        r->woke = dormant[i] && !d ? c->stamp : r->woke;
        r->slept = !dormant[i] && d ? c->stamp : r->slept;
        changed |= d != dormant[i];
        dormant[i] = d;
    }

    c->dormant_serial += changed ? 1u : 0u;
done:
    return;
}

/** Get where the build of the source being added is at.
 *
 * @param c The cull state
 * @param out Receives the mark
 */
static void box_gpu_cull_mark(
    const box_gpu_cull_t *c,
    box_gpu_cull_mark_t *out)
{
    ecs_os_memset_t(out, 0, box_gpu_cull_mark_t);
    out->groups = ecs_vec_count(&c->groups);
    out->views = ecs_vec_count(&c->views);
    out->draws = ecs_vec_count(&c->draws);
    out->dispatches = ecs_vec_count(&c->dispatches);
    out->entries = ecs_vec_count(&c->entries);
    out->uniforms = ecs_vec_count(&c->uniform_data);
    out->jobs = ecs_vec_count(&c->job_data);
    out->args = ecs_vec_count(&c->arg_data);
    out->lod_jobs = ecs_vec_count(&c->lod_jobs);
    out->lods = ecs_vec_count(&c->lods);
    out->pools = ecs_vec_count(&c->pools);
    out->pool_jobs = ecs_vec_count(&c->pool_jobs);
    out->pool_runs = ecs_vec_count(&c->pool_runs);
    out->seen = ecs_vec_count(&c->seen);
    out->reach = ecs_vec_count(&c->reach);
    out->pages = c->page_count;
    if (c->page_count) {
        const box_gpu_cull_page_t *pg = ecs_vec_get_t(
            &c->pages, box_gpu_cull_page_t, c->page_count - 1);
        out->used = pg->used;
        out->scan_used = pg->scan_used;
        out->lists = ecs_vec_count(&pg->list_data);
    }
}

/** Hash the input of a cull group but its uniforms, masks and skips.
 *
 * @param gpu The backend
 * @param frustums The frustums of the group
 * @param count Frustums
 * @param history History of its view, NULL for none
 * @param hiz Pyramid of its view, NULL for none
 * @return The hash
 */
static uint64_t box_gpu_cull_replay_key(
    const box_gpu_t *gpu,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    const box_gpu_cull_history_t *history,
    const box_gpu_hiz_t *hiz)
{
    const box_gpu_cull_t *c = gpu->cull;
    uint64_t state[16] = {
        (uint64_t)count, (uint64_t)(uintptr_t)history, history ? (uint64_t)history->serial : 0,
        (uint64_t)(uintptr_t)hiz, hiz ? (uint64_t)(uintptr_t)hiz->view : 0,
        hiz ? ((uint64_t)hiz->width << 32 | hiz->height) : 0, hiz ? hiz->levels : 0,
        (uint64_t)c->casters << 1 | (uint64_t)c->pooling,
        (uint64_t)c->exclude_page << 32 | c->exclude_slot, (uint64_t)c->lod_levels,
        gpu->options.cull_window, gpu->first_instance, c->packet_serial, c->dormant_serial,
        (uint64_t)(uintptr_t)c->empty_group, hiz ? (uint64_t)hiz->serial : 0
    };
    uint64_t result = box_hash_bytes(BOX_HASH_SEED, state, ECS_SIZEOF(state));

    int32_t f;
    for (f = 0; f < count; f ++) {
        const box_gpu_cull_desc_t *fd = &frustums[f];
        uint32_t lod, calm;
        ecs_os_memcpy(&lod, &fd->lod, ECS_SIZEOF(uint32_t));
        ecs_os_memcpy(&calm, &fd->calm, ECS_SIZEOF(uint32_t));
        int64_t desc[6] = { (int64_t)fd->view, fd->slot, fd->cascade, fd->index,
            (int64_t)fd->flags << 2 | (fd->portals ? 2 : 0) | fd->report,
            (int64_t)lod << 32 | calm };
        result = box_hash_bytes(result, desc, ECS_SIZEOF(desc));
        result = box_hash_bytes(result, &fd->ortho_height, ECS_SIZEOF(float));
    }

    return result;
}

/** Find the replay of the group being added: the group of the same place in the build before
 * of the source, added from the same input at the same point.
 *
 * @param c The cull state
 * @param start Where the build is at
 * @param key Hash of the input of the group
 * @return The replay, NULL for none
 */
static const box_gpu_cull_replay_t* box_gpu_cull_replay_find(
    const box_gpu_cull_t *c,
    const box_gpu_cull_mark_t *start,
    uint64_t key)
{
    const box_gpu_cull_replay_t *result = NULL;
    int32_t index = ecs_vec_count(&c->replays_next), batches = ecs_vec_count(&c->masks);
    if (index >= ecs_vec_count(&c->replays)) {
        goto done;
    }

    const box_gpu_cull_replay_t *r = ecs_vec_get_t(&c->replays, box_gpu_cull_replay_t, index);
    if (r->key != key || r->batches != batches ||
        ecs_os_memcmp(&r->start, start, ECS_SIZEOF(box_gpu_cull_mark_t)))
    {
        goto done;
    }

    const uint32_t *words = batches
        ? ecs_vec_get_t(&c->replay_masks, uint32_t, r->first_mask) : NULL;
    if (batches && (ecs_os_memcmp(words, ecs_vec_first(&c->masks),
        batches * ECS_SIZEOF(uint32_t)) || ecs_os_memcmp(words + batches,
            ecs_vec_first(&c->skips), batches * ECS_SIZEOF(uint32_t))))
    {
        goto done;
    }

    result = r;
done:
    return result;
}

/** Set the vectors and pages of the build of the source being added to where a replay ended.
 *
 * @param c The cull state
 * @param r The replay
 */
static void box_gpu_cull_replay_counts(
    box_gpu_cull_t *c,
    const box_gpu_cull_replay_t *r)
{
    const box_gpu_cull_mark_t *e = &r->end;
    int32_t i;
    ecs_vec_set_count_t(NULL, &c->groups, box_gpu_cull_group_t, e->groups);
    ecs_vec_set_count_t(NULL, &c->views, box_gpu_cull_view_t, e->views);
    ecs_vec_set_count_t(NULL, &c->draws, box_gpu_cull_draw_t, e->draws);
    ecs_vec_set_count_t(NULL, &c->dispatches, box_gpu_cull_dispatch_t, e->dispatches);
    ecs_vec_set_count_t(NULL, &c->entries, int32_t, e->entries);
    ecs_vec_set_count_t(NULL, &c->uniform_data, uint8_t, e->uniforms);
    ecs_vec_set_count_t(NULL, &c->job_data, box_gpu_cull_job_t, e->jobs);
    ecs_vec_set_count_t(NULL, &c->arg_data, uint32_t, e->args);
    ecs_vec_set_count_t(NULL, &c->lod_jobs, box_gpu_cull_lod_job_t, e->lod_jobs);
    ecs_vec_set_count_t(NULL, &c->lods, box_gpu_cull_lod_t, e->lods);
    ecs_vec_set_count_t(NULL, &c->pools, box_gpu_cull_pool_t, e->pools);
    ecs_vec_set_count_t(NULL, &c->pool_jobs, box_gpu_cull_lod_job_t, e->pool_jobs);
    ecs_vec_set_count_t(NULL, &c->pool_runs, box_gpu_cull_lod_t, e->pool_runs);
    ecs_vec_set_count_t(NULL, &c->seen, box_gpu_cull_seen_t, e->seen);
    ecs_vec_set_count_t(NULL, &c->reach, box_gpu_cull_reach_t, e->reach);
    c->page_count = e->pages;
    for (i = 0; i < r->page_count; i ++) {
        const box_gpu_cull_page_mark_t *pm = ecs_vec_get_t(
            &c->replay_pages, box_gpu_cull_page_mark_t, r->first_page + i);
        box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, pm->page);
        pg->used = pm->used;
        pg->scan_used = pm->scan_used;
        ecs_vec_set_count_t(NULL, &pg->list_data, uint32_t, pm->lists);
    }
}

/** Write again what a replayed group takes from the frame: the uniforms of its view, its
 * frustums and its ordered dispatches, the wind reach of its jobs, and clear what the passes
 * of the build before set in its draws and pools.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param r The replay
 * @param frustums The frustums of the group
 * @param base Uniforms of its view
 * @param history History of its view, NULL for none
 * @param hiz Pyramid of its view, NULL for none
 */
static void box_gpu_cull_replay_frame(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_cull_replay_t *r,
    const box_gpu_cull_desc_t *frustums,
    const box_gpu_cull_uniforms_t *base,
    box_gpu_cull_history_t *history,
    box_gpu_hiz_t *hiz)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_frustum_t block[BOX_GPU_CULL_GROUP_VIEWS];
    box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, r->start.groups);
    int32_t i, hist = -1;
    for (i = 0; i < g->view_count && hist < 0; i ++) {
        hist = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, g->first_view + i)->flags &
            BOX_GPU_CULL_HISTORY ? i : -1;
    }

    g->base = *base;
    g->history = hist >= 0 ? box_gpu_hiz_group(gpu, history, hiz, 0) : c->empty_group;
    box_gpu_cull_group_frustums(gpu, frustums, g->view_count, g->first_view, hist, block);
    box_gpu_cull_portals(c, frustums, g->view_count, g->portals, block);
    ecs_os_memcpy(ecs_vec_get_t(&c->uniform_data, uint8_t, (int32_t)g->frustums), block,
        ECS_SIZEOF(block));
    for (i = g->first_dispatch; i < g->first_dispatch + g->dispatch_count; i ++) {
        const box_gpu_cull_dispatch_t *d = ecs_vec_get_t(&c->dispatches,
            box_gpu_cull_dispatch_t, i);
        if (d->ordered) {
            box_gpu_cull_uniforms_t u = g->base;
            u.jobs[0] = d->first;
            u.jobs[1] = d->groups;
            u.jobs[2] = d->late ? BOX_GPU_CULL_PHASE_LATE : BOX_GPU_CULL_PHASE_ALL;
            u.jobs[3] = 0;
            while (!((d->mask >> u.jobs[3]) & 1u)) {
                u.jobs[3] ++;
            }

            ecs_os_memcpy(ecs_vec_get_t(&c->uniform_data, uint8_t, (int32_t)d->uniform), &u,
                ECS_SIZEOF(u));
        }
    }

    for (i = r->start.reach; i < r->end.reach; i ++) {
        const box_gpu_cull_reach_t *w = ecs_vec_get_t(&c->reach, box_gpu_cull_reach_t, i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, w->batch);
        box_gpu_cull_job_t *job = ecs_vec_get_t(&c->job_data, box_gpu_cull_job_t,
            (int32_t)w->job);
        float reach = b->wind_reach > 0.0f ? b->wind_reach : 0.0f;
        ecs_os_memcpy(&job->reach, &reach, ECS_SIZEOF(float));
    }

    for (i = r->start.draws; i < r->end.draws; i ++) {
        ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, i)->merged = false;
    }

    for (i = r->start.pools; i < r->end.pools; i ++) {
        box_gpu_cull_pool_t *p = ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, i);
        p->merged = false;
        p->serial = 0;
    }
}

bool box_gpu_cull_replay(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    const box_gpu_cull_uniforms_t *base,
    box_gpu_cull_history_t *history,
    box_gpu_hiz_t *hiz,
    box_gpu_cull_mark_t *start,
    uint64_t *key)
{
    box_gpu_cull_t *c = gpu->cull;
    *key = box_gpu_cull_replay_key(gpu, frustums, count, history, hiz);
    if (c->build < 0) {
        box_gpu_cull_build_pick(gpu, *key);
    }

    box_gpu_cull_mark(c, start);
    const box_gpu_cull_replay_t *r = box_gpu_cull_replay_find(c, start, *key);
    if (r) {
        box_gpu_cull_replay_counts(c, r);
        box_gpu_cull_replay_frame(gpu, packet, r, frustums, base, history, hiz);
        box_gpu_cull_replay_record(gpu, start, *key);
    }

    return r != NULL;
}

void box_gpu_cull_replay_record(
    box_gpu_t *gpu,
    const box_gpu_cull_mark_t *start,
    uint64_t key)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_replay_t r = { .key = key, .start = *start };
    int32_t p, batches = ecs_vec_count(&c->masks);
    box_gpu_cull_mark(c, &r.end);
    r.first_page = ecs_vec_count(&c->replay_pages_next);
    for (p = start->pages ? start->pages - 1 : 0; p < c->page_count; p ++) {
        const box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, p);
        *ecs_vec_append_t(NULL, &c->replay_pages_next, box_gpu_cull_page_mark_t) =
            (box_gpu_cull_page_mark_t){
                .page = p,
                .used = pg->used,
                .scan_used = pg->scan_used,
                .lists = ecs_vec_count(&pg->list_data)
            };
        r.page_count ++;
    }

    r.first_mask = ecs_vec_count(&c->replay_masks_next);
    r.batches = batches;
    if (batches) {
        uint32_t *words = ecs_vec_grow_t(NULL, &c->replay_masks_next, uint32_t, 2 * batches);
        ecs_os_memcpy_n(words, ecs_vec_first(&c->masks), uint32_t, batches);
        ecs_os_memcpy_n(words + batches, ecs_vec_first(&c->skips), uint32_t, batches);
    }

    *ecs_vec_append_t(NULL, &c->replays_next, box_gpu_cull_replay_t) = r;
}

/** Give uniforms of a dispatch of a cull group the uniforms of its view of this frame, keeping
 * its jobs and scan words.
 *
 * @param c The cull state
 * @param offset Byte offset of the uniforms
 * @param base The uniforms of the view
 */
static void box_gpu_cull_rebase(
    box_gpu_cull_t *c,
    uint32_t offset,
    const box_gpu_cull_uniforms_t *base)
{
    box_gpu_cull_uniforms_t *u = (box_gpu_cull_uniforms_t*)ecs_vec_get_t(
        &c->uniform_data, uint8_t, (int32_t)offset);
    box_gpu_cull_uniforms_t kept = *u;
    *u = *base;
    ecs_os_memcpy_n(u->jobs, kept.jobs, uint32_t, 4);
    ecs_os_memcpy_n(u->scan, kept.scan, uint32_t, 4);
}

bool box_gpu_cull_tables_kept(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_tabled_t *t = &c->tabled;
    int32_t i, p;
    bool result = t->valid && !c->rebuilt &&
        ecs_vec_count(&c->replays_next) == ecs_vec_count(&c->replays) &&
        t->first_uniform == ecs_vec_count(&c->uniform_data) &&
        t->counter_base == c->counter_base && t->seen_base == c->seen_base;
    if (!result) {
        goto done;
    }

    ecs_vec_set_count_t(NULL, &c->uniform_data, uint8_t, t->end_uniform);
    for (i = 0; i < ecs_vec_count(&c->tables); i ++) {
        const box_gpu_cull_table_t *tb = ecs_vec_get_t(&c->tables, box_gpu_cull_table_t, i);
        box_gpu_cull_rebase(c, tb->uniform,
            &ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, tb->group)->base);
    }

    for (i = 0; i < ecs_vec_count(&c->runs); i ++) {
        const box_gpu_cull_run_t *rn = ecs_vec_get_t(&c->runs, box_gpu_cull_run_t, i);
        box_gpu_cull_rebase(c, rn->uniform,
            &ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, rn->group)->base);
    }

    for (p = 0; p < c->page_count; p ++) {
        box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, p);
        uint32_t end = pg->table_base + (uint32_t)ecs_vec_count(&pg->table_data);
        pg->scan_used = end > pg->scan_used ? end : pg->scan_used;
    }

done:
    return result;
}

void box_gpu_cull_reach_upload(
    box_gpu_t *gpu,
    box_gpu_cull_plan_t *plan)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_job_t *held = (box_gpu_cull_job_t*)plan->jobs_written.data;
    const box_gpu_cull_job_t *jobs = ecs_vec_first(&c->job_data);
    int32_t i, lo = INT32_MAX, hi = -1;
    for (i = 0; i < ecs_vec_count(&c->reach); i ++) {
        int32_t job = (int32_t)ecs_vec_get_t(&c->reach, box_gpu_cull_reach_t, i)->job;
        if (ecs_os_memcmp_t(&held[job], &jobs[job], box_gpu_cull_job_t)) {
            held[job] = jobs[job];
            lo = job < lo ? job : lo;
            hi = job > hi ? job : hi;
        }
    }

    if (hi >= lo) {
        box_gpu_queue_write_buffer(gpu->queue, plan->jobs,
            (uint64_t)lo * sizeof(box_gpu_cull_job_t), &jobs[lo],
            (size_t)(hi - lo + 1) * sizeof(box_gpu_cull_job_t));
    }
}

bool box_gpu_cull_batch_dormant(
    const box_gpu_t *gpu,
    int32_t batch)
{
    const ecs_vec_t *dormant = &gpu->cull->dormant;

    return batch < ecs_vec_count(dormant) && *ecs_vec_get_t(dormant, bool, batch);
}

bool box_gpu_cull_batch_poolable(
    const box_gpu_t *gpu,
    int32_t batch)
{
    const ecs_vec_t *poolable = &gpu->cull->poolable;

    return batch < ecs_vec_count(poolable) && *ecs_vec_get_t(poolable, bool, batch);
}

#endif
