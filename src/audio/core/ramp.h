/**
 * @file audio/core/ramp.h
 * @brief Linear ramps of the core, which smooth a change of a gain or a parameter.
 */

#ifndef BOX_AUDIO_CORE_RAMP_H
#define BOX_AUDIO_CORE_RAMP_H

#include <stdint.h>

/** A value that moves linearly to its target over a number of frames */
typedef struct box_audio_ramp_t {
    float value;   /**< Current value */
    float target;  /**< Value it moves to */
    float step;    /**< Change per frame */
    int32_t left;  /**< Frames until it reaches the target, 0 when it is there */
} box_audio_ramp_t;

/** Move a ramp to a target over a number of frames.
 *
 * @param ramp The ramp
 * @param target The target
 * @param frames Frames to reach it, at least 1
 */
static inline void box_audio_ramp_to(
    box_audio_ramp_t *ramp,
    float target,
    int32_t frames)
{
    ramp->target = target;
    if (ramp->value == target) {
        ramp->left = 0;
        ramp->step = 0;
    } else {
        ramp->left = frames > 0 ? frames : 1;
        ramp->step = (target - ramp->value) / (float)ramp->left;
    }
}

/** Set a ramp to a value at once.
 *
 * @param ramp The ramp
 * @param value The value
 */
static inline void box_audio_ramp_set(
    box_audio_ramp_t *ramp,
    float value)
{
    ramp->value = value;
    ramp->target = value;
    ramp->step = 0;
    ramp->left = 0;
}

/** Advance a ramp by a frame.
 *
 * @param ramp The ramp
 * @return Its value for the frame
 */
static inline float box_audio_ramp_next(
    box_audio_ramp_t *ramp)
{
    if (ramp->left > 0) {
        ramp->left --;
        ramp->value = ramp->left ? ramp->value + ramp->step : ramp->target;
    }

    return ramp->value;
}

/** Get the frames of a block over which a ramp still moves. After as many calls of
 * box_audio_ramp_next its value is its target and stays there, so a loop can take the values
 * of a ramping run from box_audio_ramp_next and those of the rest of the block from value.
 *
 * @param ramp The ramp
 * @param frames Frames of the block
 * @return Frames of the block until the ramp reaches its target, 0 when it is there
 */
static inline int32_t box_audio_ramp_run(
    const box_audio_ramp_t *ramp,
    int32_t frames)
{
    return ramp->left < frames ? ramp->left : frames;
}

/** Widen the ramping run of a block to the frames over which another ramp still moves, for a
 * loop that advances several ramps by every frame.
 *
 * @param ramp The ramp
 * @param run Ramping run of the other ramps
 * @param frames Frames of the block
 * @return Frames of the block until every one of the ramps reaches its target
 */
static inline int32_t box_audio_ramp_join(
    const box_audio_ramp_t *ramp,
    int32_t run,
    int32_t frames)
{
    int32_t own = box_audio_ramp_run(ramp, frames);

    return own > run ? own : run;
}

/** Get the value of a ramp at a frame of a block that advances it by every frame: the next
 * value in the ramping run of the block, the target it reached after it.
 *
 * @param ramp The ramp
 * @param frame The frame of the block
 * @param run Ramping run of the block, from box_audio_ramp_run or box_audio_ramp_join
 * @return Its value for the frame
 */
static inline float box_audio_ramp_at(
    box_audio_ramp_t *ramp,
    int32_t frame,
    int32_t run)
{
    return frame < run ? box_audio_ramp_next(ramp) : ramp->value;
}

#endif
