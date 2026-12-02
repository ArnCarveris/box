/**
 * @file audio/core/dsp.h
 * @brief Constants and small building blocks of the signal processing of the core: the math
 * functions, the gain of a level in dB, the pole of a smoother, the equal power pan, the white
 * noise and the delay line.
 *
 * The math functions need no libm, so the wasm of the core needs no imports: the sine, exp2 and
 * log2 are polynomials, the square root and floor the instructions of wasm.
 */

#ifndef BOX_AUDIO_CORE_DSP_H
#define BOX_AUDIO_CORE_DSP_H

#include "core.h"

#ifdef _MSC_VER
#include <math.h>
#endif

/** Pi */
#define BOX_AUDIO_PI 3.14159265358979323846

/** Square root of 2 */
#define BOX_AUDIO_SQRT2 1.41421356237309504880

/** log2(e), for exp by box_audio_exp2 */
#define BOX_AUDIO_LOG2E 1.4426950408889634074

/** Octaves of level per dB, log2(10) / 20 */
#define BOX_AUDIO_DB_OCTAVES 0.16609640474436813

/** ln(2) */
#define BOX_AUDIO_LN2 0.69314718055994530942

/** Square root, the f64.sqrt instruction on wasm and the hardware one natively.
 *
 * @param v The value, 0 or more
 * @return Its square root
 */
static inline double box_audio_sqrt(
    double v)
{
#ifdef _MSC_VER
    return sqrt(v);
#else
    return __builtin_sqrt(v);
#endif
}

/** Round a value down to a whole number, the f64.floor instruction on wasm.
 *
 * @param x The value
 * @return The largest whole number at most x
 */
static inline double box_audio_floor(
    double x)
{
#ifdef _MSC_VER
    return floor(x);
#else
    return __builtin_floor(x);
#endif
}

/** Sine of a phase in turns, by the Taylor series of degree 17 of the sine in Horner form over
 * the phase folded into -pi/2..pi/2.
 *
 * @param turns The phase in turns, one turn is 2 pi
 * @return The sine, within 1e-13 of sin(2 pi turns)
 */
static inline double box_audio_sin(
    double turns)
{
    double x, x2;
    turns -= (double)(int64_t)turns;
    turns += turns < 0 ? 1 : 0;
    turns -= turns >= 0.5 ? 1 : 0;
    x = turns * (2 * BOX_AUDIO_PI);
    if (x > BOX_AUDIO_PI * 0.5) {
        x = BOX_AUDIO_PI - x;
    } else if (x < -BOX_AUDIO_PI * 0.5) {
        x = -BOX_AUDIO_PI - x;
    }

    x2 = x * x;

    return x * (1 + x2 * (-1.0 / 6 + x2 * (1.0 / 120 + x2 * (-1.0 / 5040 +
        x2 * (1.0 / 362880 + x2 * (-1.0 / 39916800 + x2 * (1.0 / 6227020800.0 +
        x2 * (-1.0 / 1307674368000.0 + x2 * (1.0 / 355687428096000.0)))))))));
}

/** Cosine of a phase in turns.
 *
 * @param turns The phase in turns
 * @return The cosine, within 1e-13 of cos(2 pi turns)
 */
static inline double box_audio_cos(
    double turns)
{
    return box_audio_sin(turns + 0.25);
}

/** Base 2 logarithm, from the exponent of the double and the series of atanh of its mantissa.
 *
 * @param x A positive finite value
 * @return The logarithm, within 1e-12
 */
