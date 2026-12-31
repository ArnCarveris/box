/**
 * @file render/gpu_cull_pool.c
 * @brief Pooled draws of the placed batches of a view: the batches of placed records draw a mesh
 * each, so a view of many prefabs draws many batches of few instances. The draws of meshes of
 * one page of the mesh pool with indices of one class share a pool, whose runs the cull_pool
 * jobs append the instances their runs kept to, and whose one non indexed draw pulls the
 * vertices of each instance from the page (pool_vertex.wgsl). The cull views of the static casters
 * a cascade renders again in rectangles pool every poolable batch, as their draws keep few
 * instances.
 *
 * A pool belongs to one cull view and has a run per phase its draws read: the early or only
 * phase, the late phase and both. Its draws keep their runs, which the cull, the levels of
 * detail, the draw ranges and the readback of the view still fill.
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include "gpu_shadow.h"
#include "packet_material.h"

#ifdef BOX_RENDER_WGPU

/** Runs of a pool: the early or only phase, the late phase, both once the late phase ran */
#define BOX_GPU_POOL_EARLY (0)
#define BOX_GPU_POOL_LATE (1)
#define BOX_GPU_POOL_MERGED (2)

/** What draws of a cull view must share to draw in one pool */
typedef struct box_gpu_cull_pool_key_t {
    uint64_t buffer;                /**< Page buffer of the mesh pool of the mesh */
    uint32_t page;                  /**< Page of the visible slots */
    uint32_t vertices;              /**< Class of the index count of the mesh */
    uint32_t pipeline;              /**< Shader handle of the batch */
    uint32_t depth;                 /**< Depth module of the batch */
    uint32_t back_face;             /**< BackFaceMode of the batch */
    uint32_t features;              /**< Features of the batch */
    uint32_t binding;               /**< Binding of the textures of the batch */
    uint32_t instances;             /**< Instance page of the batch */
    uint32_t surface;               /**< The batch draws parametric surfaces */
    uint32_t dormant;               /**< The draw is dormant */
    uint32_t sector;                /**< Owner code of the batch, whose portal region the draws of
                                     *   a view test, 0 for casters */
    uint8_t flags[8];               /**< Cutout, wind, range, shadow, data, late phase, texture
                                     *   blend and layers of the batch */
} box_gpu_cull_pool_key_t;

/** Get the run of a draw, or of a level of it, that a run of a pool appends.
 *
 * @param d The draw
 * @param level The level, 0 for a draw without levels
 * @param mode BOX_GPU_POOL_EARLY, _LATE or _MERGED
 * @param args Receives the draw arguments of the run
 * @param first Receives its first visible entry
 * @param count Receives its visible entries
 * @return Whether the draw has the run
 */
static bool box_gpu_cull_pool_source(
    const box_gpu_cull_draw_t *d,
    int32_t level,
    int32_t mode,
    uint32_t *args,
    uint32_t *first,
    uint32_t *count)
{
    uint32_t levels = (uint32_t)d->levels, l = (uint32_t)level;
    bool result = mode == BOX_GPU_POOL_EARLY || d->late != UINT32_MAX;
    if (!result) {
        goto done;
    }

    if (!levels) {
        *args = mode == BOX_GPU_POOL_LATE ? d->late : d->args;
        *first = mode == BOX_GPU_POOL_LATE ? d->base + d->count : d->base;
        *count = mode == BOX_GPU_POOL_MERGED ? 2 * d->count : d->count;
        goto done;
    }

    *args = d->lod + l + (mode == BOX_GPU_POOL_LATE ? levels :
        mode == BOX_GPU_POOL_MERGED ? 2 * levels : 0);
    *first = d->lod_base + l * d->lod_stride;
    *count = d->lod_stride;
    if (mode == BOX_GPU_POOL_LATE) {
        *first = d->lod_base + levels * d->lod_stride + l * d->count;
        *count = d->count;
    }

done:
    return result;
}

