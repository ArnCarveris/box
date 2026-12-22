/**
 * @file render/gpu_bundle.c
 * @brief Draw captures and the render bundles they keep (gpu_bundle.h).
 *
 * A bundle holds a reference to every pipeline, group and buffer its commands name, so an
 * object it names stays alive and no other object takes its handle while the bundle is kept:
 * equal commands are the same commands.
 */

#include "gpu.h"
#include "gpu_bundle.h"

#ifdef BOX_RENDER_WGPU

/** Frames a bundle no capture executed is kept for */
#define BOX_GPU_BUNDLE_KEEP (8)

/** Bundles of one key at most, for passes that alternate between a few sets of draws */
#define BOX_GPU_BUNDLE_VARIANTS (4)

/** A bundle of the commands of a capture */
typedef struct box_gpu_bundle_t {
    uint64_t key;                   /**< Key of the captures it is for */
    ecs_vec_t cmds;                 /**< box_gpu_capture_cmd_t, its commands */
    WGPURenderBundle bundle;        /**< The bundle */
    box_render_gpu_api_t counts;    /**< What recording it counted, added again for each
                                     *   execution */
    int64_t used;                   /**< Frame it was executed last */
} box_gpu_bundle_t;

/** The bind groups bound to the render pass the counted wrappers bound a group to last */
typedef struct box_gpu_capture_binds_t {
    WGPURenderPassEncoder pass;     /**< The pass, NULL for none */
    WGPUBindGroup groups[BOX_GPU_LAYOUT_GROUPS]; /**< Group at each index, NULL for none */
    uint32_t counts[BOX_GPU_LAYOUT_GROUPS]; /**< Dynamic offsets of each */
    uint32_t offsets[BOX_GPU_LAYOUT_GROUPS][BOX_GPU_LAYOUT_OFFSETS]; /**< The offsets */
} box_gpu_capture_binds_t;

/** The bundles of a backend and its open capture */
typedef struct box_gpu_bundles_t {
    ecs_vec_t bundles;              /**< box_gpu_bundle_t */
    ecs_vec_t cmds;                 /**< box_gpu_capture_cmd_t of the open capture */
    box_gpu_capture_desc_t desc;    /**< Key and formats of the open capture */
    WGPURenderPassEncoder pass;     /**< Pass of the open capture, NULL for none */
    int64_t frame;                  /**< Frames counted by box_gpu_bundles_frame */
} box_gpu_bundles_t;

BOX_GPU_THREAD_LOCAL WGPURenderPassEncoder box_gpu_capture_pass;

/** The bundles whose capture is open on this thread */
static BOX_GPU_THREAD_LOCAL box_gpu_bundles_t *box_gpu_capture_open;

/** The bind groups of the pass bound to last on this thread */
static BOX_GPU_THREAD_LOCAL box_gpu_capture_binds_t box_gpu_capture_binds;

void box_gpu_capture_add(
    const box_gpu_capture_cmd_t *cmd)
{
    *ecs_vec_append_t(NULL, &box_gpu_capture_open->cmds, box_gpu_capture_cmd_t) = *cmd;
}

void box_gpu_capture_pass_begin(
    WGPURenderPassEncoder pass)
{
    ecs_os_memset_t(&box_gpu_capture_binds, 0, box_gpu_capture_binds_t);
    box_gpu_capture_binds.pass = pass;
}

void box_gpu_capture_bound(
    WGPURenderPassEncoder pass,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    uint32_t const * offsets)
{
    box_gpu_capture_binds_t *b = &box_gpu_capture_binds;
    box_gpu_capture_cmd_t cmd = { .op = BOX_GPU_CAPTURE_GROUP, .index = index, .object = group,
        .size = count };
    count = count < BOX_GPU_LAYOUT_OFFSETS ? count : BOX_GPU_LAYOUT_OFFSETS;
    if (count) {
        ecs_os_memcpy_n(cmd.words, offsets, uint32_t, (int32_t)count);
    }

    if (b->pass != pass) {
        ecs_os_memset_t(b, 0, box_gpu_capture_binds_t);
        b->pass = pass;
    }

    if (index < BOX_GPU_LAYOUT_GROUPS) {
        b->groups[index] = group;
        b->counts[index] = (uint32_t)count;
        ecs_os_memcpy_n(b->offsets[index], cmd.words, uint32_t, BOX_GPU_LAYOUT_OFFSETS);
    }

    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&cmd);
    }
}

/** Record commands of a capture into a render pass or a render bundle.
 *
 * @param kind BOX_GPU_BIND_RENDER or BOX_GPU_BIND_BUNDLE
 * @param encoder The pass or the bundle encoder
 * @param cmds The commands
 * @param count Commands
 */