static inline double box_audio_log2(
    double x)
{
    union { double d; uint64_t u; } v;
    double m, s, s2, sum;
    int32_t e;
    v.d = x;
    e = (int32_t)((v.u >> 52) & 0x7FF) - 1023;
    v.u = (v.u & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull;
    m = v.d;
    if (m > BOX_AUDIO_SQRT2) {
        m *= 0.5;
        e ++;
    }

    s = (m - 1) / (m + 1);
    s2 = s * s;
    sum = 1 + s2 * (1.0 / 3 + s2 * (1.0 / 5 + s2 * (1.0 / 7 + s2 * (1.0 / 9 + s2 *
        (1.0 / 11 + s2 * (1.0 / 13 + s2 * (1.0 / 15 + s2 * (1.0 / 17))))))));

    return (double)e + 2 * BOX_AUDIO_LOG2E * s * sum;
}

/** Power of 2, from the exponent of the double and the Taylor series of exp of degree 16 in
 * Horner form over the fraction.
 *
 * @param y The exponent, clamped to -1000..1000
 * @return 2 to the y
 */
static inline double box_audio_exp2(
    double y)
{
    union { double d; uint64_t u; } v;
    double r, sum;
    int64_t n;
    if (!(y >= -1000)) {
        y = -1000;
    } else if (y > 1000) {
        y = 1000;
    }

    n = (int64_t)y;
    n -= (double)n > y ? 1 : 0;
    r = (y - (double)n) * BOX_AUDIO_LN2;
    sum = 1 + r * (1 + r * (1.0 / 2 + r * (1.0 / 6 + r * (1.0 / 24 + r * (1.0 / 120 +
        r * (1.0 / 720 + r * (1.0 / 5040 + r * (1.0 / 40320 + r * (1.0 / 362880 +
        r * (1.0 / 3628800 + r * (1.0 / 39916800 + r * (1.0 / 479001600 +
        r * (1.0 / 6227020800.0 + r * (1.0 / 87178291200.0 +
        r * (1.0 / 1307674368000.0 + r * (1.0 / 20922789888000.0))))))))))))))));
    v.u = (uint64_t)(n + 1023) << 52;

    return sum * v.d;
}

/** Base 2 logarithm of a positive normal float in single precision.
 *
 * @param x The value, positive and normal
 * @return The logarithm, within 1e-7
 */
static inline float box_audio_log2f(
    float x)
{
    union { float f; uint32_t u; } v;
    int32_t e;
    float m, s, s2;
    v.f = x;
    e = (int32_t)((v.u >> 23) & 0xFF) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    m = v.f;
    if (m > 1.41421356f) {
        m *= 0.5f;
        e ++;
    }

    s = (m - 1) / (m + 1);
    s2 = s * s;

    return (float)e + s * (2.88539008f + s2 * (0.961796694f + s2 * (0.577078016f +
        s2 * (0.412198583f + s2 * 0.320598898f))));
}

/** Power of 2 in single precision.
 *
 * @param y The exponent, clamped to -126..126
 * @return 2 to the y, within 1e-6 relative
 */
static inline float box_audio_exp2f(
    float y)
{
    union { float f; uint32_t u; } v;
    int32_t n;
    float r, p;
    if (!(y > -126.0f)) {
        y = -126.0f;
    } else if (y > 126.0f) {
        y = 126.0f;
    }

    n = (int32_t)y;
    if ((float)n > y) {
        n --;
    }

    r = (y - (float)n) * 0.693147181f;
    p = 1 + r * (1 + r * (0.5f + r * (0.166666667f + r * (0.0416666667f + r *
        (0.00833333333f + r * (0.00138888889f + r * 0.000198412698f))))));
    v.u = (uint32_t)(n + 127) << 23;

    return p * v.f;
}

/** Linear gain of a level in dB.
 *
 * @param db The level
 * @return The gain
 */
static inline double box_audio_db_gain(
    double db)
{
    return box_audio_exp2(db * BOX_AUDIO_DB_OCTAVES);
}

/** Linear gain of a level in dB in single precision.
 *
 * @param db The level
 * @return The gain, within 1e-6 relative
 */
static inline float box_audio_db_gainf(
    float db)
{
    return box_audio_exp2f((float)(db * BOX_AUDIO_DB_OCTAVES));
}

/** Share of its value a one pole smoother keeps per step for a time constant:
 * e^(-1 / (seconds rate)).
 *
 * @param seconds The time constant, above 0
 * @param rate Steps per second
 * @return The share, 0..1
 */
static inline double box_audio_decay(
    double seconds,
    double rate)
{
    return box_audio_exp2(-BOX_AUDIO_LOG2E / (seconds * rate));
}

/** Share of the distance to its target a one pole smoother moves per step for a time
 * constant: 1 - box_audio_decay.
 *
 * @param seconds The time constant, above 0
 * @param rate Steps per second
 * @return The share, 0..1
 */
static inline double box_audio_pole(
    double seconds,
    double rate)
{
    return 1 - box_audio_decay(seconds, rate);
}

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
        *left = (float)(BOX_AUDIO_SQRT2 * box_audio_cos(turns));
        *right = (float)(BOX_AUDIO_SQRT2 * box_audio_sin(turns));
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

/** Write head of a delay line, a ring of frames, shared by the lines of the channels of an
 * effect. Frames older than the ones written since it was cleared read as silence, so the memory
 * of a line needs no clearing. */
typedef struct box_audio_line_t {
    int32_t length;           /**< Frames of a line */
    int32_t pos;              /**< Frame the next input is written to */
    int32_t valid;            /**< Frames written since it was cleared, at most length */
} box_audio_line_t;

/** Clear a write head: it writes at the first frame and holds no frames.
 *
 * @param head The write head
 */
static inline void box_audio_line_clear(
    box_audio_line_t *head)
{
    head->pos = 0;
    head->valid = 0;
}

/** Move a write head on by a frame, after the input was written at its position.
 *
 * @param head The write head
 */
static inline void box_audio_line_advance(
    box_audio_line_t *head)
{
    head->pos = head->pos + 1 < head->length ? head->pos + 1 : 0;
    head->valid = head->valid < head->length ? head->valid + 1 : head->valid;
}

/** Read a line frames back from its write head with linear interpolation, from the
 * whole frames back and the fraction toward the frame before.
 *
 * @param head The write head
 * @param line The line
 * @param whole Whole frames back, 1..length - 2
 * @param frac Fraction toward the frame before, 0..1
 * @return The sample
 */
static inline float box_audio_line_linear(
    const box_audio_line_t *head,
    const float *line,
    int32_t whole,
    float frac)
{
    int32_t i0 = head->pos - whole, i1 = i0 - 1;
    float a, b;
    i0 += i0 < 0 ? head->length : 0;
    i1 += i1 < 0 ? head->length : 0;
    a = whole <= head->valid ? line[i0] : 0.0f;
    b = whole < head->valid ? line[i1] : 0.0f;

    return a + frac * (b - a);
}

/** Read a line frames back from its write head with linear interpolation.
 *
 * @param head The write head
 * @param line The line
 * @param back Frames back, 1..length - 2
 * @return The sample
 */
static inline float box_audio_line_read(
    const box_audio_line_t *head,
    const float *line,
    double back)
{
    int32_t whole = (int32_t)back;

    return box_audio_line_linear(head, line, whole, (float)(back - (double)whole));
}

/** Catmull-Rom interpolation of four points at a fraction between the middle two; a fraction
 * of 0 gives y1, and the gain is at most 1 at any fraction.
 *
 * @param y0 The point before y1
 * @param y1 The point the fraction starts at
 * @param y2 The point the fraction moves to
 * @param y3 The point after y2
 * @param t The fraction, 0..1
 * @return The value
 */
static inline float box_audio_cubic(
    float y0,
    float y1,
    float y2,
    float y3,
    float t)
{
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);

    return ((c3 * t + c2) * t + c1) * t + y1;
}

