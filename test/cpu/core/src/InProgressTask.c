/**
 * @file InProgressTask.c
 * @brief The InProgressTask singleton: reports through box_task_report give its entries, counts
 * and blocking counts, and the job groups of box.jobs report their jobs in flight.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <string.h>
#include "jobs.h"

/** Create a world with box.
 *
 * @return The world
 */
static ecs_world_t* task_world(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    return world;
}

/** Run a frame and get the tasks it wrote.
 *
 * @param world The world
 * @return The tasks
 */
static const InProgressTask* task_frame(
    ecs_world_t *world)
{
    ecs_progress(world, 0);
    const InProgressTask *result = ecs_singleton_get(world, InProgressTask);
    test_assert(result != NULL);

    return result;
}

void InProgressTask_empty_by_default(void) {
    ecs_world_t *world = task_world();
    const InProgressTask *t = ecs_singleton_get(world, InProgressTask);
    test_assert(t != NULL);
    test_int(t->count, 0);
    test_int(t->blocking, 0);
    test_assert(t->tasks[0].name == NULL);

    t = task_frame(world);
    test_int(t->count, 0);
    test_int(t->blocking, 0);

    ecs_fini(world);
}

void InProgressTask_report_lists_task(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Loading level", true, 0, 4);

    const InProgressTask *t = ecs_singleton_get(world, InProgressTask);
    test_int(t->count, 1);
    test_int(t->blocking, 1);
    test_str(t->tasks[0].name, "Loading level");
    test_bool(t->tasks[0].blocking, true);
    test_int(t->tasks[0].done, 0);
    test_int(t->tasks[0].total, 4);
    test_assert(t->tasks[1].name == NULL);

    t = task_frame(world);
    test_int(t->count, 1);

    ecs_fini(world);
}

void InProgressTask_report_sets_progress(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Loading level", false, 3, 10);
    const InProgressTask *t = task_frame(world);
    test_int(t->count, 1);
    test_int(t->blocking, 0);
    test_int(t->tasks[0].done, 3);
    test_int(t->tasks[0].total, 10);

    box_task_report(world, "Loading level", false, 7, 20);
    t = task_frame(world);
    test_int(t->count, 1);
    test_int(t->tasks[0].done, 7);
    test_int(t->tasks[0].total, 20);

    box_task_report(world, "Loading level", false, 1, 0);
    t = task_frame(world);
    test_int(t->tasks[0].done, 1);
    test_int(t->tasks[0].total, 0);

    ecs_fini(world);
}

void InProgressTask_end_removes_task(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "First", true, 0, 1);
    box_task_report(world, "Second", false, 0, 1);
    const InProgressTask *t = task_frame(world);
    test_int(t->count, 2);

    box_task_report(world, "First", true, 0, BOX_TASK_END);
    t = task_frame(world);
    test_int(t->count, 1);
    test_int(t->blocking, 0);
    test_str(t->tasks[0].name, "Second");
    test_assert(t->tasks[1].name == NULL);

    box_task_report(world, "First", true, 0, BOX_TASK_END);
    t = task_frame(world);
    test_int(t->count, 1);

    box_task_report(world, "Second", false, 1, BOX_TASK_END);
    t = task_frame(world);
    test_int(t->count, 0);
    test_int(t->blocking, 0);
    test_assert(t->tasks[0].name == NULL);

    ecs_fini(world);
}

void InProgressTask_blocking_first(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Refine A", false, 0, 0);
    box_task_report(world, "Block A", true, 0, 0);
    box_task_report(world, "Refine B", false, 0, 0);
    box_task_report(world, "Block B", true, 0, 0);

    const InProgressTask *t = task_frame(world);
    test_int(t->count, 4);
    test_int(t->blocking, 2);
    test_str(t->tasks[0].name, "Block A");
    test_str(t->tasks[1].name, "Block B");
    test_str(t->tasks[2].name, "Refine A");
    test_str(t->tasks[3].name, "Refine B");
    test_bool(t->tasks[0].blocking, true);
    test_bool(t->tasks[1].blocking, true);
    test_bool(t->tasks[2].blocking, false);
    test_bool(t->tasks[3].blocking, false);

    ecs_fini(world);
}

void InProgressTask_blocking_change_moves(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Block", true, 0, 0);
    box_task_report(world, "Refine", false, 0, 0);
    box_task_report(world, "Refine", true, 1, 2);

    const InProgressTask *t = task_frame(world);
    test_int(t->count, 2);
    test_int(t->blocking, 2);
    test_str(t->tasks[1].name, "Refine");
    test_int(t->tasks[1].done, 1);

    box_task_report(world, "Block", false, 0, 0);
    t = task_frame(world);
    test_int(t->blocking, 1);
    test_str(t->tasks[0].name, "Refine");
    test_str(t->tasks[1].name, "Block");

    ecs_fini(world);
}

