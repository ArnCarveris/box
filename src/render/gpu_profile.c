/**
 * @file render/gpu_profile.c
 * @brief GPU time of the passes of the webgpu backend, measured with timestamp queries while
 * box_render_gpu_options_t.timing is on or the BOX_GPU_PROFILE environment variable is set. It is
 * the only timer of the passes: the cull, atmosphere and grass passes name the stats their GPU
 * time adds to with box_gpu_profile_sum, and only those are timed while just the detailed stats
 * (box_render_gpu_options_t.stats_detail) are on.
 *
 * The passes of a tiled GPU overlap: a pass begins while the fragments of the one before it
 * still run. A pass counts the time from where the passes before it ended to where it ends, so
 * the times of a frame add up to the time the GPU worked on it.
 *
 * The passes of a frame write their timestamps into the queries of a slot of a ring, or into
 * queries of their own, which the slot borrows. Its own and the borrowed queries are copied into
 * the readback of the slot at the end of the next frame, then it is mapped.
 */

#include "gpu.h"
#include "gpu_terrain.h"
#include <stdlib.h>
#include <string.h>

#ifdef BOX_RENDER_WGPU

/** Passes a frame measures at most */
#define BOX_GPU_PROFILE_PASSES (1024)

/** Labels the profile tells apart at most */
#define BOX_GPU_PROFILE_LABELS (BOX_RENDER_GPU_TIMING_LABELS)

/** Frames each logged mean covers */
#define BOX_GPU_PROFILE_FRAMES (120)

/** Alignment of the destination offset of a query resolve */
#define BOX_GPU_PROFILE_ALIGN (256)

/** Nanoseconds above which a pass adds nothing to its sum, a stale timestamp */
#define BOX_GPU_PROFILE_MEASURE_MAX (1e9)

/** Bytes of the timestamps of the passes of a slot */
#define BOX_GPU_PROFILE_SLOT_BYTES (2 * BOX_GPU_PROFILE_PASSES * sizeof(uint64_t))

/** A slot of the ring: the passes of one frame */
typedef struct box_gpu_profile_slot_t {
    box_gpu_readback_t copy;    /**< Copy of its resolved timestamps, with the frame of the
                                 *   packet the passes rendered */
    int32_t passes, overflow;             /**< Passes that wrote timestamps */
    const char *labels[BOX_GPU_PROFILE_PASSES]; /**< Label of each pass */
    WGPUQuerySet borrowed[BOX_GPU_PROFILE_PASSES]; /**< Query set of a pass that writes its own
                                 *   timestamps, NULL for a pass that writes into the slot */
    uint32_t begin[BOX_GPU_PROFILE_PASSES]; /**< Query of the start of a borrowed pass */
    uint32_t end[BOX_GPU_PROFILE_PASSES]; /**< Query of the end of a borrowed pass */
    int64_t *ns[BOX_GPU_PROFILE_PASSES]; /**< Stat the GPU time of a pass adds to, or NULL */
    int64_t *timed[BOX_GPU_PROFILE_PASSES]; /**< Stat counting the passes ns holds */
} box_gpu_profile_slot_t;

/** A timed pass of a mapped slot */
typedef struct box_gpu_profile_pass_t {
    uint64_t begin;             /**< Timestamp of its start */
    uint64_t end;               /**< Timestamp of its end */
    const char *label;          /**< Its label */
} box_gpu_profile_pass_t;

/** The profile of a backend */
typedef struct box_gpu_profile_t {
    WGPUQuerySet queries[BOX_GPU_PROFILE_SLOTS]; /**< Two queries per pass per slot */
    WGPUBuffer resolve;         /**< Resolved timestamps of every slot */
    WGPUBuffer borrowed;        /**< Resolved borrowed timestamps of a frame, one per
                                 *   BOX_GPU_PROFILE_ALIGN bytes */
    box_gpu_profile_slot_t slots[BOX_GPU_PROFILE_SLOTS]; /**< The ring */
    int32_t current;            /**< Slot the frame being rendered records into, -1 for none */
    int64_t *next_ns;           /**< Stat the next pass adds its GPU time to, or NULL */
    int64_t *next_timed;        /**< Stat counting the passes next_ns holds */
    bool on;                    /**< Passes of the frame being rendered are timed */
    bool stats;                 /**< The passes that add to a stat (box_gpu_profile_sum) are
                                 *   timed, for the detailed stats */
    bool log;                   /**< BOX_GPU_PROFILE is set, the means are logged */
    const char *labels[BOX_GPU_PROFILE_LABELS]; /**< Labels logged so far */
    double sums[BOX_GPU_PROFILE_LABELS]; /**< Milliseconds of each label since the last log */
    int32_t counts[BOX_GPU_PROFILE_LABELS]; /**< Passes of each label since the last log */
    double busy_ms;             /**< Milliseconds the GPU worked in the frames since the last log */
    double span_ms;             /**< Milliseconds from the first to the last timestamp of the
                                 *   frames since the last log */
    int32_t frames;             /**< Frames read since the last log */
} box_gpu_profile_t;