static void box_gpu_capture_replay(
    box_gpu_bind_kind_t kind,
    void *encoder,
    const box_gpu_capture_cmd_t *cmds,
    int32_t count)
{
    bool bundle = kind == BOX_GPU_BIND_BUNDLE;
    int32_t i;
    for (i = 0; i < count; i ++) {
        const box_gpu_capture_cmd_t *c = &cmds[i];
        WGPUBuffer buffer = (WGPUBuffer)(uintptr_t)c->object;
        switch (c->op) {
        case BOX_GPU_CAPTURE_PIPELINE:
            box_gpu_bind_pipeline(kind, encoder, (void*)(uintptr_t)c->object);
            break;
        case BOX_GPU_CAPTURE_GROUP:
            box_gpu_bind_group(kind, encoder, c->index, (WGPUBindGroup)(uintptr_t)c->object,
                (size_t)c->size, c->words);
            break;
        case BOX_GPU_CAPTURE_VERTICES:
            if (bundle) {
                box_gpu_bundle_bind_vertices(encoder, c->index, buffer, c->offset, c->size);
            } else {
                box_gpu_pass_bind_vertices(encoder, c->index, buffer, c->offset, c->size);
            }

            break;
        case BOX_GPU_CAPTURE_INDICES:
            if (bundle) {
                box_gpu_bundle_bind_indices(encoder, buffer, (WGPUIndexFormat)c->index,
                    c->offset, c->size);
            } else {
                box_gpu_pass_bind_indices(encoder, buffer, (WGPUIndexFormat)c->index,
                    c->offset, c->size);
            }

            break;
        case BOX_GPU_CAPTURE_DRAW:
            if (bundle) {
                box_gpu_bundle_draw(encoder, c->words[0], c->words[1], c->words[2],
                    c->words[3]);
            } else {
                box_gpu_pass_draw(encoder, c->words[0], c->words[1], c->words[2], c->words[3]);
            }

            break;
        case BOX_GPU_CAPTURE_DRAW_INDEXED:
            if (bundle) {
                box_gpu_bundle_draw_indexed(encoder, c->words[0], c->words[1], c->words[2],
                    (int32_t)c->words[3], (uint32_t)c->offset);
            } else {
                box_gpu_pass_draw_indexed(encoder, c->words[0], c->words[1], c->words[2],
                    (int32_t)c->words[3], (uint32_t)c->offset);
            }

            break;
        case BOX_GPU_CAPTURE_DRAW_INDIRECT:
            if (bundle) {
                box_gpu_bundle_draw_indirect(encoder, buffer, c->offset);
            } else {
                box_gpu_pass_draw_indirect(encoder, buffer, c->offset);
            }

            break;
        default:
            if (bundle) {
                box_gpu_bundle_draw_indexed_indirect(encoder, buffer, c->offset);
            } else {
                box_gpu_pass_draw_indexed_indirect(encoder, buffer, c->offset);
            }

            break;
        }
    }
}

/** Add or drop a reference to each object the commands of a bundle name.
 *
 * @param b The bundle
 * @param add Whether to add references, else they are released
 */
static void box_gpu_bundle_hold(
    box_gpu_bundle_t *b,
    bool add)
{
    const box_gpu_capture_cmd_t *cmds = ecs_vec_first(&b->cmds);
    int32_t i, count = ecs_vec_count(&b->cmds);
    for (i = 0; i < count; i ++) {
        void *object = (void*)(uintptr_t)cmds[i].object;
        if (!object) {
            continue;
        }

        if (cmds[i].op == BOX_GPU_CAPTURE_PIPELINE) {
            if (add) {
                wgpuRenderPipelineAddRef(object);
            } else {
                wgpuRenderPipelineRelease(object);
            }
        } else if (cmds[i].op == BOX_GPU_CAPTURE_GROUP) {
            if (add) {
                wgpuBindGroupAddRef(object);
            } else {
                wgpuBindGroupRelease(object);
            }
        } else if (add) {
            wgpuBufferAddRef(object);
        } else {
            wgpuBufferRelease(object);
        }
    }
}

/** Release a bundle, the references it holds and its commands.
 *
 * @param b The bundle
 */
static void box_gpu_bundle_free(
    box_gpu_bundle_t *b)
{
    if (b->bundle) {
        box_gpu_bundle_hold(b, false);
        BOX_GPU_RELEASE(b->bundle, wgpuRenderBundleRelease);
    }

    ecs_vec_fini_t(NULL, &b->cmds, box_gpu_capture_cmd_t);
}

