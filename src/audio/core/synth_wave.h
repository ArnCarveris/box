/**
 * @file audio/core/synth_wave.h
 * @brief The waves of the oscillators of the synth source, one frame at a time: band limited
 * saws, squares, pulses and triangles with their polyBLEP and polyBLAMP, wavetables read across
 * their mip levels, hard sync, the sub oscillator and the phase that advances them. Private to
 * src/audio/core; included by synth_render.c.
 */

#ifndef BOX_AUDIO_CORE_SYNTH_WAVE_H
#define BOX_AUDIO_CORE_SYNTH_WAVE_H

#include "synth_internal.h"

/** Inline a function of the render of the synth, so the kernels of a run fold into one loop */
#if defined(__GNUC__) || defined(__clang__)
#define BOX_AUDIO_SYNTH_INLINE inline __attribute__((always_inline))
#else
#define BOX_AUDIO_SYNTH_INLINE inline
#endif

/** The correction of polyBLEP for a step of the wave at phase 0.
 *
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame
 * @return The correction
 */
static inline float box_audio_synth_blep(
    double t,
    double dt)
{
    float result = 0;
    if (t < dt) {
        t /= dt;
        result = (float)(t + t - t * t - 1);
    } else if (t > 1 - dt) {
        t = (t - 1) / dt;
        result = (float)(t * t + t + t + 1);
    }

    return result;
}

/** The correction of polyBLAMP for a corner of the wave at phase 0, the integral of the
 * polyBLEP: a change of the slope by 1 per frame.
 *
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame
 * @return The correction
 */
static inline float box_audio_synth_blamp(
    double t,
    double dt)
{
    float result = 0;
    if (t < dt) {
        t = t / dt - 1;
        result = (float)(t * t * t * (-1.0 / 3));
    } else if (t > 1 - dt) {
        t = (t - 1) / dt + 1;
        result = (float)(t * t * t * (1.0 / 3));
    }

    return result;
}

/** Render a frame of a pulse, a square that is high for a share of its period other than half,
 * without its DC: a step up at phase 0 and one down at the width, each with its polyBLEP. The
 * width keeps a frame from either end, so the two steps never fall in one frame.
 *
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame
 * @param w Share of the period it is high
 * @return The sample, 2 w - 2..2 w
 */
static inline float box_audio_synth_pulse(
    double t,
    double dt,
    double w)
{
    double lo = dt < 0.5 ? dt : 0.5;
    w = w > lo ? (w < 1 - lo ? w : 1 - lo) : lo;

    return (float)((t < w ? 1.0 : -1.0) - (2 * w - 1)) + box_audio_synth_blep(t, dt) -
        box_audio_synth_blep(t < w ? t + 1 - w : t - w, dt);
}

/** Offset of each mip level of a wavetable in samples of one frame; the level holds the
 * offset times the frames of the table after the levels before it */
static const int32_t box_audio_synth_table_offset[BOX_AUDIO_TABLE_LEVELS] = {
    0, 2048, 3072, 3584, 3840, 3968, 4032, 4064, 4096, 4128 };

_Static_assert(4128 + BOX_AUDIO_TABLE_LEVEL_LENGTH(BOX_AUDIO_TABLE_LEVELS - 1) ==
    BOX_AUDIO_TABLE_FRAME_FLOATS, "the mip levels of a wavetable fill its frame floats");

/** Read a period of a mip level of a wavetable between samples, with the optimal 4 point 3rd
 * order interpolator for audio oversampled twice of Niemitalo, which a level is at least: its
 * images stay under -70 dB of a saw.
 *
 * @param y The period, mask + 1 samples
 * @param i Index of the sample at or before the read point
 * @param mask Samples of the period minus 1, a power of 2 minus 1
 * @param z Place of the read point between sample i and the next minus a half, -0.5..0.5
 * @return The sample
 */
static inline float box_audio_synth_table_tap(
    const float *y,
    int32_t i,
    int32_t mask,
    float z)
{
    float ym1 = y[(i - 1) & mask], y0 = y[i & mask], y1 = y[(i + 1) & mask];
    float y2 = y[(i + 2) & mask];
    float even1 = y1 + y0, odd1 = y1 - y0, even2 = y2 + ym1, odd2 = y2 - ym1;
    float c0 = even1 * 0.45868970870461956f + even2 * 0.04131401926395584f;
    float c1 = odd1 * 0.48068024766578432f + odd2 * 0.17577925564495955f;
    float c2 = even1 * -0.246185007019907091f + even2 * 0.24614027139700284f;
    float c3 = odd1 * -0.36030925263849456f + odd2 * 0.10174985775982505f;

    return ((c3 * z + c2) * z + c1) * z + c0;
}