/** Create the profile of a backend when the timing or BOX_GPU_PROFILE needs it and the device
 * has timestamp queries.
 *
 * @param gpu The backend
 * @param on The timing is on
 * @return The profile, NULL when there is none
 */
static box_gpu_profile_t* box_gpu_profile_get(
    box_gpu_t *gpu,
    bool on)
{
    box_gpu_profile_t *p = gpu->profile;
    bool log = gpu->profile_log;
    int32_t i;
    if (p || (!on && !log) || !gpu->timestamps || !gpu->device) {
        goto done;
    }

    p = ecs_os_calloc_t(box_gpu_profile_t);
    p->resolve = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc,
        .size = BOX_GPU_PROFILE_SLOT_BYTES * BOX_GPU_PROFILE_SLOTS
    });
    p->borrowed = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc,
        .size = 2 * BOX_GPU_PROFILE_PASSES * BOX_GPU_PROFILE_ALIGN
    });
    for (i = 0; i < BOX_GPU_PROFILE_SLOTS; i ++) {
        p->queries[i] = wgpuDeviceCreateQuerySet(gpu->device, &(WGPUQuerySetDescriptor){
            .type = WGPUQueryType_Timestamp,
            .count = 2 * BOX_GPU_PROFILE_PASSES
        });
        box_gpu_readback_reserve(gpu, &p->slots[i].copy, BOX_GPU_PROFILE_SLOT_BYTES);
    }

    p->current = -1;
    p->log = log;
    gpu->profile = p;
    if (log) {
        ecs_trace("gpu profile: measuring the passes, logged every %d frames",
            BOX_GPU_PROFILE_FRAMES);
    }

done:
    return p;
}

/** Get the slot the passes of the frame being rendered record into, taking a free one for the
 * first pass of the frame.
 *
 * @param p The profile
 * @return The slot, NULL when the profile does not time the next pass, every slot is in use or
 * the slot is full
 */
static box_gpu_profile_slot_t* box_gpu_profile_slot(
    box_gpu_profile_t *p)
{
    box_gpu_profile_slot_t *result = NULL;
    int32_t i;
    if (!p || (!p->on && !(p->stats && p->next_ns))) {
        goto done;
    }

    for (i = 0; p->current < 0 && i < BOX_GPU_PROFILE_SLOTS; i ++) {
        if (p->slots[i].copy.state == BOX_GPU_READBACK_FREE) {
            p->current = i;
            p->slots[i].copy.state = BOX_GPU_READBACK_RECORDING;
            p->slots[i].passes = 0;
            p->slots[i].overflow = false;
        }
    }

    if (p->current >= 0 && p->slots[p->current].passes < BOX_GPU_PROFILE_PASSES) {
        result = &p->slots[p->current];
    } else if (p->current >= 0) {
        p->slots[p->current].overflow = true;
    }

done:
    return result;
}

/** Add a pass to the slot of the frame being rendered, with the stats box_gpu_profile_sum named
 * for it.
 *
 * @param p The profile
 * @param s The slot
 * @param label Label of the pass
 * @param borrowed Query set of a pass that writes its own timestamps, NULL for none
 * @param begin Query of its start in borrowed
 * @param end Query of its end in borrowed
 */
static void box_gpu_profile_add(
    box_gpu_profile_t *p,
    box_gpu_profile_slot_t *s,
    const char *label,
    WGPUQuerySet borrowed,
    uint32_t begin,
    uint32_t end)
{
    s->borrowed[s->passes] = borrowed;
    s->begin[s->passes] = begin;
    s->end[s->passes] = end;
    s->ns[s->passes] = p->next_ns;
    s->timed[s->passes] = p->next_timed;
    s->labels[s->passes ++] = label ? label : "other";
}

