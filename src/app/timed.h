/**
 * @file app/timed.h
 * @brief A timed run: wait until the frames settle, then sample the intervals of a number of
 * frames. PerfRun and the ablate command time their frames with it.
 */

#ifndef BOX_APP_TIMED_H
#define BOX_APP_TIMED_H

#include <box.h>
#include "../render/stats.h"

/** Where a timed run is */
typedef enum box_timed_phase_t {
    BoxTimedSettle = 0,     /**< Waiting for settled frames in a row */
    BoxTimedMeasure,        /**< Sampling the frame intervals */
    BoxTimedDone            /**< Sampled every frame */
} box_timed_phase_t;

/** What a frame did to a timed run */
typedef enum box_timed_event_t {
    BoxTimedSettling = 0,   /**< The frame settled or not, no frame is sampled yet */
    BoxTimedBegin,          /**< The run settled, the next frame is the first sampled */
    BoxTimedSample,         /**< The frame was sampled */
    BoxTimedEnd             /**< The frame was the last sampled */
} box_timed_event_t;

/** Settings of a timed run */
typedef struct box_timed_desc_t {
    int32_t settle;         /**< Settled frames in a row before the sampling */
    int32_t frames;         /**< Frames sampled */
    int32_t timeout;        /**< Frames the run may wait for the settling before it samples
                             *   anyway, marked unsettled, 0 for no limit */
    bool loads;             /**< A blocking task, a pipeline being created or a new pipeline or
                             *   shader module unsettles a frame, not only a progressing bake */
    bool strict;            /**< A frame that is not settled while sampling starts the settling
                             *   over */
} box_timed_desc_t;

/** State of a timed run, zero initialized */
typedef struct box_timed_t {
    box_timed_desc_t desc;  /**< The settings */
    box_timed_phase_t phase; /**< Where the run is */
    int32_t stable;         /**< Settled frames in a row */
    int32_t waited;         /**< Frames since the run started */
    bool unsettled;         /**< The sampling began without settling */
    bool stalled;           /**< The bakes were given up on at the last frame */
    int64_t pipelines;      /**< Pipelines the GPU created at the last frame */
    int64_t compiles;       /**< Shader modules the GPU compiled at the last frame */
    box_render_bake_progress_t bake; /**< Progress of the bakes */
    ecs_vec_t samples;      /**< Sampled frame intervals in milliseconds, of double */
} box_timed_t;

/** Start a timed run, or start it over: throw away the samples and wait for the settling.
 *
 * @param timed The run
 * @param desc The settings
 */
void box_timed_start(
    box_timed_t *timed,
    const box_timed_desc_t *desc);

/** Advance a timed run by a frame, once at the end of every frame.
 *
 * @param world The world
 * @param timed The run
 * @param interval_ms Interval of the frame in milliseconds, sampled while the run samples
 * @return What the frame did to the run
 */
box_timed_event_t box_timed_frame(
    ecs_world_t *world,
    box_timed_t *timed,
    double interval_ms);

/** Free the samples of a timed run.
 *
 * @param timed The run
 */
void box_timed_fini(
    box_timed_t *timed);

#endif