/** Get the mesh a draw draws a level with in a pool: a draw of a placed batch of a mesh of up
 * to BOX_GPU_CULL_POOL_VERTICES indices, without surfaces outside a caster view, or any poolable
 * draw that keeps few instances: a dormant one or one of a sparse view (BOX_GPU_CULL_SPARSE).
 *
 * @param gpu The backend
 * @param packet The packet
 * @param cv The cull view of the draw
 * @param d The draw
 * @param level The level, 0 for a draw without levels
 * @return The mesh, NULL when the level does not draw in a pool
 */
static const box_gpu_mesh_t* box_gpu_cull_pool_mesh(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    const box_gpu_cull_draw_t *d,
    int32_t level)
{
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, d->batch);
    const box_gpu_mesh_t *result = NULL;
    bool casters = (cv->flags & BOX_GPU_CULL_CASTERS) != 0;
    bool any = d->dormant || (cv->flags & BOX_GPU_CULL_SPARSE);
    bool poolable = casters
        ? box_gpu_shadow_poolable(b) : box_gpu_cull_batch_poolable(gpu, d->batch);
    bool placed = b->placed && (casters ||
        (!b->surface && !(b->features & BOX_RENDER_FEATURE_SURFACES)));
    if (d->skip || d->args == UINT32_MAX || !r->ready || (!placed && !any) || !poolable) {
        goto done;
    }

    level = d->levels ? level : d->first_level;
    result = level ? r->level_meshes[level] : r->mesh;
    if (!result || result->own_assets || !result->header ||
        (!any && result->index_count > BOX_GPU_CULL_POOL_VERTICES) ||
        (r->data && !result->data_size))
    {
        result = NULL;
    }

done:
    return result;
}

/** Check whether a draw of a cull view is dormant: a draw of a frustum with a history whose
 * batch is dormant (box_gpu_cull_batch_dormant), unless the view has portal marks.
 *
 * @param gpu The backend
 * @param cv The cull view
 * @param d The draw
 * @return Whether it is dormant
 */
static bool box_gpu_cull_pool_dormant(
    const box_gpu_t *gpu,
    const box_gpu_cull_view_t *cv,
    const box_gpu_cull_draw_t *d)
{
    const uint32_t flags = cv->flags & (BOX_GPU_CULL_HISTORY | BOX_GPU_CULL_MARKED);

    return flags == BOX_GPU_CULL_HISTORY && !d->skip && d->args != UINT32_MAX &&
        box_gpu_cull_batch_dormant(gpu, d->batch);
}

/** List the draws of a cull view with a history whose seen bits the read back of the target
 * reads, those with draw arguments.
 *
 * @param gpu The backend
 * @param cv The cull view
 */
static void box_gpu_cull_pool_seen(
    box_gpu_t *gpu,
    const box_gpu_cull_view_t *cv)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i;
    for (i = cv->first_draw; i < cv->first_draw + cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, i);
        if (d->args != UINT32_MAX) {
            *ecs_vec_append_t(NULL, &c->seen, box_gpu_cull_seen_t) = (box_gpu_cull_seen_t){
                .args = d->args,
                .late = d->late,
                .batch = d->batch
            };
        }
    }
}

/** Get the pool of a level of a draw, adding it to the pools of the target. The draws of a
 * caster view share a pool when they bind the same in a shadow pass: the shadow pipeline and,
 * alpha tested, the textures.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param view Index of the cull view of the draw
 * @param casters Whether the cull view draws shadow casters (BOX_GPU_CULL_CASTERS)
 * @param d The draw
 * @param m The mesh of the level
 * @return Index of the pool
 */
