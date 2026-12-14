/**
 * @file render/gpu_cull_group.c
 * @brief Cull groups of the webgpu backend: the frustums one pass of the cull shader tests.
 *
 * A group is a scene and up to BOX_GPU_CULL_GROUP_VIEWS frustums (a view and its cascades, the
 * tiles of a shadow atlas or the probe captures), each a cull view with its own draws; more
 * are split into further groups. A batch several frustums draw is one job with their mask.
 *
 * Its draws share a page of visible slots, so the scan words of its job are in one buffer.
 * Blended draws are culled in slot order, keeping their back to front sort; only a view has them.
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "packet_light.h"
#include "gpu_cull.h"
#include "gpu_forward.h"
#include "packet_material.h"
#include "gpu_shadow.h"
#include "shadows.h"
#include <stdlib.h>

#ifdef BOX_RENDER_WGPU

void box_gpu_cull_planes(
    mat4 m,
    vec4 *out)
{
    int32_t i, j;
    for (i = 0; i < 6; i ++) {
        int32_t row = i / 2;
        float sign = (i & 1) ? -1.0f : 1.0f;
        for (j = 0; j < 4; j ++) {
            out[i][j] = i < 4 ? m[j][3] + sign * m[j][row] : 0.0f;
        }
    }

    for (j = 0; j < 4; j ++) {
        out[4][j] = m[j][3] - m[j][2];
        out[5][j] = m[j][2];
    }

    for (i = 0; i < 6; i ++) {
        float len = sqrtf(out[i][0] * out[i][0] + out[i][1] * out[i][1] +
            out[i][2] * out[i][2]);
        if (len < 1e-12f) {
            glm_vec4_copy((vec4){0, 0, 0, 1}, out[i]);
        } else {
            glm_vec4_scale(out[i], 1.0f / len, out[i]);
        }
    }
}

uint32_t box_gpu_cull_bits(
    uint32_t mask)
{
    uint32_t result = 0;
    while (mask) {
        mask &= mask - 1;
        result ++;
    }

    return result;
}

uint32_t box_gpu_cull_uniform(
    box_gpu_cull_t *c,
    const void *data,
    uint32_t size)
{
    uint32_t result = (uint32_t)ecs_vec_count(&c->uniform_data);
    uint32_t stride = (size + BOX_GPU_CULL_STRIDE - 1) / BOX_GPU_CULL_STRIDE * BOX_GPU_CULL_STRIDE;
    uint8_t *dst = ecs_vec_grow_t(NULL, &c->uniform_data, uint8_t, (int32_t)stride);
    ecs_os_memset(dst, 0, (ecs_size_t)stride);
    ecs_os_memcpy(dst, data, (ecs_size_t)size);

    return result;
}

/** Check whether a frustum of a cull group draws a batch, before checking the backend has it.
 *
 * @param gpu The backend
 * @param b The batch
 * @param scene Scene of the group
 * @param f The frustum
 * @return Whether the batch is of the scene and the frustum draws it: the batches of every view
 * and those of its own view, only opaque casters for a frustum of casters, the baked batches
 * for probe captures
 */
static bool box_gpu_cull_wants(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    const box_gpu_cull_desc_t *f)
{
    bool result = false;
    bool casters = (f->flags & BOX_GPU_CULL_CASTERS) != 0;
    bool pipeline = box_render_is_mesh(b->pipeline) ||
        (!casters && b->pipeline == BOX_RENDER_SHADER_SHAPE2D);
    if (f->flags & BOX_GPU_CULL_EMPTY) {
        goto done;
    }

    if (f->flags & BOX_GPU_CULL_BAKE) {
        result = box_gpu_cull_capture_draws(gpu, b, scene, casters ? 0 : -1);
        goto done;
    }

    if (f->flags & BOX_GPU_CULL_REFLECT) {
        result = b->scene == scene && box_render_is_mesh(b->pipeline) && b->instance_count &&
            !b->transmissive && !b->water && (b->view == -1 || b->view == f->index);
        goto done;
    }

    if (b->scene != scene || !pipeline || !b->instance_count) {
        goto done;
    }

    result = casters ? (b->view == -1 && b->blend == Opaque && b->shadow)
        : (b->view == -1 || b->view == f->index);
done:
    return result;
}

/** Check whether the cull pass keeps no instance of a batch in a frustum that culls batches by
 * their bounds (BOX_GPU_CULL_BOUNDS), so the frustum can skip the draws of the batch. Batches of
 * one view are always drawn, as their dispatches keep the order of their slots.
 *
 * The world box of the batch holds the world box the cull pass computes for each instance, so
 * when it is outside a plane of the frustum every instance is (visible of cull.wgsl).
 *
 * With a smallest size, no instance passes it when the nearest w of the box is in front of the
 * largest radius of an instance and that radius is below the size at that w. Padding and a
 * margin make rounding keep batches, never skip them.
 *
 * @param b The batch
 * @param f The frustum
 * @return Whether the frustum keeps no instance of the batch, false for a batch without bounds
 */
static bool box_gpu_cull_outside(
    const box_render_batch_t *b,
    const box_gpu_cull_desc_t *f)
{
    bool result = false;
    vec3 center, extent;
    int32_t i;
    if (!(f->flags & BOX_GPU_CULL_BOUNDS) || !b->bounds || b->view != -1) {
        goto done;
    }

    for (i = 0; i < 3; i ++) {
        center[i] = (b->min[i] + b->max[i]) * 0.5f;
        extent[i] = (b->max[i] - b->min[i]) * 0.5f;
    }

    for (i = 0; i < 6 && !result; i ++) {
        const float *p = f->frustum.planes[i];
        float d = p[0] * center[0] + p[1] * center[1] + p[2] * center[2] + p[3] +
            fabsf(p[0]) * extent[0] + fabsf(p[1]) * extent[1] + fabsf(p[2]) * extent[2];
        result = d < 0.0f;
    }

    const float *size = f->frustum.size;
    if (!result && size[1] > 0.0f && size[0] > 0.0f) {
        const float *cw = f->frustum.clip_w;
        float w = cw[0] * center[0] + cw[1] * center[1] + cw[2] * center[2] + cw[3] -
            fabsf(cw[0]) * extent[0] - fabsf(cw[1]) * extent[1] - fabsf(cw[2]) * extent[2];
        float front = w * 0.999f;
        result = w > 0.0f && front > b->radius * size[2] &&
            2.0f * b->radius * size[0] < size[1] * front;
    }

done:
    return result;
}

/** Check whether a view of a packet in a scene culls batches by their bounds, for the frustums
 * of the scene that belong to no view: the tiles of its shadow atlas and its captures.
 *
 * @param packet The packet
 * @param scene The scene
 * @return Whether one does
 */
static bool box_gpu_cull_scene_bounds(
    const box_render_packet_t *packet,
    ecs_entity_t scene)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&packet->views) && !result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, i);
        result = v->scene == scene && v->cull.bounds;
    }

    return result;
}

/** Get the visible slots a draw takes in its page.
 *
 * @param count Instances of the batch
 * @param twice Whether the draw has a late phase, which takes as many again
 * @param levels Its levels of detail, 0 for none: a run per level for the early or only phase,
 * twice as long with a late phase, and with one a run per level for the late phase
 * @return The slots
 */
static uint64_t box_gpu_cull_draw_slots(
    uint32_t count,
    bool twice,
    int32_t levels)
{
    uint64_t n = count, l = (uint64_t)levels;

    return twice ? n * (2 + 3 * l) : n * (1 + l);
}

/** Get the visible entries a cull page holds at most: the entries (box_gpu_visible_t) of the
 * words of box_render_gpu_options_t.cull_window, at least one.
 *
 * @param gpu The backend
 * @return The entries
 */
static uint64_t box_gpu_cull_window(
    const box_gpu_t *gpu)
{
    uint64_t result = (uint64_t)gpu->options.cull_window * sizeof(uint32_t) /
        sizeof(box_gpu_visible_t);

    return result ? result : 1;
}

/** Append the level job of a draw with levels of detail for a phase (box_gpu_cull_lod_job_t).
 *
 * The job of the late phase goes to the late jobs of the group, which follow its other jobs. A
 * batch with a DrawRange passes it on, as its passes dither the crossfade between its levels.
 *
 * The draw of a shadow caster frustum takes the level after the one the camera picks, as its
 * texels do not resolve the finer one, without a crossfade, which its shadow does not show.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 * @param d The draw
 * @param late Whether it sorts what the late phase kept
 * @param flags Flags of the frustum of the draw: shadow casters take the next level, deferred
 * ones sort in the late phase
 */
