/**
 * @file Jobs.c
 * @brief Tests for the job system: completion order, many jobs, chained jobs and shutdown.
 */

#include <box.h>
#include <bake_test.h>
#include "jobs.h"

/** Context of a test job */
typedef struct test_job_t {
    int32_t index;                      /**< Position in submission order */
    int32_t sleep_ms;                   /**< Milliseconds the work sleeps */
    int32_t value;                      /**< Result the work writes */
    int32_t seen;                       /**< Result the completion read */
    ecs_os_thread_id_t work_thread;     /**< Thread the work ran on */
    ecs_os_thread_id_t complete_thread; /**< Thread the completion ran on */
} test_job_t;

static int32_t work_count = 0;
static int32_t complete_count = 0;
static int32_t free_count = 0;
static int32_t chain_count = 0;
static int32_t chain_length = 0;
static int32_t seen_work = -1;
static int64_t sum = 0;
static int32_t order[64];
static int32_t order_count = 0;
static char events[8];
static int32_t event_count = 0;

static void WorkCount(
    void *ctx)
{
    ecs_os_ainc(&work_count);
}

static void WorkJob(
    void *ctx)
{
    test_job_t *job = ctx;
    if (job->sleep_ms) {
        ecs_sleepf((double)job->sleep_ms / 1000.0);
    }

    job->value = job->index * 2 + 1;
    job->work_thread = ecs_os_thread_self();
    ecs_os_ainc(&work_count);
}

static void CompleteCount(
    ecs_world_t *world,
    void *ctx)
{
    complete_count ++;
}

static void CompleteJob(
    ecs_world_t *world,
    void *ctx)
{
    test_job_t *job = ctx;
    job->seen = job->value;
    job->complete_thread = ecs_os_thread_self();
    if (order_count < 64) {
        order[order_count ++] = job->index;
    }

    sum += job->value;
    complete_count ++;
}

static void CompleteEvent(
    ecs_world_t *world,
    void *ctx)
{
    events[event_count ++] = 'c';
}

static void CompleteChain(
    ecs_world_t *world,
    void *ctx)
{
    chain_count ++;
    if (chain_count < chain_length) {
        box_job_submit(world, &(box_job_desc_t){
            .work = WorkCount, .complete = CompleteChain });
    }
}

static void FreeCount(
    void *ctx)
{
    free_count ++;
}

static void FreeEvent(
    void *ctx)
{
    events[event_count ++] = 'f';
}

static int32_t hold_started = 0;
static int32_t hold_release = 0;

static void WorkHold(
    void *ctx)
{
    ecs_os_ainc(&hold_started);
    while (!*(volatile int32_t*)&hold_release) {
        ecs_sleepf(0.001);
    }

    ecs_os_ainc(&work_count);
}

static void RecordWork(
    ecs_iter_t *it)
{
    seen_work = work_count;
}

void Jobs_setup(void)
{
    work_count = 0;
    complete_count = 0;
    free_count = 0;
    chain_count = 0;
    chain_length = 0;
    seen_work = -1;
    sum = 0;
    order_count = 0;
    event_count = 0;
    hold_started = 0;
    hold_release = 0;
    ecs_os_memset(order, 0, sizeof(order));
    ecs_os_memset(events, 0, sizeof(events));
}

void Jobs_complete_after_work(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_job_t job = { .index = 20 };
    test_int(box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx = &job }), 0);
    test_int(complete_count, 0);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(box_jobs_pending(world), 0);
    test_int(work_count, 1);
    test_int(complete_count, 1);
    test_int(job.value, 41);
    test_int(job.seen, 41);

    ecs_fini(world);
}

void Jobs_complete_on_main_thread(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_job_t job = { .index = 1 };
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx = &job });

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(complete_count, 1);
    test_assert(job.work_thread != ecs_os_thread_self());
    test_assert(job.complete_thread == ecs_os_thread_self());

    ecs_fini(world);
}

void Jobs_completion_order(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 8), 0);

    test_job_t jobs[8] = {{0}};
    for (int32_t i = 0; i < 8; i ++) {
        jobs[i].index = i;
        jobs[i].sleep_ms = (8 - i) * 5;
        box_job_submit(world, &(box_job_desc_t){
            .work = WorkJob, .complete = CompleteJob, .ctx = &jobs[i] });
    }

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(order_count, 8);
    for (int32_t i = 0; i < 8; i ++) {
        test_int(order[i], i);
        test_int(jobs[i].seen, i * 2 + 1);
    }

    ecs_fini(world);
}

