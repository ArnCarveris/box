/**
 * @file app/timed.c
 * @brief A timed run: wait until the frames settle, then sample the intervals of a number of
 * frames.
 */

#include "timed.h"
#include "../render/render.h"

void box_timed_start(
    box_timed_t *timed,
    const box_timed_desc_t *desc)
{
    timed->desc = *desc;
    timed->phase = BoxTimedSettle;
    timed->stable = 0;
    timed->waited = 0;
    timed->unsettled = false;
    timed->stalled = false;
    timed->bake = (box_render_bake_progress_t){0};
    ecs_vec_init_if_t(&timed->samples, double);
    ecs_vec_clear(&timed->samples);
}

/** Check whether a frame settled: no bake progresses and, when the run waits for the loads,
 * no blocking task such as a shader compile or a load, no pipeline created or being created and
 * no shader compiled.
 *
 * @param world The world
 * @param timed The run
 * @return Whether the frame settled
 */
static bool box_timed_settled(
    ecs_world_t *world,
    box_timed_t *timed)
{
    const InProgressTask *tasks = ecs_singleton_get(world, InProgressTask);
    box_render_gpu_stats_t stats;
    box_render_bake_state_t bake;
    bool result = true;
    if (timed->desc.loads) {
        result = !tasks || !tasks->blocking;
        if (box_render_gpu_stats(world, &stats)) {
            result = result && !stats.count.pipelines_building &&
                stats.count.pipelines == timed->pipelines &&
                stats.count.compiles == timed->compiles;
            timed->pipelines = stats.count.pipelines;
            timed->compiles = stats.count.compiles;
        }
    }

    bake = box_render_bake_progress(world, &timed->bake);
    timed->stalled = bake == BoxRenderBakeStalled;

    return bake != BoxRenderBakeBusy && result;
}

box_timed_event_t box_timed_frame(
    ecs_world_t *world,
    box_timed_t *timed,
    double interval_ms)
{
    box_timed_event_t result = BoxTimedSettling;
    bool waited, settled;
    timed->stalled = false;
    if (timed->phase == BoxTimedDone) {
        goto done;
    }

    settled = (timed->phase == BoxTimedSettle || timed->desc.strict) &&
        box_timed_settled(world, timed);
    timed->waited ++;
    waited = timed->desc.timeout > 0 && timed->waited >= timed->desc.timeout;
    if (timed->phase == BoxTimedSettle) {
        timed->stable = settled ? timed->stable + 1 : 0;
        if (timed->stable >= timed->desc.settle || waited) {
            timed->unsettled = timed->stable < timed->desc.settle;
            timed->phase = BoxTimedMeasure;
            ecs_vec_clear(&timed->samples);
            result = BoxTimedBegin;
        }
    } else if (timed->desc.strict && !settled && !waited) {
        timed->phase = BoxTimedSettle;
        timed->stable = 0;
    } else {
        ecs_vec_append_t(NULL, &timed->samples, double)[0] = interval_ms;
        result = BoxTimedSample;
        if (ecs_vec_count(&timed->samples) >= timed->desc.frames) {
            timed->phase = BoxTimedDone;
            result = BoxTimedEnd;
        }
    }

done:
    return result;
}

void box_timed_fini(
    box_timed_t *timed)
{
    ecs_vec_fini_t(NULL, &timed->samples, double);
}