static void box_gpu_cull_lod_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group,
    const box_gpu_cull_draw_t *d,
    bool late,
    uint32_t flags)
{
    bool casters = (flags & BOX_GPU_CULL_CASTERS) != 0;
    box_gpu_cull_t *c = gpu->cull;
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch);
    box_gpu_cull_lod_job_t *lj = ecs_vec_append_t(NULL, late ? &c->lod_late : &c->lod_jobs,
        box_gpu_cull_lod_job_t);
    uint32_t levels = (uint32_t)d->levels;
    ecs_os_memset_t(lj, 0, box_gpu_cull_lod_job_t);
    lj->group = group;
    lj->late = late || (flags & BOX_GPU_CULL_DEFERRED);
    lj->page = d->page;
    lj->buffer = b->instances;
    box_gpu_cull_job_t *job = &lj->job;
    job->first = late ? d->base + d->count : d->base;
    job->count = d->count;
    job->args = late ? d->late : d->args;
    job->base = d->lod_base + (late ? levels * d->lod_stride : 0);
    job->history = late ? d->count : d->lod_stride;
    job->list = d->lod + (late ? levels : 0);
    job->mask = levels;
    if (d->late != UINT32_MAX) {
        job->fixture = d->lod + 2 * levels + 1;
        if (late) {
            job->exclude = d->lod_base + 1;
            job->reach = d->lod_stride;
        }
    }

    if (box_render_batch_ranged(b)) {
        ecs_os_memcpy_n(job->range, b->range, float, 3);
    }

    job->range[3] = casters ? 1.0f : 0.0f;

    box_gpu_batch_bounds(gpu, b, job->center, job->extent);
}

/** Get the workgroups along x a level job takes in a cull_lod dispatch.
 *
 * @param lj The level job
 * @return Its parts, from 1 to BOX_GPU_CULL_LOD_PARTS
 */
static uint32_t box_gpu_cull_lod_parts(
    const box_gpu_cull_lod_job_t *lj)
{
    uint32_t result = (lj->job.count + BOX_GPU_CULL_GROUP - 1) / BOX_GPU_CULL_GROUP;
    result = result < BOX_GPU_CULL_LOD_PARTS ? result : BOX_GPU_CULL_LOD_PARTS;

    return result ? result : 1;
}

/** Get the class of the parts of a level job: the power of two they round up to.
 *
 * @param lj The level job
 * @return The class
 */
static int32_t box_gpu_cull_lod_class(
    const box_gpu_cull_lod_job_t *lj)
{
    uint32_t parts = box_gpu_cull_lod_parts(lj) - 1;
    int32_t result = 0;
    while (parts) {
        parts >>= 1;
        result ++;
    }

    return result;
}

/** Order level jobs by phase, page, instance page and class of parts.
 *
 * @param a The first job
 * @param b The second job
 * @return Negative, zero or positive as a goes before, with or after b
 */
static int box_gpu_cull_lod_compare(
    const void *a,
    const void *b)
{
    const box_gpu_cull_lod_job_t *x = a, *y = b;
    int result = (int)x->late - (int)y->late;
    if (!result) {
        result = (x->page > y->page) - (x->page < y->page);
    }

    if (!result) {
        result = (x->buffer > y->buffer) - (x->buffer < y->buffer);
    }

    if (!result) {
        result = box_gpu_cull_lod_class(x) - box_gpu_cull_lod_class(y);
    }

    return result;
}

/** Add the cull_lod dispatches of the level jobs of a group: jobs of one phase, page, instance
 * page and class of parts share one, so a dispatch sized by its largest job runs at most twice
 * the workgroups its jobs use.
 *
 * @param c The cull state
 * @param first First level job of the group
 */
static void box_gpu_cull_lod_dispatches(
    box_gpu_cull_t *c,
    int32_t first)
{
    box_gpu_cull_lod_t *d = NULL;
    int32_t i, count = ecs_vec_count(&c->lod_jobs), cls = 0;
    if (count - first > 1) {
        qsort(ecs_vec_get_t(&c->lod_jobs, box_gpu_cull_lod_job_t, first), (size_t)(count - first),
            sizeof(box_gpu_cull_lod_job_t), box_gpu_cull_lod_compare);
    }

    for (i = first; i < count; i ++) {
        const box_gpu_cull_lod_job_t *lj = ecs_vec_get_t(
            &c->lod_jobs, box_gpu_cull_lod_job_t, i);
        uint32_t parts = box_gpu_cull_lod_parts(lj);
        if (!d || d->late != lj->late || d->page != lj->page || d->buffer != lj->buffer ||
            cls != box_gpu_cull_lod_class(lj) || d->count >= BOX_GPU_CULL_LOD_JOBS)
        {
            cls = box_gpu_cull_lod_class(lj);
            d = ecs_vec_append_t(NULL, &c->lods, box_gpu_cull_lod_t);
            ecs_os_memset_t(d, 0, box_gpu_cull_lod_t);
            d->group = lj->group;
            d->late = lj->late;
            d->page = lj->page;
            d->buffer = lj->buffer;
            d->first = (uint32_t)i;
        }

        d->count ++;
        d->parts = parts > d->parts ? parts : d->parts;
    }
}

/** Place the level or pool jobs a group added after its other jobs in the job data, so a change
 * of a later group leaves them where they are, and make the dispatches it added point at them
 * there.
 *
 * @param c The cull state
 * @param jobs The jobs, box_gpu_cull_lod_job_t
 * @param first First job of the group
 * @param dispatches Their dispatches, box_gpu_cull_lod_t
 * @param first_dispatch First dispatch of the group
 */
static void box_gpu_cull_lod_place(
    box_gpu_cull_t *c,
    const ecs_vec_t *jobs,
    int32_t first,
    ecs_vec_t *dispatches,
    int32_t first_dispatch)
{
    int32_t i, count = ecs_vec_count(jobs) - first;
    uint32_t at = (uint32_t)ecs_vec_count(&c->job_data);
    if (count) {
        box_gpu_cull_job_t *out = ecs_vec_grow_t(NULL, &c->job_data, box_gpu_cull_job_t, count);
        for (i = 0; i < count; i ++) {
            out[i] = ecs_vec_get_t(jobs, box_gpu_cull_lod_job_t, first + i)->job;
        }
    }

    for (i = first_dispatch; i < ecs_vec_count(dispatches); i ++) {
        box_gpu_cull_lod_t *l = ecs_vec_get_t(dispatches, box_gpu_cull_lod_t, i);
        l->first = at + l->first - (uint32_t)first;
    }
}

/** Start the next page of visible slots of the target.
 *
 * @param c The cull state
 * @return The page, empty
 */
static box_gpu_cull_page_t* box_gpu_cull_page_next(
    box_gpu_cull_t *c)
{
    box_gpu_cull_page_t *result;
    if (c->page_count == ecs_vec_count(&c->pages)) {
        result = ecs_vec_append_t(NULL, &c->pages, box_gpu_cull_page_t);
        ecs_os_memset_t(result, 0, box_gpu_cull_page_t);
        ecs_vec_init_t(NULL, &result->list_data, uint32_t, 0);
        ecs_vec_init_t(NULL, &result->table_data, uint32_t, 0);
    } else {
        result = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, c->page_count);
    }

    ecs_vec_clear(&result->list_data);
    ecs_vec_clear(&result->table_data);
    result->used = 0;
    result->scan_used = result->table_room;
    c->page_count ++;

    return result;
}

void box_gpu_batch_bounds(
    const box_gpu_t *gpu,
    const box_render_batch_t *b,
    float *center,
    float *extent)
{
    const box_gpu_batch_t *r;
    const box_gpu_mesh_t *m;
    if (b->bounded) {
        glm_vec3_copy(ECS_CONST_CAST(float*, b->center), center);
        glm_vec3_copy(ECS_CONST_CAST(float*, b->extent), extent);
    } else {
        r = box_gpu_batch_resolved(gpu, b);
        m = r ? r->mesh : ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh);
        glm_vec3_copy(ECS_CONST_CAST(float*, m->center), center);
        glm_vec3_copy(ECS_CONST_CAST(float*, m->extent), extent);
    }
}

uint32_t box_gpu_batch_slots(
    ecs_vec_t *list,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    uint32_t count)
{
    uint32_t result = b->first_instance;
    if (b->listed) {
        result = (uint32_t)ecs_vec_count(list);
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, list, uint32_t, (int32_t)count),
            box_render_packet_data(packet, b->slots), uint32_t, (int32_t)count);
    }

    return result;
}

/** Append the job of a batch: the slot range it tests, the mesh bounds and the frustums that
 * draw it.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param draw A draw of the batch, whose arguments and visible slots an ordered job writes
 * @param history First history word of its instance page, UINT32_MAX for none
 * @param mask Frustums of the group that draw a parallel job
 * @return Index of the job
 */
