/**
 * @file Delay.c
 * @brief Benchmarks for the delay of the audio core, one item per stereo frame.
 *
 * Each iteration renders one quantum of 128 frames, so the time per item is the time per
 * sample of the delay and what feeds it.
 */

#include <core.h>
#include <bake_bench.h>
#include "bench_audio.h"

/** Create a core with a delay on bus 1 and bus 2 sending to it, and voices on bus 2.
 *
 * @param voices Looping voices to start
 * @param ping_pong 1 for ping pong
 * @return The core
 */
static box_audio_core_t* bench_delay_core(
    uint32_t voices,
    float ping_pong)
{
    box_audio_delay_params_t params = { 0.375f, 0.5f, 6000, ping_pong, 1 };

    return bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_DELAY, .params = &params, .size = sizeof(params),
        .voices = voices, .send = true });
}

void Delay_one_delay(
    bench_t *b)
{
    // audio/delay
    box_audio_core_t *core = bench_delay_core(1, 0);
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Delay_one_delay_ping_pong(
    bench_t *b)
{
    // audio/delay
    box_audio_core_t *core = bench_delay_core(1, 1);
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Delay_silent_tail(
    bench_t *b)
{
    // audio/delay
    box_audio_core_t *core = bench_delay_core(0, 0);
    bench_audio_render(b, core);
    bench_audio_free(core);
}
