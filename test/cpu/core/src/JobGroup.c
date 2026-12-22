/**
 * @file JobGroup.c
 * @brief The JobGroup and Job entities of box.task: the counts of the units of a kind of work
 * and of the units for one entity, written at the start of a frame, from box_task_submit and
 * box_task_finish, from box_task_report and from the job groups of box.jobs.
 */

#include <box.h>
#include <bake_test.h>
#include "jobs.h"

static int32_t group_sets = 0;

static void task_work(
    void *ctx)
{
    (void)ctx;
}

static void fail_complete(
    ecs_world_t *world,
    void *ctx)
{
    box_job_fail(world, ctx);
}

static void CountGroupSet(
    ecs_iter_t *it)
{
    group_sets += it->count;
}

static void SubmitOnGroupSet(
    ecs_iter_t *it)
{
    ecs_entity_t *submit = it->ctx;
    for (int32_t i = 0; i < it->count; i ++) {
        if (*submit) {
            box_task_submit(it->world, *submit, 0, 1);
            *submit = 0;
        }
    }
}

static void ReportFromSystem(
    ecs_iter_t *it)
{
    box_task_report(ecs_get_world(it->world), "From a system", false, 1, 2);
}

void JobGroup_setup(void)
{
    group_sets = 0;
}

void JobGroup_group_entity(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", true);
    test_assert(g != 0);
    test_assert(box_task_group(world, "Testing", true) == g);
    test_assert(box_task_group(world, "Other", false) != g);
    test_assert(ecs_has_pair(world, g, EcsChildOf, ecs_lookup(world, "box.task.groups")));
    test_assert(ecs_has_id(world, ecs_id(JobGroup), RuntimeState));
    test_assert(ecs_has_id(world, ecs_id(Job), RuntimeState));

    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_assert(v != NULL);
    test_str(v->name, "Testing");
    test_bool(v->blocking, true);
    test_int(v->state, JobIdle);
    test_int(v->submitted, 0);

    ecs_fini(world);
}

void JobGroup_submit_counts(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    box_task_submit(world, g, 0, 3);
    test_int(ecs_get(world, g, JobGroup)->submitted, 0);

    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 3);
    test_int(v->finished, 0);
    test_int(v->failed, 0);
    test_assert(v->ended == 0);

    box_task_finish(world, g, 0, NULL);
    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 3);
    test_int(v->finished, 1);

    box_task_finish(world, g, 0, NULL);
    box_task_finish(world, g, 0, NULL);
    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobFinished);
    test_int(v->submitted, 3);
    test_int(v->finished, 3);
    test_int(v->failed, 0);
    test_assert(v->ended >= v->started);

    ecs_fini(world);
}

void JobGroup_failure_counts(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    box_task_submit(world, g, 0, 2);
    box_task_finish(world, g, 0, "broken");
    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->finished, 1);
    test_int(v->failed, 1);

    box_task_finish(world, g, 0, NULL);
    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobFailed);
    test_int(v->finished, 2);
    test_int(v->failed, 1);

    ecs_fini(world);
}

void JobGroup_restart_resets_counts(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    box_task_submit(world, g, 0, 2);
    box_task_finish(world, g, 0, "broken");
    box_task_finish(world, g, 0, NULL);
    ecs_progress(world, 0);
    test_int(ecs_get(world, g, JobGroup)->state, JobFailed);

    box_task_submit(world, g, 0, 1);
    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 1);
    test_int(v->finished, 0);
    test_int(v->failed, 0);
    test_assert(v->ended == 0);

    ecs_fini(world);
}

void JobGroup_job_for_target(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t target = ecs_new(world);
    box_task_submit(world, g, target, 2);
    ecs_progress(world, 0);

    ecs_iter_t it = ecs_children(world, g);
    ecs_entity_t job = 0;
    int32_t count = 0;
    while (ecs_children_next(&it)) {
        count += it.count;
        job = it.count ? it.entities[0] : job;
    }

    test_int(count, 1);
    const Job *v = ecs_get(world, job, Job);
    test_assert(v != NULL);
    test_uint(v->target, target);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 2);
    test_int(v->finished, 0);
    test_assert(v->error == NULL);

    box_task_finish(world, g, target, NULL);
    ecs_progress(world, 0);
    test_int(ecs_get(world, job, Job)->finished, 1);

    box_task_finish(world, g, target, NULL);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, job));
    test_int(ecs_get(world, g, JobGroup)->state, JobFinished);

    ecs_fini(world);
}

