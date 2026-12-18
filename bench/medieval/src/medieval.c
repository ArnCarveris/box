#include <box.h>
#include "render/render.h"
#include "app/stats.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { Warmup, Steady, Near, Far, Zoom, Place, Move, Resize, Delete, Drain, Selected, Bend, River, Forest, House, Mask, Mound, Settled, Between,
    Converge, Seam, Corner, FadeAction, Lane, Width, Priority, Falloff, Paving, Bank, Travel,
    Topology, Alternate, Teleport, HoldSelection, Phases };
static const char *names[] = {
    "warmup", "steady", "near", "far", "zoom", "place", "move", "resize", "delete",
    "drain", "selected", "bend", "river", "forest", "house", "mask", "mound", "settled", "transition",
    "converge", "seam", "corner", "opacity", "lane", "width", "priority", "falloff", "paving",
    "bank", "travel", "topology", "alternate", "teleport", "focused"
};

typedef struct {
    int phase, timing_age;
    double wall, main, render, wait;
    int pending, over_budget, query_pending;
    int64_t bytes, query_bytes;
    box_render_gpu_timing_t gpu;
} sample_t;

enum { Capacity = 4096 };
static sample_t samples[Capacity];
static bool finished, invalid;
static int64_t last_packet = -1;
static bool queued;
static int missed, idle;
static int expected[Phases];

static void workload(ecs_world_t *world) {
    bool city = ecs_lookup(world, "cityTrial") != 0;
    bool town = ecs_lookup(world, "townTrial") != 0;
    bool paths = ecs_lookup(world, "pathsTrial") != 0;
    bool life = ecs_lookup(world, "lifeTrial") != 0;
    if (ecs_lookup(world, "riverTrial")) {
        for (int i = Selected; i <= Settled; i ++) expected[i] = 96;
        expected[Between] = 140;
        return;
    }
    expected[Steady] = expected[Near] = expected[Far] = 180;
    expected[Zoom] = 184;
    if (city || town || paths || life) expected[HoldSelection] = 180;
    if (city) {
        expected[Mask] = expected[Seam] = expected[Corner] = expected[FadeAction] = 96;
    } else if (town) {
        for (int i = Lane; i <= Travel; i ++) expected[i] = 96;
    } else if (paths) {
        expected[Bend] = expected[River] = expected[Width] = expected[Travel] = 96;
        expected[Topology] = 96;
        expected[Alternate] = 240;
        expected[Teleport] = 96;
    } else {
        int kinds = life ? 6 : 1;
        expected[Place] = expected[Delete] = kinds * 32;
        expected[Move] = expected[Resize] = kinds * 96;
    }
}