static uint32_t box_gpu_cull_job(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t history,
    uint32_t mask)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, draw->batch);
    uint32_t result = (uint32_t)ecs_vec_count(&c->job_data);
    box_gpu_cull_job_t *job = ecs_vec_append_t(NULL, &c->job_data, box_gpu_cull_job_t);
    ecs_os_memset_t(job, 0, box_gpu_cull_job_t);
    job->first = b->listed ? box_gpu_batch_slots(
        &ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)draw->page)->list_data,
        packet, b, draw->count) : draw->first;
    job->count = draw->count;
    job->list = b->listed ? 1u : 0u;

    job->args = draw->args;
    job->base = draw->base;
    job->history = history;
    job->mask = mask;
    job->fixture = b->fixture ? 1u : 0u;
    if (b->wind) {
        float reach = b->wind_reach > 0.0f ? b->wind_reach : 0.0f;
        ecs_os_memcpy(&job->reach, &reach, ECS_SIZEOF(float));
        *ecs_vec_append_t(NULL, &c->reach, box_gpu_cull_reach_t) = (box_gpu_cull_reach_t){
            .job = result,
            .batch = draw->batch
        };
    }

    if (c->exclude_page && b->instances == c->exclude_page) {
        job->exclude = c->exclude_slot + 1u;
    }

    if (b->range[0] > 0.0f || b->range[1] > 0.0f) {
        ecs_os_memcpy_n(job->range, b->range, float, 3);
    }

    box_gpu_batch_bounds(gpu, b, job->center, job->extent);
    job->surfaces = b->bounded ? 1u : 0u;

    return result;
}

/** Append the parallel dispatch of a job of a group and reserve its scan words: those of every
 * workgroup for each frustum that draws it.
 *
 * @param c The cull state
 * @param buffer Handle of the instance page of the job
 * @param job The job
 * @param count Instances of the job
 * @param page Page that holds the visible slots of its draws
 * @param history History page and pyramid of the job, NULL for those of the group
 * @param mask Frustums of the group that draw the job
 * @param late Whether it runs in the late phase
 * @param draws The draw of each frustum of the mask, in the order of their bits
 */
static void box_gpu_cull_parallel(
    box_gpu_cull_t *c,
    uint32_t buffer,
    uint32_t job,
    uint32_t count,
    uint32_t page,
    WGPUBindGroup history,
    uint32_t mask,
    bool late,
    const int32_t *draws)
{
    uint32_t frustums = box_gpu_cull_bits(mask);
    box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)page);
    box_gpu_cull_dispatch_t *d = ecs_vec_append_t(NULL, &c->dispatches, box_gpu_cull_dispatch_t);
    ecs_os_memset_t(d, 0, box_gpu_cull_dispatch_t);
    d->buffer = buffer;
    d->groups = (count + BOX_GPU_CULL_GROUP - 1) / BOX_GPU_CULL_GROUP;
    d->ordered = false;
    d->late = late;
    d->page = page;
    d->history = history;
    d->first = job;
    d->mask = mask;
    d->first_entry = ecs_vec_count(&c->entries);
    d->scan = pg->scan_used;
    pg->scan_used += d->groups * BOX_GPU_CULL_SCAN_WORDS * frustums;
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &c->entries, int32_t, (int32_t)frustums),
        draws, int32_t, (int32_t)frustums);
}

/** Append an ordered dispatch over consecutive jobs of one frustum of a group.
 *
 * @param c The cull state
 * @param group Index of the cull group
 * @param frustum The frustum in the group
 * @param buffer Handle of the instance page of its jobs
 * @param first First job
 * @param count Jobs
 * @param phase BOX_GPU_CULL_PHASE_ALL or _LATE
 * @param page Page that holds the visible slots of its jobs
 */
static void box_gpu_cull_ordered_dispatch(
    box_gpu_cull_t *c,
    int32_t group,
    int32_t frustum,
    uint32_t buffer,
    uint32_t first,
    uint32_t count,
    uint32_t phase,
    uint32_t page)
{
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    box_gpu_cull_uniforms_t u = g->base;
    u.jobs[0] = first;
    u.jobs[1] = count;
    u.jobs[2] = phase;
    u.jobs[3] = (uint32_t)frustum;
    uint32_t uniform = box_gpu_cull_uniform(c, &u, sizeof(u));
    box_gpu_cull_dispatch_t *d = ecs_vec_append_t(NULL, &c->dispatches, box_gpu_cull_dispatch_t);
    ecs_os_memset_t(d, 0, box_gpu_cull_dispatch_t);
    d->buffer = buffer;
    d->groups = count;
    d->ordered = true;
    d->late = phase == BOX_GPU_CULL_PHASE_LATE;
    d->page = page;
    d->first = first;
    d->uniform = uniform;
    d->mask = 1u << frustum;
    d->first_entry = -1;
}

/** Order keys of draws: the instance page handle, then the draw.
 *
 * @param a The first key
 * @param b The second key
 * @return Negative when a comes first
 */
static int box_gpu_cull_order_cmp(
    const void *a,
    const void *b)
{
    uint64_t ka = *(const uint64_t*)a, kb = *(const uint64_t*)b;

    return (ka > kb) - (ka < kb);
}

/** Add the dispatches of the blended draws of a frustum of a group, one per instance page.
 *
 * Each draw is a job of an ordered dispatch, which keeps the back to front order of its slots.
 * Only a frustum that draws the batches of its own view has them.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 * @param frustum The frustum in the group
 * @param phase Phase the blended draws are culled in
 */
static void box_gpu_cull_ordered(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group,
    int32_t frustum,
    uint32_t phase)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    const box_gpu_cull_view_t *cv = ecs_vec_get_t(
        &c->views, box_gpu_cull_view_t, g->first_view + frustum);
    box_gpu_cull_draw_t *draws = ecs_vec_first(&c->draws);
    int32_t i, first = cv->first_draw, count;
    uint32_t job_first = 0, jobs = 0, buffer = 0, page = 0;
    ecs_vec_clear(&c->order);
    for (i = first; i < first + cv->draw_count; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, draws[i].batch);
        if (b->view != -1 || b->ordered) {
            *ecs_vec_append_t(NULL, &c->order, uint64_t) =
                ((uint64_t)b->instances << 32) | (uint32_t)(i - first);
        }
    }

    count = ecs_vec_count(&c->order);
    uint64_t *order = ecs_vec_first(&c->order);
    if (!count) {
        goto done;
    }

    qsort(order, (size_t)count, sizeof(uint64_t), box_gpu_cull_order_cmp);
    for (i = 0; i < count; i ++) {
        uint32_t handle = (uint32_t)(order[i] >> 32);
        const box_gpu_cull_draw_t *draw = &draws[first + (int32_t)(uint32_t)order[i]];
        if (jobs && (handle != buffer || draw->page != page)) {
            box_gpu_cull_ordered_dispatch(c, group, frustum, buffer, job_first, jobs, phase,
                page);
            jobs = 0;
        }

        uint32_t job = box_gpu_cull_job(gpu, packet, draw, UINT32_MAX, 0);
        if (!jobs) {
            job_first = job;
            buffer = handle;
            page = draw->page;
        }

        jobs ++;
    }

    box_gpu_cull_ordered_dispatch(c, group, frustum, buffer, job_first, jobs, phase, page);
done:
    return;
}

/** Add the arguments of a draw of a mesh before culling: its indices, no instances, the first
 * index and vertex of the mesh in its page, the first instance of its visible entries and the
 * surface asset base of the mesh.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param first First visible entry of the draw
 */
static void box_gpu_cull_args_add(
    box_gpu_t *gpu,
    const box_gpu_mesh_t *m,
    uint32_t first)
{
    uint32_t *args = ecs_vec_grow_t(NULL, &gpu->cull->arg_data, uint32_t, BOX_GPU_DRAW_ARGS);
    args[0] = m->index_count;
    args[1] = 0;
    args[2] = m->first_index;
    args[3] = m->base_vertex;
    args[4] = gpu->first_instance ? first : 0;
    args[BOX_GPU_DRAW_ASSETS] = m->asset_base;
}

/** Add the draws of a batch to some of the frustums of the group being added that draw it,
 * with their jobs and dispatches.
 *
 * All these draws are in one page, so the scan words of their job are too. The early phase, or
 * the only one, tests every frustum of the mask in one job; a view that culls by occlusion
 * tests it again alone in a late job, the only job of its opaque 2D shapes.
 *
 * Blended and per view draws get their ordered dispatches once the group has all its draws.
 * The frustum with a history keeps its job for a batch it skips by its bounds
 * (box_gpu_cull_group_add), with a draw that skips.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 * @param range The slots it draws: all those of a batch drawn whole or a run of an ordered
 * batch
 * @param mask Frustums of the group that draw it, whose visible slots fit one page
 * @param filled Draws added to each frustum, updated
 * @param history History of the frustum with one, NULL for none
 * @param hist The frustum with a history, -1 for none
 */