/** Read a line frames back from its write head with Catmull-Rom interpolation between
 * the frames either side, which keeps the highs that a linear read damps. Under 2 frames back
 * the frame on the near side is not written yet, and it reads as box_audio_line_read.
 *
 * @param head The write head
 * @param line The line
 * @param back Frames back, 1..length - 2
 * @return The sample
 */
static inline float box_audio_line_cubic(
    const box_audio_line_t *head,
    const float *line,
    double back)
{
    int32_t whole = (int32_t)back, length = head->length, valid = head->valid;
    int32_t i0, i1, i2, i3;
    float result;
    if (whole < 2 || whole + 2 > length - 1) {
        result = box_audio_line_read(head, line, back);
    } else {
        i1 = head->pos - whole;
        i1 += i1 < 0 ? length : 0;
        i0 = i1 + 1 < length ? i1 + 1 : 0;
        i2 = i1 > 0 ? i1 - 1 : length - 1;
        i3 = i2 > 0 ? i2 - 1 : length - 1;
        result = box_audio_cubic(whole - 1 <= valid ? line[i0] : 0.0f,
            whole <= valid ? line[i1] : 0.0f, whole + 1 <= valid ? line[i2] : 0.0f,
            whole + 2 <= valid ? line[i3] : 0.0f, (float)(back - (double)whole));
    }

    return result;
}

/** Read a line of a power of 2 frames at a fractional delay by a 3rd order Lagrange
 * interpolation of the 4 frames around it.
 *
 * @param line The line
 * @param mask Frames of the line less 1
 * @param write Index the next frame is written to
 * @param delay Frames back, at least 2
 * @return The sample
 */
static inline float box_audio_lagrange(
    const float *line,
    int32_t mask,
    int32_t write,
    double delay)
{
    int32_t d = (int32_t)delay, at = write - d;
    float f = (float)(delay - (double)d), fm = f - 1, fm2 = f - 2, fp = f + 1;

    return -f * fm * fm2 * (1.0f / 6) * line[(at + 1) & mask] +
        fp * fm * fm2 * 0.5f * line[at & mask] -
        fp * f * fm2 * 0.5f * line[(at - 1) & mask] +
        fp * f * fm * (1.0f / 6) * line[(at - 2) & mask];
}

#endif