void box_gpu_profile_sum(
    box_gpu_t *gpu,
    int64_t *ns,
    int64_t *timed)
{
    box_gpu_profile_t *p = gpu->profile;
    if (p) {
        p->next_ns = ns;
        p->next_timed = timed;
    }
}

const WGPUPassTimestampWrites* box_gpu_profile_writes(
    box_gpu_t *gpu,
    const char *label,
    WGPUPassTimestampWrites *out)
{
    box_gpu_profile_t *p = gpu->profile;
    box_gpu_profile_slot_t *s = box_gpu_profile_slot(p);
    const WGPUPassTimestampWrites *result = NULL;
    if (!s) {
        goto done;
    }

    uint32_t query = (uint32_t)s->passes * 2u;
    box_gpu_profile_add(p, s, label, NULL, 0, 0);
    *out = (WGPUPassTimestampWrites){
        .querySet = p->queries[p->current],
        .beginningOfPassWriteIndex = query,
        .endOfPassWriteIndex = query + 1u
    };
    result = out;
done:
    if (p) {
        p->next_ns = NULL;
        p->next_timed = NULL;
    }

    return result;
}

void box_gpu_profile_borrow(
    box_gpu_t *gpu,
    const char *label,
    const WGPUPassTimestampWrites *writes)
{
    box_gpu_profile_t *p = gpu->profile;
    box_gpu_profile_slot_t *s = box_gpu_profile_slot(p);
    if (!s || !writes || !writes->querySet ||
        writes->beginningOfPassWriteIndex == WGPU_QUERY_SET_INDEX_UNDEFINED ||
        writes->endOfPassWriteIndex == WGPU_QUERY_SET_INDEX_UNDEFINED)
    {
        goto done;
    }

    box_gpu_profile_add(p, s, label, writes->querySet, writes->beginningOfPassWriteIndex,
        writes->endOfPassWriteIndex);
done:
    if (p) {
        p->next_ns = NULL;
        p->next_timed = NULL;
    }

    return;
}

WGPURenderPassEncoder box_gpu_render_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const WGPURenderPassDescriptor *desc,
    const char *label)
{
    WGPURenderPassDescriptor d = *desc;
    WGPURenderPassColorAttachment colors[BOX_GPU_COLOR_ATTACHMENTS];
    WGPUPassTimestampWrites writes;
    box_gpu_target_clear_load(gpu, &d, colors);
    if (d.timestampWrites) {
        box_gpu_profile_borrow(gpu, label, d.timestampWrites);
    } else {
        d.timestampWrites = box_gpu_profile_writes(gpu, label, &writes);
    }

    return box_gpu_render_pass_begin(encoder, &d);
}

void box_gpu_fullscreen_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_fullscreen_t *pass)
{
    WGPURenderPassColorAttachment attachment = {
        .view = pass->view,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = pass->load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder rp = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, pass->label);
    box_gpu_pass_bind_pipeline(rp, pass->pipeline);
    box_gpu_pass_bind_group(rp, 0, pass->group, 0, NULL);
    if (pass->constant) {
        wgpuRenderPassEncoderSetBlendConstant(rp, pass->constant);
    }

    uint32_t vertices = pass->quads ? 6 * pass->quads : 3;
    box_gpu_pass_draw(rp, vertices, 1, 0, 0);
    if (pass->overlay) {
        box_gpu_pass_bind_pipeline(rp, pass->overlay);
        box_gpu_pass_draw(rp, vertices, 1, 0, 0);
    }

    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
}
WGPUComputePassEncoder box_gpu_compute_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const WGPUPassTimestampWrites *writes,
    const char *label)
{
    WGPUPassTimestampWrites own;
    ecs_assert(!writes || writes->querySet, ECS_INVALID_PARAMETER,
        "timestamp writes without a query set");
    ecs_assert(!writes ||
        writes->beginningOfPassWriteIndex < wgpuQuerySetGetCount(writes->querySet),
        ECS_INVALID_PARAMETER, "timestamp beginning index out of range of its query set");
    ecs_assert(!writes ||
        writes->endOfPassWriteIndex < wgpuQuerySetGetCount(writes->querySet),
        ECS_INVALID_PARAMETER, "timestamp end index out of range of its query set");

    if (writes) {
        box_gpu_profile_borrow(gpu, label, writes);
    } else {
        writes = box_gpu_profile_writes(gpu, label, &own);
    }

    return box_gpu_compute_pass_begin(encoder,
        &(WGPUComputePassDescriptor){ .timestampWrites = writes });
}