static int32_t box_gpu_cull_pool_find(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t view,
    bool casters,
    const box_gpu_cull_draw_t *d,
    const box_gpu_mesh_t *m)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, d->batch);
    box_gpu_cull_pool_key_t key;
    uint32_t vertices = BOX_GPU_CULL_POOL_SMALLEST;
    bool textured = !casters || b->cutout;
    while (vertices < m->index_count) {
        vertices *= 2;
    }

    ecs_os_memset_t(&key, 0, box_gpu_cull_pool_key_t);
    key.buffer = (uint64_t)(uintptr_t)m->buffer;
    key.page = d->page;
    key.vertices = vertices;
    key.pipeline = casters ? 0 : b->pipeline;
    key.depth = casters ? 0 : b->depth;
    key.back_face = casters ? 0 : b->back_face;
    key.features = casters ? 0 : b->features;
    key.binding = textured ? b->binding : 0;
    key.instances = b->instances;
    key.surface = b->surface;
    key.dormant = d->dormant;
    key.sector = casters ? 0 : b->sector;
    key.flags[0] = b->cutout | ((!casters && b->clip_only) << 1);
    key.flags[1] = b->wind;
    key.flags[2] = box_render_batch_ranged(b);
    key.flags[3] = b->shadow;
    key.flags[4] = r->data;
    key.flags[5] = d->late != UINT32_MAX;
    key.flags[6] = textured && b->texture_blend;
    key.flags[7] = !casters && b->texture_layers;
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &view, ECS_SIZEOF(view));
    hash = box_hash_bytes(hash, &key, ECS_SIZEOF(key));
    ecs_map_val_t *index = ecs_map_ensure(&c->pool_index, hash);
    if (!*index) {
        box_gpu_cull_pool_t *p = ecs_vec_append_t(NULL, &c->pools, box_gpu_cull_pool_t);
        ecs_os_memset_t(p, 0, box_gpu_cull_pool_t);
        p->view = view;
        p->page = d->page;
        p->mesh = m;
        p->vertices = vertices;
        p->dormant = d->dormant;
        *index = (ecs_map_val_t)ecs_vec_count(&c->pools);
    }

    return (int32_t)*index - 1;
}

/** Give the pools of a cull view with two draws or more, or with dormant draws, their runs and
 * draw arguments in the page of their visible slots, and leave the others out.
 *
 * @param gpu The backend
 * @param first First pool of the view
 */
static void box_gpu_cull_pool_runs(
    box_gpu_t *gpu,
    int32_t first)
{
    box_gpu_cull_t *c = gpu->cull;
    uint64_t window = (uint64_t)gpu->options.cull_window * sizeof(uint32_t) /
        sizeof(box_gpu_visible_t);
    int32_t i, mode;
    for (i = first; i < ecs_vec_count(&c->pools); i ++) {
        box_gpu_cull_pool_t *p = ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, i);
        box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)p->page);
        uint64_t total = 0;
        for (mode = 0; mode < BOX_GPU_CULL_POOL_MODES; mode ++) {
            p->args[mode] = UINT32_MAX;
            total += p->capacity[mode];
        }

        if ((p->members < 2 && !p->dormant) ||
            (uint64_t)pg->used + total > (window ? window : 1))
        {
            p->members = 0;
            continue;
        }

        for (mode = 0; mode < BOX_GPU_CULL_POOL_MODES; mode ++) {
            if (!p->capacity[mode]) {
                continue;
            }

            uint32_t *args = ecs_vec_grow_t(NULL, &c->arg_data, uint32_t, BOX_GPU_DRAW_ARGS);
            p->base[mode] = pg->used;
            p->args[mode] = (uint32_t)((ecs_vec_count(&c->arg_data) - BOX_GPU_DRAW_ARGS) /
                BOX_GPU_DRAW_ARGS);
            pg->used += p->capacity[mode];
            args[0] = p->vertices;
            args[1] = 0;
            args[2] = 0;
            args[3] = gpu->first_instance ? p->base[mode] : 0;
            args[4] = args[3];
            args[BOX_GPU_DRAW_ASSETS] = 0;
            args[BOX_GPU_DRAW_OWNER] = 0;
        }
    }
}

/** Append the cull_pool jobs of the draws of a cull view in its pools for the runs of one
 * phase: the early or only phase, or the late phase and both.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 * @param cv The cull view
 * @param late Whether the jobs are those of the late phase and both, which run after it as
 * those of a deferred cull view do
 */
