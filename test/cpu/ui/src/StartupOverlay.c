/**
 * @file StartupOverlay.c
 * @brief The startup overlay: it opens while a task of InProgressTask blocks, sends the tasks to
 * the renderer, closes once none blocks and stays closed after that.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

/** Frames a test waits at most for the overlay to close */
#define STARTUP_WAIT (2000)

/** Create a world with box that renders to a null backend.
 *
 * @param null Receives the backend, which records the last packet
 * @return The world
 */
static ecs_world_t* startup_world(
    box_render_null_t **null)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    return world;
}

/** Let the overlay open in a world without box_app_run.
 *
 * @param world The world
 */
static void startup_enable(
    ecs_world_t *world)
{
    StartupOverlay *o = ecs_singleton_get_mut(world, StartupOverlay);
    o->enabled = true;
    ecs_singleton_modified(world, StartupOverlay);
}

/** Run frames.
 *
 * @param world The world
 * @param count Number of frames
 */
static void startup_frames(
    ecs_world_t *world,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_progress(world, 0);
    }
}

/** Get whether the overlay is open.
 *
 * @param world The world
 * @return StartupOverlay.open
 */
static bool startup_open(
    ecs_world_t *world)
{
    const StartupOverlay *o = ecs_singleton_get(world, StartupOverlay);
    test_assert(o != NULL);

    return o->open;
}

/** Run frames until the overlay closed, at most STARTUP_WAIT.
 *
 * @param world The world
 * @return Whether it closed
 */
static bool startup_wait_closed(
    ecs_world_t *world)
{
    int32_t i;
    for (i = 0; i < STARTUP_WAIT && startup_open(world); i ++) {
        ecs_progress(world, 0);
    }

    return !startup_open(world);
}

/** Wait for the renderer and get the last packet it received.
 *
 * @param world The world
 * @param null The backend
 * @return The last packet
 */
static const box_render_packet_t* startup_packet(
    ecs_world_t *world,
    box_render_null_t *null)
{
    box_render_sync(world);

    return &null->last;
}