/** Compare two timed passes by their start, for qsort.
 *
 * @param a The first pass
 * @param b The second pass
 * @return Negative when a starts first, positive when b does, 0 when they start together
 */
static int box_gpu_profile_cmp(
    const void *a,
    const void *b)
{
    uint64_t x = ((const box_gpu_profile_pass_t*)a)->begin;
    uint64_t y = ((const box_gpu_profile_pass_t*)b)->begin;

    return (x > y) - (x < y);
}

/** Add the milliseconds of a pass to the label of a timing.
 *
 * @param t The timing
 * @param label The label of the pass
 * @param ms The milliseconds the pass added
 */
static void box_gpu_profile_label(
    box_render_gpu_timing_t *t,
    const char *label,
    double ms)
{
    int32_t l;
    for (l = 0; l < t->labels && strcmp(t->label[l], label); l ++) { }
    if (l == t->labels && l < BOX_RENDER_GPU_TIMING_LABELS) {
        t->label[l] = label;
        t->labels ++;
    }

    if (l < t->labels) {
        t->label_ms[l] += ms;
    } else {
        t->incomplete = true;
    }
}

/** Compute the timing of a mapped slot: its passes in the order they started, each counting
 * from where the passes before it ended. The whole time of each pass adds to the stat
 * box_gpu_profile_sum named for it.
 *
 * @param gpu The backend
 * @param s The slot
 * @param stamps Its mapped timestamps
 * @param t Receives the timing
 */
static void box_gpu_profile_timing(
    box_gpu_t *gpu,
    const box_gpu_profile_slot_t *s,
    const uint64_t *stamps,
    box_render_gpu_timing_t *t)
{
    double period = box_gpu_timestamp_period(gpu) * 1e-6;
    box_gpu_profile_pass_t passes[BOX_GPU_PROFILE_PASSES];
    uint64_t first = UINT64_MAX, last = 0;
    int32_t i, count = 0;
    ecs_os_memset_t(t, 0, box_render_gpu_timing_t);
    t->frame = s->copy.frame;
    for (i = 0; i < s->passes; i ++) {
        if (stamps[2 * i] && stamps[2 * i + 1] >= stamps[2 * i]) {
            double ns = (double)(stamps[2 * i + 1] - stamps[2 * i]) * period * 1e6;
            passes[count ++] = (box_gpu_profile_pass_t){
                stamps[2 * i], stamps[2 * i + 1], s->labels[i] };
            if (s->ns[i] && stamps[2 * i + 1] > stamps[2 * i] &&
                ns < BOX_GPU_PROFILE_MEASURE_MAX)
            {
                *s->ns[i] += (int64_t)ns;
                (*s->timed[i]) ++;
            }
        }
    }

    qsort(passes, (size_t)count, sizeof(box_gpu_profile_pass_t), box_gpu_profile_cmp);
    for (i = 0; i < count; i ++) {
        uint64_t begin = passes[i].begin > last ? passes[i].begin : last;
        double ms = passes[i].end > begin ? (double)(passes[i].end - begin) * period : 0;
        first = passes[i].begin < first ? passes[i].begin : first;
        last = passes[i].end > last ? passes[i].end : last;
        t->busy_ms += ms;
        box_gpu_profile_label(t, passes[i].label, ms);
    }

    t->incomplete |= s->overflow || count != s->passes;
    t->passes = count;
    t->span_ms = last > first ? (double)(last - first) * period : 0;
}

/** Add a timing to the sums of the log, and log the means every BOX_GPU_PROFILE_FRAMES frames.
 *
 * @param p The profile
 * @param t The timing
 */