/** Read a mip level of the wavetable of an oscillator at a phase, at the frame of its position
 * and, between two frames, mixed linearly with the next.
 *
 * @param o The oscillator, with a table
 * @param k The mip level
 * @param t Phase in turns, 0..1
 * @return The sample
 */
static inline float box_audio_synth_table_level(
    const box_audio_synth_osc_t *o,
    int32_t k,
    double t)
{
    int32_t len = BOX_AUDIO_TABLE_LEVEL_LENGTH(k), a = (int32_t)o->position, i;
    const float *level = o->table + o->table_frames * box_audio_synth_table_offset[k];
    double x = t * (double)len, w = o->position - (double)a;
    float y, z;
    i = (int32_t)x;
    z = (float)(x - (double)i) - 0.5f;
    y = box_audio_synth_table_tap(level + a * len, i, len - 1, z);
    if (w > 0 && a + 1 < o->table_frames) {
        y += (float)w * (box_audio_synth_table_tap(level + (a + 1) * len, i, len - 1, z) - y);
    }

    return y;
}

/** Render a frame of a wavetable at a phase: the mip level of the speed of the phase, the first
 * whose highest harmonic stays under Nyquist at it.
 *
 * Over the upper half of the octave of a level it crossfades linearly into the next level, of half
 * the harmonics, which it reaches at the top of the octave, so a sweep moves from level to level
 * without a step and never aliases.
 *
 * @param o The oscillator, with a table
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame, the magnitude of the speed of the phase
 * @return The sample
 */
static inline float box_audio_synth_table(
    const box_audio_synth_osc_t *o,
    double t,
    double dt)
{
    double top = 1.0 / (2 * BOX_AUDIO_TABLE_HARMONICS), fade;
    int32_t k = 0;
    float y;
    while (k < BOX_AUDIO_TABLE_LEVELS - 1 && dt > top) {
        top += top;
        k ++;
    }

    y = box_audio_synth_table_level(o, k, t);
    fade = k < BOX_AUDIO_TABLE_LEVELS - 1 ? 4 * dt / top - 3 : 0.0;
    if (fade > 0) {
        y += (float)fade * (box_audio_synth_table_level(o, k + 1, t) - y);
    }

    return y;
}

/** Render a frame of a wave at a phase.
 *
 *
 * A phase that moves backwards takes the magnitude of its speed as dt: the polyBLEP is odd in
 * time and the step changes sign with the direction, the polyBLAMP is even in time and the
 * change of slope keeps its sign, so both corrections stay the same function of the phase.
 *
 * @param o The oscillator, whose wavetable it renders
 * @param wave The wave of the oscillator
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame, the magnitude of the speed of the phase
 * @param width Square: share of the period it is high
 * @param rng State of the noise
 * @return The sample, -1..1, a pulse 2 width - 2..2 width
 */
static BOX_AUDIO_SYNTH_INLINE float box_audio_synth_wave(
    const box_audio_synth_osc_t *o,
    int32_t wave,
    double t,
    double dt,
    double width,
    uint32_t *rng)
{
    float x;
    switch (wave) {
    case BOX_AUDIO_SYNTH_SAW:
        x = (float)(2 * t - 1) - box_audio_synth_blep(t, dt);
        break;
    case BOX_AUDIO_SYNTH_SQUARE:
        if (width != 0.5) {
            x = box_audio_synth_pulse(t, dt, width);
        } else {
            x = (t < 0.5 ? 1.0f : -1.0f) + box_audio_synth_blep(t, dt) -
                box_audio_synth_blep(t < 0.5 ? t + 0.5 : t - 0.5, dt);
        }

        break;
    case BOX_AUDIO_SYNTH_TRIANGLE:
        x = (float)(t < 0.5 ? 4 * t - 1 : 3 - 4 * t) + (float)(4 * dt) *
            (box_audio_synth_blamp(t, dt) -
             box_audio_synth_blamp(t < 0.5 ? t + 0.5 : t - 0.5, dt));
        break;
    case BOX_AUDIO_SYNTH_NOISE:
        x = box_audio_noise(rng);
        break;
    case BOX_AUDIO_SYNTH_WAVETABLE:
        x = o->table ? box_audio_synth_table(o, t, dt) : (float)box_audio_sin(t);
        break;
    default:
        x = (float)box_audio_sin(t);
        break;
    }

    return x;
}