/** Remove a bundle from the bundles of a backend.
 *
 * @param s The bundles
 * @param index Index of the bundle
 */
static void box_gpu_bundle_remove(
    box_gpu_bundles_t *s,
    int32_t index)
{
    box_gpu_bundle_free(ecs_vec_get_t(&s->bundles, box_gpu_bundle_t, index));
    ecs_vec_remove_t(&s->bundles, box_gpu_bundle_t, index);
}

/** Find the bundle of the commands of the open capture.
 *
 * @param s The bundles
 * @return The bundle, NULL for none
 */
static box_gpu_bundle_t* box_gpu_bundle_find(
    box_gpu_bundles_t *s)
{
    box_gpu_bundle_t *oldest = NULL, *result = NULL;
    int32_t count = ecs_vec_count(&s->cmds), i, variants = 0;
    for (i = 0; i < ecs_vec_count(&s->bundles); i ++) {
        box_gpu_bundle_t *b = ecs_vec_get_t(&s->bundles, box_gpu_bundle_t, i);
        if (b->key != s->desc.key) {
            continue;
        }

        if (ecs_vec_count(&b->cmds) == count &&
            !ecs_os_memcmp(ecs_vec_first(&b->cmds), ecs_vec_first(&s->cmds),
                count * ECS_SIZEOF(box_gpu_capture_cmd_t)))
        {
            b->used = s->frame;
            result = b;
            goto done;
        }

        variants ++;
        if (!oldest || b->used < oldest->used) {
            oldest = b;
        }
    }

    if (variants < BOX_GPU_BUNDLE_VARIANTS) {
        oldest = ecs_vec_append_t(NULL, &s->bundles, box_gpu_bundle_t);
        ecs_os_memset_t(oldest, 0, box_gpu_bundle_t);
        oldest->key = s->desc.key;
        ecs_vec_init_t(NULL, &oldest->cmds, box_gpu_capture_cmd_t, count);
    } else if (oldest->bundle) {
        box_gpu_bundle_hold(oldest, false);
        BOX_GPU_RELEASE(oldest->bundle, wgpuRenderBundleRelease);
    }

    oldest->used = s->frame;
    ecs_vec_set_count_t(NULL, &oldest->cmds, box_gpu_capture_cmd_t, count);
    ecs_os_memcpy_n(ecs_vec_first(&oldest->cmds), ecs_vec_first(&s->cmds),
        box_gpu_capture_cmd_t, count);
done:
    return result;
}

/** Record a bundle of the commands of the open capture.
 *
 * Recording counts the commands of the bundle; the counts are taken back and added again for
 * each execution, so the statistics count the commands each frame executes.
 *
 * @param gpu The backend
 * @param s The bundles
 * @return The bundle
 */
static box_gpu_bundle_t* box_gpu_bundle_record(
    box_gpu_t *gpu,
    box_gpu_bundles_t *s)
{
    box_gpu_bundle_t *result = box_gpu_bundle_find(s);
    if (!result || result->bundle) {
        goto done;
    }

    box_render_gpu_api_t before = box_gpu_api;
    int32_t count = ecs_vec_count(&s->cmds);
    WGPUTextureFormat color = s->desc.color;
    WGPURenderBundleEncoder e = wgpuDeviceCreateRenderBundleEncoder(gpu->device,
        &(WGPURenderBundleEncoderDescriptor){
            .colorFormatCount = color != WGPUTextureFormat_Undefined ? 1 : 0,
            .colorFormats = &color,
            .depthStencilFormat = s->desc.depth,
            .sampleCount = 1
        });
    box_gpu_bind_begin(e);
    box_gpu_capture_replay(BOX_GPU_BIND_BUNDLE, e, ecs_vec_first(&s->cmds), count);
    result->bundle = wgpuRenderBundleEncoderFinish(e, NULL);
    wgpuRenderBundleEncoderRelease(e);
    result->counts = (box_render_gpu_api_t){
        .pipelines = box_gpu_api.pipelines - before.pipelines,
        .bind_groups = box_gpu_api.bind_groups - before.bind_groups,
        .buffer_binds = box_gpu_api.buffer_binds - before.buffer_binds,
        .draws = box_gpu_api.draws - before.draws,
        .triangles = box_gpu_api.triangles - before.triangles
    };
    box_gpu_api = before;
    ecs_os_memcpy_n(ecs_vec_first(&result->cmds), ecs_vec_first(&s->cmds),
        box_gpu_capture_cmd_t, count);
    box_gpu_bundle_hold(result, true);
done:
    return result;
}

