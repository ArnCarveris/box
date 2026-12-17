/**
 * @file render/gpu_cull.c
 * @brief Cull pass of the webgpu backend: frustum, size and occlusion culling into indirect draws.
 *
 * A view and its shadow cascades are a cull group (gpu_cull_group.c): cull.wgsl tests each
 * instance once against every frustum of the group and compacts the visible slots of each one
 * in slot order. A view that culls by occlusion adds a late phase over itself (gpu_hiz.c).
 *
 * Separate View entities do not share a cull pass: each view records its cull right before its
 * own shadow and forward passes, with its own history, pyramid and late phase; views of one scene
 * in one target (split screen) are rare and would only share the early test.
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "gpu_light.h"
#include <stdlib.h>

#ifdef BOX_RENDER_WGPU

/** Smallest size of a cull buffer in bytes */
#define BOX_GPU_CULL_MIN_SIZE (4096)

/** Workgroups along x of a cull_write dispatch at most, the WebGPU dispatch size limit */
#define BOX_GPU_CULL_WRITE_ROW (65535)

/** Words of the counters of a cull view: drawn, frustum culled, range culled and one unused */
#define BOX_GPU_CULL_COUNTERS (4)

/** Cull passes between two releases of the unused histories and pyramids */
#define BOX_GPU_CULL_PURGE (64)

/** Cull passes the state of a view stays alive after its target last rendered the view */
#define BOX_GPU_VIEW_STATE_IDLE (240)

/** Words of an entry of a cull table: job, first scan word, workgroups, draw arguments, first
 * visible entry, counters, and for a late entry with a history its early draw arguments plus
 * one and first early visible entry, else two zeros, as ENTRY_WORDS of cull.wgsl */
#define BOX_GPU_CULL_ENTRY_WORDS (8)

/** Words of a workgroup of the cull_instances list: job, first scan word, first table entry of
 * the job and the workgroup in the job, as LIST_WORDS of cull.wgsl */
#define BOX_GPU_CULL_LIST_WORDS (4)

void box_gpu_cull_init(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = ecs_os_calloc_t(box_gpu_cull_t);
    ecs_os_mutex_lock(gpu->lock);
    gpu->cull = c;
    ecs_os_mutex_unlock(gpu->lock);
    WGPUBindGroupLayoutEntry entries[8] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Compute, sizeof(box_gpu_cull_uniforms_t)),
        box_gpu_entry_readonly(1, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(2, WGPUShaderStage_Compute),
        box_gpu_entry_storage(3, WGPUShaderStage_Compute),
        box_gpu_entry_texture(4, WGPUShaderStage_Compute, WGPUTextureSampleType_Uint,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_readonly(5, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(6, WGPUShaderStage_Compute),
        box_gpu_entry_dynamic(7, WGPUShaderStage_Compute, BOX_GPU_CULL_FRUSTUMS_SIZE)
    };
    int32_t i;
    box_gpu_instance_layouts_init(gpu);
    gpu->no_assets = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(vec4)
    });
    gpu->no_surfaces = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(box_render_surface_t)
    });
    gpu->no_frames = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = sizeof(box_render_transform_t)
    });
    c->layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 8, .entries = entries });
    box_gpu_hiz_init(gpu);
    box_gpu_receivers_init(gpu);
    WGPUBindGroupLayout groups[3] = { c->layout, gpu->transform_layout, c->history_layout };
    c->pipeline_layout = box_gpu_pipeline_layout_create(gpu,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 3,
            .bindGroupLayouts = groups
        });
    for (i = 0; i < BOX_GPU_CULL_READBACKS; i ++) {
        ecs_vec_init_t(NULL, &c->readbacks[i].records, box_gpu_cull_record_t, 0);
        ecs_vec_init_t(NULL, &c->readbacks[i].view_args, uint32_t, 0);
        ecs_vec_init_t(NULL, &c->readbacks[i].shadow_args, uint32_t, 0);
        ecs_vec_init_t(NULL, &c->readbacks[i].seen, box_gpu_cull_seen_t, 0);
    }

    ecs_vec_init_t(NULL, &c->status, box_render_cull_status_t, 0);
    ecs_vec_init_t(NULL, &c->views, box_gpu_cull_view_t, 0);
    ecs_map_init(&c->view_index, NULL);
    ecs_vec_init_t(NULL, &c->draws, box_gpu_cull_draw_t, 0);
    ecs_vec_init_t(NULL, &c->dispatches, box_gpu_cull_dispatch_t, 0);
    ecs_vec_init_t(NULL, &c->uniform_data, uint8_t, 0);
    ecs_vec_init_t(NULL, &c->job_data, box_gpu_cull_job_t, 0);
    ecs_vec_init_t(NULL, &c->pages, box_gpu_cull_page_t, 0);
    ecs_vec_init_t(NULL, &c->tables, box_gpu_cull_table_t, 0);
    ecs_vec_init_t(NULL, &c->runs, box_gpu_cull_run_t, 0);
    ecs_vec_init_t(NULL, &c->groups, box_gpu_cull_group_t, 0);
    ecs_vec_init_t(NULL, &c->entries, int32_t, 0);
    ecs_vec_init_t(NULL, &c->masks, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->skips, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->batch_order, box_gpu_cull_sort_t, 0);
    ecs_vec_init_t(NULL, &c->batch_keys, box_gpu_cull_sort_t, 0);
    c->batch_order_mark = -1;
    ecs_vec_init_t(NULL, &c->frustums, box_gpu_cull_desc_t, 0);
    ecs_vec_init_t(NULL, &c->lod_jobs, box_gpu_cull_lod_job_t, 0);
    ecs_vec_init_t(NULL, &c->lod_late, box_gpu_cull_lod_job_t, 0);
    ecs_vec_init_t(NULL, &c->lods, box_gpu_cull_lod_t, 0);
    ecs_vec_init_t(NULL, &c->pools, box_gpu_cull_pool_t, 0);
    ecs_vec_init_t(NULL, &c->pool_jobs, box_gpu_cull_lod_job_t, 0);
    ecs_vec_init_t(NULL, &c->pool_runs, box_gpu_cull_lod_t, 0);
    ecs_map_init(&c->pool_index, NULL);
    ecs_vec_init_t(NULL, &c->seen, box_gpu_cull_seen_t, 0);
    ecs_vec_init_t(NULL, &c->arg_data, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->order, uint64_t, 0);
    ecs_vec_init_t(NULL, &c->reach, box_gpu_cull_reach_t, 0);
    ecs_vec_init_t(NULL, &c->replays, box_gpu_cull_replay_t, 0);
    ecs_vec_init_t(NULL, &c->replay_pages, box_gpu_cull_page_mark_t, 0);
    ecs_vec_init_t(NULL, &c->replay_masks, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->replays_next, box_gpu_cull_replay_t, 0);
    ecs_vec_init_t(NULL, &c->replay_pages_next, box_gpu_cull_page_mark_t, 0);
    ecs_vec_init_t(NULL, &c->replay_masks_next, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->packet_batches, box_render_batch_t, 0);
    ecs_vec_init_t(NULL, &c->packet_slots, uint32_t, 0);
    ecs_vec_init_t(NULL, &c->packet_runs, box_render_run_t, 0);
    ecs_vec_init_t(NULL, &c->packet_records, uint8_t, 0);
    ecs_vec_init_t(NULL, &c->poolable, bool, 0);
    ecs_vec_init_t(NULL, &c->dormant, bool, 0);
    c->packet_mark = -1;
    c->build = -1;
    for (i = 0; i < BOX_GPU_CULL_BUILDS; i ++) {
        box_gpu_cull_build_init(&c->builds[i]);
    }
}

