/**
 * @file terrain/frame_budget.h
 * @brief Work estimates and frame budgets for terrain updates.
 */

#ifndef BOX_TERRAIN_FRAME_BUDGET_H
#define BOX_TERRAIN_FRAME_BUDGET_H

#include <math.h>
#include <stdint.h>

/** Measurements and counters for one frame of terrain work */
typedef struct box_terrain_work_t {
    double modifiers_ms, biome_ms, query_ms, tiles_ms; /**< Main thread times of terrain passes
                                 *   in milliseconds */
    int32_t requests, superseded, oldest, cpu_pending, cached, uploads; /**< Requests,
                                 *   replacements, age, backlog, hits and uploads */
    int32_t generation, oldest_submit, latest_submit; /**< Generation and submission frame range */
    double units, record_ms, main_ms, render_left, gpu_left; /**< Work estimate, recorded time
                                 *   and remaining frame budgets */
    double service_ms, allowance_ms, planned_ms; /**< Service, available and planned time in
                                 *   milliseconds */
    int32_t edits, tiles, levels, samples, cells, lanes, dispatches, pages; /**< Submitted work
                                 *   counts by stage */
    int32_t pending, readbacks, peak_words; /**< Outstanding work, readbacks and peak scratch
                                 *   usage */
} box_terrain_work_t;

/** Estimates and scheduling state for terrain generation */
typedef struct box_terrain_plan_t {
    box_terrain_work_t work;    /**< Work measured in the current frame */
    double render_rate, record_ms; /**< Estimated throughput and recording cost */
    int32_t cursor, minimum;    /**< Resume index and minimum work per frame */
} box_terrain_plan_t;

/** Smooth a terrain work estimate against the latest measurement.
 *
 * @param previous Previous estimate
 * @param current Latest measurement
 * @return Updated estimate
 */
static inline double box_terrain_estimate(
    double previous,
    double current)
{
    return previous > 0 ? previous + (current - previous) * (current > previous ? .3 : .08)
        : current;
}

#define BOX_TERRAIN_REFRESH_TILES (24)
#define BOX_TERRAIN_WORK_MS (8.3 - .3)

/** Scale the resolve workload by material count.
 *
 * @param samples Number of samples
 * @param materials Number of material lanes
 * @return Estimated work units
 */
static inline double box_terrain_units(
    uint32_t samples,
    uint32_t materials)
{
    return (double)samples * (double)(materials + 2) / 32768.0;
}

/** Estimate the time required to generate terrain control data.
 *
 * @param units Estimated work units
 * @param materials Number of material lanes
 * @return Milliseconds
 */
static inline double box_terrain_control_ms(
    double units,
    uint32_t materials)
{
    return units * (materials <= 16 ? .014 : .05);
}

/** Compute the available terrain budget under load.
 *
 * @param planned Planned time in milliseconds
 * @param pressure Measured load in milliseconds
 * @return Allowed work time
 */
static inline double box_terrain_allowance(
    double planned,
    double pressure)
{
    double spare = BOX_TERRAIN_WORK_MS - pressure;
    double adjusted = planned + (spare > 0 ? .25 : .5) * spare;

    return fmin(BOX_TERRAIN_WORK_MS * .4, fmax(BOX_TERRAIN_WORK_MS * .1, adjusted));
}

/** Compute the unscheduled part of the frame budget.
 *
 * @param frame Frame duration in milliseconds
 * @param scheduled Time already scheduled in milliseconds
 * @return Remaining time
 */
static inline double box_terrain_left(
    double frame,
    double scheduled)
{
    return fmax(0, BOX_TERRAIN_WORK_MS - fmax(0, frame - scheduled));
}

#endif
