/**
 * @file audio/core/dsp.h
 * @brief Constants and small building blocks of the signal processing of the core: the
 * equal power pan and the white noise.
 */

#ifndef BOX_AUDIO_CORE_DSP_H
#define BOX_AUDIO_CORE_DSP_H

#include "core.h"

/** Pi */
#define BOX_AUDIO_PI 3.14159265358979323846

/** Square root of 2 */
#define BOX_AUDIO_SQRT2 1.41421356237309504880

/** log2(e), for exp by box_audio_synth_exp2 */
#define BOX_AUDIO_LOG2E 1.4426950408889634074

/** Octaves of level per dB, log2(10) / 20 */
#define BOX_AUDIO_DB_OCTAVES 0.16609640474436813

/** Equal power gains of a pan, 1 for both channels at the center and sqrt 2 at a side.
 *
 * @param pan Pan, -1..1
 * @param left Receives the gain of the left channel
 * @param right Receives the gain of the right channel
 */
static inline void box_audio_pan(
    double pan,
    float *left,
    float *right)
{
    double turns;
    if (pan == 0) {
        *left = 1;
        *right = 1;
    } else if (pan <= -1) {
        *left = (float)BOX_AUDIO_SQRT2;
        *right = 0;
    } else if (pan >= 1) {
        *left = 0;
        *right = (float)BOX_AUDIO_SQRT2;
    } else {
        turns = (pan + 1) * 0.125;
        *left = (float)(BOX_AUDIO_SQRT2 * box_audio_core_sin(turns + 0.25));
        *right = (float)(BOX_AUDIO_SQRT2 * box_audio_core_sin(turns));
    }
}

/** Next value of a white noise, xorshift32.
 *
 * @param state The state, never 0
 * @return A value in -1..1
 */
static inline float box_audio_noise(
    uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;

    return (float)(int32_t)x * (1.0f / 2147483648.0f);
}

#endif