static void box_gpu_cull_batch_part(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group,
    const box_render_run_t *range,
    uint32_t mask,
    int32_t *filled,
    box_gpu_cull_history_t *history,
    int32_t hist)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t batch = range->batch;
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, batch);
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, batch);
    bool view = hist >= 0 && ((mask >> hist) & 1u);
    bool late = view && b->view == -1 && box_render_is_mesh(b->pipeline);
    uint32_t skips = *ecs_vec_get_t(&c->skips, uint32_t, batch);
    int32_t levels = box_gpu_batch_levels(r, c->lod_levels);
    int32_t draws[BOX_GPU_CULL_GROUP_VIEWS], first[BOX_GPU_CULL_GROUP_VIEWS];
    int32_t second[BOX_GPU_CULL_GROUP_VIEWS];
    int32_t f, i, l, k = 0, n = 0, m = 0;
    uint32_t deferred = 0;
    uint64_t slots = 0;
    for (f = 0; f < g->view_count; f ++) {
        if ((mask >> f) & 1u) {
            slots += box_gpu_cull_draw_slots(range->count, late && f == hist, levels);
        }
    }

    box_gpu_cull_page_t *pg = c->page_count
        ? ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, c->page_count - 1) : NULL;
    if (!pg || (pg->used && (uint64_t)pg->used + slots > box_gpu_cull_window(gpu))) {
        pg = box_gpu_cull_page_next(c);
    }

    ecs_assert(pg->used + slots <= box_gpu_cull_window(gpu) || box_gpu_cull_bits(mask) == 1,
        ECS_INTERNAL_ERROR, NULL);

    for (f = 0; f < g->view_count; f ++) {
        if (!((mask >> f) & 1u)) {
            continue;
        }

        const box_gpu_cull_view_t *cv = ecs_vec_get_t(
            &c->views, box_gpu_cull_view_t, g->first_view + f);
        bool twice = late && f == hist;
        int32_t index = cv->first_draw + filled[f];
        filled[f] ++;
        box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, index);
        d->batch = batch;
        d->skip = (skips >> f) & 1u;
        d->args = (uint32_t)(ecs_vec_count(&c->arg_data) / BOX_GPU_DRAW_ARGS);
        d->late = twice ? d->args + 1 : UINT32_MAX;
        d->page = (uint32_t)c->page_count - 1;
        d->base = pg->used;
        d->first = range->first;
        d->count = range->count;
        pg->used += range->count * (twice ? 2u : 1u);
        for (i = 0; i < (twice ? 2 : 1); i ++) {
            box_gpu_cull_args_add(gpu, r->mesh, d->base + (uint32_t)i * d->count);
        }

        d->lod = UINT32_MAX;
        d->lod_base = 0;
        d->lod_stride = 0;
        d->levels = levels;
        d->first_level = levels > 1 && (cv->flags & BOX_GPU_CULL_CASTERS) ? 1 : 0;
        d->merged = false;
        d->dormant = false;
        ecs_os_memset_n(d->pool, 0, uint32_t, BOX_LOD_LEVELS_MAX);
        if (levels) {
            d->lod = (uint32_t)(ecs_vec_count(&c->arg_data) / BOX_GPU_DRAW_ARGS);
            d->lod_stride = range->count * (twice ? 2u : 1u);
            d->lod_base = pg->used;
            pg->used += (uint32_t)levels * (d->lod_stride + (twice ? range->count : 0));
            for (i = 0; i < (twice ? 3 : 1); i ++) {
                for (l = 0; l < levels; l ++) {
                    uint32_t run = d->lod_base + (uint32_t)l * d->lod_stride;
                    if (i == 1) {
                        run = d->lod_base + (uint32_t)levels * d->lod_stride +
                            (uint32_t)l * d->count;
                    }

                    box_gpu_cull_args_add(gpu, r->level_meshes[l], run);
                }
            }

            box_gpu_cull_lod_add(gpu, packet, group, d, false, cv->flags);
            if (twice) {
                box_gpu_cull_lod_add(gpu, packet, group, d, true, cv->flags);
            }
        }

        if (cv->flags & BOX_GPU_CULL_DEFERRED) {
            deferred |= 1u << f;
        }

        draws[k ++] = index;
    }

    if (b->view != -1 || b->ordered) {
        goto done;
    }

    const box_gpu_cull_draw_t *d = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, draws[0]);
    uint32_t page = d->page;
    uint32_t offset = UINT32_MAX, history_page = 0;
    WGPUBindGroup group_history = NULL;
    if (late) {
        const box_gpu_cull_view_t *cv = ecs_vec_get_t(
            &c->views, box_gpu_cull_view_t, g->first_view + hist);
        box_gpu_hiz_words_of(history, b->instances, &offset, &history_page);
        group_history = box_gpu_hiz_group(gpu, history, cv->hiz, history_page);
    }

    uint32_t early = (view && !late ? mask & ~(1u << hist) : mask) & ~deferred;
    uint32_t after = (view ? 1u << hist : 0) | deferred;
    for (f = 0, k = 0; f < g->view_count; f ++) {
        if ((mask >> f) & 1u) {
            if ((early >> f) & 1u) {
                first[n ++] = draws[k];
            }

            if ((after >> f) & 1u) {
                second[m ++] = draws[k];
            }

            k ++;
        }
    }

    if (early) {
        uint32_t job = box_gpu_cull_job(gpu, packet, d, view ? offset : UINT32_MAX, early);
        box_gpu_cull_parallel(c, b->instances, job, range->count, page,
            view ? group_history : NULL, early, false, first);
    }

    if (after) {
        uint32_t job = box_gpu_cull_job(gpu, packet,
            ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, second[0]),
            view ? offset : UINT32_MAX, after);
        box_gpu_cull_parallel(c, b->instances, job, range->count, page,
            view ? group_history : NULL, after, true, second);
    }

done:
    return;
}

/** Add the draws of a batch to frustums of the group being added that skip it by its bounds
 * without a job: draws that skip, without arguments, so passes still request its pipelines.
 *
 * @param gpu The backend
 * @param group Index of the cull group
 * @param batch Index of the batch in the packet
 * @param mask Frustums of the group that skip it without a job
 * @param filled Draws added to each frustum, updated
 */
static void box_gpu_cull_batch_skip(
    box_gpu_t *gpu,
    int32_t group,
    int32_t batch,
    uint32_t mask,
    int32_t *filled)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    int32_t f;
    for (f = 0; f < g->view_count; f ++) {
        if (!((mask >> f) & 1u)) {
            continue;
        }

        const box_gpu_cull_view_t *cv = ecs_vec_get_t(
            &c->views, box_gpu_cull_view_t, g->first_view + f);
        box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &c->draws, box_gpu_cull_draw_t, cv->first_draw + filled[f]);
        filled[f] ++;
        *d = (box_gpu_cull_draw_t){
            .batch = batch,
            .args = UINT32_MAX,
            .late = UINT32_MAX,
            .skip = true,
            .lod = UINT32_MAX
        };
    }
}

/** Add the draws of a batch to the frustums of the group being added that draw it, with its
 * jobs and dispatches.
 *
 * Its draws in all the frustums of the mask go on one page when they fit the window. A large
 * batch drawn by many frustums is split over parts of the mask instead, each a job on a page
 * of its own, so that no page holds more than the window.
 *
 * The frustum with a history counts twice for its late phase. A part of one frustum may still
 * exceed a lowered window.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param group Index of the cull group
 * @param range The slots it draws: all those of a batch drawn whole or a run of an ordered
 * batch
 * @param mask Frustums of the group that draw it
 * @param filled Draws added to each frustum, updated
 * @param history History of the frustum with one, NULL for none
 * @param hist The frustum with a history, -1 for none
 */
static void box_gpu_cull_batch_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t group,
    const box_render_run_t *range,
    uint32_t mask,
    int32_t *filled,
    box_gpu_cull_history_t *history,
    int32_t hist)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, range->batch);
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    bool late = hist >= 0 && ((mask >> hist) & 1u) && b->view == -1 &&
        box_render_is_mesh(b->pipeline);
    int32_t levels = box_gpu_batch_levels(box_gpu_batch_at(gpu, range->batch), c->lod_levels);
    uint32_t part = 0;
    uint64_t slots = 0;
    int32_t f;
    for (f = 0; f < g->view_count; f ++) {
        if (!((mask >> f) & 1u)) {
            continue;
        }

        uint64_t own = box_gpu_cull_draw_slots(range->count, late && f == hist, levels);
        if (part && slots + own > box_gpu_cull_window(gpu)) {
            box_gpu_cull_batch_part(gpu, packet, group, range, part, filled, history, hist);
            part = 0;
            slots = 0;
        }

        part |= 1u << f;
        slots += own;
    }

    box_gpu_cull_batch_part(gpu, packet, group, range, part, filled, history, hist);
}

/** Get the phase a batch draws in: plain opaque meshes, then alpha tested opaque meshes, then
 * impostors, then the runs of the 2D shapes and glyphs, then blended.
 *
 * The alpha tested meshes and impostor cards discard fragments, so a tiled GPU shades every
 * fragment of theirs that passes the depth before: they draw after the plain ones and the
 * cards, the farthest, last. The 2D shapes blend their edges, so they draw over the meshes.
 *
 * @param b The batch
 * @return The phase
 */
