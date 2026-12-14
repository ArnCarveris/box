/**
 * @file Shadow.c
 * @brief Benchmarks for the cost of the cascaded shadow pass and the spot and point light shadow
 * atlas.
 *
 * A headless world renders the field of 100k static boxes of bench_field into a 1280x720
 * offscreen surface on the main thread, and waits for the GPU after every frame by reading back
 * a word of the first instance buffer, so a case measures a whole frame: extract, shadow and
 * forward pass. The field with sun shadows alone is Cull.shadows_100k.
 */

#include <box.h>
#include <bake_bench.h>
#include "../../bench.h"
#include "render.h"
#include "bench_field.h"

/** Render frames of the field lit by a sun, with or without shadows, and optionally by shadowed
 * spot or point lights.
 *
 * @param b The benchmark
 * @param shadows Whether the view renders shadows
 * @param spots Whether 16 spot lights with shadows light the boxes too
 * @param points Whether 8 point lights with shadows light the boxes too
 */
static void bench_shadow(
    bench_t *b,
    bool shadows,
    bool spots,
    bool points)
{
    ecs_world_t *world = bench_field(&(bench_field_desc_t){
        .fov = 50, .shadows = shadows, .spots = spots, .points = points });
    bench_set_items(b, BENCH_FIELD_X * BENCH_FIELD_Z);
    while (bench_iter(b)) {
        ecs_progress(world, 0);
        bench_gpu_wait(world, BOX_RENDER_BUFFER_FIRST);
    }

    ecs_fini(world);
}

void Shadow_off_100k(
    bench_t *b)
{
    // lighting/shadows
    bench_shadow(b, false, false, false);
}

void Shadow_spots_16_100k(
    bench_t *b)
{
    // lighting/shadows
    bench_shadow(b, true, true, false);
}

void Shadow_points_8_100k(
    bench_t *b)
{
    // lighting/shadows
    bench_shadow(b, true, false, true);
}