void box_gpu_cull_fini(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, p;
    for (i = 0; i < BOX_GPU_CULL_READBACKS; i ++) {
        box_gpu_cull_readback_t *r = &c->readbacks[i];
        box_gpu_readback_fini(&r->copy);
        ecs_vec_fini_t(NULL, &r->records, box_gpu_cull_record_t);
        ecs_vec_fini_t(NULL, &r->view_args, uint32_t);
        ecs_vec_fini_t(NULL, &r->shadow_args, uint32_t);
        ecs_vec_fini_t(NULL, &r->seen, box_gpu_cull_seen_t);
    }

    box_gpu_receivers_fini(gpu);

    ecs_os_mutex_lock(gpu->lock);
    ecs_vec_fini_t(NULL, &c->status, box_render_cull_status_t);
    ecs_os_mutex_unlock(gpu->lock);
    box_gpu_hiz_fini(gpu);
    ecs_vec_fini_t(NULL, &c->views, box_gpu_cull_view_t);
    ecs_map_fini(&c->view_index);
    ecs_vec_fini_t(NULL, &c->draws, box_gpu_cull_draw_t);
    ecs_vec_fini_t(NULL, &c->dispatches, box_gpu_cull_dispatch_t);
    ecs_vec_fini_t(NULL, &c->uniform_data, uint8_t);
    ecs_vec_fini_t(NULL, &c->job_data, box_gpu_cull_job_t);
    ecs_vec_fini_t(NULL, &c->arg_data, uint32_t);
    ecs_vec_fini_t(NULL, &c->order, uint64_t);
    box_gpu_cull_pages_fini(&c->pages);
    ecs_vec_fini_t(NULL, &c->tables, box_gpu_cull_table_t);
    ecs_vec_fini_t(NULL, &c->runs, box_gpu_cull_run_t);
    ecs_vec_fini_t(NULL, &c->groups, box_gpu_cull_group_t);
    ecs_vec_fini_t(NULL, &c->entries, int32_t);
    ecs_vec_fini_t(NULL, &c->masks, uint32_t);
    ecs_vec_fini_t(NULL, &c->skips, uint32_t);
    ecs_vec_fini_t(NULL, &c->batch_order, box_gpu_cull_sort_t);
    ecs_vec_fini_t(NULL, &c->batch_keys, box_gpu_cull_sort_t);
    ecs_vec_fini_t(NULL, &c->frustums, box_gpu_cull_desc_t);
    ecs_vec_fini_t(NULL, &c->lod_jobs, box_gpu_cull_lod_job_t);
    ecs_vec_fini_t(NULL, &c->lod_late, box_gpu_cull_lod_job_t);
    ecs_vec_fini_t(NULL, &c->lods, box_gpu_cull_lod_t);
    ecs_vec_fini_t(NULL, &c->pools, box_gpu_cull_pool_t);
    ecs_vec_fini_t(NULL, &c->pool_jobs, box_gpu_cull_lod_job_t);
    ecs_vec_fini_t(NULL, &c->pool_runs, box_gpu_cull_lod_t);
    ecs_map_fini(&c->pool_index);
    ecs_vec_fini_t(NULL, &c->seen, box_gpu_cull_seen_t);
    ecs_vec_fini_t(NULL, &c->reach, box_gpu_cull_reach_t);
    ecs_vec_fini_t(NULL, &c->replays, box_gpu_cull_replay_t);
    ecs_vec_fini_t(NULL, &c->replay_pages, box_gpu_cull_page_mark_t);
    ecs_vec_fini_t(NULL, &c->replay_masks, uint32_t);
    ecs_vec_fini_t(NULL, &c->replays_next, box_gpu_cull_replay_t);
    ecs_vec_fini_t(NULL, &c->replay_pages_next, box_gpu_cull_page_mark_t);
    ecs_vec_fini_t(NULL, &c->replay_masks_next, uint32_t);
    ecs_vec_fini_t(NULL, &c->packet_batches, box_render_batch_t);
    ecs_vec_fini_t(NULL, &c->packet_slots, uint32_t);
    ecs_vec_fini_t(NULL, &c->packet_runs, box_render_run_t);
    ecs_vec_fini_t(NULL, &c->packet_records, uint8_t);
    ecs_vec_fini_t(NULL, &c->poolable, bool);
    ecs_vec_fini_t(NULL, &c->dormant, bool);
    for (i = 0; i < BOX_GPU_CULL_BUILDS; i ++) {
        box_gpu_cull_build_fini(&c->builds[i]);
    }

    c->bound = false;
    for (p = 0; p < BOX_GPU_CULL_PLANS; p ++) {
        box_gpu_cull_plan_t *plan = &c->plans[p];
        BOX_GPU_RELEASE(plan->uniforms, wgpuBufferRelease);
        BOX_GPU_RELEASE(plan->jobs, wgpuBufferRelease);
        BOX_GPU_RELEASE(plan->args, wgpuBufferRelease);
        box_gpu_written_free(&plan->uniforms_written);
        box_gpu_written_free(&plan->jobs_written);
        box_gpu_written_free(&plan->args_written);
    }

    BOX_GPU_RELEASE(c->args, wgpuBufferRelease);
    box_gpu_compute_set_release(&c->pipelines);
    BOX_GPU_RELEASE(c->pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(c->layout, wgpuBindGroupLayoutRelease);

    box_gpu_instance_layouts_fini(gpu);

    BOX_GPU_RELEASE(gpu->no_assets, wgpuBufferRelease);
    BOX_GPU_RELEASE(gpu->no_surfaces, wgpuBufferRelease);
    BOX_GPU_RELEASE(gpu->no_frames, wgpuBufferRelease);
    ecs_os_mutex_lock(gpu->lock);
    gpu->cull = NULL;
    ecs_os_mutex_unlock(gpu->lock);
    ecs_os_free(c);
}

/** Get the cull and pyramid pipelines, created again when the cull shader was recompiled; the
 * previous ones stay until every new one exists.
 *
 * @param gpu The backend
 * @return Whether every pipeline exists
 */
static bool box_gpu_cull_pipelines(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_compute_entry_t entries[BOX_GPU_CULL_PIPELINES] = {
        [BOX_GPU_CULL_PARALLEL] = { c->pipeline_layout, "cull_instances" },
        [BOX_GPU_CULL_ORDERED] = { c->pipeline_layout, "cull_ordered" },
        [BOX_GPU_CULL_SCAN] = { c->pipeline_layout, "cull_scan" },
        [BOX_GPU_CULL_WRITE] = { c->pipeline_layout, "cull_write" },
        [BOX_GPU_CULL_LOD] = { c->pipeline_layout, "cull_lod" },
        [BOX_GPU_CULL_POOL] = { c->pipeline_layout, "cull_pool" },
        [BOX_GPU_HIZ_FIRST] = { c->hiz_first_pipeline_layout, "hiz_first" },
        [BOX_GPU_HIZ_REDUCE] = { c->hiz_reduce_pipeline_layout, "hiz_reduce" }
    };

    return box_gpu_compute_set_update(gpu, &c->pipelines, BOX_RENDER_SHADER_CULL, entries,
        BOX_GPU_CULL_PIPELINES);
}

/** Count the triangles of a list of draw arguments read back: indices times instances, over 3.
 *
 * @param args The draw arguments
 * @param list uint32_t, indices of the draw arguments
 * @return The triangles
 */
static int64_t box_gpu_cull_triangles(
    const uint32_t *args,
    const ecs_vec_t *list)
{
    const uint32_t *at = ecs_vec_first(list);
    int64_t result = 0;
    int32_t i, count = ecs_vec_count(list);
    for (i = 0; i < count; i ++) {
        const uint32_t *a = &args[at[i] * BOX_GPU_DRAW_ARGS];
        result += (int64_t)a[0] * a[1];
    }

    return result / 3;
}

/** Mark the batches of the draws a mapped copy lists classified, and those that kept an instance
 * seen.
 *
 * @param gpu The backend
 * @param r The copy, mapped
 * @param counters Its mapped bytes
 */
static void box_gpu_cull_publish_seen(
    box_gpu_t *gpu,
    const box_gpu_cull_readback_t *r,
    const uint32_t *counters)
{
    const uint32_t *words = (const uint32_t*)ECS_OFFSET(counters, r->seen_offset);
    const box_gpu_cull_seen_t *draws = ecs_vec_first(&r->seen);
    ecs_vec_t *records = gpu->batches ? &gpu->batches->records : NULL;
    int32_t i, count = records ? ecs_vec_count(&r->seen) : 0;
    for (i = 0; i < count; i ++) {
        const box_gpu_cull_seen_t *d = &draws[i];
        if (d->batch >= ecs_vec_count(records)) {
            continue;
        }

        box_gpu_batch_t *b = ecs_vec_get_t(records, box_gpu_batch_t, d->batch);
        bool kept = (words[d->args / 32] >> (d->args % 32)) & 1u;
        kept |= d->late != UINT32_MAX && ((words[d->late / 32] >> (d->late % 32)) & 1u);
        b->classified = true;
        b->seen = kept ? gpu->cull->stamp : b->seen;
        if (r->copy.frame > b->read) {
            b->read = r->copy.frame;
            b->kept = kept;
        } else if (r->copy.frame == b->read) {
            b->kept |= kept;
        }
    }
}

/** Turn the counters of a mapped copy into the status of its views.
 *
 * A view whose status is from a newer frame keeps it: copies finish mapping in any order, and
 * CullStatus never steps back to an older frame.
 *
 * @param gpu The backend
 * @param r The copy, mapped
 * @param counters Its mapped bytes
 */
static void box_gpu_cull_publish(
    box_gpu_t *gpu,
    box_gpu_cull_readback_t *r,
    const uint32_t *counters)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, j, count = ecs_vec_count(&r->records);
    ecs_os_mutex_lock(gpu->lock);
    for (i = 0; counters && i < count; i ++) {
        const box_gpu_cull_record_t *rec = ecs_vec_get_t(
            &r->records, box_gpu_cull_record_t, i);
        const uint32_t *words = &counters[rec->counter * BOX_GPU_CULL_COUNTERS];
        box_render_cull_status_t *st = NULL;
        for (j = 0; j < ecs_vec_count(&c->status); j ++) {
            st = ecs_vec_get_t(&c->status, box_render_cull_status_t, j);
            if (st->view == rec->view) {
                break;
            }

            st = NULL;
        }

        if (!st) {
            st = ecs_vec_append_t(NULL, &c->status, box_render_cull_status_t);
            st->view = rec->view;
        } else if (st->status.frame > r->copy.frame) {
            continue;
        }

        int32_t visible = (int32_t)words[0];
        int32_t frustum = (int32_t)words[1] + rec->untested;
        int32_t range = (int32_t)words[2];
        int32_t hidden = rec->tested - visible - frustum - range;
        st->status = (CullStatus){
            .frame = r->copy.frame,
            .instances = rec->tested,
            .visible = visible,
            .frustum_culled = frustum,
            .occlusion_culled = hidden > 0 ? hidden : 0,
            .range_culled = range,
            .batches_skipped = rec->skipped,
            .casters_skipped = rec->casters_skipped
        };
    }

    ecs_os_mutex_unlock(gpu->lock);
    if (counters) {
        box_gpu_cull_publish_seen(gpu, r, counters);
    }

    if (counters && r->args_words) {
        const uint32_t *args = (const uint32_t*)ECS_OFFSET(counters, r->args_offset);
        if (ecs_vec_count(&r->view_args) || ecs_vec_count(&r->shadow_args)) {
            gpu->pending.view_triangles += box_gpu_cull_triangles(args, &r->view_args);
            gpu->pending.shadow_triangles += box_gpu_cull_triangles(args, &r->shadow_args);
            gpu->pending.triangle_reads += r->copy.frame != c->triangle_frame;
            c->triangle_frame = r->copy.frame;
        }
    }
}

