/**
 * @file surface/schedule.c
 * @brief Renders a surface at most once per interval and only while what it names is seen.
 */

#include "schedule.h"
#include "../render/view_sight.h"

bool box_surface_schedule_due(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_render_packet_t *p,
    float delta_time,
    float *wait)
{
    const SurfaceSchedule *schedule = ecs_get(world, e, SurfaceSchedule);
    const SurfaceScheduleStatus *current = ecs_get(world, e, SurfaceScheduleStatus);
    SurfaceScheduleStatus status = { 0 };
    bool result = true;

    if (!schedule) {
        goto done;
    }

    if (current) {
        status = *current;
    }

    status.seen = !schedule->seen ||
        box_render_window_views_see(world, p, schedule->seen, schedule->radius, schedule->range);

    *wait -= delta_time;
    if (status.renders == 0) {
        result = true;
    } else if (schedule->paused || !status.seen) {
        result = false;
    } else {
        result = *wait <= 0;
    }

    if (result) {
        *wait = schedule->interval;
        status.renders ++;
    }

    if (!current || current->seen != status.seen || current->renders != status.renders) {
        ecs_set_ptr(world, e, SurfaceScheduleStatus, &status);
    }

done:
    return result;
}

void box_surface_schedule_captures(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t count)
{
    const SurfaceScheduleStatus *current = NULL;
    SurfaceScheduleStatus status = { 0 };

    if (!ecs_has(world, e, SurfaceSchedule)) {
        goto done;
    }

    current = ecs_get(world, e, SurfaceScheduleStatus);
    if (current) {
        status = *current;
    }

    if (!current || status.captures != count) {
        status.captures = count;
        ecs_set_ptr(world, e, SurfaceScheduleStatus, &status);
    }

done:
    return;
}