void Jobs_completion_order_inline(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 0), 0);

    test_job_t jobs[8] = {{0}};
    for (int32_t i = 0; i < 8; i ++) {
        jobs[i].index = i;
        box_job_submit(world, &(box_job_desc_t){
            .work = WorkJob, .complete = CompleteJob, .ctx = &jobs[i] });
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    test_int(order_count, 8);
    for (int32_t i = 0; i < 8; i ++) {
        test_int(order[i], i);
        test_assert(jobs[i].work_thread == ecs_os_thread_self());
    }

    ecs_fini(world);
}

void Jobs_many_jobs(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    int32_t count = 10000;
    test_job_t *jobs = ecs_os_calloc_n(test_job_t, count);
    int64_t expect = 0;
    for (int32_t i = 0; i < count; i ++) {
        jobs[i].index = i;
        expect += i * 2 + 1;
        test_int(box_job_submit(world, &(box_job_desc_t){
            .work = WorkJob, .complete = CompleteJob, .ctx = &jobs[i] }), 0);
    }

    test_assert(box_jobs_pending(world) > 0);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(box_jobs_pending(world), 0);
    test_int(work_count, count);
    test_int(complete_count, count);
    test_assert(sum == expect);

    ecs_fini(world);
    ecs_os_free(jobs);
}

void Jobs_many_jobs_inline(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 0);

    for (int32_t i = 0; i < 1000; i ++) {
        box_job_submit(world, &(box_job_desc_t){
            .work = WorkCount, .complete = CompleteCount, .ctx_free = FreeCount });
    }

    ecs_progress(world, 0);
    test_int(work_count, 1000);
    test_int(complete_count, 0);

    ecs_progress(world, 0);
    test_int(complete_count, 1000);
    test_int(free_count, 1000);
    test_int(box_jobs_pending(world), 0);

    ecs_fini(world);
}

void Jobs_submit_from_completion(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    chain_length = 100;
    box_job_submit(world, &(box_job_desc_t){ .work = WorkCount, .complete = CompleteChain });

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(chain_count, 100);
    test_int(work_count, 100);
    test_int(box_jobs_pending(world), 0);

    ecs_fini(world);
}

void Jobs_submit_from_completion_inline(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 0);

    chain_length = 10;
    box_job_submit(world, &(box_job_desc_t){ .work = WorkCount, .complete = CompleteChain });

    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    test_int(chain_count, 9);
    test_int(work_count, 10);

    ecs_progress(world, 0);
    test_int(chain_count, 10);
    test_int(box_jobs_pending(world), 0);

    ecs_fini(world);
}

void Jobs_no_complete(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_job_submit(world, &(box_job_desc_t){ .work = WorkCount, .ctx_free = FreeCount });

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(work_count, 1);
    test_int(free_count, 1);

    ecs_fini(world);
    test_int(free_count, 1);
}

void Jobs_ctx_free_after_complete(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_job_submit(world, &(box_job_desc_t){
        .work = WorkCount, .complete = CompleteEvent, .ctx_free = FreeEvent });

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(event_count, 2);
    test_str(events, "cf");

    ecs_fini(world);
    test_int(event_count, 2);
}

void Jobs_submit_without_work(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_log_set_level(-4);
    test_assert(box_job_submit(world, &(box_job_desc_t){ .complete = CompleteCount }) != 0);
    test_assert(box_job_submit(world, NULL) != 0);
    test_int(box_jobs_pending(world), 0);

    ecs_progress(world, 0);
    test_int(complete_count, 0);

    ecs_fini(world);
}

void Jobs_pending_count(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 0);

    test_int(box_jobs_pending(world), 0);
    for (int32_t i = 0; i < 3; i ++) {
        box_job_submit(world, &(box_job_desc_t){ .work = WorkCount });
    }

    test_int(box_jobs_pending(world), 3);

    ecs_progress(world, 0);
    test_int(box_jobs_pending(world), 3);

    ecs_progress(world, 0);
    test_int(box_jobs_pending(world), 0);

    ecs_fini(world);
}