static void box_gpu_profile_log(
    box_gpu_profile_t *p,
    const box_render_gpu_timing_t *t)
{
    int32_t i, l;
    for (i = 0; i < t->labels; i ++) {
        for (l = 0; l < BOX_GPU_PROFILE_LABELS && p->labels[l] &&
            strcmp(p->labels[l], t->label[i]); l ++) { }
        if (l < BOX_GPU_PROFILE_LABELS) {
            p->labels[l] = t->label[i];
            p->sums[l] += t->label_ms[i];
            p->counts[l] ++;
        }
    }

    p->busy_ms += t->busy_ms;
    p->span_ms += t->span_ms;
    p->frames ++;
    if (p->frames < BOX_GPU_PROFILE_FRAMES) {
        goto done;
    }

    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    ecs_strbuf_append(&buf, "gpu profile over %d frames: frame span %.2f ms, busy %.2f ms",
        p->frames, p->span_ms / p->frames, p->busy_ms / p->frames);
    for (l = 0; l < BOX_GPU_PROFILE_LABELS && p->labels[l]; l ++) {
        ecs_strbuf_append(&buf, "\n  %-24s %6.3f ms in %d frames",
            p->labels[l], p->sums[l] / p->frames, p->counts[l]);
        p->sums[l] = 0;
        p->counts[l] = 0;
    }

    char *str = ecs_strbuf_get(&buf);
    ecs_trace("%s", str);
    ecs_os_free(str);
    p->busy_ms = 0;
    p->span_ms = 0;
    p->frames = 0;
done:
    return;
}

/** Read the mapped slots: publish their timings while the timing is on and log them with
 * BOX_GPU_PROFILE, then free them.
 *
 * @param gpu The backend
 * @param p The profile
 * @param on The timing is on
 */
static void box_gpu_profile_read(
    box_gpu_t *gpu,
    box_gpu_profile_t *p,
    bool on)
{
    box_render_gpu_timing_t t;
    int32_t i;
    for (i = 0; i < BOX_GPU_PROFILE_SLOTS; i ++) {
        box_gpu_profile_slot_t *s = &p->slots[i];
        const uint64_t *stamps = box_gpu_readback_poll(gpu, &s->copy);
        if (!stamps) {
            continue;
        }

        box_gpu_profile_timing(gpu, s, stamps, &t);
        if (gpu->terrain) {
            t.terrain = gpu->terrain->history[i];
        }

        if (gpu->terrain && !t.incomplete && t.busy_ms > 0) {
            box_terrain_plan_t *plan = &gpu->terrain->plan;
            double controls = 0, pages = 0;
            for (int32_t j = 0; j < t.labels; j ++) {
                const char *label = t.label[j];
                if (!strcmp(label, "terrain stack") || !strcmp(label, "terrain pins") ||
                    !strcmp(label, "terrain palette") || !strcmp(label, "terrain weights"))
                {
                    controls += t.label_ms[j];
                } else if (!strncmp(label, "terrain cache", 13)) {
                    pages += t.label_ms[j];
                }
            }

            plan->gpu_base = box_terrain_estimate(plan->gpu_base, t.busy_ms - controls - pages);
            if (controls && t.terrain.units) {
                plan->gpu_rate = box_terrain_estimate(plan->gpu_rate, controls / t.terrain.units);
            }
        }

        box_gpu_readback_free(&s->copy);
        if (p->log) {
            box_gpu_profile_log(p, &t);
        }

        ecs_os_mutex_lock(gpu->lock);
        if (on && ecs_vec_count(&gpu->timings) < BOX_RENDER_GPU_TIMING_KEEP) {
            ecs_vec_append_t(NULL, &gpu->timings, box_render_gpu_timing_t)[0] = t;
        }

        ecs_os_mutex_unlock(gpu->lock);
    }
}

/** Copy the borrowed timestamps of a slot into its readback, one per BOX_GPU_PROFILE_ALIGN
 * bytes, when its own are resolved.
 *
 * @param p The profile
 * @param s The slot
 * @param encoder The encoder of the copies
 */
static void box_gpu_profile_borrowed(
    box_gpu_profile_t *p,
    box_gpu_profile_slot_t *s,
    WGPUCommandEncoder encoder)
{
    uint64_t pair = 2 * sizeof(uint64_t);
    int32_t i, q;
    for (i = 0; i < s->passes; i ++) {
        uint32_t queries[2] = { s->begin[i], s->end[i] };
        for (q = 0; s->borrowed[i] && q < 2; q ++) {
            uint64_t at = (uint64_t)(2 * i + q) * BOX_GPU_PROFILE_ALIGN;
            box_gpu_encoder_resolve_queries(encoder, s->borrowed[i], queries[q], 1,
                p->borrowed, at);
            box_gpu_encoder_copy_buffer(encoder, p->borrowed, at, s->copy.buffer,
                (uint64_t)i * pair + (uint64_t)q * sizeof(uint64_t), sizeof(uint64_t));
        }
    }
}