/** Map the counter copies that were submitted and publish the ones that arrived.
 *
 * Mapped copies publish in slot order, or as box_render_gpu_options_t.readback_delivery asks.
 *
 * @param gpu The backend
 */
static void box_gpu_cull_readback_poll(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_readback_t *mapped[BOX_GPU_CULL_READBACKS];
    const uint32_t *counters[BOX_GPU_CULL_READBACKS];
    int32_t i, j, count = 0;
    box_render_readback_delivery_t delivery = gpu->options.readback_delivery;
    for (i = 0; i < BOX_GPU_CULL_READBACKS; i ++) {
        box_gpu_cull_readback_t *r = &c->readbacks[i];
        const uint32_t *bytes = box_gpu_readback_poll(gpu, &r->copy);
        if (bytes && delivery != BOX_RENDER_READBACK_HOLD) {
            for (j = count; j > 0 && delivery >= BOX_RENDER_READBACK_NEWEST_FIRST &&
                mapped[j - 1]->copy.frame < r->copy.frame; j --)
            {
                mapped[j] = mapped[j - 1];
                counters[j] = counters[j - 1];
            }

            mapped[j] = r;
            counters[j] = bytes;
            count ++;
        }
    }

    if (delivery == BOX_RENDER_READBACK_ONE_NEWEST && count > 1) {
        count = 1;
    }

    for (i = 0; i < count; i ++) {
        box_gpu_cull_publish(gpu, mapped[i], counters[i]);
        box_gpu_readback_free(&mapped[i]->copy);
    }
}

void box_gpu_cull_begin(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = gpu->cull;
    c->frame = packet->frame;
    c->stamp ++;
    box_gpu_cull_readback_poll(gpu);
    if (!(c->stamp % BOX_GPU_CULL_PURGE)) {
        box_gpu_hiz_purge(gpu);
        ecs_map_iter_t it = ecs_map_iter(&gpu->targets);
        while (ecs_map_next(&it)) {
            box_gpu_view_states_purge(gpu, ecs_map_ptr(&it), BOX_GPU_VIEW_STATE_IDLE);
        }
    }

    box_gpu_cull_reset_source(gpu, (uint64_t)(uintptr_t)t);
    box_gpu_receivers_begin(gpu);
}

/** Make the buffers of a page hold its slots and lists, upload its lists to the buffers of the
 * plan of the target and bind them. The lists and tables that are the ones the plan holds are
 * not uploaded again: the cull shader writes neither.
 *
 * @param gpu The backend
 * @param pg The page
 */
static void box_gpu_cull_page_upload(
    box_gpu_t *gpu,
    box_gpu_cull_page_t *pg)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_plan_t *plan = &c->plans[c->plan];
    box_gpu_cull_page_plan_t *pp = &pg->plans[c->plan];
    int32_t lists = ecs_vec_count(&pg->list_data);
    if ((int64_t)pg->used > gpu->gauge.cull_page_slots) {
        gpu->gauge.cull_page_slots = (int32_t)pg->used;
    }

    bool lists_new, scan_new;
    box_gpu_buffer_reserve(gpu, &pg->visible, &pg->visible_size,
        (uint64_t)pg->used * sizeof(box_gpu_visible_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_Vertex,
        BOX_GPU_CULL_MIN_SIZE);
    lists_new = box_gpu_buffer_reserve(gpu, &pp->lists, &pp->lists_size,
        (uint64_t)lists * sizeof(uint32_t), WGPUBufferUsage_Storage, BOX_GPU_CULL_MIN_SIZE);
    scan_new = box_gpu_buffer_reserve(gpu, &pp->scan, &pp->scan_size,
        (uint64_t)pg->scan_used * sizeof(uint32_t), WGPUBufferUsage_Storage, BOX_GPU_CULL_MIN_SIZE);
    WGPUBindGroupEntry entries[8] = {
        { .binding = 0, .buffer = plan->uniforms, .size = sizeof(box_gpu_cull_uniforms_t) },
        { .binding = 1, .buffer = plan->jobs, .size = plan->jobs_size },
        { .binding = 2, .buffer = pg->visible, .size = pg->visible_size },
        { .binding = 3, .buffer = c->args, .size = c->args_size },
        { .binding = 4, .textureView = c->receivers.view },
        { .binding = 5, .buffer = pp->lists, .size = pp->lists_size },
        { .binding = 6, .buffer = pp->scan, .size = pp->scan_size },
        { .binding = 7, .buffer = plan->uniforms, .size = BOX_GPU_CULL_FRUSTUMS_SIZE }
    };
    box_gpu_group_get(gpu, &pp->group, c->layout, entries, 8);

    if (lists) {
        box_gpu_write_changed(gpu, &pp->list_written, lists_new, pp->lists, 0,
            ecs_vec_first(&pg->list_data), (size_t)lists * sizeof(uint32_t));
    }

    if (ecs_vec_count(&pg->table_data)) {
        box_gpu_write_changed(gpu, &pp->table_written, scan_new, pp->scan,
            (uint64_t)pg->table_base * sizeof(uint32_t), ecs_vec_first(&pg->table_data),
            (size_t)ecs_vec_count(&pg->table_data) * sizeof(uint32_t));
    } else {
        pp->table_written.size = 0;
    }
}

/** Add a run of a table: the cull_instances dispatch of its next parallel jobs.
 *
 * @param c The cull state
 * @param table The table
 * @param buffer Instance page of its jobs
 * @param history History page and pyramid of its jobs, NULL for those of the group
 * @param list First word of its part of the workgroup list
 * @return Index of the run
 */
static int32_t box_gpu_cull_run_add(
    box_gpu_cull_t *c,
    const box_gpu_cull_table_t *table,
    uint32_t buffer,
    WGPUBindGroup history,
    uint32_t list)
{
    int32_t result = ecs_vec_count(&c->runs);
    box_gpu_cull_run_t *r = ecs_vec_append_t(NULL, &c->runs, box_gpu_cull_run_t);
    r->group = table->group;
    r->late = table->late;
    r->page = table->page;
    r->uniform = list;
    r->buffer = buffer;
    r->history = history;
    r->groups = 0;

    return result;
}

/** Check whether a dispatch is a parallel job of a phase and page.
 *
 * @param dp The dispatch
 * @param late The phase
 * @param page The page
 * @return Whether it belongs to the table of the phase and page
 */
static bool box_gpu_cull_tabled(
    const box_gpu_cull_dispatch_t *dp,
    bool late,
    uint32_t page)
{
    return !dp->ordered && dp->late == late && dp->page == page;
}

/** Append a list entry per workgroup of a parallel job to the table data of its page.
 *
 * @param pg The page
 * @param dp The job
 * @param entry First table entry of the job
 */
static void box_gpu_cull_list(
    box_gpu_cull_page_t *pg,
    const box_gpu_cull_dispatch_t *dp,
    uint32_t entry)
{
    uint32_t *l = ecs_vec_grow_t(NULL, &pg->table_data, uint32_t,
        (int32_t)dp->groups * BOX_GPU_CULL_LIST_WORDS);
    uint32_t g;
    for (g = 0; g < dp->groups; g ++) {
        l[g * BOX_GPU_CULL_LIST_WORDS] = dp->first;
        l[g * BOX_GPU_CULL_LIST_WORDS + 1] = dp->scan;
        l[g * BOX_GPU_CULL_LIST_WORDS + 2] = entry;
        l[g * BOX_GPU_CULL_LIST_WORDS + 3] = g;
    }
}

/** Add the table of the parallel jobs of a cull group, phase and page.
 *
 * Appends an entry per (job, frustum) to the table data of the page, jobs of more than one
 * workgroup first, a list entry per workgroup of each job for cull_instances, then one per
 * workgroup of the jobs of more than one workgroup for cull_write, and the uniforms.
 *
 * The consecutive jobs that read the same instance page and history are a run, one
 * cull_instances dispatch over its part of the list with its own copy of those uniforms. A job
 * without history joins any run of its instance page.
 *
 * @param gpu The backend
 * @param index Index of the cull group
 * @param late The phase
 * @param page The page
 */