static int32_t box_gpu_cull_phase(
    const box_render_batch_t *b)
{
    int32_t result = b->impostor ? 2 : (b->cutout ? 1 : 0);
    if (b->pipeline == BOX_RENDER_SHADER_SHAPE2D) {
        result = 3;
    }

    if (b->view != -1) {
        result = 4;
    }

    return result;
}

/** Get the order of the draws of a cull group: by phase, the opaque meshes by pipeline state,
 * dormant or not, material group and instance group, else in packet order.
 *
 * @param a The first batch
 * @param b The second batch
 * @return Negative when a draws first
 */
static int box_gpu_cull_sort_cmp(
    const void *a,
    const void *b)
{
    const box_gpu_cull_sort_t *sa = a, *sb = b;
    int result = (sa->phase > sb->phase) - (sa->phase < sb->phase);
    if (!result) {
        result = (sa->state > sb->state) - (sa->state < sb->state);
    }

    if (!result) {
        result = (sa->dormant > sb->dormant) - (sa->dormant < sb->dormant);
    }

    if (!result) {
        result = (sa->material > sb->material) - (sa->material < sb->material);
    }

    if (!result) {
        result = (sa->bind > sb->bind) - (sa->bind < sb->bind);
    }

    if (!result) {
        result = (sa->run > sb->run) - (sa->run < sb->run);
    }

    if (!result) {
        result = (sa->batch > sb->batch) - (sa->batch < sb->batch);
    }

    return result;
}

/** Describe a batch a cull group draws for the order of its draws.
 *
 * @param gpu The backend
 * @param b The batch
 * @param batch Index of the batch in the packet
 * @param out Receives the description
 */
static void box_gpu_cull_sort_key(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    int32_t batch,
    box_gpu_cull_sort_t *out)
{
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, batch);
    out->phase = box_gpu_cull_phase(b);
    out->batch = batch;
    out->run = -1;
    out->state = 0;
    out->material = 0;
    if (out->phase > 2) {
        goto done;
    }

    out->state = ((uint64_t)b->depth << 52) | ((uint64_t)b->pipeline << 40) |
        ((uint64_t)b->texture_blend << 39) | ((uint64_t)b->surface << 38) |
        ((uint64_t)(b->back_face != BackFaceCull) << 37) | ((uint64_t)r->data << 36) |
        b->features;
    out->material = b->binding;
    out->bind = ((uint64_t)b->instances << 32) | (uint32_t)(r->mesh ? r->mesh->page + 1 : 0);
    out->dormant = box_gpu_cull_batch_dormant(gpu, batch);
done:
    return;
}

/** Order the batches of the packet once per packet for the draws of every cull group: each
 * batch drawn whole and each run of an ordered batch, sorted by box_gpu_cull_sort_cmp. A group
 * keeps the entries it draws, in this order.
 *
 * A packet whose batches and runs have the keys of the packet the order was sorted for keeps
 * the order without sorting it again, and one the cull draws the same as the packet before
 * (box_gpu_cull_packet) without finding them again.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_cull_order(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_run_t *runs = ecs_vec_first(&packet->runs);
    int32_t i, batches = ecs_vec_count(&packet->batches), count = ecs_vec_count(&packet->runs);
    int32_t kept = ecs_vec_count(&c->batch_keys);
    uint64_t serials[2] = { c->packet_serial, c->dormant_serial };
    uint64_t serial = box_hash_bytes(BOX_HASH_SEED, serials, ECS_SIZEOF(serials));
    if (c->batch_order_mark == gpu->batches->mark || c->batch_order_serial == serial) {
        goto done;
    }

    c->batch_order_mark = gpu->batches->mark;
    c->batch_order_serial = serial;
    for (i = 0; i < batches + count; i ++) {
        int32_t batch = i < batches ? i : runs[i - batches].batch;
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, batch);
        if (i < batches && b->ordered) {
            continue;
        }

        box_gpu_cull_sort_t *key = ecs_vec_append_t(NULL, &c->batch_keys, box_gpu_cull_sort_t);
        ecs_os_memset_t(key, 0, box_gpu_cull_sort_t);
        box_gpu_cull_sort_key(gpu, b, batch, key);
        key->run = i < batches ? -1 : i - batches;
    }

    box_gpu_cull_sort_t *keys = ecs_vec_first(&c->batch_keys);
    count = ecs_vec_count(&c->batch_keys) - kept;
    if (count == kept && ecs_vec_count(&c->batch_order) == kept &&
        !ecs_os_memcmp(keys, keys + kept, kept * ECS_SIZEOF(box_gpu_cull_sort_t)))
    {
        ecs_vec_set_count_t(NULL, &c->batch_keys, box_gpu_cull_sort_t, kept);
        goto done;
    }

    ecs_os_memmove_n(keys, keys + kept, box_gpu_cull_sort_t, count);
    ecs_vec_set_count_t(NULL, &c->batch_keys, box_gpu_cull_sort_t, count);
    ecs_vec_set_count_t(NULL, &c->batch_order, box_gpu_cull_sort_t, count);
    ecs_os_memcpy_n(ecs_vec_first(&c->batch_order), keys, box_gpu_cull_sort_t, count);
    if (count > 1) {
        qsort(ecs_vec_first(&c->batch_order), (size_t)count, sizeof(box_gpu_cull_sort_t),
            box_gpu_cull_sort_cmp);
    }

done:
    return;
}

/** Get the runs of the ordered batches of a scene, consecutive in the packet.
 *
 * @param packet The packet
 * @param scene The scene
 * @param first Receives the index of its first run
 * @return Runs of the scene
 */
static int32_t box_gpu_cull_runs(
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    int32_t *first)
{
    const box_render_run_t *runs = ecs_vec_first(&packet->runs);
    int32_t i, count = ecs_vec_count(&packet->runs), result = 0;
    *first = 0;
    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, runs[i].batch);
        if (b->scene == scene) {
            *first = result ? *first : i;
            result ++;
        } else if (result) {
            break;
        }
    }

    return result;
}

/** Find the frustums of a cull group that draw each batch of the packet (box_gpu_cull_t.masks)
 * and those that skip it by its bounds (skips), and count the draws of each frustum.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene the frustums draw
 * @param frustums The frustums
 * @param count Frustums
 * @param hist The frustum with a history, which keeps a job for what it skips, -1 for none
 * @param counts Receives the draws of each frustum, added to
 * @param skipped Receives the batches each frustum skips, added to
 * @param untested Receives the instances of those each frustum leaves untested, added to
 */
static void box_gpu_cull_group_masks(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    int32_t hist,
    int32_t *counts,
    int32_t *skipped,
    int32_t *untested)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, f, batches = ecs_vec_count(&packet->batches);
    ecs_vec_set_count_t(NULL, &c->masks, uint32_t, batches);
    ecs_vec_set_count_t(NULL, &c->skips, uint32_t, batches);
    uint32_t *masks = ecs_vec_first(&c->masks);
    uint32_t *skips = ecs_vec_first(&c->skips);
    for (i = 0; i < batches; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        uint32_t mask = 0, skip = 0;
        for (f = 0; f < count; f ++) {
            if (box_gpu_cull_wants(gpu, b, scene, &frustums[f])) {
                mask |= 1u << f;
                if (box_gpu_cull_outside(b, &frustums[f])) {
                    skip |= 1u << f;
                }
            }
        }

        if (mask && !box_gpu_batch_at(gpu, i)->ready) {
            mask = 0;
            skip = 0;
        }

        for (f = 0; skip && f < count; f ++) {
            if (!((skip >> f) & 1u)) {
                continue;
            }

            skipped[f] ++;
            if (f != hist) {
                mask &= ~(1u << f);
                untested[f] += (int32_t)b->instance_count;
            }
        }

        masks[i] = mask;
        skips[i] = skip;
        for (f = 0; !b->ordered && f < count; f ++) {
            counts[f] += (int32_t)(((mask | skip) >> f) & 1u);
        }
    }

    const box_render_run_t *runs = ecs_vec_first(&packet->runs);
    int32_t run_first, run_count = box_gpu_cull_runs(packet, scene, &run_first);
    for (i = run_first; i < run_first + run_count; i ++) {
        for (f = 0; f < count; f ++) {
            counts[f] += (int32_t)((masks[runs[i].batch] >> f) & 1u);
        }
    }
}

void box_gpu_cull_group_frustums(
    box_gpu_t *gpu,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    int32_t first_view,
    int32_t hist,
    box_gpu_cull_frustum_t *block)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t f;
    ecs_os_memset(block, 0, ECS_SIZEOF(box_gpu_cull_frustum_t) * BOX_GPU_CULL_GROUP_VIEWS);
    for (f = 0; f < count; f ++) {
        const box_gpu_cull_desc_t *fd = &frustums[f];
        int32_t key[4] = { fd->slot, fd->cascade, fd->index, (int32_t)fd->flags };
        c->plan_key = box_hash_bytes(c->plan_key, key, ECS_SIZEOF(key));
        ecs_map_val_t *index = ecs_map_ensure(&c->view_index,
            BOX_GPU_CULL_VIEW_KEY(fd->slot, fd->cascade));
        if (!*index) {
            *index = (ecs_map_val_t)(first_view + f + 1);
        }

        block[f] = fd->frustum;
        block[f].flags[0] = 0;
        block[f].flags[1] = (fd->flags & ~BOX_GPU_CULL_HISTORY) |
            (f == hist ? BOX_GPU_CULL_HISTORY : 0);
        block[f].flags[3] = 0;
    }
}

