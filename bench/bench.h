/**
 * @file bench.h
 * @brief Helpers the benchmark projects share: the worlds they run, the GPU wait at the end of a
 * frame, the instructions and system times they count and their random numbers.
 */

#ifndef BOX_BENCH_H
#define BOX_BENCH_H

#include <box.h>
#include <bake_bench.h>
#include "../src/render/render.h"
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif

/** Accept a packet without rendering it.
 *
 * @param ctx Unused
 * @param packet The packet
 */
static inline void bench_drop(
    void *ctx,
    const box_render_packet_t *packet)
{
    (void)ctx;
    (void)packet;
}

/** Render the packets of a world with a backend that drops them, so the frames measure the
 * main thread.
 *
 * @param world The world
 */
static inline void bench_world_dropped(
    ecs_world_t *world)
{
    box_render_backend_t backend = { .render = bench_drop };
    box_render_set_backend(world, &backend);
}

/** Run a world without a window and without pacing its frames.
 *
 * @param world The world
 */
static inline void bench_world_headless(
    ecs_world_t *world)
{
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
}

/** Run a world without a window and without pacing its frames, rendering with the GPU on the
 * main thread with two packets in flight.
 *
 * @param world The world
 */
static inline void bench_world_gpu(
    ecs_world_t *world)
{
    bench_world_headless(world);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
}

/** Wait until the GPU rendered the last frame: sync the renderer and read back a word of a
 * buffer.
 *
 * @param world The world
 * @param buffer Handle of the buffer to read from
 */
static inline void bench_gpu_wait(
    ecs_world_t *world,
    uint32_t buffer)
{
    uint32_t word = 0;
    box_render_sync(world);
    box_render_gpu_read_buffer(world, buffer, 0, sizeof(word), &word);
    bench_keep(word);
}

/** Get the instructions the process retired so far.
 *
 * @return The instructions, 0 where the platform does not count them
 */
static inline uint64_t bench_instructions(void)
{
    uint64_t result = 0;
#ifdef __APPLE__
    struct rusage_info_v4 info;
    if (!proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t*)&info)) {
        result = info.ri_instructions;
    }
#endif

    return result;
}

/** Get the time a system spent in the last frame, over every stage.
 *
 * @param world The world
 * @param system The system, 0 for none
 * @return Seconds the system spent in the last frame, 0 without the system
 */
static inline double bench_system_seconds(
    const ecs_world_t *world,
    ecs_entity_t system)
{
    const ecs_system_t *s = system ? ecs_system_get(world, system) : NULL;
    double result = 0;
    int32_t i;
    for (i = 0; s && i < ecs_vec_count(&s->time_spent); i ++) {
        result += (double)*ecs_vec_get_t(&s->time_spent, ecs_ftime_t, i);
    }

    return result;
}

/** Get the next number of a linear congruential generator.
 *
 * @param seed The state of the generator
 * @return A number in [0, 1)
 */
static inline float bench_random(
    uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;

    return (float)(*seed >> 8) / 16777216.0f;
}

#endif