static void box_gpu_cull_table(
    box_gpu_t *gpu,
    int32_t index,
    bool late,
    uint32_t page)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_group_t *grp = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, index);
    box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)page);
    box_gpu_cull_table_t table = { .group = index, .late = late, .page = page };
    int32_t d, k, f, pass, first = -1, end = grp->first_dispatch + grp->dispatch_count;
    uint32_t entries = pg->table_base + (uint32_t)ecs_vec_count(&pg->table_data);
    for (pass = 0; pass < 2; pass ++) {
        for (d = grp->first_dispatch; d < end; d ++) {
            const box_gpu_cull_dispatch_t *dp = ecs_vec_get_t(
                &c->dispatches, box_gpu_cull_dispatch_t, d);
            if (!box_gpu_cull_tabled(dp, late, page) || (dp->groups > 1) == (pass != 0)) {
                continue;
            }

            for (f = 0, k = 0; f < BOX_GPU_CULL_GROUP_VIEWS; f ++) {
                if (!((dp->mask >> f) & 1u)) {
                    continue;
                }

                const box_gpu_cull_draw_t *draw = ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t,
                    *ecs_vec_get_t(&c->entries, int32_t, dp->first_entry + k));
                bool second = late && draw->late != UINT32_MAX;
                bool merged = second && ecs_vec_get_t(&c->job_data, box_gpu_cull_job_t,
                    (int32_t)dp->first)->history != UINT32_MAX;
                uint32_t *e = ecs_vec_grow_t(NULL, &pg->table_data, uint32_t,
                    BOX_GPU_CULL_ENTRY_WORDS);
                e[0] = dp->first;
                e[1] = dp->scan + (uint32_t)k * dp->groups * BOX_GPU_CULL_SCAN_WORDS;
                e[2] = dp->groups;
                e[3] = second ? draw->late : draw->args;
                e[4] = second ? draw->base + draw->count : draw->base;
                e[5] = c->counter_base + ecs_vec_get_t(&c->views, box_gpu_cull_view_t,
                    grp->first_view + f)->counter * BOX_GPU_CULL_COUNTERS;
                e[6] = merged ? draw->args + 1 : 0;
                e[7] = merged ? draw->base : 0;
                table.entries += pass ? 0 : 1;
                k ++;
            }

            first = first < 0 || d < first ? d : first;
            table.buffer = dp->buffer;
        }
    }

    if (first < 0) {
        goto done;
    }

    uint32_t jobs = pg->table_base + (uint32_t)ecs_vec_count(&pg->table_data), listed = 0;
    uint32_t multi = entries, single = entries + table.entries * BOX_GPU_CULL_ENTRY_WORDS;
    int32_t first_run = ecs_vec_count(&c->runs), run = -1, r;
    for (d = first; d < end; d ++) {
        const box_gpu_cull_dispatch_t *dp = ecs_vec_get_t(
            &c->dispatches, box_gpu_cull_dispatch_t, d);
        if (!box_gpu_cull_tabled(dp, late, page)) {
            continue;
        }

        uint32_t *cursor = dp->groups > 1 ? &multi : &single;
        uint32_t entry = *cursor;
        *cursor += box_gpu_cull_bits(dp->mask) * BOX_GPU_CULL_ENTRY_WORDS;
        box_gpu_cull_run_t *last = run < 0 ? NULL
            : ecs_vec_get_t(&c->runs, box_gpu_cull_run_t, run);
        if (!last || last->buffer != dp->buffer ||
            (dp->history && last->history && last->history != dp->history))
        {
            run = box_gpu_cull_run_add(c, &table, dp->buffer, dp->history,
                jobs + listed * BOX_GPU_CULL_LIST_WORDS);
        } else if (dp->history && !last->history) {
            last->history = dp->history;
        }

        ecs_vec_get_t(&c->runs, box_gpu_cull_run_t, run)->groups += dp->groups;
        box_gpu_cull_list(pg, dp, entry);
        listed += dp->groups;
    }

    uint32_t writes = jobs + listed * BOX_GPU_CULL_LIST_WORDS;
    for (d = first, multi = entries; d < end; d ++) {
        const box_gpu_cull_dispatch_t *dp = ecs_vec_get_t(
            &c->dispatches, box_gpu_cull_dispatch_t, d);
        if (box_gpu_cull_tabled(dp, late, page) && dp->groups > 1) {
            box_gpu_cull_list(pg, dp, multi);
            multi += box_gpu_cull_bits(dp->mask) * BOX_GPU_CULL_ENTRY_WORDS;
            table.groups += dp->groups;
        }
    }

    box_gpu_cull_uniforms_t u = grp->base;
    WGPUBindGroup history = grp->history;
    u.jobs[2] = late ? BOX_GPU_CULL_PHASE_LATE
        : grp->occlusion ? BOX_GPU_CULL_PHASE_EARLY : BOX_GPU_CULL_PHASE_ALL;
    u.scan[0] = entries;
    u.scan[1] = table.entries;
    u.scan[2] = writes;
    u.scan[3] = table.groups;
    u.jobs[3] = grp->occlusion && ecs_vec_count(&c->seen) ? c->seen_base : 0;
    table.uniform = box_gpu_cull_uniform(c, &u, sizeof(u));
    *ecs_vec_append_t(NULL, &c->tables, box_gpu_cull_table_t) = table;
    for (r = first_run; r < ecs_vec_count(&c->runs); r ++) {
        box_gpu_cull_run_t *rn = ecs_vec_get_t(&c->runs, box_gpu_cull_run_t, r);
        box_gpu_cull_uniforms_t ru = u;
        ru.scan[2] = rn->uniform;
        ru.scan[3] = rn->groups;
        rn->uniform = box_gpu_cull_uniform(c, &ru, sizeof(ru));
        rn->history = rn->history ? rn->history : history;
    }
done:
    return;
}

/** Add the tables of every cull group, phase and page of the target, in the room kept before
 * the scan words of each page. When the tables of a page outgrow it, every page places them
 * after its scan words, and the page keeps more room from the next target on.
 *
 * The next build of the target replays none of its groups then (box_gpu_cull_replay). A target
 * that replayed every group keeps its tables (box_gpu_cull_tables_kept).
 *
 * @param gpu The backend
 */
static void box_gpu_cull_tables(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t g, p, late, uniforms = ecs_vec_count(&c->uniform_data);
    bool fits = false, outside = false;
    if (box_gpu_cull_tables_kept(gpu)) {
        goto done;
    }

    while (!fits) {
        ecs_vec_clear(&c->tables);
        ecs_vec_clear(&c->runs);
        ecs_vec_set_count_t(NULL, &c->uniform_data, uint8_t, uniforms);
        for (p = 0; p < c->page_count; p ++) {
            box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, p);
            ecs_vec_clear(&pg->table_data);
            pg->table_base = outside ? pg->scan_used : 0;
        }

        for (g = 0; g < ecs_vec_count(&c->groups); g ++) {
            for (late = 0; late < 2; late ++) {
                for (p = 0; p < c->page_count; p ++) {
                    box_gpu_cull_table(gpu, g, late != 0, (uint32_t)p);
                }
            }
        }

        fits = true;
        for (p = 0; p < c->page_count; p ++) {
            box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, p);
            uint32_t words = (uint32_t)ecs_vec_count(&pg->table_data);
            if (!outside && words > pg->table_room) {
                pg->table_room = words + words / 4;
                fits = false;
            }
        }

        outside = !fits;
        if (!fits) {
            ecs_vec_clear(&c->replays_next);
        }
    }

    for (p = 0; p < c->page_count; p ++) {
        box_gpu_cull_page_t *pg = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, p);
        uint32_t end = pg->table_base + (uint32_t)ecs_vec_count(&pg->table_data);
        pg->scan_used = end > pg->scan_used ? end : pg->scan_used;
    }

    c->tabled = (box_gpu_cull_tabled_t){
        .valid = true,
        .first_uniform = uniforms,
        .end_uniform = ecs_vec_count(&c->uniform_data),
        .counter_base = c->counter_base,
        .seen_base = c->seen_base
    };
done:
    return;
}

/** Add the uniforms of the cull_lod or cull_pool dispatches of the target, whose jobs their
 * groups placed in the job data (box_gpu_cull_lod_place).
 *
 * @param gpu The backend
 * @param dispatches The dispatches, box_gpu_cull_lod_t
 */
static void box_gpu_cull_lod_upload(
    box_gpu_t *gpu,
    ecs_vec_t *dispatches)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i;
    for (i = 0; i < ecs_vec_count(dispatches); i ++) {
        box_gpu_cull_lod_t *l = ecs_vec_get_t(dispatches, box_gpu_cull_lod_t, i);
        box_gpu_cull_uniforms_t u = ecs_vec_get_t(
            &c->groups, box_gpu_cull_group_t, l->group)->base;
        u.jobs[0] = l->first;
        u.jobs[1] = l->count;
        u.jobs[2] = l->late ? BOX_GPU_CULL_PHASE_LATE : BOX_GPU_CULL_PHASE_ALL;
        u.jobs[3] = 0;
        l->uniform = box_gpu_cull_uniform(c, &u, sizeof(u));
    }
}

/** Place the counters of the cull views in the room before the draw arguments, or after them
 * when they do not fit, then the seen bits of the draw arguments, zeroed, and give each frustum
 * of a cull group the first word of the counters of its view (flags.x of Frustum in cull.wgsl).
 *
 * @param c The cull state
 */
static void box_gpu_cull_counters(
    box_gpu_cull_t *c)
{
    int32_t g, f, words = ecs_vec_count(&c->views) * BOX_GPU_CULL_COUNTERS;
    uint32_t draws = (uint32_t)ecs_vec_count(&c->arg_data) / BOX_GPU_DRAW_ARGS;
    c->counter_base = 0;
    if ((uint32_t)words > c->counter_room) {
        c->counter_base = (uint32_t)ecs_vec_count(&c->arg_data);
        c->counter_room = ((uint32_t)words + BOX_GPU_DRAW_ARGS - 1) / BOX_GPU_DRAW_ARGS *
            BOX_GPU_DRAW_ARGS;
        ecs_os_memset(ecs_vec_grow_t(NULL, &c->arg_data, uint32_t, words), 0,
            words * ECS_SIZEOF(uint32_t));
    }

    c->seen_base = (uint32_t)ecs_vec_count(&c->arg_data);
    words = ecs_vec_count(&c->seen) ? (int32_t)(draws + 31) / 32 : 0;
    ecs_os_memset(ecs_vec_grow_t(NULL, &c->arg_data, uint32_t, words), 0,
        words * ECS_SIZEOF(uint32_t));
    for (g = 0; g < ecs_vec_count(&c->groups); g ++) {
        const box_gpu_cull_group_t *grp = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, g);
        box_gpu_cull_frustum_t *block = ECS_OFFSET(ecs_vec_first(&c->uniform_data),
            grp->frustums);
        for (f = 0; f < grp->view_count; f ++) {
            block[f].flags[0] = c->counter_base + ecs_vec_get_t(&c->views,
                box_gpu_cull_view_t, grp->first_view + f)->counter * BOX_GPU_CULL_COUNTERS;
        }
    }
}

/** Select the plan the target uploads over: the plan holding the jobs of the target, else the
 * plan last used by the same cull views, else the one used least recently. A plan holds the jobs
 * of a target that replayed every group when it holds jobs of the same serial.
 *
 * @param c The cull state
 * @return Whether the plan holds the jobs by their serial, all but their wind reach
 */