void StartupOverlay_opens_while_blocking(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    const StartupOverlay *o = ecs_singleton_get(world, StartupOverlay);
    test_assert(o != NULL);
    test_bool(o->enabled, false);
    test_bool(o->open, false);
    test_bool(o->finished, false);

    box_task_report(world, "Blocking work", true, 0, 3);
    startup_frames(world, 3);
    test_bool(startup_open(world), false);
    const box_render_packet_t *p = startup_packet(world, null);
    test_bool(p->startup, false);
    test_int(ecs_vec_count(&p->progress), 0);

    startup_enable(world);
    startup_frames(world, 2);

    test_bool(startup_open(world), true);
    p = startup_packet(world, null);
    test_bool(p->startup, true);
    test_int(ecs_vec_count(&p->progress), 1);
    const box_render_progress_t *task = ecs_vec_first_t(&p->progress, box_render_progress_t);
    test_str(task->name, "Blocking work");
    test_int(task->done, 0);
    test_int(task->total, 3);
    test_bool(task->blocking, true);

    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_not_for_non_blocking(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Baking", false, 0, 3);
    startup_enable(world);
    startup_frames(world, 3);

    test_bool(startup_open(world), false);
    test_bool(startup_packet(world, null)->startup, false);

    box_task_report(world, "Baking", false, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_lists_tasks(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Refining", false, 0, 0);
    box_task_report(world, "Blocking work", true, 0, 4);
    box_task_report(world, "Blocking work", true, 1, 4);
    startup_enable(world);
    startup_frames(world, 3);
    test_bool(startup_open(world), true);

    const box_render_packet_t *p = startup_packet(world, null);
    const InProgressTask *t = ecs_singleton_get(world, InProgressTask);
    test_int(ecs_vec_count(&p->progress), t->count);
    const box_render_progress_t *tasks = ecs_vec_first_t(&p->progress, box_render_progress_t);
    test_str(tasks[0].name, "Blocking work");
    test_int(tasks[0].done, 1);
    test_int(tasks[0].total, 4);
    test_bool(tasks[0].blocking, true);
    int32_t last = t->count - 1;
    test_assert(last >= 1);
    test_str(tasks[last].name, "Refining");
    test_int(tasks[last].total, 0);
    test_bool(tasks[last].blocking, false);

    box_task_report(world, "Blocking work", true, 3, 4);
    startup_frames(world, 2);
    p = startup_packet(world, null);
    tasks = ecs_vec_first_t(&p->progress, box_render_progress_t);
    test_str(tasks[0].name, "Blocking work");
    test_int(tasks[0].done, 3);

    box_task_report(world, "Refining", false, 0, BOX_TASK_END);
    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_open_without_tasks(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    startup_enable(world);
    startup_frames(world, 2);
    test_bool(startup_open(world), true);

    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    startup_frames(world, 2);
    test_bool(startup_open(world), true);
    const box_render_packet_t *p = startup_packet(world, null);
    test_bool(p->startup, true);
    test_int(ecs_vec_count(&p->progress), 0);

    ecs_fini(world);
}

void StartupOverlay_closes_when_none_blocks(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    box_task_report(world, "Refining", false, 0, 0);
    startup_enable(world);
    startup_frames(world, 2);
    test_bool(startup_open(world), true);

    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    test_bool(startup_wait_closed(world), true);
    const StartupOverlay *o = ecs_singleton_get(world, StartupOverlay);
    test_bool(o->finished, true);
    startup_frames(world, 1);
    const box_render_packet_t *p = startup_packet(world, null);
    test_bool(p->startup, false);
    test_int(ecs_vec_count(&p->progress), 0);
    test_assert(box_task_find(ecs_singleton_get(world, InProgressTask), "Refining") != NULL);

    box_task_report(world, "Refining", false, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_does_not_reopen(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    startup_enable(world);
    startup_frames(world, 2);
    test_bool(startup_open(world), true);
    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    test_bool(startup_wait_closed(world), true);

    box_task_report(world, "Rebaking", true, 0, 1);
    startup_frames(world, 5);
    test_bool(startup_open(world), false);
    test_bool(ecs_singleton_get(world, StartupOverlay)->finished, true);
    test_bool(startup_packet(world, null)->startup, false);
    test_int(ecs_singleton_get(world, InProgressTask)->blocking, 1);

    box_task_report(world, "Rebaking", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_no_task_in_first_frames(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    startup_enable(world);
    startup_frames(world, BOX_STARTUP_FRAMES + 2);
    test_bool(startup_open(world), false);
    test_bool(ecs_singleton_get(world, StartupOverlay)->finished, true);

    box_task_report(world, "Late work", true, 0, 1);
    startup_frames(world, 3);
    test_bool(startup_open(world), false);
    test_bool(startup_packet(world, null)->startup, false);

    box_task_report(world, "Late work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_disabled(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    StartupOverlay *o = ecs_singleton_get_mut(world, StartupOverlay);
    o->enabled = true;
    o->disabled = true;
    ecs_singleton_modified(world, StartupOverlay);
    startup_frames(world, 3);
    test_bool(startup_open(world), false);
    test_bool(startup_packet(world, null)->startup, false);

    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_app_run_with_window(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    AppStatus *status = ecs_singleton_get_mut(world, AppStatus);
    status->running = true;
    ecs_singleton_modified(world, AppStatus);
    startup_frames(world, 2);
    test_bool(startup_open(world), true);
    test_bool(startup_packet(world, null)->startup, true);

    status = ecs_singleton_get_mut(world, AppStatus);
    status->running = false;
    ecs_singleton_modified(world, AppStatus);
    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}

void StartupOverlay_headless_never_opens(void) {
    box_render_null_t *null;
    ecs_world_t *world = startup_world(&null);
    box_task_report(world, "Blocking work", true, 0, 1);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    AppStatus *status = ecs_singleton_get_mut(world, AppStatus);
    status->running = true;
    ecs_singleton_modified(world, AppStatus);
    startup_frames(world, 3);
    test_bool(startup_open(world), false);
    test_bool(startup_packet(world, null)->startup, false);

    status = ecs_singleton_get_mut(world, AppStatus);
    status->running = false;
    ecs_singleton_modified(world, AppStatus);
    box_task_report(world, "Blocking work", true, 0, BOX_TASK_END);
    ecs_fini(world);
}