/** Wrap a phase into 0..1.
 *
 * @param t Phase in turns
 * @return The phase, 0..1
 */
static inline double box_audio_synth_wrap(
    double t)
{
    if (t < 0 || t >= 1) {
        t -= (double)(int64_t)t;
        t = t < 0 ? t + 1 : t;
        t = t >= 1 ? t - 1 : t;
    }

    return t;
}

/** Value of a wave at a phase without its corrections, a pulse without its DC, as
 * box_audio_synth_wave renders it away from its edges.
 *
 * @param o The oscillator, whose wave is not noise
 * @param t Phase in turns, 0..1
 * @param dt Turns per frame, for the mip level of a wavetable
 * @param width Square: share of the period it is high
 * @return The value
 */
static inline double box_audio_synth_naive(
    const box_audio_synth_osc_t *o,
    double t,
    double dt,
    double width)
{
    double x;
    switch (o->wave) {
    case BOX_AUDIO_SYNTH_SAW:
        x = 2 * t - 1;
        break;
    case BOX_AUDIO_SYNTH_SQUARE:
        x = (t < width ? 1.0 : -1.0) - (2 * width - 1);
        break;
    case BOX_AUDIO_SYNTH_TRIANGLE:
        x = t < 0.5 ? 4 * t - 1 : 3 - 4 * t;
        break;
    case BOX_AUDIO_SYNTH_WAVETABLE:
        x = o->table ? box_audio_synth_table(o, t, dt) : (float)box_audio_sin(t);
        break;
    default:
        x = (float)box_audio_sin(t);
        break;
    }

    return x;
}

/** Slope of a triangle or a sine at a phase, per turn.
 *
 * @param wave BOX_AUDIO_SYNTH_TRIANGLE or BOX_AUDIO_SYNTH_SINE
 * @param t Phase in turns, 0..1
 * @return The slope
 */
static inline double box_audio_synth_slope(
    int32_t wave,
    double t)
{
    return wave == BOX_AUDIO_SYNTH_TRIANGLE ? (t < 0.5 ? 4.0 : -4.0) :
        2 * BOX_AUDIO_PI * box_audio_cos(t);
}

/** Corrections of the edges of a wave that fall at unwrapped phases e, lo < e <= hi, seen from
 * an unwrapped phase s: the polyBLEP of each step of a saw or a square, the polyBLAMP of each
 * corner of a triangle, as box_audio_synth_wave adds them.
 *
 * A synced wave restarts, so an edge near the restart counts only on the side of it that the
 * wave crossed it on.
 *
 * @param wave A box_audio_synth_wave_t, not noise
 * @param width Square: share of the period it is high, clamped as box_audio_synth_pulse does
 * @param s Phase in turns, unwrapped
 * @param ds Turns per frame, at most a half
 * @param lo Edges after this phase
 * @param hi Edges up to this phase, at most a turn and ds after lo
 * @return The correction
 */
static inline double box_audio_synth_edges(
    int32_t wave,
    double width,
    double s,
    double ds,
    double lo,
    double hi)
{
    double at[2] = { 0, 0.5 }, step[2] = { 8, -8 }, result = 0, e, d;
    int32_t i, n = 2;
    if (wave == BOX_AUDIO_SYNTH_SAW) {
        n = 1;
        step[0] = -2;
    } else if (wave == BOX_AUDIO_SYNTH_SQUARE) {
        at[1] = width;
        step[0] = 2;
        step[1] = -2;
    } else if (wave != BOX_AUDIO_SYNTH_TRIANGLE) {
        n = 0;
    }

    for (i = 0; i < n; i ++) {
        for (e = lo - box_audio_synth_wrap(lo - at[i]) + 1; e <= hi; e += 1) {
            d = s - e;
            if (d > -ds && d < ds) {
                d = d < 0 ? d + 1 : d;
                result += wave == BOX_AUDIO_SYNTH_TRIANGLE ?
                    0.5 * step[i] * ds * (double)box_audio_synth_blamp(d, ds) :
                    0.5 * step[i] * (double)box_audio_synth_blep(d, ds);
            }
        }
    }

    return result;
}

