/**
 * @file audio/core/dsp.h
 * @brief Constants and small building blocks of the signal processing of the core: the math
 * functions, the equal power pan and the white noise.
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

#endif
