/**
 * @file LargeBatch.c
 * @brief Benchmark for frames of one key with as many instances as one batch holds, and more.
 *
 * Static unlit boxes of one key render into a 64x64 headless surface with the GPU waited for
 * every frame; instructions (macOS) are those the process retired over the measured frames,
 * frames the frames they ran.
 */

#include <box.h>
#include <bake_bench.h>
#include "../../bench.h"
#include "render.h"

/** Render frames of a number of static boxes of one key.
 *
 * @param b The benchmark
 * @param count Boxes of the scene
 */
static void bench_large(
    bench_t *b,
    int32_t count)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    bench_world_gpu(world);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 1200});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_scale = 0.05f, .near_ = 0.1f,
        .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .clear = {.enabled = true,
        .color = {0, 0, 0, 255}}, .culling = {.enabled = true, .min_dimension_px = 1}});
    Position *pos = ecs_os_malloc_n(Position, count);
    Box *box = ecs_os_malloc_n(Box, count);
    Rgb *rgb = ecs_os_malloc_n(Rgb, count);
    int32_t i;
    for (i = 0; i < count; i ++) {
        pos[i] = (Position){(float)(i % 1024) - 512, (float)((i / 1024) % 1024) - 512,
            -(float)(i / (1024 * 1024))};
        box[i] = (Box){0.8f, 0.8f, 0.8f};
        rgb[i] = (Rgb){255, 255, 255};
    }

    void *data[] = {pos, box, rgb};
    ecs_bulk_init(world, &(ecs_bulk_desc_t){
        .count = count,
        .ids = {ecs_id(Position), ecs_id(Box), ecs_id(Rgb)},
        .data = data
    });
    ecs_os_free(pos);
    ecs_os_free(box);
    ecs_os_free(rgb);
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1});
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    double frames = 0;
    uint64_t start = bench_instructions();
    bench_set_items(b, count);
    while (bench_iter(b)) {
        ecs_progress(world, 1.0f / 60);
        bench_gpu_wait(world, BOX_RENDER_BUFFER_FIRST);
        frames ++;
    }

    bench_counter(b, "instructions", (double)(bench_instructions() - start));
    bench_counter(b, "frames", frames);
    ecs_fini(world);
}

void LargeBatch_instances_1m(
    bench_t *b)
{
    // render_fixes/unbounded_batches
    bench_large(b, 1 << 20);
}

void LargeBatch_instances_1m5(
    bench_t *b)
{
    // render_fixes/unbounded_batches
    bench_large(b, (1 << 20) + (1 << 19));
}