void JobGroup_quick_job_makes_no_entity(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t target = ecs_new(world);
    box_task_submit(world, g, target, 1);
    box_task_finish(world, g, target, NULL);
    ecs_progress(world, 0);

    ecs_iter_t it = ecs_children(world, g);
    int32_t count = 0;
    while (ecs_children_next(&it)) {
        count += it.count;
    }

    test_int(count, 0);
    test_int(ecs_get(world, g, JobGroup)->state, JobFinished);
    test_int(ecs_get(world, g, JobGroup)->finished, 1);

    ecs_fini(world);
}

void JobGroup_failed_job_kept(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t target = ecs_new(world);
    box_task_submit(world, g, target, 1);
    box_task_finish(world, g, target, "cannot read 'a.png'");
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_iter_t it = ecs_children(world, g);
    ecs_entity_t job = 0;
    while (ecs_children_next(&it)) {
        job = it.count ? it.entities[0] : job;
    }

    test_assert(job != 0);
    const Job *v = ecs_get(world, job, Job);
    test_uint(v->target, target);
    test_int(v->state, JobFailed);
    test_int(v->finished, 1);
    test_int(v->failed, 1);
    test_str(v->error, "cannot read 'a.png'");
    test_assert(v->ended >= v->started);

    box_task_submit(world, g, target, 1);
    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, job));
    v = ecs_get(world, job, Job);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 1);
    test_int(v->finished, 0);
    test_int(v->failed, 0);
    test_assert(v->error == NULL);

    box_task_finish(world, g, target, NULL);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, job));

    ecs_fini(world);
}

void JobGroup_failed_job_target_deleted(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t target = ecs_new(world);
    box_task_submit(world, g, target, 1);
    box_task_finish(world, g, target, "broken");
    ecs_progress(world, 0);

    ecs_iter_t it = ecs_children(world, g);
    ecs_entity_t job = 0;
    while (ecs_children_next(&it)) {
        job = it.count ? it.entities[0] : job;
    }

    test_assert(job != 0);
    ecs_delete(world, target);
    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, job));

    ecs_fini(world);
}

void JobGroup_report_counts(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_task_report(world, "Compiling", true, 1, 4);
    ecs_progress(world, 0);
    ecs_entity_t g = box_task_group(world, "Compiling", true);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_bool(v->blocking, true);
    test_int(v->submitted, 4);
    test_int(v->finished, 1);

    box_task_report(world, "Compiling", true, 3, 4);
    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->finished, 3);

    box_task_report(world, "Compiling", true, 0, BOX_TASK_END);
    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobFinished);
    test_int(v->submitted, 4);
    test_int(v->finished, 4);

    ecs_fini(world);
}

void JobGroup_end_without_report_makes_no_group(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_task_report(world, "Nothing", false, 0, BOX_TASK_END);
    ecs_progress(world, 0);

    ecs_iter_t it = ecs_children(world, ecs_lookup(world, "box.task.groups"));
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            test_assert(ecs_os_strcmp(
                ecs_get(world, it.entities[i], JobGroup)->name, "Nothing") != 0);
        }
    }

    ecs_fini(world);
}

void JobGroup_counted_ignores_report(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    box_task_submit(world, g, 0, 2);
    box_task_report(world, "Testing", false, 7, 9);
    ecs_progress(world, 0);

    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->submitted, 2);
    test_int(v->finished, 0);
    test_assert(box_task_find(ecs_singleton_get(world, InProgressTask), "Testing") != NULL);

    ecs_fini(world);
}

void JobGroup_unchanged_not_written(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_progress(world, 0);
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(JobGroup) }},
        .events = { EcsOnSet },
        .callback = CountGroupSet
    });

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(group_sets, 0);

    box_task_submit(world, g, 0, 1);
    box_task_finish(world, g, 0, NULL);
    ecs_progress(world, 0);
    test_int(group_sets, 1);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(group_sets, 1);

    ecs_fini(world);
}

void JobGroup_job_system_counts(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 0), 0);

    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "test", .task = "Testing" });
    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t a = ecs_new(world), b = ecs_new(world);
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group, .entity = a });
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group, .target = b });
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group });

    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 3);
    test_int(v->finished, 0);

    ecs_iter_t it = ecs_children(world, g);
    int32_t count = 0;
    bool seen_a = false, seen_b = false;
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            const Job *job = ecs_get(world, it.entities[i], Job);
            seen_a |= job->target == a;
            seen_b |= job->target == b;
            count ++;
        }
    }

    test_int(count, 2);
    test_bool(seen_a, true);
    test_bool(seen_b, true);

    ecs_progress(world, 0);
    v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobFinished);
    test_int(v->submitted, 3);
    test_int(v->finished, 3);

    it = ecs_children(world, g);
    count = 0;
    while (ecs_children_next(&it)) {
        count += it.count;
    }

    test_int(count, 0);

    ecs_fini(world);
}