void InProgressTask_limit(void) {
    ecs_world_t *world = task_world();
    static char names[BOX_TASK_MAX + 4][16];
    int32_t i;
    for (i = 0; i < BOX_TASK_MAX + 4; i ++) {
        snprintf(names[i], sizeof(names[i]), "Task %d", i);
        box_task_report(world, names[i], i == BOX_TASK_MAX + 2, 0, 1);
    }

    const InProgressTask *t = task_frame(world);
    test_int(t->count, BOX_TASK_MAX);
    test_int(t->blocking, 0);
    test_str(t->tasks[0].name, "Task 0");
    test_str(t->tasks[BOX_TASK_MAX - 1].name, "Task 15");

    ecs_fini(world);
}

void InProgressTask_find(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Alpha", false, 0, 2);
    box_task_report(world, "Beta", true, 0, 3);
    const InProgressTask *t = task_frame(world);

    const InProgressTaskItem *item = box_task_find(t, "Alpha");
    test_assert(item != NULL);
    test_int(item->total, 2);
    item = box_task_find(t, "Beta");
    test_assert(item != NULL);
    test_bool(item->blocking, true);
    test_assert(box_task_find(t, "Gamma") == NULL);
    test_assert(box_task_find(NULL, "Alpha") == NULL);

    ecs_fini(world);
}

/** Count the sets of InProgressTask.
 *
 * @param it Iterator of the observer, whose ctx is the counter
 */
static void task_count_set(
    ecs_iter_t *it)
{
    int32_t *count = it->ctx;
    (*count) ++;
}

void InProgressTask_unchanged_not_set(void) {
    ecs_world_t *world = task_world();
    int32_t sets = 0;
    box_task_report(world, "Steady", true, 0, 4);
    task_frame(world);
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(InProgressTask), .src.id = ecs_id(InProgressTask) }},
        .events = { EcsOnSet },
        .callback = task_count_set,
        .ctx = &sets
    });

    box_task_report(world, "Steady", true, 0, 4);
    box_task_report(world, "Gone", true, 0, BOX_TASK_END);
    task_frame(world);
    task_frame(world);
    test_int(sets, 0);

    box_task_report(world, "Steady", true, 1, 4);
    task_frame(world);
    test_int(sets, 1);
    test_int(ecs_singleton_get(world, InProgressTask)->tasks[0].done, 1);

    ecs_fini(world);
}

void InProgressTask_reflected(void) {
    ecs_world_t *world = task_world();
    box_task_report(world, "Compiling shaders", true, 3, 8);
    const InProgressTask *t = task_frame(world);

    char *json = ecs_ptr_to_json(world, ecs_id(InProgressTask), t);
    test_assert(json != NULL);
    test_assert(strstr(json, "\"count\":1") != NULL);
    test_assert(strstr(json, "\"blocking\":1") != NULL);
    test_assert(strstr(json, "\"name\":\"Compiling shaders\"") != NULL);
    test_assert(strstr(json, "\"done\":3") != NULL);
    test_assert(strstr(json, "\"total\":8") != NULL);
    ecs_os_free(json);

    char *expr = ecs_ptr_to_expr(world, ecs_id(InProgressTask), t);
    test_assert(expr != NULL);
    test_assert(strstr(expr, "Compiling shaders") != NULL);
    ecs_os_free(expr);

    ecs_fini(world);
}

/** Do nothing on a worker.
 *
 * @param ctx Unused
 */
static void task_work(
    void *ctx)
{
    (void)ctx;
}

void InProgressTask_job_group(void) {
    ecs_world_t *world = task_world();
    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "test", .task = "Testing", .blocking = true });
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group });
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group });

    int32_t frames = 0, seen = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        const InProgressTask *t = task_frame(world);
        const InProgressTaskItem *item = box_task_find(t, "Testing");
        if (item) {
            test_bool(item->blocking, true);
            test_int(item->total, 2);
            test_assert(item->done < 2);
            seen ++;
        }

        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(box_jobs_pending(world), 0);
    test_assert(box_task_find(ecs_singleton_get(world, InProgressTask), "Testing") == NULL);

    ecs_fini(world);
}

void InProgressTask_without_world(void) {
    box_task_report(NULL, "Nothing", true, 0, 1);
    box_task_report(NULL, "Nothing", true, 0, BOX_TASK_END);
    test_assert(box_task_find(NULL, "Nothing") == NULL);
}