static void box_gpu_cull_pool_jobs(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group,
    const box_gpu_cull_view_t *cv,
    bool late)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, l, mode;
    for (i = cv->first_draw; i < cv->first_draw + cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        int32_t levels = d->levels ? d->levels : 1;
        for (l = 0; l < levels; l ++) {
            const box_gpu_cull_pool_t *p = d->pool[l]
                ? ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, (int32_t)d->pool[l] - 1) : NULL;
            const box_gpu_mesh_t *m = p ? box_gpu_cull_pool_mesh(gpu, packet, cv, d, l) : NULL;
            for (mode = late ? 1 : 0; m && mode < (late ? BOX_GPU_CULL_POOL_MODES : 1); mode ++) {
                uint32_t args, first, count;
                if (p->args[mode] == UINT32_MAX ||
                    !box_gpu_cull_pool_source(d, l, mode, &args, &first, &count))
                {
                    continue;
                }

                box_gpu_cull_lod_job_t *lj = ecs_vec_append_t(NULL, &c->pool_jobs,
                    box_gpu_cull_lod_job_t);
                ecs_os_memset_t(lj, 0, box_gpu_cull_lod_job_t);
                lj->group = group;
                lj->late = late || (cv->flags & BOX_GPU_CULL_DEFERRED);
                lj->page = d->page;
                lj->buffer = b->instances;
                lj->sparse = p->dormant || (cv->flags & BOX_GPU_CULL_SPARSE);
                lj->job.first = first;
                lj->job.count = count;
                lj->job.args = args;
                lj->job.base = p->base[mode];
                lj->job.list = p->args[mode];
                lj->job.mask = m->header;
            }
        }
    }
}

/** Add the cull_pool dispatches of the jobs from a job on: consecutive jobs of one phase and
 * page share one, those of cull views with few instances one of a workgroup per job.
 *
 * @param c The cull state
 * @param first First job
 */
static void box_gpu_cull_pool_dispatches(
    box_gpu_cull_t *c,
    int32_t first)
{
    box_gpu_cull_lod_t *d = NULL;
    bool sparse = false;
    int32_t i, count = ecs_vec_count(&c->pool_jobs);
    for (i = first; i < count; i ++) {
        const box_gpu_cull_lod_job_t *lj = ecs_vec_get_t(
            &c->pool_jobs, box_gpu_cull_lod_job_t, i);
        uint32_t parts = (lj->job.count + BOX_GPU_CULL_GROUP - 1) / BOX_GPU_CULL_GROUP;
        parts = parts < BOX_GPU_CULL_LOD_PARTS ? parts : BOX_GPU_CULL_LOD_PARTS;
        parts = parts && !lj->sparse ? parts : 1;
        if (!d || d->late != lj->late || d->page != lj->page || d->group != lj->group ||
            d->count >= BOX_GPU_CULL_LOD_JOBS || sparse != lj->sparse)
        {
            d = ecs_vec_append_t(NULL, &c->pool_runs, box_gpu_cull_lod_t);
            ecs_os_memset_t(d, 0, box_gpu_cull_lod_t);
            d->group = lj->group;
            d->late = lj->late;
            d->page = lj->page;
            d->buffer = lj->buffer;
            d->first = (uint32_t)i;
            sparse = lj->sparse;
        }

        d->count ++;
        d->parts = parts > d->parts ? parts : d->parts;
    }
}