static void report(int count) {
    const char *path = getenv("BOX_TERRAIN_TRACE");
    FILE *trace = path ? fopen(path, "w") : NULL;
    if (path && !trace) {
        perror(path);
        invalid = true;
    }
    if (trace) {
        fprintf(trace, "frame,phase,wall,main,render,wait,gpu,span,passes,pending,over_budget,bytes,terrain_ms,record_ms,edits,resolves,levels,cells,samples,lanes,dispatches,pages,queued,readbacks,scratch,render_left,gpu_left,generation,requests,superseded,cpu_pending,oldest,oldest_submit,latest_submit,modifiers_ms,biome_ms,tiles_ms,query_ms,cached,height_bytes,query_pending,query_bytes,gpu_gap,timing_age,labels\n");
    }
    int counts[Phases] = {0};
    for (int i = 0; i < count; i ++) {
        const sample_t *s = &samples[i];
        const box_render_gpu_timing_t *g = &s->gpu;
        counts[s->phase] ++;
        if (s->phase == Warmup || s->phase == Drain) {
            continue;
        }
        if (!g->passes || g->incomplete || g->frame != i) {
            fprintf(stderr, "Incomplete GPU timing for frame %d (%d passes)\n", i, g->passes);
            invalid = true;
        }
        if (trace) {
            const box_terrain_work_t *w = &g->terrain;
            fprintf(trace, "%d,%s,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%d,%lld,",
                i, names[s->phase], s->wall, s->main, s->render, s->wait, g->busy_ms,
                g->span_ms, g->passes, s->pending, s->over_budget, (long long)s->bytes);
            fprintf(trace, "%.6f,%.6f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.6f,%.6f,",
                w->main_ms, w->record_ms, w->edits, w->tiles, w->levels, w->cells, w->samples,
                w->lanes, w->dispatches, w->pages, w->pending, w->readbacks, w->peak_words * 4,
                w->render_left, w->gpu_left);
            fprintf(trace, "%d,%d,%d,%d,%d,%d,%d,%.6f,%.6f,%.6f,%.6f,%d,%d,%d,%lld,",
                w->generation, w->requests, w->superseded, w->cpu_pending, w->oldest,
                w->oldest_submit, w->latest_submit, w->modifiers_ms, w->biome_ms, w->tiles_ms,
                w->query_ms, w->cached, w->uploads, s->query_pending, (long long)s->query_bytes);
            const box_render_gpu_timing_t *prev = i ? &samples[i - 1].gpu : NULL;
            if (prev && prev->passes && !prev->incomplete && prev->frame == i - 1) {
                fprintf(trace, "%.6f", g->begin_ms - prev->begin_ms - prev->span_ms);
            }
            fprintf(trace, ",%d,\"", s->timing_age);
            for (int j = 0; j < g->labels; j ++) {
                fprintf(trace, "%s=%.6f|", g->label[j], g->label_ms[j]);
            }
            fprintf(trace, "\"\n");
        }
    }
    if (trace && fclose(trace)) {
        invalid = true;
    }
    if (counts[Warmup] != 600 || counts[Drain] < 32) {
        fprintf(stderr, "Invalid warmup or drain duration\n");
        invalid = true;
    }
    const char *metrics[] = {"wall", "main", "render", "gpu"};
    printf("3840x2160    frames   mean    p95    p99     max   worst   >8.3ms\n");
    for (int phase = Steady; phase < Phases; phase ++) {
        if (phase == Drain || (!counts[phase] && !expected[phase])) {
            continue;
        }
        if (phase != Converge && counts[phase] != expected[phase]) {
            fprintf(stderr, "Expected %d frames for %s, got %d\n",
                expected[phase], names[phase], counts[phase]);
            invalid = true;
        }
        for (int k = 0; k < 4; k ++) {
            double values[Capacity], peak = -1;
            int n = 0, worst = 0, late = 0;
            for (int i = 0; i < count; i ++) {
                const sample_t *s = &samples[i];
                if (s->phase != phase) {
                    continue;
                }
                double v = k == 0 ? s->wall : k == 1 ? s->main :
                    k == 2 ? s->render : s->gpu.busy_ms;
                if (v > peak) {
                    peak = v;
                    worst = i;
                }
                values[n ++] = v;
                late += v > 8.3;
            }
            if (n) {
                box_series_stats_t stats;
                box_series_stats(values, n, &stats);
                printf("%-11s %-6s %4d %7.2f %6.2f %6.2f %7.2f %6d %6d\n",
                    names[phase], metrics[k], n, stats.mean, stats.p95, stats.p99,
                    stats.max, worst, late);
                missed += late;
            }
        }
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
            samples[timing[i].frame].timing_age = frame - (int)timing[i].frame;
            if (timing[i].frame > last_packet) {
                last_packet = timing[i].frame;
                const box_terrain_work_t *w = &timing[i].terrain;
                queued = w->pending || w->readbacks || w->cpu_pending;
            }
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
    if (!phase || *phase < Warmup || *phase >= Phases) {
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
        invalid |= *phase > Warmup && *phase != Drain;
    }
    ecs_entity_t ground = ecs_lookup(world, "ground");
    if (!ground) ground = ecs_lookup(world, "v2_terrain");
    const TerrainStatus *status = ground ? ecs_get(world, ground, TerrainStatus) : NULL;
    if (status) {
        s->pending = status->pending;
        s->over_budget = status->over_budget;
        s->bytes = status->gpu_bytes;
    }
    const TerrainQueryStatus *queries = ground ? ecs_get(world, ground, TerrainQueryStatus) : NULL;
    if (queries) {
        s->query_pending = queries->pending;
        s->query_bytes = queries->cpu_bytes;
    }
    s->wait = box_frame_sample(&load->gpu, 0);
    s->main = box_frame_sample(&load->main, 0);
    s->render = box_frame_sample(&load->render, 0);
    if (*phase != Drain) return;
    if (s->pending || s->query_pending || queued) {
        idle = 0;
    } else {
        idle ++;
    }
    if (idle < 5 && (ecs_lookup(world, "riverTrial") || ecs_lookup(world, "cityTrial") ||
        ecs_lookup(world, "pathsTrial") || ecs_lookup(world, "townTrial") ||
        ecs_lookup(world, "lifeTrial"))) s->phase = Converge;
    if (idle >= 37) {
        workload(world);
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