static bool box_gpu_cull_plan_select(
    box_gpu_cull_t *c)
{
    const void *data = ecs_vec_first(&c->job_data);
    size_t jobs = (size_t)ecs_vec_count(&c->job_data) * sizeof(box_gpu_cull_job_t);
    int32_t p, result = 0, keyed = -1;
    bool same = false, serial = false;
    for (p = 0; p < BOX_GPU_CULL_PLANS && !c->rebuilt && !same; p ++) {
        const box_gpu_cull_plan_t *plan = &c->plans[p];
        same = plan->jobs_serial == c->jobs_serial && plan->jobs_written.size == jobs;
        result = same ? p : result;
    }

    serial = same;
    for (p = 0; p < BOX_GPU_CULL_PLANS && !same; p ++) {
        const box_gpu_cull_plan_t *plan = &c->plans[p];
        const box_gpu_written_t *w = &plan->jobs_written;
        same = w->data && w->size == jobs && !ecs_os_memcmp(w->data, data, (ecs_size_t)jobs);
        if (plan->used && plan->key == c->plan_key &&
            (keyed == -1 || plan->used > c->plans[keyed].used))
        {
            keyed = p;
        }

        result = same || plan->used < c->plans[result].used ? p : result;
    }

    c->plan = same || keyed == -1 ? result : keyed;
    c->plans[c->plan].used = ++ c->uploads;
    c->plans[c->plan].key = c->plan_key;

    return serial;
}

void box_gpu_cull_upload(
    box_gpu_t *gpu)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i;
    if (!ecs_vec_count(&c->views)) {
        goto done;
    }

    box_gpu_receivers_upload(gpu);
    box_gpu_cull_counters(c);
    box_gpu_cull_tables(gpu);
    box_gpu_cull_lod_upload(gpu, &c->lods);
    box_gpu_cull_lod_upload(gpu, &c->pool_runs);
    c->jobs_serial = c->rebuilt ? ++ c->jobs_serials : c->jobs_serial;
    bool held = box_gpu_cull_plan_select(c);
    box_gpu_cull_plan_t *plan = &c->plans[c->plan];
    uint64_t uniforms = (uint64_t)ecs_vec_count(&c->uniform_data);
    size_t jobs = (size_t)ecs_vec_count(&c->job_data) * sizeof(box_gpu_cull_job_t);
    size_t args = (size_t)ecs_vec_count(&c->arg_data) * sizeof(uint32_t);
    bool uniforms_new = box_gpu_buffer_reserve(gpu, &plan->uniforms, &plan->uniforms_size,
        uniforms > BOX_GPU_CULL_FRUSTUMS_SIZE ? uniforms : BOX_GPU_CULL_FRUSTUMS_SIZE,
        WGPUBufferUsage_Uniform, BOX_GPU_CULL_MIN_SIZE);
    bool jobs_new = box_gpu_buffer_reserve(gpu, &plan->jobs, &plan->jobs_size, jobs,
        WGPUBufferUsage_Storage, BOX_GPU_CULL_MIN_SIZE);
    bool args_new = box_gpu_buffer_reserve(gpu, &plan->args, &plan->args_size, args,
        WGPUBufferUsage_CopySrc, BOX_GPU_CULL_MIN_SIZE);
    box_gpu_buffer_reserve(gpu, &c->args, &c->args_size, args,
        WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopySrc,
        BOX_GPU_CULL_MIN_SIZE);
    for (i = 0; i < c->page_count; i ++) {
        box_gpu_cull_page_upload(gpu, ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, i));
    }

    c->bound = true;
    if (ecs_vec_count(&c->dispatches)) {
        box_gpu_write_changed(gpu, &plan->uniforms_written, uniforms_new, plan->uniforms, 0,
            ecs_vec_first(&c->uniform_data), (size_t)uniforms);
        if (held && !jobs_new) {
            box_gpu_cull_reach_upload(gpu, plan);
        } else {
            box_gpu_write_changed(gpu, &plan->jobs_written, jobs_new, plan->jobs, 0,
                ecs_vec_first(&c->job_data), jobs);
        }

        plan->jobs_serial = c->jobs_serial;
    }

    box_gpu_write_changed(gpu, &plan->args_written, args_new, plan->args, 0,
        ecs_vec_first(&c->arg_data), args);
    c->args_reset = args;

done:
    return;
}

/** Bind the groups of a cull dispatch and dispatch it.
 *
 * The instance page is set only when it differs from the one bound last in the pass. A dispatch
 * that reads no instances keeps the page bound last, if any.
 *
 * @param gpu The backend
 * @param pass The compute pass
 * @param page Page whose bind group is group 0
 * @param uniform Byte offset of the uniforms of the dispatch
 * @param frustums Byte offset of the frustums of its cull group
 * @param buffer Instance page bound as group 1
 * @param any Whether any page will do, for a dispatch that reads no instances
 * @param history Group 2
 * @param groups Workgroups along x and y
 * @param bound Instance and history bind groups bound last in the pass, NULL for none, updated
 * @return Whether the instance page exists and the dispatch was recorded
 */
static bool box_gpu_cull_run(
    box_gpu_t *gpu,
    WGPUComputePassEncoder pass,
    uint32_t page,
    uint32_t uniform,
    uint32_t frustums,
    uint32_t buffer,
    bool any,
    WGPUBindGroup history,
    const uint32_t *groups,
    WGPUBindGroup *bound)
{
    box_gpu_cull_t *c = gpu->cull;
    WGPUBindGroup instances = any ? bound[0] : NULL;
    uint32_t offsets[2] = { uniform, frustums };
    if (!instances) {
        instances = box_gpu_instance_group(gpu, buffer, NULL, false);
    }

    if (!instances) {
        goto done;
    }

    box_gpu_compute_bind_group(pass, 0, ecs_vec_get_t(&c->pages,
        box_gpu_cull_page_t, (int32_t)page)->plans[c->plan].group.group, 2, offsets);
    if (instances != bound[0]) {
        box_gpu_compute_bind_group(pass, 1, instances, 0, NULL);
        gpu->pending.instance_binds ++;
        bound[0] = instances;
    }

    if (history != bound[1]) {
        box_gpu_compute_bind_group(pass, 2, history, 0, NULL);
        bound[1] = history;
    }

    box_gpu_compute_dispatch(pass, groups[0], groups[1], 1);
done:
    return instances != NULL;
}

/** Begin the compute pass of the cull dispatches when it is not begun yet.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param pass The pass, set when it begins
 * @param views The pass culls views, whose GPU time the profile adds to the cull time
 */
static void box_gpu_cull_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUComputePassEncoder *pass,
    bool views)
{
    if (!*pass) {
        if (views) {
            box_gpu_profile_sum(gpu, &gpu->pending.cull_ns, &gpu->pending.cull_passes);
        }

        *pass = box_gpu_compute_pass(gpu, encoder, NULL, "cull");
    }
}

/** Get the workgroups along x and y of a dispatch over a number of workgroups.
 *
 * @param count Workgroups
 * @param out Receives the workgroups along x, at most the WebGPU dispatch size limit, and y
 */
static void box_gpu_cull_rows(
    uint32_t count,
    uint32_t *out)
{
    out[0] = count < BOX_GPU_CULL_WRITE_ROW ? count : BOX_GPU_CULL_WRITE_ROW;
    out[1] = (count + BOX_GPU_CULL_WRITE_ROW - 1) / BOX_GPU_CULL_WRITE_ROW;
}

/** Check whether a cull group belongs to a slot.
 *
 * @param c The cull state
 * @param group Index of the cull group
 * @param slot Slot of the view in the view buffer, -1 for every group
 * @return Whether the group is recorded for the slot
 */
static bool box_gpu_cull_slot(
    box_gpu_cull_t *c,
    int32_t group,
    int32_t slot)
{
    const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, group);

    return slot == -1 || g->slot == slot;
}

/** Record the dispatches of the cull groups of a slot in one phase.
 *
 * Every ordered dispatch has its cull_ordered dispatch, every run of parallel jobs its
 * cull_instances dispatch; one cull_scan and one cull_write dispatch per table (cull group,
 * phase and page) finish its (job, frustum) entries, then cull_lod sorts out the levels.
 *
 * The draws keep the order of their slots at a number of dispatches that does not grow with
 * them nor with the frustums of a group. The dispatches of the cull of views count in the
 * stats of the backend.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param slot Slot of the view in the view buffer, -1 for every cull group
 * @param late Record the late dispatches instead of the others
 */