/** Resolve the timestamps of the passes of a slot that wrote into its own queries and copy them
 * into its readback with the borrowed ones, a packet after its frame.
 *
 * Metal writes the timestamps of a pass when the pass completed, which a resolve in the same or
 * the next command buffer does not wait for, so the resolve waits for one more packet.
 *
 * @param p The profile
 * @param slot Index of the slot
 * @param encoder The encoder of the copies
 */
static void box_gpu_profile_resolve(
    box_gpu_profile_t *p,
    int32_t slot,
    WGPUCommandEncoder encoder)
{
    box_gpu_profile_slot_t *s = &p->slots[slot];
    uint64_t offset = (uint64_t)slot * BOX_GPU_PROFILE_SLOT_BYTES;
    uint64_t pair = 2 * sizeof(uint64_t);
    int32_t i, run;
    box_gpu_encoder_resolve_queries(encoder, p->queries[slot],
        0, (uint32_t)s->passes * 2u,
        p->resolve, offset);
    for (i = 0; i < s->passes; i = run) {
        for (run = i; run < s->passes && !s->borrowed[run]; run ++) { }
        if (run > i) {
            box_gpu_encoder_copy_buffer(encoder, p->resolve, offset + (uint64_t)i * pair,
                s->copy.buffer, (uint64_t)i * pair, (uint64_t)(run - i) * pair);
        } else {
            run ++;
        }
    }

    box_gpu_profile_borrowed(p, s, encoder);
}

void box_gpu_profile_frame(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    bool on = gpu->options.timing;
    bool stats = gpu->options.stats_detail;
    bool terrain = packet->spread && ecs_vec_count(&packet->terrain_heights);
    box_gpu_profile_t *p = box_gpu_profile_get(gpu, on || stats || terrain);
    WGPUCommandEncoder encoder = NULL;
    int32_t i;
    if (!p) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_PROFILE_SLOTS; i ++) {
        if (p->slots[i].copy.state == BOX_GPU_READBACK_WRITTEN) {
            encoder = encoder ? encoder : wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
            box_gpu_profile_resolve(p, i, encoder);
            box_gpu_readback_copied(&p->slots[i].copy, BOX_GPU_PROFILE_SLOT_BYTES,
                p->slots[i].copy.frame);
        }
    }

    if (p->current >= 0) {
        box_gpu_profile_slot_t *s = &p->slots[p->current];
        s->copy.state = s->passes ? BOX_GPU_READBACK_WRITTEN : BOX_GPU_READBACK_FREE;
        if (gpu->terrain) {
            box_terrain_work_t *w = &gpu->terrain->history[p->current];
            *w = gpu->terrain->plan.work;
            w->pages = (int32_t)gpu->gauge.terrain_cache_baked;
        }

        s->copy.frame = packet->frame;
        p->current = -1;
    }

    if (encoder) {
        box_gpu_submit(gpu, encoder);
    }

    for (i = 0; i < BOX_GPU_PROFILE_SLOTS; i ++) {
        if (p->slots[i].copy.state == BOX_GPU_READBACK_COPIED) {
            box_gpu_readback_poll(gpu, &p->slots[i].copy);
        }
    }

    wgpuDevicePoll(gpu->device, false, NULL);
    box_gpu_profile_read(gpu, p, on);
    p->on = on || terrain || p->log;
    p->stats = stats;
done:
    return;
}

bool box_gpu_profile_timed(
    box_gpu_t *gpu)
{
    return gpu->profile && (gpu->profile->on || gpu->profile->stats);
}

void box_gpu_profile_fini(
    box_gpu_t *gpu)
{
    box_gpu_profile_t *p = gpu->profile;
    int32_t i;
    if (!p) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_PROFILE_SLOTS; i ++) {
        wgpuQuerySetRelease(p->queries[i]);
        box_gpu_readback_fini(&p->slots[i].copy);
    }

    wgpuBufferRelease(p->borrowed);
    wgpuBufferRelease(p->resolve);
    ecs_os_free(p);
    gpu->profile = NULL;
done:
    return;
}

#endif