/** Check whether commands draw.
 *
 * @param cmds The commands
 * @return Whether one of them is a draw
 */
static bool box_gpu_capture_draws(
    const ecs_vec_t *cmds)
{
    const box_gpu_capture_cmd_t *c = ecs_vec_first(cmds);
    int32_t i, count = ecs_vec_count(cmds);
    bool result = false;
    for (i = count - 1; i >= 0 && !result; i --) {
        result = c[i].op >= BOX_GPU_CAPTURE_DRAW;
    }

    return result;
}

void box_gpu_bundles_init(
    box_gpu_t *gpu)
{
    box_gpu_bundles_t *s = ecs_os_calloc_t(box_gpu_bundles_t);
    ecs_vec_init_t(NULL, &s->bundles, box_gpu_bundle_t, 0);
    ecs_vec_init_t(NULL, &s->cmds, box_gpu_capture_cmd_t, 0);
    gpu->bundles = s;
}

void box_gpu_bundles_fini(
    box_gpu_t *gpu)
{
    box_gpu_bundles_t *s = gpu->bundles;
    int32_t i;
    if (!s) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&s->bundles); i ++) {
        box_gpu_bundle_free(ecs_vec_get_t(&s->bundles, box_gpu_bundle_t, i));
    }

    ecs_vec_fini_t(NULL, &s->bundles, box_gpu_bundle_t);
    ecs_vec_fini_t(NULL, &s->cmds, box_gpu_capture_cmd_t);
    ecs_os_free(s);
    gpu->bundles = NULL;
done:
    return;
}

void box_gpu_bundles_frame(
    box_gpu_t *gpu)
{
    box_gpu_bundles_t *s = gpu->bundles;
    int32_t i;
    s->frame ++;
    for (i = ecs_vec_count(&s->bundles) - 1; i >= 0; i --) {
        if (ecs_vec_get_t(&s->bundles, box_gpu_bundle_t, i)->used <
            s->frame - BOX_GPU_BUNDLE_KEEP)
        {
            box_gpu_bundle_remove(s, i);
        }
    }
}

void box_gpu_capture_begin(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_capture_desc_t *desc)
{
    box_gpu_bundles_t *s = gpu->bundles;
    const box_gpu_capture_binds_t *b = &box_gpu_capture_binds;
    uint32_t i;
    ecs_assert(!s->pass, ECS_INVALID_OPERATION, NULL);
    ecs_vec_clear(&s->cmds);
    s->desc = *desc;
    s->pass = pass;
    box_gpu_capture_open = s;
    box_gpu_capture_pass = pass;
    for (i = 0; b->pass == pass && i < BOX_GPU_LAYOUT_GROUPS; i ++) {
        if (b->groups[i]) {
            box_gpu_capture_cmd_t *c = ecs_vec_append_t(NULL, &s->cmds, box_gpu_capture_cmd_t);
            ecs_os_memset_t(c, 0, box_gpu_capture_cmd_t);
            c->op = BOX_GPU_CAPTURE_GROUP;
            c->index = i;
            c->object = b->groups[i];
            c->size = b->counts[i];
            ecs_os_memcpy_n(c->words, b->offsets[i], uint32_t, BOX_GPU_LAYOUT_OFFSETS);
        }
    }
}

bool box_gpu_capture_end(
    box_gpu_t *gpu)
{
    box_gpu_bundles_t *s = gpu->bundles;
    WGPURenderPassEncoder pass = s->pass;
    int32_t count = ecs_vec_count(&s->cmds);
    bool result = false;
    s->pass = NULL;
    box_gpu_capture_open = NULL;
    box_gpu_capture_pass = NULL;
    if (!pass) {
        goto done;
    }

    box_gpu_bundle_t *b = box_gpu_capture_draws(&s->cmds) ? box_gpu_bundle_record(gpu, s) : NULL;
    if (!b) {
        box_gpu_capture_replay(BOX_GPU_BIND_RENDER, pass, ecs_vec_first(&s->cmds), count);
        goto done;
    }

    box_gpu_pass_execute_bundles(pass, 1, &b->bundle);
    box_gpu_api.pipelines += b->counts.pipelines;
    box_gpu_api.bind_groups += b->counts.bind_groups;
    box_gpu_api.buffer_binds += b->counts.buffer_binds;
    box_gpu_api.draws += b->counts.draws;
    box_gpu_api.triangles += b->counts.triangles;
    box_gpu_bind_begin(pass);
    ecs_os_memset_t(&box_gpu_capture_binds, 0, box_gpu_capture_binds_t);
    result = true;
done:
    return result;
}

#endif
