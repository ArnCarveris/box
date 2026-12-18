#ifndef BOX_TERRAIN_FRAME_BUDGET_H
#define BOX_TERRAIN_FRAME_BUDGET_H

#include <math.h>
#include <stdint.h>

typedef struct box_terrain_work_t {
    double modifiers_ms, biome_ms, query_ms, tiles_ms;
    int32_t requests, superseded, oldest, cpu_pending, cached, uploads;
    int32_t generation, oldest_submit, latest_submit;
    double units, record_ms, main_ms, render_left, gpu_left;
    double service_ms, allowance_ms, planned_ms;
    int32_t edits, tiles, levels, samples, cells, lanes, dispatches, pages;
    int32_t pending, readbacks, peak_words;
} box_terrain_work_t;

typedef struct box_terrain_plan_t {
    box_terrain_work_t work;
    double render_rate, record_ms;
    int32_t cursor, minimum;
} box_terrain_plan_t;

static inline double box_terrain_estimate(double previous, double current)
{
    return previous > 0 ? previous + (current - previous) * (current > previous ? .3 : .08)
        : current;
}

#define BOX_TERRAIN_REFRESH_TILES (24)
#define BOX_TERRAIN_WORK_MS (8.3 - .3)

static inline double box_terrain_units(uint32_t samples, uint32_t materials)
{
    return (double)samples * (double)(materials + 2) / 32768.0;
}

static inline double box_terrain_control_ms(double units, uint32_t materials)
{
    return units * (materials <= 16 ? .014 : .05);
}

static inline double box_terrain_allowance(double planned, double pressure)
{
    double spare = BOX_TERRAIN_WORK_MS - pressure;
    double adjusted = planned + (spare > 0 ? .25 : .5) * spare;
    return fmin(BOX_TERRAIN_WORK_MS * .4, fmax(BOX_TERRAIN_WORK_MS * .1, adjusted));
}

static inline double box_terrain_left(double frame, double scheduled)
{
    return fmax(0, BOX_TERRAIN_WORK_MS - fmax(0, frame - scheduled));
}

#endif