/** Get the frustum of a cull group with an occlusion history, the first with
 * BOX_GPU_CULL_HISTORY when the view has a history and a pyramid.
 *
 * @param frustums The frustums
 * @param count Frustums
 * @param history History of the view, NULL for none
 * @param hiz Pyramid of the view, NULL for none
 * @return The frustum, -1 for none
 */
static int32_t box_gpu_cull_group_hist(
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    const box_gpu_cull_history_t *history,
    const box_gpu_hiz_t *hiz)
{
    int32_t f, result = -1;
    for (f = 0; f < count && result < 0 && history && hiz; f ++) {
        result = (frustums[f].flags & BOX_GPU_CULL_HISTORY) ? f : -1;
    }

    return result;
}

/** Add a cull group: frustums of a scene that one pass tests together, with their cull views,
 * draws, jobs and dispatches.
 *
 * Each frustum is a cull view with its own draws, added by phase. The opaque meshes are grouped
 * by pipeline state and material group within their phase (box_gpu_cull_sort_cmp), an ordered
 * batch is a draw per run of it in the runs of the scene, the rest keep packet order.
 *
 * A batch is one job with the mask of the frustums that draw it, less those that skip it by
 * its bounds (box_gpu_cull_outside) but for the one with a history, so the history is written
 * as without the bounds. Each keeps a draw that skips, so its passes still request the batch.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene the frustums draw
 * @param frustums The frustums
 * @param count Frustums, at most BOX_GPU_CULL_GROUP_VIEWS
 * @param base Uniforms of the view, its view projection and pyramid for the occlusion test
 * @param history History of the frustum with BOX_GPU_CULL_HISTORY, NULL for none
 * @param hiz Pyramid of that frustum, NULL for none
 */
static void box_gpu_cull_group_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    const box_gpu_cull_uniforms_t *base,
    box_gpu_cull_history_t *history,
    box_gpu_hiz_t *hiz)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_frustum_t block[BOX_GPU_CULL_GROUP_VIEWS];
    int32_t counts[BOX_GPU_CULL_GROUP_VIEWS] = {0}, filled[BOX_GPU_CULL_GROUP_VIEWS] = {0};
    int32_t skipped[BOX_GPU_CULL_GROUP_VIEWS] = {0}, untested[BOX_GPU_CULL_GROUP_VIEWS] = {0};
    int32_t group = ecs_vec_count(&c->groups), total = 0, f, i;
    int32_t hist = box_gpu_cull_group_hist(frustums, count, history, hiz);
    int32_t first = ecs_vec_count(&c->draws);
    int32_t lod_first = ecs_vec_count(&c->lod_jobs), lods = ecs_vec_count(&c->lods);
    int32_t pool_first = ecs_vec_count(&c->pool_jobs), pools = ecs_vec_count(&c->pool_runs);
    box_gpu_cull_mark_t start;
    uint64_t key;
    ecs_assert(count > 0 && count <= BOX_GPU_CULL_GROUP_VIEWS, ECS_INTERNAL_ERROR, NULL);
    box_gpu_cull_packet(gpu, packet);
    box_gpu_cull_group_masks(gpu, packet, scene, frustums, count, hist, counts, skipped,
        untested);
    if (box_gpu_cull_replay(gpu, packet, frustums, count, base, history, hiz, &start, &key)) {
        goto done;
    }

    c->rebuilt = true;
    box_gpu_cull_group_t *g = ecs_vec_append_t(NULL, &c->groups, box_gpu_cull_group_t);
    ecs_os_memset_t(g, 0, box_gpu_cull_group_t);
    g->slot = frustums[0].slot;
    g->casters = c->casters;
    g->first_view = ecs_vec_count(&c->views);
    g->view_count = count;
    g->first_dispatch = ecs_vec_count(&c->dispatches);
    g->base = *base;
    g->history = hist >= 0 ? box_gpu_hiz_group(gpu, history, hiz, 0) : c->empty_group;
    g->occlusion = hist >= 0;
    box_gpu_cull_group_frustums(gpu, frustums, count, g->first_view, hist, block);
    for (f = 0; f < count; f ++) {
        const box_gpu_cull_desc_t *fd = &frustums[f];
        box_gpu_cull_view_t *cv = ecs_vec_append_t(NULL, &c->views, box_gpu_cull_view_t);
        ecs_os_memset_t(cv, 0, box_gpu_cull_view_t);
        cv->view = fd->view;
        cv->slot = fd->slot;
        cv->cascade = fd->cascade;
        cv->flags = block[f].flags[1];
        cv->counter = (uint32_t)(g->first_view + f);
        cv->report = fd->report;
        cv->hiz = f == hist ? hiz : NULL;
        cv->skipped = skipped[f];
        cv->skipped_untested = untested[f];
        cv->first_draw = first + total;
        cv->draw_count = counts[f];
        total += counts[f];
    }

    g->frustums = box_gpu_cull_uniform(c, block, (uint32_t)sizeof(block));
    uint32_t *masks = ecs_vec_first(&c->masks);
    uint32_t *skips = ecs_vec_first(&c->skips);
    const box_render_run_t *runs = ecs_vec_first(&packet->runs);
    int32_t run_first, run_count = box_gpu_cull_runs(packet, scene, &run_first);
    if (total) {
        ecs_vec_grow_t(NULL, &c->draws, box_gpu_cull_draw_t, total);
    }

    box_gpu_cull_order(gpu, packet);
    int32_t sorted = ecs_vec_count(&c->batch_order);
    const box_gpu_cull_sort_t *order = ecs_vec_first(&c->batch_order);
    for (i = 0; i < sorted; i ++) {
        int32_t batch = order[i].batch, run = order[i].run;
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, batch);
        box_render_run_t whole = { batch, b->first_instance, b->instance_count };
        if (run >= 0 && (run < run_first || run >= run_first + run_count || !masks[batch])) {
            continue;
        }

        if (run < 0 && !(masks[batch] | skips[batch])) {
            continue;
        }

        if (run >= 0) {
            box_gpu_cull_batch_add(gpu, packet, group, &runs[run], masks[batch],
                filled, history, hist);
            continue;
        }

        box_gpu_cull_batch_skip(gpu, group, batch, skips[batch] & ~masks[batch], filled);
        if (masks[batch]) {
            box_gpu_cull_batch_add(gpu, packet, group, &whole, masks[batch], filled, history,
                hist);
        }
    }

    for (f = 0; f < count; f ++) {
        if (!(frustums[f].flags & (BOX_GPU_CULL_CASTERS | BOX_GPU_CULL_BAKE))) {
            box_gpu_cull_ordered(gpu, packet, group, f,
                f == hist ? BOX_GPU_CULL_PHASE_LATE : BOX_GPU_CULL_PHASE_ALL);
        }
    }

    g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);
    g->dispatch_count = ecs_vec_count(&c->dispatches) - g->first_dispatch;
    if (ecs_vec_count(&c->lod_late)) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &c->lod_jobs, box_gpu_cull_lod_job_t,
            ecs_vec_count(&c->lod_late)), ecs_vec_first(&c->lod_late), box_gpu_cull_lod_job_t,
            ecs_vec_count(&c->lod_late));
        ecs_vec_clear(&c->lod_late);
    }

    box_gpu_cull_lod_dispatches(c, lod_first);
    box_gpu_cull_pools_add(gpu, packet, group);
    box_gpu_cull_lod_place(c, &c->lod_jobs, lod_first, &c->lods, lods);
    box_gpu_cull_lod_place(c, &c->pool_jobs, pool_first, &c->pool_runs, pools);
    box_gpu_cull_replay_record(gpu, &start, key);
done:
    return;
}

/** Add the frustums of a scene as cull groups of at most BOX_GPU_CULL_GROUP_VIEWS frustums,
 * each tested in a pass of its own. No frustum is dropped.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene the frustums draw
 * @param frustums The frustums
 * @param count Frustums
 * @param base Uniforms of the view, its view projection and pyramid for the occlusion test
 * @param history History of the frustum with BOX_GPU_CULL_HISTORY, NULL for none
 * @param hiz Pyramid of that frustum, NULL for none
 */
static void box_gpu_cull_groups_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    const box_gpu_cull_desc_t *frustums,
    int32_t count,
    const box_gpu_cull_uniforms_t *base,
    box_gpu_cull_history_t *history,
    box_gpu_hiz_t *hiz)
{
    int32_t i;
    for (i = 0; i < count; i += BOX_GPU_CULL_GROUP_VIEWS) {
        int32_t n = count - i < BOX_GPU_CULL_GROUP_VIEWS ? count - i : BOX_GPU_CULL_GROUP_VIEWS;
        box_gpu_cull_group_add(gpu, packet, scene, &frustums[i], n, base, history, hiz);
    }
}

