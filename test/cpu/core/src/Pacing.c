/**
 * @file Pacing.c
 * @brief Tests for the sleep a headless process inserts when it exceeds its CPU budget.
 */

#include <box.h>
#include <app.h>
#include <bake_test.h>

/** Fake wall clock of the pacing cases, in nanoseconds */
static uint64_t pacing_now = 0;

/** Read the fake wall clock, which advances one microsecond per read.
 *
 * @param time Receives the time
 */
static void PacingTime(
    ecs_time_t *time)
{
    pacing_now += 1000;
    time->sec = (uint32_t)(pacing_now / 1000000000);
    time->nanosec = (uint32_t)(pacing_now % 1000000000);
}

/** Sleep of the pacing cases, which returns at once.
 *
 * @param sec Seconds
 * @param nanosec Nanoseconds
 */
static void PacingSleep(
    int32_t sec,
    int32_t nanosec)
{
    (void)sec;
    (void)nanosec;
}

void Pacing_sleep_over_budget(void) {
    // engine_core/app
    test_flt(box_app_pace(0.02, 0.02, 50), 0.02);
    test_flt(box_app_pace(0.03, 0.01, 100), 0.02);
}

void Pacing_no_sleep_within_budget(void) {
    // engine_core/app
    test_flt(box_app_pace(0.01, 0.02, 50), 0);
    test_flt(box_app_pace(0.02, 0.02, 100), 0);
}

void Pacing_budget_above_one_core(void) {
    // engine_core/app
    test_flt(box_app_pace(0.04, 0.02, 200), 0);
    test_flt(box_app_pace(0.06, 0.02, 200), 0.01);
}

void Pacing_never_sleeps(void) {
    // engine_core/app
    const App apps[] = {
        { .headless = true, .frames = 6, .cpu_budget = 50, .unguarded = true, .unpaced = true },
        { .frames = 6, .cpu_budget = 50 }
    };
    int32_t i, f;
    for (i = 0; i < 2; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        ecs_os_api_get_time_t get_time = ecs_os_api.get_time_;
        ecs_os_api_sleep_t sleep = ecs_os_api.sleep_;
        ecs_singleton_set_ptr(world, App, &apps[i]);
        ecs_time_t start;
        ecs_os_get_time(&start);
        pacing_now = (uint64_t)start.sec * 1000000000 + start.nanosec;
        ecs_os_api.get_time_ = PacingTime;
        ecs_os_api.sleep_ = PacingSleep;
        for (f = 0; f < 6; f ++) {
            ecs_progress(world, 0);
        }

        ecs_os_api.get_time_ = get_time;
        ecs_os_api.sleep_ = sleep;
        test_flt(ecs_singleton_get(world, AppStatus)->slept, 0);
        ecs_fini(world);
    }
}
