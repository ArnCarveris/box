#ifndef BOX_TERRAIN_FRAME_BUDGET_H
#define BOX_TERRAIN_FRAME_BUDGET_H

#include <math.h>

typedef struct box_terrain_work_t {
    double modifiers_ms, biome_ms, query_ms, tiles_ms;
    int32_t requests, superseded, oldest, cpu_pending, cached, uploads;
    int32_t generation, oldest_submit, latest_submit;
    double units, record_ms, main_ms, render_left, gpu_left;
    int32_t edits, tiles, levels, samples, cells, lanes, dispatches, pages;
    int32_t pending, readbacks, peak_words;
} box_terrain_work_t;

typedef struct box_terrain_plan_t {
    box_terrain_work_t work;
    double gpu_base, gpu_rate, render_rate, record_ms;
    int32_t cursor, minimum;
} box_terrain_plan_t;

static inline double box_terrain_estimate(double previous, double current)
{
    return previous > 0 ? previous + (current - previous) * (current > previous ? .3 : .08)
        : current;
}

static inline double box_terrain_left(double frame, double scheduled)
{
    return fmax(0, 8.3 - .3 - fmax(0, frame - scheduled));
}

#endif