static void box_gpu_cull_dispatches(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot,
    bool late)
{
    box_gpu_cull_t *c = gpu->cull;
    WGPUComputePassEncoder pass = NULL;
    WGPUComputePipeline bound = NULL;
    WGPUBindGroup instances[2] = { NULL, NULL };
    bool views = slot != -1;
    int32_t stage, i, d;
    if (!c->bound || !box_gpu_cull_pipelines(gpu)) {
        goto done;
    }

    if (c->args_reset) {
        box_gpu_encoder_copy_buffer(encoder, c->plans[c->plan].args, 0, c->args, 0,
            c->args_reset);
        c->args_reset = 0;
    }

    for (i = 0; i < ecs_vec_count(&c->groups); i ++) {
        const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, i);
        if (!box_gpu_cull_slot(c, i, slot)) {
            continue;
        }

        for (d = g->first_dispatch; d < g->first_dispatch + g->dispatch_count; d ++) {
            const box_gpu_cull_dispatch_t *dp = ecs_vec_get_t(
                &c->dispatches, box_gpu_cull_dispatch_t, d);
            uint32_t groups[2];
            if (dp->late != late || !dp->ordered) {
                continue;
            }

            box_gpu_cull_rows(dp->groups, groups);
            box_gpu_cull_pass(gpu, encoder, &pass, views);
            if (box_gpu_compute_set_pipeline(&c->pipelines, BOX_GPU_CULL_ORDERED) != bound) {
                bound = box_gpu_compute_set_pipeline(&c->pipelines, BOX_GPU_CULL_ORDERED);
                box_gpu_compute_bind_pipeline(pass, bound);
            }

            if (box_gpu_cull_run(gpu, pass, dp->page, dp->uniform, g->frustums, dp->buffer,
                false, dp->history ? dp->history : g->history, groups, instances) && views)
            {
                gpu->pending.cull_dispatches ++;
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&c->runs); i ++) {
        const box_gpu_cull_run_t *r = ecs_vec_get_t(&c->runs, box_gpu_cull_run_t, i);
        const box_gpu_cull_group_t *g = ecs_vec_get_t(
            &c->groups, box_gpu_cull_group_t, r->group);
        uint32_t groups[2];
        if (!box_gpu_cull_slot(c, r->group, slot) || r->late != late) {
            continue;
        }

        box_gpu_cull_rows(r->groups, groups);
        box_gpu_cull_pass(gpu, encoder, &pass, views);
        if (box_gpu_compute_set_pipeline(&c->pipelines, BOX_GPU_CULL_PARALLEL) != bound) {
            bound = box_gpu_compute_set_pipeline(&c->pipelines, BOX_GPU_CULL_PARALLEL);
            box_gpu_compute_bind_pipeline(pass, bound);
        }

        if (box_gpu_cull_run(gpu, pass, r->page, r->uniform, g->frustums, r->buffer, false,
            r->history, groups, instances) && views)
        {
            gpu->pending.cull_dispatches ++;
            gpu->pending.cull_instance_dispatches ++;
        }
    }

    for (stage = 0; stage < 2; stage ++) {
        WGPUComputePipeline pipeline = box_gpu_compute_set_pipeline(&c->pipelines,
            stage ? BOX_GPU_CULL_WRITE : BOX_GPU_CULL_SCAN);
        for (i = 0; i < ecs_vec_count(&c->tables); i ++) {
            const box_gpu_cull_table_t *t = ecs_vec_get_t(&c->tables, box_gpu_cull_table_t, i);
            const box_gpu_cull_group_t *g = ecs_vec_get_t(
                &c->groups, box_gpu_cull_group_t, t->group);
            uint32_t groups[2];
            if (!box_gpu_cull_slot(c, t->group, slot) || t->late != late) {
                continue;
            }

            box_gpu_cull_rows(stage ? (t->entries ? t->groups : 0) : t->entries, groups);
            box_gpu_cull_pass(gpu, encoder, &pass, views);
            if (pipeline != bound) {
                box_gpu_compute_bind_pipeline(pass, pipeline);
                bound = pipeline;
            }

            if (box_gpu_cull_run(gpu, pass, t->page, t->uniform, g->frustums, t->buffer, true,
                g->history, groups, instances) && views)
            {
                gpu->pending.cull_dispatches ++;
            }
        }
    }

    for (stage = 0; stage < 2; stage ++) {
        const ecs_vec_t *list = stage ? &c->pool_runs : &c->lods;
        WGPUComputePipeline pipeline = box_gpu_compute_set_pipeline(&c->pipelines,
            stage ? BOX_GPU_CULL_POOL : BOX_GPU_CULL_LOD);
        for (i = 0; i < ecs_vec_count(list); i ++) {
            const box_gpu_cull_lod_t *l = ecs_vec_get_t(list, box_gpu_cull_lod_t, i);
            const box_gpu_cull_group_t *g = ecs_vec_get_t(
                &c->groups, box_gpu_cull_group_t, l->group);
            uint32_t groups[2] = { l->parts, l->count };
            if (!box_gpu_cull_slot(c, l->group, slot) || l->late != late) {
                continue;
            }

            box_gpu_cull_pass(gpu, encoder, &pass, views);
            if (pipeline != bound) {
                bound = pipeline;
                box_gpu_compute_bind_pipeline(pass, bound);
            }

            if (box_gpu_cull_run(gpu, pass, l->page, l->uniform, g->frustums, l->buffer, false,
                g->history, groups, instances) && views)
            {
                gpu->pending.cull_dispatches ++;
            }
        }
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

done:
    return;
}

void box_gpu_cull_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot)
{
    box_gpu_cull_dispatches(gpu, encoder, slot, false);
}

bool box_gpu_cull_record_all(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder)
{
    box_gpu_cull_dispatches(gpu, encoder, -1, false);

    return ecs_vec_count(&gpu->cull->dispatches) && gpu->cull->bound &&
        box_gpu_compute_set_pipeline(&gpu->cull->pipelines, 0);
}

const box_gpu_cull_view_t* box_gpu_cull_view(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_gpu_cull_view_t *result = NULL;
    if (!c->bound || !box_gpu_compute_set_pipeline(&c->pipelines, 0)) {
        goto done;
    }

    const ecs_map_val_t *index = ecs_map_get(&c->view_index,
        BOX_GPU_CULL_VIEW_KEY(slot, cascade));
    if (index) {
        result = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, (int32_t)*index - 1);
    }

done:
    return result;
}

bool box_gpu_cull_masked(
    box_gpu_t *gpu,
    int32_t slot)
{
    box_gpu_cull_t *c = gpu->cull;
    bool result = false;
    int32_t i;
    for (i = 0; c->bound && i < ecs_vec_count(&c->groups) && !result; i ++) {
        const box_gpu_cull_group_t *g = ecs_vec_get_t(&c->groups, box_gpu_cull_group_t, i);
        result = g->slot == slot && g->casters;
    }

    return result;
}

void box_gpu_cull_record_casters(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    WGPUTextureView blended,
    uint32_t width,
    uint32_t height,
    int32_t slot)
{
    box_gpu_cull_t *c = gpu->cull;
    if (!c->bound || !box_gpu_cull_pipelines(gpu)) {
        goto done;
    }

    box_gpu_api_flush(encoder);
    box_gpu_receivers_record(gpu, encoder, depth, blended, width, height, slot);
done:
    return;
}

bool box_gpu_cull_occludes(
    box_gpu_t *gpu,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_pipelines(gpu)
        ? box_gpu_cull_view(gpu, slot, -1) : NULL;

    return cv && cv->hiz;
}

void box_gpu_cull_record_hiz(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    if (cv && cv->hiz && (!cv->hiz->freeze || !cv->hiz->built)) {
        box_gpu_hiz_build(gpu, encoder, cv->hiz, depth);
    }
}

void box_gpu_cull_record_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    if (!cv || !cv->hiz) {
        goto done;
    }

    int32_t d;
    box_gpu_cull_dispatches(gpu, encoder, slot, true);
    for (d = cv->first_draw; d < cv->first_draw + cv->draw_count; d ++) {
        box_gpu_cull_draw_t *draw = ecs_vec_get_t(&gpu->cull->draws, box_gpu_cull_draw_t, d);
        draw->merged = draw->levels && draw->late != UINT32_MAX;
    }

    box_gpu_cull_pools_merged(gpu, (int32_t)(cv - ecs_vec_first_t(&gpu->cull->views,
        box_gpu_cull_view_t)));
done:
    return;
}

/** Find a free counter copy with room for a number of bytes.
 *
 * @param gpu The backend
 * @param size Bytes it must hold
 * @return The copy, NULL when every copy is in flight
 */
static box_gpu_cull_readback_t* box_gpu_cull_readback(
    box_gpu_t *gpu,
    uint64_t size)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_cull_readback_t *result = NULL;
    int32_t i;
    for (i = 0; i < BOX_GPU_CULL_READBACKS; i ++) {
        if (c->readbacks[i].copy.state == BOX_GPU_READBACK_FREE) {
            result = &c->readbacks[i];
            break;
        }
    }

    if (!result || (result->copy.buffer && result->copy.size >= size)) {
        goto done;
    }

    uint64_t grown = BOX_GPU_CULL_COUNTERS * sizeof(uint32_t) * 16;
    while (grown < size) {
        grown *= 2;
    }

    box_gpu_readback_reserve(gpu, &result->copy, grown);
done:
    return result;
}

/** Get the draw arguments and visible run of a level of a draw with levels of detail.
 *
 * @param draw The draw
 * @param level The level
 * @param late The late phase instead of the early or only phase, or both when merged
 * @param base Receives the first visible entry of the run
 * @param count Receives the entries of the run
 * @return Index of the draw arguments of the level
 */
static uint32_t box_gpu_cull_lod_args(
    const box_gpu_cull_draw_t *draw,
    int32_t level,
    bool late,
    uint32_t *base,
    uint32_t *count)
{
    uint32_t levels = (uint32_t)draw->levels, l = (uint32_t)level;
    uint32_t result = draw->lod + l;
    *base = draw->lod_base + l * draw->lod_stride;
    *count = draw->lod_stride;
    if (late) {
        result = draw->lod + levels + l;
        *base = draw->lod_base + levels * draw->lod_stride + l * draw->count;
        *count = draw->count;
    } else if (draw->merged) {
        result = draw->lod + 2 * levels + l;
    }

    return result;
}

/** List the draw arguments the views and the shadow cascades of a target drew with, whose
 * triangles the read back counts: the early and late arguments of a draw, or the arguments of
 * its levels, which with a late phase are merged over both. Probe captures are not listed.
 *
 * @param c The cull state
 * @param r The read back
 */