void Jobs_running_until_done(void)
{
    // ui_fixes/wrap_removed_flake
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(box_jobs_running(world), 0);
    test_int(box_job_submit(world, &(box_job_desc_t){
        .work = WorkHold, .complete = CompleteCount }), 0);

    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_int(box_jobs_running(world), 1);
    test_int(work_count, 0);
    ecs_os_ainc(&hold_release);
    for (i = 0; i < 5000 && (!*(volatile int32_t*)&work_count || box_jobs_running(world)); i ++) {
        ecs_sleepf(0.001);
    }

    test_int(work_count, 1);
    test_int(box_jobs_running(world), 0);
    ecs_progress(world, 0);
    test_int(complete_count, 1);
    test_int(box_jobs_pending(world), 0);

    ecs_fini(world);
}

void Jobs_set_workers_after_start(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(box_jobs_set_workers(world, 2), 0);
    test_int(box_jobs_set_workers(world, 3), 0);
    box_job_submit(world, &(box_job_desc_t){ .work = WorkCount });
    test_assert(box_jobs_set_workers(world, 4) != 0);

    ecs_fini(world);
}

void Jobs_inline_runs_at_end_of_frame(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 0);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "RecordWork" }),
        .phase = EcsOnUpdate,
        .run = RecordWork
    });

    box_job_submit(world, &(box_job_desc_t){ .work = WorkCount, .complete = CompleteCount });
    test_int(work_count, 0);

    ecs_progress(world, 0);
    test_int(seen_work, 0);
    test_int(work_count, 1);
    test_int(complete_count, 0);

    ecs_progress(world, 0);
    test_int(complete_count, 1);

    ecs_fini(world);
}

void Jobs_shutdown_with_finished(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_job_submit(world, &(box_job_desc_t){
        .work = WorkCount, .complete = CompleteCount, .ctx_free = FreeCount });

    int32_t tries = 0;
    while (*(volatile int32_t*)&work_count == 0 && tries < 5000) {
        ecs_sleepf(0.001);
        tries ++;
    }

    test_int(work_count, 1);

    ecs_fini(world);

    test_int(complete_count, 0);
    test_int(free_count, 1);
}

void Jobs_shutdown_idle_workers(void)
{
    // engine_core/jobs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 4);

    box_job_submit(world, &(box_job_desc_t){
        .work = WorkCount, .complete = CompleteCount, .ctx_free = FreeCount });

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(complete_count, 1);
    ecs_sleepf(0.01);

    ecs_fini(world);

    test_int(work_count, 1);
    test_int(free_count, 1);
}

void Jobs_worker_count(void)
{
    // engine_core/jobs
    test_assert(box_jobs_worker_count(1, 0) >= 1);
    test_assert(box_jobs_worker_count(2, 0) >= 1);
    test_assert(box_jobs_worker_count(12, 0) < 12);
    test_assert(box_jobs_worker_count(12, 0) >= box_jobs_worker_count(2, 0));
    test_assert(box_jobs_worker_count(64, 0) >= box_jobs_worker_count(12, 0));
    test_assert(box_jobs_worker_count(12, 50) >= 1);
    test_assert(box_jobs_worker_count(12, 50) <= box_jobs_worker_count(12, 400));
    test_assert(box_jobs_worker_count(12, 400) <= box_jobs_worker_count(12, 0));
    test_assert(box_jobs_worker_count(4, 1000) < 4);
}

void Jobs_group_completes_past_other_group(void)
{
    // test_fixes/job_groups
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_jobs_set_workers(world, 2);
    box_job_group_t slow = box_job_group_init(world, &(box_job_group_desc_t){ .name = "slow" });
    box_job_group_t fast = box_job_group_init(world, &(box_job_group_desc_t){ .name = "fast" });
    test_assert(slow != 0);
    test_assert(fast != 0);
    test_assert(slow != fast);

    test_job_t job = { .index = 7 };
    test_int(box_job_submit(world, &(box_job_desc_t){
        .work = WorkHold, .complete = CompleteCount, .group = slow }), 0);
    test_int(box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx = &job, .group = fast }), 0);

    int32_t frames = 0;
    while (!order_count && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(order_count, 1);
    test_int(order[0], 7);
    test_int(complete_count, 1);
    test_int(box_jobs_pending(world), 1);
    test_int(box_job_group_working(world, slow), 1);
    test_int(box_job_group_working(world, fast), 0);

    ecs_os_ainc(&hold_release);
    while (box_jobs_pending(world) && frames < 10000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(complete_count, 2);
    test_int(box_job_group_working(world, slow), 0);

    ecs_fini(world);
}

void Jobs_newer_request_skips_completion(void)
{
    // test_fixes/job_groups
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 1), 0);
    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "loads" });
    ecs_entity_t e = ecs_new(world);

    box_job_submit(world, &(box_job_desc_t){ .work = WorkHold });
    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_int(hold_started, 1);
    test_job_t first = { .index = 1 }, second = { .index = 2 };
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &first,
        .group = group, .entity = e });
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &second,
        .group = group, .entity = e });
    ecs_os_ainc(&hold_release);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(work_count, 2);
    test_int(first.value, 0);
    test_int(second.value, 5);
    test_int(order_count, 1);
    test_int(order[0], 2);
    test_int(free_count, 2);

    ecs_fini(world);
}