/** Render a frame of a hard synced oscillator: its wave at the phase of the master times the
 * ratio, so it restarts at phase 0 on every wrap of the master, plus a shift.
 *
 * Near a wrap each edge of the wave is corrected on the side of the restart it falls on, and
 * a polyBLEP on the master phase, at the wrap's fraction of a frame, corrects the jump of the
 * restart by its size; a polyBLAMP the change of slope of a triangle or a sine.
 *
 * @param o The oscillator, synced
 * @param t Phase of the master in turns, 0..1
 * @param dt Turns per frame of the master
 * @param ratio Ratio of the wave to the master
 * @param width Square: share of the period it is high
 * @param shift Turns added to the synced phase, its modulation and feedback
 * @param moved Change of the shift since the last frame, for the speed of the edges
 * @param rng State of the noise
 * @return The sample
 */
static inline float box_audio_synth_sync(
    const box_audio_synth_osc_t *o,
    double t,
    double dt,
    double ratio,
    double width,
    double shift,
    double moved,
    uint32_t *rng)
{
    double ds = dt * ratio + moved, u = t * ratio + shift, end = ratio + shift, start, x, lo;
    if (moved != 0) {
        ds -= (double)(int64_t)ds;
        ds = ds >= 0.5 ? ds - 1 : (ds < -0.5 ? ds + 1 : ds);
        ds = ds < 0 ? -ds : ds;
    }

    ds = ds < BOX_AUDIO_SYNTH_NYQUIST ? ds : BOX_AUDIO_SYNTH_NYQUIST;
    if (t >= dt && t <= 1 - dt) {
        x = box_audio_synth_wave(o, o->wave, box_audio_synth_wrap(u), ds, width, rng);
    } else {
        if (o->wave == BOX_AUDIO_SYNTH_SQUARE && width != 0.5) {
            lo = ds < 0.5 ? ds : 0.5;
            width = width > lo ? (width < 1 - lo ? width : 1 - lo) : lo;
        }

        start = box_audio_synth_wrap(shift);
        x = box_audio_synth_naive(o, box_audio_synth_wrap(u), ds, width);
        if (t > 1 - dt) {
            x += box_audio_synth_edges(o->wave, width, u, ds, u - ds, end) +
                box_audio_synth_edges(o->wave, width, u - ratio, ds, shift, u - ratio + ds);
        } else {
            x += box_audio_synth_edges(o->wave, width, u, ds, shift, u + ds) +
                box_audio_synth_edges(o->wave, width, u + ratio, ds, u + ratio - ds, end);
        }

        end = box_audio_synth_wrap(end);
        x += 0.5 * (box_audio_synth_naive(o, start, ds, width) -
            box_audio_synth_naive(o, end, ds, width)) * (double)box_audio_synth_blep(t, dt);
        if (o->wave == BOX_AUDIO_SYNTH_TRIANGLE || o->wave == BOX_AUDIO_SYNTH_SINE) {
            x += 0.5 * ratio * (box_audio_synth_slope(o->wave, start) -
                box_audio_synth_slope(o->wave, end)) * dt * (double)box_audio_synth_blamp(t, dt);
        }
    }

    return (float)x;
}

/** Render a frame of the sub oscillator of a layer: a square sub_octave octaves under it at
 * the phase of the layer, with its polyBLEP. Its phase is that of the layer plus the wraps of
 * it, over 2 or 4, so it flips on every wrap of the layer and stays locked to it.
 *
 * @param t Phase of the layer in turns, 0..1, without its modulation and feedback
 * @param wraps Times the phase of the layer wrapped
 * @param octave Octaves under the layer, 1 or 2
 * @param dt Turns per frame of the layer
 * @return The sample, -1..1
 */
static inline float box_audio_synth_sub(
    double t,
    uint32_t wraps,
    int32_t octave,
    double dt)
{
    double scale = octave > 1 ? 0.25 : 0.5;
    double s = (t + (double)(wraps & (octave > 1 ? 3u : 1u))) * scale;
    dt *= scale;

    return (s < 0.5 ? 1.0f : -1.0f) + box_audio_synth_blep(s, dt) -
        box_audio_synth_blep(s < 0.5 ? s + 0.5 : s - 0.5, dt);
}

/** Advance the phase of an oscillator by a frame.
 *
 * @param o The oscillator
 * @param inc Turns of the frame: its inc, or its inc times the vibrato of the LFOs
 */
static inline void box_audio_synth_osc_advance(
    box_audio_synth_osc_t *o,
    double inc)
{
    double t = o->phase + inc;
    o->wraps += t >= 1;
    o->phase = t >= 1 ? t - 1 : t;
}

#endif