static void box_gpu_cull_args_list(
    const box_gpu_cull_t *c,
    box_gpu_cull_readback_t *r)
{
    int32_t i, d, l, count = ecs_vec_count(&c->views);
    for (i = 0; i < count; i ++) {
        const box_gpu_cull_view_t *cv = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, i);
        ecs_vec_t *out = cv->cascade < 0 ? &r->view_args : &r->shadow_args;
        if (cv->flags & BOX_GPU_CULL_BAKE) {
            continue;
        }

        for (d = cv->first_draw; d < cv->first_draw + cv->draw_count; d ++) {
            const box_gpu_cull_draw_t *draw = ecs_vec_get_t(
                &c->draws, box_gpu_cull_draw_t, d);
            if (draw->args == UINT32_MAX) {
                continue;
            }

            if (!draw->levels) {
                *ecs_vec_append_t(NULL, out, uint32_t) = draw->args;
                if (draw->late != UINT32_MAX) {
                    *ecs_vec_append_t(NULL, out, uint32_t) = draw->late;
                }

                continue;
            }

            for (l = 0; l < draw->levels; l ++) {
                uint32_t base, entries;
                *ecs_vec_append_t(NULL, out, uint32_t) = box_gpu_cull_lod_args(
                    draw, l, false, &base, &entries);
            }
        }
    }
}

void box_gpu_cull_finish(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder)
{
    box_gpu_cull_t *c = gpu->cull;
    int32_t i, d, count = ecs_vec_count(&c->views);
    int32_t seen = ecs_vec_count(&c->seen);
    uint64_t size = ((uint64_t)count * BOX_GPU_CULL_COUNTERS +
        (seen ? (uint64_t)ecs_vec_count(&c->arg_data) - c->seen_base : 0)) * sizeof(uint32_t);
    box_gpu_cull_readback_t *r = NULL;
    if (!count || !c->bound || !box_gpu_compute_set_pipeline(&c->pipelines, 0)) {
        goto done;
    }

    uint64_t args_offset = size;
    uint32_t args_words = gpu->options.stats_detail && c->args
        ? (uint32_t)ecs_vec_count(&c->arg_data) : 0;
    r = box_gpu_cull_readback(gpu, args_offset + args_words * sizeof(uint32_t));
    if (!r) {
        goto done;
    }

    ecs_vec_clear(&r->records);
    ecs_vec_clear(&r->view_args);
    ecs_vec_clear(&r->shadow_args);
    ecs_vec_set_count_t(NULL, &r->seen, box_gpu_cull_seen_t, seen);
    r->seen_offset = (uint64_t)count * BOX_GPU_CULL_COUNTERS * sizeof(uint32_t);
    if (seen) {
        ecs_os_memcpy_n(ecs_vec_first(&r->seen), ecs_vec_first(&c->seen),
            box_gpu_cull_seen_t, seen);
    }

    r->args_words = 0;
    if (args_words) {
        box_gpu_cull_args_list(c, r);
    }

    for (i = 0; i < count; i ++) {
        const box_gpu_cull_view_t *cv = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, i);
        if (!cv->report) {
            continue;
        }

        box_gpu_cull_record_t *rec = ecs_vec_append_t(
            NULL, &r->records, box_gpu_cull_record_t);
        rec->view = cv->view;
        rec->counter = cv->counter;
        rec->tested = cv->skipped_untested;
        rec->untested = cv->skipped_untested;
        rec->skipped = cv->skipped;
        rec->casters_skipped = 0;
        for (d = cv->first_draw; d < cv->first_draw + cv->draw_count; d ++) {
            rec->tested += (int32_t)ecs_vec_get_t(&c->draws, box_gpu_cull_draw_t, d)->count;
        }

        for (d = 0; d < count; d ++) {
            const box_gpu_cull_view_t *cascade = ecs_vec_get_t(
                &c->views, box_gpu_cull_view_t, d);
            if (cascade->view == cv->view && cascade->slot == cv->slot &&
                cascade->cascade >= 0)
            {
                rec->casters_skipped += cascade->skipped;
            }
        }
    }

    if (!ecs_vec_count(&r->records) && !ecs_vec_count(&r->view_args) &&
        !ecs_vec_count(&r->shadow_args) && !seen)
    {
        goto done;
    }

    uint64_t used = size;
    box_gpu_encoder_copy_buffer(encoder, c->args, (uint64_t)c->counter_base * sizeof(uint32_t),
        r->copy.buffer, 0, r->seen_offset);
    if (size > r->seen_offset) {
        box_gpu_encoder_copy_buffer(encoder, c->args, (uint64_t)c->seen_base * sizeof(uint32_t),
            r->copy.buffer, r->seen_offset, size - r->seen_offset);
    }

    if (args_words && (ecs_vec_count(&r->view_args) || ecs_vec_count(&r->shadow_args))) {
        box_gpu_encoder_copy_buffer(encoder, c->args, 0, r->copy.buffer, args_offset,
            (uint64_t)args_words * sizeof(uint32_t));
        r->args_offset = args_offset;
        r->args_words = args_words;
        used = args_offset + (uint64_t)args_words * sizeof(uint32_t);
    }

    box_gpu_readback_copied(&r->copy, used, c->frame);
done:
    return;
}

/** Record one indirect draw of a mesh over a run of visible slots.
 *
 * The draw binds the page of the mesh pool as the vertex and index buffer, and its arguments
 * find the mesh in it with firstIndex and baseVertex, so the draws of a page bind them once.
 *
 * A mesh with per vertex data binds its vertices at their offset and its data stream in vertex
 * buffer slot 2; a level of detail without data of a batch whose mesh has it does not draw, as
 * its pipeline reads the stream.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param b The batch
 * @param r The record of the batch
 * @param level Level of detail of the mesh, 0 for the mesh of the batch
 * @param page Page of the visible slots
 * @param base First visible entry of the run
 * @param count Entries of the run
 * @param args Index of the draw arguments
 * @param group Bind group index the instance page is bound at
 * @param shading Bind the shading stream of the page too
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether the draw was recorded
 */
static bool box_gpu_cull_draw_mesh(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_batch_t *b,
    const box_gpu_batch_t *r,
    int32_t level,
    uint32_t page,
    uint32_t base,
    uint32_t count,
    uint32_t args,
    uint32_t group,
    bool shading,
    WGPUBindGroup *bound)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_mesh_t *m = level ? r->level_meshes[level] : r->geometry;
    WGPUBindGroup instances = box_gpu_page_group(gpu, r->page, b->instances,
        level ? m : r->mesh, shading);
    bool result = instances && args != UINT32_MAX && (m->data_size || !r->data);
    if (!result) {
        goto done;
    }

    if (pass != c->mesh_pass || !*bound) {
        c->mesh_pass = pass;
        c->mesh_vertices = NULL;
        c->mesh_indices = NULL;
        c->mesh_visible = NULL;
        c->mesh_data = NULL;
    }

    if (instances != *bound) {
        box_gpu_pass_bind_group(pass, group, instances, 0, NULL);
        gpu->pending.instance_binds ++;
        *bound = instances;
    }

    if (c->mesh_vertices != m->buffer || c->mesh_vertex_offset != m->vertex_bind) {
        box_gpu_pass_bind_vertices(pass, 0, m->buffer, m->vertex_bind,
            m->vertex_bind ? m->vertex_size : WGPU_WHOLE_SIZE);
        c->mesh_vertices = m->buffer;
        c->mesh_vertex_offset = m->vertex_bind;
    }

    if (m->data_size && (c->mesh_data != m->buffer || c->mesh_data_offset != m->data_offset)) {
        box_gpu_pass_bind_vertices(pass, 2, m->buffer, m->data_offset, m->data_size);
        gpu->pending.data_binds ++;
        c->mesh_data = m->buffer;
        c->mesh_data_offset = m->data_offset;
    }

    WGPUBuffer visible = ecs_vec_get_t(&c->pages, box_gpu_cull_page_t, (int32_t)page)->visible;
    if (!gpu->first_instance) {
        box_gpu_pass_bind_vertices(pass, 1, visible, (uint64_t)base * sizeof(box_gpu_visible_t),
            (uint64_t)count * sizeof(box_gpu_visible_t));
    } else if (c->mesh_visible != visible) {
        box_gpu_pass_bind_vertices(pass, 1, visible, 0, WGPU_WHOLE_SIZE);
        c->mesh_visible = visible;
    }

    if (c->mesh_indices != m->buffer) {
        box_gpu_pass_bind_indices(pass, m->buffer, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
        c->mesh_indices = m->buffer;
    }

    box_gpu_pass_draw_indexed_indirect(pass, c->args,
        (uint64_t)args * BOX_GPU_DRAW_ARGS * sizeof(uint32_t));
    gpu->pending.placed_draws += b->placed;
done:
    return result;
}

/** Record the draws of the levels of a draw over its visible slots, but those of some levels.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param draw The draw
 * @param group Bind group index the instance page is bound at
 * @param late Whether it draws what the late phase kept
 * @param shading Bind the shading stream of the page too
 * @param pooled Levels it leaves out, bit 0 for a draw without levels
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether a draw was recorded
 */
static bool box_gpu_cull_draw_levels(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    bool late,
    bool shading,
    uint32_t pooled,
    WGPUBindGroup *bound)
{
    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, draw->batch);
    const box_gpu_batch_t *r = box_gpu_batch_at(gpu, draw->batch);
    uint32_t args = late ? draw->late : draw->args;
    uint32_t base = late ? draw->base + draw->count : draw->base;
    bool result = false;
    int32_t l;
    if (!r->ready) {
        goto done;
    }

    if (!draw->levels || args == UINT32_MAX) {
        result = !(pooled & 1u) && box_gpu_cull_draw_mesh(gpu, pass, b, r, 0, draw->page, base,
            draw->count, args, group, shading, bound);
        goto done;
    }

    for (l = draw->first_level; l < draw->levels; l ++) {
        uint32_t count, level = box_gpu_cull_lod_args(draw, l, late, &base, &count);
        if (!(pooled & (1u << l))) {
            result |= box_gpu_cull_draw_mesh(gpu, pass, b, r, l, draw->page, base,
                count, level, group, shading, bound);
        }
    }