void Jobs_cancel_skips_completion(void)
{
    // test_fixes/job_groups
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 1), 0);
    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "loads" });
    ecs_entity_t e = ecs_new(world);
    ecs_entity_t other = ecs_new(world);
    ecs_entity_t deleted = ecs_new(world);

    box_job_submit(world, &(box_job_desc_t){ .work = WorkHold });
    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_int(hold_started, 1);
    test_job_t a = { .index = 1 }, b = { .index = 2 }, c = { .index = 3 };
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &a,
        .group = group, .entity = e });
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &b,
        .group = group, .entity = other });
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &c,
        .group = group, .entity = deleted });
    box_job_cancel(world, group, e);
    ecs_delete(world, deleted);
    ecs_os_ainc(&hold_release);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(work_count, 3);
    test_int(a.value, 0);
    test_int(b.value, 5);
    test_int(c.value, 7);
    test_int(order_count, 1);
    test_int(order[0], 2);
    test_int(free_count, 3);

    ecs_fini(world);
}

void Jobs_cancel_taken_job_keeps_work(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 1), 0);
    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "loads" });
    ecs_entity_t e = ecs_new(world);

    box_job_submit(world, &(box_job_desc_t){
        .work = WorkHold, .complete = CompleteCount, .ctx_free = FreeCount, .group = group,
        .entity = e });
    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_int(hold_started, 1);
    box_job_cancel(world, group, e);
    ecs_os_ainc(&hold_release);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(work_count, 1);
    test_int(complete_count, 0);
    test_int(free_count, 1);

    ecs_fini(world);
}

void Jobs_cancel_skips_work_in_requests_group(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 1), 0);
    box_job_group_t loads = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "loads" });
    box_job_group_t reads = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "reads", .requests = loads });
    box_job_group_t unrelated = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "unrelated" });
    ecs_entity_t e = ecs_new(world);

    box_job_submit(world, &(box_job_desc_t){ .work = WorkHold });
    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_int(hold_started, 1);
    test_job_t a = { .index = 1 }, b = { .index = 2 }, c = { .index = 3 };
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &a,
        .group = reads, .entity = e });
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &c,
        .group = unrelated, .entity = e });
    box_job_cancel(world, loads, e);
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx_free = FreeCount, .ctx = &b,
        .group = loads, .entity = e });
    ecs_os_ainc(&hold_release);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(a.value, 0);
    test_int(b.value, 5);
    test_int(c.value, 7);
    test_int(work_count, 3);
    test_int(order_count, 2);
    test_int(free_count, 3);

    ecs_fini(world);
}

void Jobs_resubmit_after_skip_runs_work(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(box_jobs_set_workers(world, 1), 0);
    box_job_group_t group = box_job_group_init(world, &(box_job_group_desc_t){
        .name = "loads" });
    ecs_entity_t e = ecs_new(world);

    box_job_submit(world, &(box_job_desc_t){ .work = WorkHold });
    int32_t i;
    for (i = 0; i < 5000 && !*(volatile int32_t*)&hold_started; i ++) {
        ecs_sleepf(0.001);
    }

    test_job_t a = { .index = 1 }, b = { .index = 2 };
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx = &a, .group = group, .entity = e });
    box_job_cancel(world, group, e);
    ecs_os_ainc(&hold_release);

    int32_t frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(a.value, 0);
    box_job_submit(world, &(box_job_desc_t){
        .work = WorkJob, .complete = CompleteJob, .ctx = &b, .group = group, .entity = e });
    frames = 0;
    while (box_jobs_pending(world) && frames < 5000) {
        ecs_progress(world, 0);
        ecs_sleepf(0.001);
        frames ++;
    }

    test_int(b.value, 5);
    test_int(order_count, 1);
    test_int(order[0], 2);

    ecs_fini(world);
}