void box_gpu_cull_pools_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    int32_t f, i, l, mode, jobs = ecs_vec_count(&c->pool_jobs);
    if (!c->pooling) {
        goto done;
    }

    for (f = 0; f < g->view_count; f ++) {
        int32_t view = g->first_view + f, first = ecs_vec_count(&c->pools);
        const box_gpu_cull_view_t *cv = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, view);
        ecs_map_clear(&c->pool_index);
        if (cv->flags & BOX_GPU_CULL_HISTORY) {
            box_gpu_cull_pool_seen(gpu, cv);
        }

        for (i = cv->first_draw; i < cv->first_draw + cv->draw_count; i ++) {
            box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, i);
            int32_t levels = d->levels ? d->levels : 1;
            d->dormant = box_gpu_cull_pool_dormant(gpu, cv, d);
            ecs_os_memset_n(d->pool, 0, uint32_t, BOX_LOD_LEVELS_MAX);
            for (l = d->levels ? d->first_level : 0; l < levels; l ++) {
                const box_gpu_mesh_t *m = box_gpu_cull_pool_mesh(gpu, packet, cv, d, l);
                if (!m) {
                    continue;
                }

                int32_t index = box_gpu_cull_pool_find(gpu, packet, view,
                    (cv->flags & BOX_GPU_CULL_CASTERS) != 0, d, m);
                box_gpu_cull_pool_t *p = ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, index);
                p->members ++;
                d->pool[l] = (uint32_t)index + 1;
                for (mode = d->dormant ? BOX_GPU_POOL_MERGED : 0;
                    mode < BOX_GPU_CULL_POOL_MODES; mode ++)
                {
                    uint32_t args, start, count;
                    if (box_gpu_cull_pool_source(d, l, mode, &args, &start, &count)) {
                        p->capacity[mode] += count;
                    }
                }
            }
        }

        box_gpu_cull_pool_runs(gpu, first);
        for (i = cv->first_draw; i < cv->first_draw + cv->draw_count; i ++) {
            box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, i);
            for (l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
                if (d->pool[l] && !ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t,
                    (int32_t)d->pool[l] - 1)->members)
                {
                    d->pool[l] = 0;
                }
            }
        }

        box_gpu_cull_pool_jobs(gpu, packet, group, cv, false);
        box_gpu_cull_pool_jobs(gpu, packet, group, cv, true);
    }

    box_gpu_cull_pool_dispatches(c, jobs);
done:
    return;
}

void box_gpu_cull_pools_merged(
    box_gpu_t *gpu,
    int32_t view)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&c->pools); i ++) {
        box_gpu_cull_pool_t *p = ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, i);
        if (p->view == view && p->args[BOX_GPU_POOL_MERGED] != UINT32_MAX) {
            p->merged = true;
        }
    }
}

bool box_gpu_cull_pooled(
    const box_gpu_cull_draw_t *d)
{
    bool result = false;
    int32_t l;
    for (l = 0; l < BOX_LOD_LEVELS_MAX && !result; l ++) {
        result = d->pool[l] != 0;
    }

    return result;
}

bool box_gpu_draw_resolved(
    const box_gpu_batch_t *r,
    const void *resolve)
{
    int32_t i;
    bool result = false;
    for (i = 0; r && i < 4 && !result; i ++) {
        result = r->resolved[i] == resolve;
    }

    return result;
}

void box_gpu_draw_resolved_add(
    box_gpu_batch_t *r,
    const void *resolve)
{
    int32_t i;
    for (i = 0; r && i < 4 && r->resolved[i] != resolve; i ++) {
        if (!r->resolved[i]) {
            r->resolved[i] = resolve;
            break;
        }
    }
}

/** Find the mode a draw run draws a pool in, and whether it leaves the pool idle.
 *
 * @param p The pool
 * @param state The state of the draw run
 * @param idle Receives whether the run leaves it idle
 * @return The mode (BOX_GPU_POOL_EARLY, LATE or MERGED)
 */
static int32_t box_gpu_cull_pool_mode(
    const box_gpu_cull_pool_t *p,
    const box_gpu_draw_state_t *state,
    bool *idle)
{
    int32_t result = state->late ? BOX_GPU_POOL_LATE :
        p->merged ? BOX_GPU_POOL_MERGED : BOX_GPU_POOL_EARLY;
    *idle = p->dormant && !p->merged && !state->late;

    return p->dormant && p->merged ? BOX_GPU_POOL_MERGED : result;
}