done:
    return result;
}

bool box_gpu_cull_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    bool late,
    bool shading,
    WGPUBindGroup *bound)
{
    return box_gpu_cull_draw_levels(gpu, pass, packet, draw, group, late, shading, 0, bound);
}

void box_gpu_draw_state_reset(
    box_gpu_draw_state_t *state)
{
    state->pipeline = NULL;
    state->material = NULL;
    state->kind = 0;
    state->instances = NULL;
}

bool box_gpu_draw_bound(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *draw,
    const box_gpu_draw_bind_t *bind)
{
    int32_t drawn = 0;
    if (bind->material != state->material || bind->kind != state->kind) {
        box_gpu_pass_bind_group(pass, state->material_group, bind->material, 1,
            &bind->kind);
        state->material = bind->material;
        state->kind = bind->kind;
    }

    uint32_t levels = draw->levels ? (1u << draw->levels) - 1u : 1u;
    levels &= ~((1u << (draw->levels ? draw->first_level : 0)) - 1u);
    uint32_t pooled = box_gpu_cull_pool_draw(gpu, pass, packet, state, draw, bind, &drawn);
    if ((levels & ~pooled) && bind->pipeline != state->pipeline) {
        box_gpu_pass_bind_pipeline(pass, bind->pipeline);
        state->pipeline = bind->pipeline;
    }

    bool result = (levels & ~pooled) && box_gpu_cull_draw_levels(gpu, pass, packet, draw,
        state->instance_group, state->late, true, pooled, &state->instances);

    return result || drawn;
}

int32_t box_gpu_draw_run(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    box_gpu_draw_state_t *state,
    box_gpu_draw_resolve_t resolve,
    void *ctx)
{
    int32_t i, result = 0;
    state->serial = box_gpu_draw_serial(gpu);
    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        box_gpu_draw_bind_t bind = { .pools = box_gpu_cull_pooled(d) };
        box_gpu_batch_t *r = box_gpu_batch_at(gpu, d->batch);
        if (bind.pools && !d->skip && box_gpu_draw_resolved(r, (const void*)resolve) &&
            box_gpu_cull_pool_held(gpu, state, d) >= 0)
        {
            continue;
        }

        if (!resolve(gpu, packet, b, ctx, &bind) || !bind.pipeline || d->skip) {
            continue;
        }

        box_gpu_draw_resolved_add(r, (const void*)resolve);

        result += box_gpu_draw_bound(gpu, pass, packet, state, d, &bind);
    }

    return result;
}

WGPUBuffer box_gpu_cull_wire_args(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_cull_view_t *cv)
{
    box_gpu_cull_t *c = gpu->cull;
    WGPUBuffer result = NULL;
    int32_t i;
    if (!cv || !cv->draw_count || !c->args) {
        goto done;
    }

    uint64_t record = BOX_GPU_INDIRECT_ARGS * sizeof(uint32_t);
    result = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Indirect | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)cv->draw_count * record,
        .mappedAtCreation = true
    });
    uint32_t *words = wgpuBufferGetMappedRange(result, 0, (size_t)cv->draw_count * record);
    for (i = 0; i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &c->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        uint32_t *w = &words[i * BOX_GPU_INDIRECT_ARGS];
        ecs_os_memset_n(w, 0, uint32_t, BOX_GPU_INDIRECT_ARGS);
        if (d->args != UINT32_MAX) {
            const uint32_t *a = ecs_vec_get_t(
                &c->arg_data, uint32_t, (int32_t)(d->args * BOX_GPU_DRAW_ARGS));
            w[0] = a[0];
            w[4] = a[4];
        }
    }

    wgpuBufferUnmap(result);
    for (i = 0; i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &c->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        if (d->args != UINT32_MAX && !d->skip) {
            box_gpu_encoder_copy_buffer(encoder, c->args,
                ((uint64_t)d->args * BOX_GPU_DRAW_ARGS + 1) * sizeof(uint32_t), result,
                (uint64_t)i * record + sizeof(uint32_t), sizeof(uint32_t));
        }
    }

done:
    return result;
}

bool box_gpu_cull_draw_wire(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    WGPUBuffer args,
    uint32_t record,
    WGPUBuffer sequence,
    bool shading,
    WGPUBindGroup *bound)
{
    box_gpu_cull_t *c = gpu->cull;
    const box_render_batch_t *b = ecs_vec_get_t(
        &packet->batches, box_render_batch_t, draw->batch);
    box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh);
    WGPUBindGroup instances = !m ? NULL : shading
        ? box_gpu_instance_group_material(gpu, b->instances, m)
        : box_gpu_instance_group(gpu, b->instances, m, false);
    bool result = m && instances && args && sequence && draw->args != UINT32_MAX;
    if (!result) {
        goto done;
    }

    c->mesh_vertices = NULL;
    c->mesh_indices = NULL;
    c->mesh_visible = NULL;
    c->mesh_data = NULL;
    if (instances != *bound) {
        box_gpu_pass_bind_group(pass, group, instances, 0, NULL);
        gpu->pending.instance_binds ++;
        *bound = instances;
    }

    box_gpu_pass_bind_vertices(pass, 0, ecs_vec_get_t(&c->pages,
        box_gpu_cull_page_t, (int32_t)draw->page)->visible,
        gpu->first_instance ? 0 : (uint64_t)draw->base * sizeof(box_gpu_visible_t),
        gpu->first_instance ? WGPU_WHOLE_SIZE :
            (uint64_t)draw->count * sizeof(box_gpu_visible_t));
    box_gpu_pass_bind_indices(
        pass, sequence, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    box_gpu_pass_draw_indexed_indirect(pass, args,
        (uint64_t)record * BOX_GPU_INDIRECT_ARGS * sizeof(uint32_t));
done:
    return result;
}

bool box_gpu_cull_stats_read(
    box_gpu_t *gpu,
    ecs_entity_t view,
    int32_t cascade,
    bool all,
    box_render_cull_stats_t *out)
{
    bool result = false;
    ecs_vec_t args;
    int32_t i, d, l;
    ecs_vec_init_t(NULL, &args, uint32_t, 0);
    ecs_os_memset_t(out, 0, box_render_cull_stats_t);
    if (!gpu || !gpu->cull) {
        goto done;
    }

    box_gpu_cull_t *c = gpu->cull;
    int32_t words = ecs_vec_count(&c->arg_data);
    if (!c->args || !words) {
        goto done;
    }

    ecs_vec_set_count_t(NULL, &args, uint32_t, words);
    uint32_t *counts = ecs_vec_first(&args);
    if (!box_gpu_read(gpu, c->args, 0, (uint32_t)words * sizeof(uint32_t), counts)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&c->views); i ++) {
        const box_gpu_cull_view_t *cv = ecs_vec_get_t(&c->views, box_gpu_cull_view_t, i);
        if (cv->view != view || (!all && cv->cascade != cascade)) {
            continue;
        }

        result = true;
        if (cv->cascade < 0 || !all) {
            out->tested += cv->skipped_untested;
            out->skipped += cv->skipped;
        } else {
            out->casters_tested += cv->skipped_untested;
            out->casters_skipped += cv->skipped;
        }

        for (d = cv->first_draw; d < cv->first_draw + cv->draw_count; d ++) {
            const box_gpu_cull_draw_t *draw = ecs_vec_get_t(
                &c->draws, box_gpu_cull_draw_t, d);
            if (draw->args == UINT32_MAX) {
                continue;
            }

            int32_t kept = (int32_t)counts[draw->args * BOX_GPU_DRAW_ARGS + 1];
            bool own = cv->cascade < 0 || !all;
            int64_t *indices = own ? &out->indices : &out->casters_indices;
            int32_t *levels = own ? out->levels : out->casters_levels;
            if (own) {
                out->tested += (int32_t)draw->count;
                out->visible += kept;
            } else {
                out->casters_tested += (int32_t)draw->count;
                out->casters_visible += kept;
            }

            if (!draw->levels) {
                levels[0] += kept;
                *indices += (int64_t)kept * counts[draw->args * BOX_GPU_DRAW_ARGS];
                continue;
            }

            for (l = 0; l < draw->levels; l ++) {
                uint32_t base, entries, at = box_gpu_cull_lod_args(draw, l, false, &base,
                    &entries) * BOX_GPU_DRAW_ARGS;
                levels[l] += (int32_t)counts[at + 1];
                *indices += (int64_t)counts[at + 1] * counts[at];
            }
        }
    }

done:
    ecs_vec_fini_t(NULL, &args, uint32_t);

    return result;
}

bool box_render_gpu_cull_stats(
    ecs_world_t *world,
    ecs_entity_t view,
    box_render_cull_stats_t *out)
{
    return box_gpu_cull_stats_read(box_gpu_inspect(world, "box_render_gpu_cull_stats"), view, -1,
        true, out);
}

bool box_render_gpu_cull_status(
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
    box_gpu_cull_t *c = gpu->cull;
    int32_t count = c ? ecs_vec_count(&c->status) : 0;
    if (count) {
        ecs_vec_set_count_t(NULL, out, box_render_cull_status_t, count);
        ecs_os_memcpy_n(ecs_vec_first(out), ecs_vec_first(&c->status),
            box_render_cull_status_t, count);
        ecs_vec_clear(&c->status);
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

#else

bool box_render_gpu_cull_status(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    ecs_vec_clear(out);

    return false;
}

bool box_render_gpu_cull_stats(
    ecs_world_t *world,
    ecs_entity_t view,
    box_render_cull_stats_t *out)
{
    (void)world;
    (void)view;
    ecs_os_memset_t(out, 0, box_render_cull_stats_t);

    return false;
}

#endif