/** Get a frustum that keeps everything: planes without a direction and no smallest size.
 *
 * @param out Receives the frustum
 */
static void box_gpu_cull_frustum_all(
    box_gpu_cull_frustum_t *out)
{
    int32_t i;
    ecs_os_memset_t(out, 0, box_gpu_cull_frustum_t);
    for (i = 0; i < 6; i ++) {
        out->planes[i][3] = 1.0f;
    }
}

/** Clear the uniforms of the cull groups of a cull view and set the render origin.
 *
 * @param gpu The backend
 * @param base Receives the uniforms
 */
static void box_gpu_cull_base_init(
    const box_gpu_t *gpu,
    box_gpu_cull_uniforms_t *base)
{
    ecs_os_memset_t(base, 0, box_gpu_cull_uniforms_t);
    box_gpu_origin_split(gpu->origin, base->origin);
}

/** Start the description of a frustum that keeps everything.
 *
 * @param desc Receives the description
 * @param view Entity of the view, 0 for none
 * @param slot Slot of the view in the view buffer
 * @param cascade Cascade of the frustum, -1 for the view itself
 * @param index Index of the view in the packet, -1 for none
 * @param flags BOX_GPU_CULL_ flags
 */
static void box_gpu_cull_desc_init(
    box_gpu_cull_desc_t *desc,
    ecs_entity_t view,
    int32_t slot,
    int32_t cascade,
    int32_t index,
    uint32_t flags)
{
    ecs_os_memset_t(desc, 0, box_gpu_cull_desc_t);
    desc->view = view;
    desc->slot = slot;
    desc->cascade = cascade;
    desc->index = index;
    desc->flags = flags;
    box_gpu_cull_frustum_all(&desc->frustum);
}

/** Give the frustum of a description the planes and the smallest projected size of a
 * projection; a minimum size above 0 sets BOX_GPU_CULL_SIZE.
 *
 * @param desc The description
 * @param view_proj World to clip space of the frustum
 * @param pixels Pixels per unit at w 1
 * @param min_size Smallest projected size in pixels that is drawn, 0 for none
 * @param perspective Whether the projection divides by w
 */
static void box_gpu_cull_desc_project(
    box_gpu_cull_desc_t *desc,
    mat4 view_proj,
    float pixels,
    float min_size,
    bool perspective)
{
    int32_t i;
    box_gpu_cull_planes(view_proj, desc->frustum.planes);
    for (i = 0; i < 4; i ++) {
        desc->frustum.clip_w[i] = view_proj[i][3];
    }

    desc->frustum.size[0] = pixels;
    desc->frustum.size[1] = min_size > 0 ? min_size : 0.0f;
    desc->frustum.size[2] = perspective ? 1.0f : 0.0f;
    desc->flags |= min_size > 0 ? BOX_GPU_CULL_SIZE : 0;
}

/** Give the groups of a view the levels of detail of the view (LodSettings), picked by the
 * distance from a camera, until box_gpu_cull_lod_end. The camera is also the one the draw
 * ranges of the instances are measured from, with or without levels.
 *
 * @param c The cull state
 * @param v The view
 * @param camera World position of the camera that picks the levels
 * @param base Uniforms of the groups, which receive the camera and the distances
 */
static void box_gpu_cull_lod_begin(
    box_gpu_cull_t *c,
    const box_render_view_t *v,
    const float *camera,
    box_gpu_cull_uniforms_t *base)
{
    int32_t i;
    glm_vec3_copy(ECS_CONST_CAST(float*, camera), base->camera);
    base->camera[3] = 1.0f;
    c->lod_levels = v->lod.levels > 1 ? v->lod.levels : 0;
    if (!c->lod_levels) {
        goto done;
    }

    for (i = 1; i < BOX_LOD_LEVELS_MAX; i ++) {
        base->lod[i] = v->lod.distances[i];
    }

    base->lod[0] = v->lod.fade;

done:
    return;
}

/** Stop giving the groups that are added levels of detail.
 *
 * @param c The cull state
 */
static void box_gpu_cull_lod_end(
    box_gpu_cull_t *c)
{
    c->lod_levels = 0;
}

/** Give a cascade its receiver mask: the rows of its light space x and y and the first word of
 * the mask.
 *
 * @param desc The cascade
 * @param m World space to the light space of the cascade
 * @param receivers Index of the masks of the view
 * @param cascade The cascade
 */
static void box_gpu_cull_receiver_axes(
    box_gpu_cull_desc_t *desc,
    mat4 m,
    int32_t receivers,
    int32_t cascade)
{
    int32_t k, j;
    for (k = 0; k < 2; k ++) {
        for (j = 0; j < 4; j ++) {
            desc->frustum.axes[k][j] = m[j][k];
        }
    }

    desc->frustum.flags[2] = 1u + (uint32_t)(receivers * BOX_GPU_RECEIVER_VIEW_WORDS +
        cascade * BOX_GPU_RECEIVER_WORDS);
}

/** Add the receiver masks of a view whose cascades cull their casters by the surfaces it draws:
 * a lit view with cascades that culls by occlusion and draws a depth prepass, with no planar
 * reflection or fog volume, whose surfaces its depths and particles do not hold.
 *
 * Its late phase culls the cascades against the masks.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param view The frustum of the view
 * @param hiz Pyramid of the view, NULL for a view that does not cull by occlusion
 * @param slot Slot of the view in the view buffer
 * @param lens The lens of the view
 * @param u Uniforms of the view, with its cascades
 * @param kept Receives the cascades that keep their render and add the casters their mask did
 * not hold yet
 * @return Index of the masks of the view, -1 for a view without
 */
static int32_t box_gpu_cull_receivers(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_desc_t *view,
    const box_gpu_hiz_t *hiz,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u,
    uint32_t *kept)
{
    int32_t result = -1, i;
    bool prepass = false;
    mat4 inv;
    *kept = 0;
    if (!v->shadows.enabled || v->shadows.cascades < 1 || !v->cull.enabled ||
        !v->cull.receivers || !v->lights.enabled || !hiz || hiz->freeze ||
        !(v->features & BOX_RENDER_FEATURE_DEPTH_PREPASS) ||
        v->debug.wireframe == WireframeOnly ||
        !box_camera_has_depth(&v->camera_data) || v->planar_count > 0 ||
        (v->fog_count > 0 && v->light_settings.fog_volumes))
    {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&packet->batches) && !prepass; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        prepass = box_gpu_prepass_draws(b) && box_gpu_cull_wants(gpu, b, v->scene, view);
    }

    if (!prepass) {
        goto done;
    }

    glm_mat4_inv(ECS_CONST_CAST(vec4*, lens->view_proj), inv);
    *kept = box_gpu_shadow_delta(gpu, slot);
    result = box_gpu_receivers_add(gpu, v, slot, inv, u, *kept, packet->diffuse_thickness);
done:
    return result;
}