void JobGroup_job_system_failure(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 0), 0);

    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "test", .task = "Testing" });
    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t a = ecs_new(world);
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .complete = fail_complete,
        .ctx = "cannot read 'a.png'", .group = group, .entity = a });
    box_job_fail(world, "outside a completion");

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, g, JobGroup);
    test_int(v->state, JobFailed);
    test_int(v->finished, 1);
    test_int(v->failed, 1);

    ecs_iter_t it = ecs_children(world, g);
    ecs_entity_t job = 0;
    while (ecs_children_next(&it)) {
        job = it.count ? it.entities[0] : job;
    }

    test_assert(job != 0);
    const Job *j = ecs_get(world, job, Job);
    test_uint(j->target, a);
    test_int(j->state, JobFailed);
    test_str(j->error, "cannot read 'a.png'");

    ecs_fini(world);
}

void JobGroup_group_without_task(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 0), 0);

    ecs_entity_t groups = ecs_lookup(world, "box.task.groups");
    int32_t before = 0, after = 0;
    ecs_iter_t it = ecs_children(world, groups);
    while (ecs_children_next(&it)) {
        before += it.count;
    }

    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "quiet" });
    box_job_submit(world, &(box_job_desc_t){ .work = task_work, .group = group });
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    it = ecs_children(world, groups);
    while (ecs_children_next(&it)) {
        after += it.count;
    }

    test_int(after, before);

    ecs_fini(world);
}

void JobGroup_jobs_function(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_set_name(world, g, "testing");
    ecs_entity_t a = ecs_new(world), b = ecs_new(world), c = ecs_new(world);
    box_task_submit(world, g, a, 1);
    ecs_progress(world, 0);
    box_task_submit(world, g, b, 1);
    box_task_submit(world, g, c, 1);
    box_task_finish(world, g, c, "broken");
    ecs_progress(world, 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.task.jobs(box.task.groups.testing, true, 8)", &v, NULL) != NULL);
    const ecs_vec_t *list = v.ptr;
    test_int(ecs_vec_count(list), 2);
    test_uint(ecs_get(world, ecs_vec_get_t(list, ecs_entity_t, 0)[0], Job)->target, a);
    test_uint(ecs_get(world, ecs_vec_get_t(list, ecs_entity_t, 1)[0], Job)->target, b);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.task.jobs(box.task.groups.testing, true, 1)", &v, NULL) != NULL);
    list = v.ptr;
    test_int(ecs_vec_count(list), 1);
    test_uint(ecs_get(world, ecs_vec_get_t(list, ecs_entity_t, 0)[0], Job)->target, a);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.task.jobs(box.task.groups.testing, false, 8)", &v, NULL) != NULL);
    list = v.ptr;
    test_int(ecs_vec_count(list), 1);
    test_uint(ecs_get(world, ecs_vec_get_t(list, ecs_entity_t, 0)[0], Job)->target, c);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void JobGroup_font_loads_finish(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Text, { .value = "Loading fonts", .size = 16,
        .font = ecs_lookup(world, "box.text.DefaultFont") });

    int32_t frames = 0;
    while ((box_jobs_pending(world) || frames < 10) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, box_task_group(world, BOX_TASK_FONTS, true), JobGroup);
    test_assert(v->submitted > 0);
    test_int(v->finished, v->submitted);
    test_int(v->state, JobFinished);

    ecs_fini(world);
}

void JobGroup_count_from_observer_written(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t g = box_task_group(world, "Testing", false);
    ecs_entity_t other = box_task_group(world, "Other", false);
    ecs_progress(world, 0);
    ecs_entity_t submit = other;
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(JobGroup) }},
        .events = { EcsOnSet },
        .callback = SubmitOnGroupSet,
        .ctx = &submit
    });

    box_task_submit(world, g, 0, 1);
    ecs_progress(world, 0);
    test_assert(submit == 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, other, JobGroup)->state, JobRunning);
    test_int(ecs_get(world, other, JobGroup)->submitted, 1);

    box_task_finish(world, other, 0, NULL);
    ecs_progress(world, 0);
    test_int(ecs_get(world, other, JobGroup)->state, JobFinished);

    ecs_fini(world);
}

void JobGroup_report_from_system_makes_group(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_system(world, {
        .phase = EcsOnUpdate,
        .run = ReportFromSystem
    });

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const JobGroup *v = ecs_get(world, box_task_group(world, "From a system", false), JobGroup);
    test_assert(v != NULL);
    test_int(v->state, JobRunning);
    test_int(v->submitted, 2);
    test_int(v->finished, 1);

    ecs_fini(world);
}
