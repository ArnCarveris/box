/**
 * @file bench_audio.h
 * @brief Helpers of the audio benchmarks: a core with an effect on a bus, the render loop and
 * freeing the core with the memory of its effect.
 */

#ifndef BENCH_AUDIO_H
#define BENCH_AUDIO_H

#include <core.h>
#include <bake_bench.h>

/** Sample rate of the benchmarks */
#define BENCH_RATE 48000

/** Frames of the sound of bench_audio_core */
#define BENCH_SOUND 48000

/** A core with an effect on bus 1 */
typedef struct bench_audio_desc_t {
    uint32_t kind;          /**< Kind of the effect */
    const void *params;     /**< Parameters of the effect */
    size_t size;            /**< Bytes of the parameters */
    uint32_t voices;        /**< Looping voices to start */
    bool send;              /**< The voices play on bus 2, which sends to bus 1 at 0.3; else they
                             *   play on bus 1 */
    bool dry;               /**< The effect gets no memory, so it does not run */
} bench_audio_desc_t;

/** Create a core with sound 1, a mono sound of BENCH_SOUND frames, and the memory of an effect
 * in slot 0 when its kind needs it.
 *
 * @param kind Kind of the effect
 * @param dry The effect gets no memory, so it does not run
 * @return The core, freed with bench_audio_free
 */
box_audio_core_t* bench_audio_new(
    uint32_t kind,
    bool dry);

/** Create a core with an effect on bus 1 and looping voices of sound 1.
 *
 * @param desc The core
 * @return The core, freed with bench_audio_free
 */
box_audio_core_t* bench_audio_core(
    const bench_audio_desc_t *desc);

/** Render quanta of a core until the benchmark ends, one item per frame of a quantum.
 *
 * @param b The benchmark
 * @param core The core
 */
void bench_audio_render(
    bench_t *b,
    box_audio_core_t *core);

/** Free a core and the memory of the effect bench_audio_core gave it.
 *
 * @param core The core
 */
void bench_audio_free(
    box_audio_core_t *core);

#endif