void box_gpu_cull_add(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t view;
    box_gpu_cull_history_t *history = NULL;
    box_gpu_hiz_t *hiz = NULL;
    bool draws = box_camera_has_depth(&v->camera_data);
    int32_t i, cascades = draws ? (int32_t)u->shadow_config[0] : 0;
    int32_t count = cascades ? cascades + gpu->options.cull_copies : 0;
    uint32_t renders = box_gpu_shadow_renders(gpu, slot);
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&view, v->view, slot, -1, index, draws ? 0 : BOX_GPU_CULL_EMPTY);
    view.report = !v->target && v->view;
    if (v->cull.enabled) {
        box_gpu_cull_desc_project(&view, ECS_CONST_CAST(vec4*, lens->view_proj),
            lens->proj[1][1] * (float)t->desc.render_height * 0.5f, v->cull.min_dimension,
            !box_render_view_cull_camera(v)->ortho);
        view.flags |= v->cull.bounds && draws ? BOX_GPU_CULL_BOUNDS : 0;
    }

    if (v->cull.enabled && v->cull.occlusion) {
        hiz = v->freeze.enabled
            ? box_gpu_hiz_frozen(gpu, v, packet->frame, t->desc.render_width,
                t->desc.render_height)
            : box_gpu_hiz_get(gpu, t->desc.render_width, t->desc.render_height);
    }

    if (hiz) {
        history = box_gpu_hiz_history(gpu, t, v);
        box_gpu_hiz_ranges(gpu, history, packet, index);
        glm_mat4_copy(ECS_CONST_CAST(vec4*, lens->view_proj), base.view_proj);
        base.hiz[0] = hiz->width;
        base.hiz[1] = hiz->height;
        base.hiz[2] = hiz->levels;
        view.flags |= BOX_GPU_CULL_HISTORY;
    }

    uint32_t kept = 0;
    int32_t receivers = cascades
        ? box_gpu_cull_receivers(gpu, packet, v, &view, hiz, slot, lens, u, &kept) : -1;
    ecs_vec_clear(&c->frustums);
    *ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t) = view;
    for (i = 0; i < count; i ++) {
        if (i < cascades && !((renders | kept) & (1u << i))) {
            continue;
        }

        box_gpu_cull_desc_t *cascade = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
        box_gpu_cull_desc_init(cascade, v->view, slot, i, index, BOX_GPU_CULL_CASTERS |
            (i < cascades && (kept & (1u << i)) ? BOX_GPU_CULL_DELTA : 0) |
            (receivers >= 0 && i < cascades ? BOX_GPU_CULL_DEFERRED : 0));
        if (v->cull.enabled) {
            cascade->flags |= v->cull.bounds ? BOX_GPU_CULL_BOUNDS : 0;
            vec4 *m = ECS_CONST_CAST(vec4*, u->shadow_matrix[i < cascades ? i : 0]);
            if (v->shadows.min_texels > 0) {
                box_gpu_cull_desc_project(cascade, m, 0.5f * (float)v->shadows.resolution *
                    glm_vec3_norm((vec3){m[0][0], m[1][0], m[2][0]}), v->shadows.min_texels,
                    false);
            } else {
                box_gpu_cull_planes(m, cascade->frustum.planes);
            }

            if (receivers >= 0 && i < cascades) {
                box_gpu_cull_receiver_axes(cascade, m, receivers, i);
            }
        }
    }

    box_gpu_cull_lod_begin(c, v, lens->camera, &base);
    c->pooling = true;
    c->casters = receivers >= 0;
    box_gpu_cull_groups_add(gpu, packet, v->scene, ecs_vec_first(&c->frustums),
        ecs_vec_count(&c->frustums), &base, history, hiz);
    c->casters = false;
    c->pooling = false;
    box_gpu_cull_lod_end(c);
}

void box_gpu_cull_reflect_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    mat4 view_proj,
    const float *camera,
    float pixels,
    uint32_t exclude_page,
    uint32_t exclude_slot)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t f;
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&f, v->view, slot, -1, index, BOX_GPU_CULL_REFLECT);
    if (v->cull.enabled) {
        box_gpu_cull_desc_project(&f, view_proj, pixels, v->cull.min_dimension, true);
        f.flags |= v->cull.bounds ? BOX_GPU_CULL_BOUNDS : 0;
    }

    c->exclude_page = exclude_page;
    c->exclude_slot = exclude_slot;
    box_gpu_cull_lod_begin(c, v, camera, &base);
    box_gpu_cull_group_add(gpu, packet, v->scene, &f, 1, &base, NULL, NULL);
    box_gpu_cull_lod_end(c);
    c->exclude_page = 0;
    c->exclude_slot = 0;
}

/** Give the frustum of an octant of a point light tile its planes and, with a smallest size,
 * the texels per radian of the octahedral map of the tile.
 *
 * Its w is the sum of the distances to the light along the axes of the octant over the root
 * of 3, which is never farther than the distance to the light.
 *
 * @param desc The description
 * @param tile The tile
 * @param octant The octant
 * @param min_texels Smallest projected size in texels of a caster, 0 for none
 */
static void box_gpu_cull_octant_project(
    box_gpu_cull_desc_t *desc,
    const box_render_shadow_tile_t *tile,
    int32_t octant,
    float min_texels)
{
    int32_t i;
    box_render_shadow_octant_planes(tile, octant, desc->frustum.planes);
    if (min_texels <= 0) {
        goto done;
    }

    desc->frustum.clip_w[3] = 0.0f;
    for (i = 0; i < 3; i ++) {
        float axis = ((octant >> i) & 1 ? -1.0f : 1.0f) / sqrtf(3.0f);
        desc->frustum.clip_w[i] = axis;
        desc->frustum.clip_w[3] -= axis * tile->position[i];
    }

    desc->frustum.size[0] = (float)tile->size / sqrtf(4.0f * GLM_PIf);
    desc->frustum.size[1] = min_texels;
    desc->frustum.size[2] = 1.0f;
    desc->flags |= BOX_GPU_CULL_SIZE;
done:
    return;
}

void box_gpu_cull_casters_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    int32_t slot,
    const box_render_shadow_tile_t *tiles,
    const bool *renders,
    int32_t count,
    float min_texels)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_uniforms_t base;
    uint32_t bounds = box_gpu_cull_scene_bounds(packet, scene) ? BOX_GPU_CULL_BOUNDS : 0;
    int32_t i, o;
    box_gpu_cull_base_init(gpu, &base);
    ecs_vec_clear(&c->frustums);
    for (i = 0; i < count; i ++) {
        bool octahedral = tiles[i].projection == BOX_RENDER_SHADOW_OCTAHEDRAL;
        if (renders && !renders[i]) {
            continue;
        }

        for (o = 0; o < (octahedral ? BOX_RENDER_SHADOW_OCTANTS : 1); o ++) {
            box_gpu_cull_desc_t *f = ecs_vec_append_t(NULL, &c->frustums, box_gpu_cull_desc_t);
            box_gpu_cull_desc_init(f, 0, slot, BOX_GPU_ATLAS_FRUSTUM(i, o), -1,
                BOX_GPU_CULL_CASTERS | bounds);
            if (octahedral) {
                box_gpu_cull_octant_project(f, &tiles[i], o, min_texels);
            } else if (min_texels > 0) {
                vec4 *m = ECS_CONST_CAST(vec4*, tiles[i].matrix);
                box_gpu_cull_desc_project(f, m, 0.5f * (float)tiles[i].size *
                    glm_vec3_norm((vec3){m[0][1], m[1][1], m[2][1]}), min_texels, true);
            } else {
                box_gpu_cull_planes(ECS_CONST_CAST(vec4*, tiles[i].matrix), f->frustum.planes);
            }

            glm_vec3_copy(ECS_CONST_CAST(float*, tiles[i].position), f->frustum.light);
            f->frustum.light[3] = 1.0f;
        }
    }

    if (ecs_vec_count(&c->frustums)) {
        box_gpu_cull_groups_add(gpu, packet, scene, ecs_vec_first(&c->frustums),
            ecs_vec_count(&c->frustums), &base, NULL, NULL);
    }
}

void box_gpu_cull_clear(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    ecs_vec_clear(&c->reach);
    ecs_vec_clear(&c->views);
    ecs_vec_clear(&c->groups);
    ecs_vec_clear(&c->draws);
    ecs_vec_clear(&c->dispatches);
    ecs_vec_clear(&c->entries);
    ecs_vec_clear(&c->uniform_data);
    ecs_vec_clear(&c->job_data);
    ecs_vec_set_count_t(NULL, &c->arg_data, uint32_t, (int32_t)c->counter_room);
    ecs_os_memset_n(ecs_vec_first(&c->arg_data), 0, uint32_t, (int32_t)c->counter_room);
    c->page_count = 0;
    ecs_vec_clear(&c->lod_jobs);
    ecs_vec_clear(&c->lods);
    ecs_vec_clear(&c->pools);
    ecs_vec_clear(&c->pool_jobs);
    ecs_vec_clear(&c->pool_runs);
    ecs_vec_clear(&c->seen);
}

void box_gpu_cull_reset_source(
    box_gpu_t *gpu,
    uint64_t source)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_build_keep(gpu);
    c->source = source;
    box_gpu_cull_clear(gpu);
    ecs_map_clear(&c->view_index);
    c->plan_key = BOX_HASH_SEED;
    c->rebuilt = true;
    ecs_vec_clear(&c->lod_late);
    c->lod_levels = 0;
}

void box_gpu_cull_reset(
    box_gpu_t *gpu)
{
    box_gpu_cull_reset_source(gpu, BOX_GPU_CULL_SOURCE_PACKET);
}

bool box_gpu_cull_capture_draws(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    int32_t cascade)
{
    bool result = b->scene == scene && b->bake && b->view == -1 && b->blend == Opaque &&
        box_render_is_mesh(b->pipeline) && b->instance_count &&
        (cascade < 0 || b->shadow);
    if (result) {
        const box_gpu_batch_t *r = box_gpu_batch_resolved(gpu, b);
        result = r && r->ready;
    }

    return result;
}

void box_gpu_cull_capture_cascade_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    mat4 view_proj)
{
    box_gpu_cull_uniforms_t base;
    box_gpu_cull_desc_t f;
    box_gpu_cull_base_init(gpu, &base);
    box_gpu_cull_desc_init(&f, 0, 0, 0, -1, BOX_GPU_CULL_BAKE | BOX_GPU_CULL_CASTERS |
        (box_gpu_cull_scene_bounds(packet, scene) ? BOX_GPU_CULL_BOUNDS : 0));
    box_gpu_cull_desc_project(&f, view_proj, 0, 0, true);
    box_gpu_cull_group_add(gpu, packet, scene, &f, 1, &base, NULL, NULL);
}

#endif
