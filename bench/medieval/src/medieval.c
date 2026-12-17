#include <box.h>
#include "render/render.h"
#include "app/stats.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { Warmup, Steady, Near, Far, Zoom, Place, Move, Resize, Delete, Drain };
static const char *names[] = {
    "warmup", "steady", "near", "far", "zoom", "place", "move", "resize", "delete"
};

typedef struct {
    int phase;
    double wall, main, render;
    box_render_gpu_timing_t gpu;
} sample_t;

enum { Capacity = 4096 };
static sample_t samples[Capacity];
static bool finished, invalid;
static int missed;

static void report(int count) {
    printf("3840x2160, milliseconds, CPU and GPU columns are means\n");
    printf("phase   frames  main   render    GPU   wall   p50    p99     max  >8.3ms"
           "    peak main/render/GPU    leading GPU passes\n");
    for (int phase = Steady; phase < Drain; phase ++) {
        double intervals[Capacity], main = 0, render = 0, gpu = 0;
        int n = 0, late = 0, timed = 0, passes = 0;
        double peak_main = 0, peak_render = 0, peak_gpu = 0;
        const char *labels[BOX_RENDER_GPU_TIMING_LABELS];
        double totals[BOX_RENDER_GPU_TIMING_LABELS] = {0};
        for (int i = 0; i < count; i ++) {
            const sample_t *s = &samples[i];
            if (s->phase == phase) {
                intervals[n ++] = s->wall;
                main += s->main;
                render += s->render;
                const box_render_gpu_timing_t *g = &s->gpu;
                gpu += g->busy_ms;
                timed += g->passes > 0;
                peak_main = fmax(peak_main, s->main);
                peak_render = fmax(peak_render, s->render);
                peak_gpu = fmax(peak_gpu, g->busy_ms);
                for (int j = 0; j < g->labels; j ++) {
                    int k = 0;
                    while (k < passes && strcmp(g->label[j], labels[k])) {
                        k ++;
                    }
                    if (k < BOX_RENDER_GPU_TIMING_LABELS) {
                        if (k == passes) {
                            labels[passes ++] = g->label[j];
                        }
                        totals[k] += g->label_ms[j];
                    }
                }
                late += s->wall > 8.3;
            }
        }
        if (!n) {
            fprintf(stderr, "Missing phase %s\n", names[phase]);
            invalid = true;
            continue;
        }
        box_series_stats_t stats;
        box_series_stats(intervals, n, &stats);
        printf("%-8s %5d %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %7.2f %5d",
            names[phase], n, main / n, render / n, timed ? gpu / timed : 0,
            stats.mean, stats.p50, stats.p99, stats.max, late);
        printf("   %6.2f %6.2f %6.2f ", peak_main, peak_render, peak_gpu);
        for (int j = 0; timed && j < 3 && j < passes; j ++) {
            int best = 0;
            for (int k = 1; k < passes; k ++) {
                if (totals[k] > totals[best]) {
                    best = k;
                }
            }
            const char *file = strrchr(labels[best], '/');
            printf("  %s %.2f", file ? file + 1 : labels[best], totals[best] / timed);
            totals[best] = -1;
        }
        printf("\n");
        if (timed != n) {
            invalid = true;
            printf("GPU timestamps for %d of %d frames\n", timed, n);
        }
        missed += late;
    }
    finished = !invalid;
}

static void measure(ecs_iter_t *it) {
    ecs_world_t *world = it->world;
    int frame = (int)ecs_get_world_info(world)->frame_count_total - 1;
    box_render_gpu_options_t options;
    if (box_render_gpu_get_options(world, &options) && !options.timing) {
        options.timing = true;
        box_render_gpu_set_options(world, &options);
    }
    box_render_gpu_timing_t timing[32];
    int n = box_render_gpu_timings(world, timing, 32);
    for (int i = 0; i < n; i ++) {
        if (timing[i].frame >= 0 && timing[i].frame < Capacity) {
            samples[timing[i].frame].gpu = timing[i];
        }
    }
    if (frame < 0) {
        return;
    }
    if (frame >= Capacity) {
        fprintf(stderr, "Workload did not finish within %d frames\n", Capacity);
        ecs_quit(world);
        return;
    }
    ecs_entity_t trial = ecs_lookup(world, "trial");
    ecs_entity_t type = ecs_lookup(world, "Trial");
    const int32_t *phase = trial && type ? ecs_get_id(world, trial, type) : NULL;
    if (!phase || *phase < Warmup || *phase > Drain) {
        fprintf(stderr, "Expected a run-*.flecs benchmark workload\n");
        ecs_quit(world);
        return;
    }
    const LoadSamples *load = ecs_singleton_get(world, LoadSamples);
    if (*phase != Warmup) {
        ecs_entity_t window = ecs_lookup(world, "window");
        const SurfaceStatus *surface = window ? ecs_get(world, window, SurfaceStatus) : NULL;
        if (!surface || surface->render_width != BOX_APP_BENCHMARK_WIDTH ||
            surface->render_height != BOX_APP_BENCHMARK_HEIGHT || !load) {
            fprintf(stderr, "Expected a 3840x2160 render surface and load samples\n");
            ecs_quit(world);
            return;
        }
    }
    if (!load) {
        return;
    }
    sample_t *s = &samples[frame];
    s->phase = *phase;
    s->wall = ecs_singleton_get(world, FrameTiming)->interval_ms;
    if (!isfinite(s->wall) || s->wall <= 0) {
        invalid |= *phase > Warmup && *phase < Drain;
    }
    s->main = box_frame_sample(&load->main, 0);
    s->render = box_frame_sample(&load->render, 0);
    if (*phase == Drain && frame >= 32 && samples[frame - 32].phase == Drain) {
        report(frame);
        ecs_quit(world);
    }
}

static void start(ecs_world_t *world) {
    App *app = ecs_singleton_get_mut(world, App);
    app->unpaced = true;
    app->headless = true;
    app->no_hot_reload = true;
    app->fail_on_error = true;
    app->surface_width = BOX_APP_BENCHMARK_WIDTH;
    app->surface_height = BOX_APP_BENCHMARK_HEIGHT;
    app->timeout = 180;
    ecs_singleton_modified(world, App);
    ecs_system(world, { .phase = EcsOnLoad, .run = measure, .immediate = true });
}

int main(int argc, char *argv[]) {
    ecs_log_set_level(-2);
    int result = box_app_main(argc, argv, &(box_app_main_desc_t){ .start = start });
    return result ? result : !finished ? 1 : missed ? 2 : 0;
}
