/**
 * @file Reverb.c
 * @brief Benchmarks for the reverb of the audio core, one item per stereo frame.
 *
 * Each iteration renders one quantum of 128 frames, so the time per item is the time per
 * sample of the reverb and what feeds it.
 */

#include <core.h>
#include <bake_bench.h>
#include "bench_audio.h"

/** Create a core with a reverb on bus 1 and bus 2 sending to it, and voices on bus 2.
 *
 * @param voices Looping voices to start
 * @param reverb Whether the reverb has its memory and runs
 * @return The core
 */
static box_audio_core_t* bench_reverb_core(
    uint32_t voices,
    bool reverb)
{
    box_audio_reverb_params_t params = { 2.4f, 0.4f, 0.02f, 0.7f, 1 };

    return bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_REVERB, .params = &params, .size = sizeof(params),
        .voices = voices, .send = true, .dry = !reverb });
}

void Reverb_one_reverb(
    bench_t *b)
{
    // audio/reverb
    box_audio_core_t *core = bench_reverb_core(1, true);
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Reverb_voices_32_reverb(
    bench_t *b)
{
    // audio/reverb
    box_audio_core_t *core = bench_reverb_core(32, true);
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Reverb_voices_32_dry(
    bench_t *b)
{
    // audio/reverb
    box_audio_core_t *core = bench_reverb_core(32, false);
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Reverb_silent_tail(
    bench_t *b)
{
    // audio/reverb
    box_audio_core_t *core = bench_reverb_core(0, true);
    bench_audio_render(b, core);
    bench_audio_free(core);
}