int32_t box_gpu_cull_pool_held(
    box_gpu_t *gpu,
    const box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *d)
{
    const box_gpu_cull_t *c = gpu->cull;
    int32_t l, levels = d->levels ? d->levels : 1, result = state->serial ? 0 : -1;
    for (l = d->levels ? d->first_level : 0; l < levels && result >= 0; l ++) {
        const box_gpu_cull_pool_t *p = d->pool[l] ? ecs_vec_get_t(&c->pools,
            box_gpu_cull_pool_t, (int32_t)d->pool[l] - 1) : NULL;
        bool idle = false;
        int32_t mode = p ? box_gpu_cull_pool_mode(p, state, &idle) : 0;
        result = p && p->serial == state->serial ? result : -1;
        result += result >= 0 && (p->args[mode] != UINT32_MAX || idle);
    }

    if (result > 0) {
        gpu->pending.pooled_runs += result;
    }

    return result;
}

uint32_t box_gpu_draw_serial(
    box_gpu_t *gpu)
{
    gpu->cull->draw_serial = gpu->cull->draw_serial + 1 ? gpu->cull->draw_serial + 1 : 1;

    return gpu->cull->draw_serial;
}

/** Record the draw of a run of a pool.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param state The state of the draw run
 * @param bind What the draw binds
 * @param p The pool
 * @param mode The run
 * @param instances The instance group with the page of the meshes of the pool
 */
static void box_gpu_cull_pool_record(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    box_gpu_draw_state_t *state,
    const box_gpu_draw_bind_t *bind,
    const box_gpu_cull_pool_t *p,
    int32_t mode,
    WGPUBindGroup instances)
{
    box_gpu_cull_t *c = gpu->cull;
    WGPUBuffer visible = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)p->page)->visible;
    if (bind->pooled != state->pipeline) {
        box_gpu_pass_bind_pipeline(pass, bind->pooled);
        state->pipeline = bind->pooled;
    }

    if (pass != c->mesh_pass || !state->instances) {
        c->mesh_pass = pass;
        c->mesh_indices = NULL;
        c->mesh_visible = NULL;
        c->mesh_data = NULL;
    }

    if (instances != state->instances) {
        box_gpu_pass_bind_group(pass, state->instance_group, instances, 0, NULL);
        gpu->pending.instance_binds ++;
        state->instances = instances;
    }

    if (gpu->first_instance) {
        box_gpu_pass_bind_vertices(pass, 0, visible, 0, WGPU_WHOLE_SIZE);
    } else {
        box_gpu_pass_bind_vertices(pass, 0, visible,
            (uint64_t)p->base[mode] * sizeof(box_gpu_visible_t),
            (uint64_t)p->capacity[mode] * sizeof(box_gpu_visible_t));
    }

    c->mesh_vertices = NULL;
    box_gpu_pass_draw_indirect(pass, c->args,
        (uint64_t)p->args[mode] * BOX_GPU_DRAW_ARGS * sizeof(uint32_t));
    gpu->pending.placed_draws ++;
    gpu->pending.pooled_draws ++;
}

uint32_t box_gpu_cull_pool_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *draw,
    const box_gpu_draw_bind_t *bind,
    int32_t *drawn)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t l, levels = draw->levels ? draw->levels : 1;
    uint32_t result = 0;
    *drawn = 0;
    if (!state->serial || !bind->pooled) {
        goto done;
    }

    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, draw->batch);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, draw->batch);
    for (l = draw->levels ? draw->first_level : 0; l < levels; l ++) {
        box_gpu_cull_pool_t *p = draw->pool[l]
            ? ecs_vec_get_t(&c->pools, box_gpu_cull_pool_t, (int32_t)draw->pool[l] - 1) : NULL;
        bool idle = false;
        int32_t mode = p ? box_gpu_cull_pool_mode(p, state, &idle) : 0;
        if (!p || (p->args[mode] == UINT32_MAX && !idle)) {
            continue;
        }

        if (!idle && p->serial != state->serial) {
            WGPUBindGroup instances = box_gpu_page_group(gpu, r->page, b->instances,
                p->mesh, true);
            if (!instances) {
                continue;
            }

            box_gpu_cull_pool_record(gpu, pass, state, bind, p, mode, instances);
            (*drawn) ++;
        }

        p->serial = state->serial;

        gpu->pending.pooled_runs ++;
        result |= 1u << l;
    }

done:
    return result;
}

#endif
