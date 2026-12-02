/**
 * @file Saturator.c
 * @brief Benchmarks for the saturator of the audio core in each of its modes, and with its
 * filters and its sample and hold, one item per stereo frame.
 *
 * Each iteration renders one quantum of 128 frames, so the time per item is the time per
 * sample of the effect and what feeds it.
 */

#include <core.h>
#include <bake_bench.h>
#include "bench_audio.h"

void Saturator_tanh(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_TANH, 0, 0, 0, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_tube(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_TUBE, 0, 0, 0, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_hard(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_HARD, 0, 0, 0, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_fold(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_FOLD, 0, 0, 0, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_rectify(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_RECTIFY, 0, 0, 0, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_tanh_filters(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_TANH, 150, 6000, 0.4f, 0 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_fold_filters_rate(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_FOLD, 150, 6000, 0.4f, 8000 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 1 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}

void Saturator_silent_tail(
    bench_t *b)
{
    // audio/saturator
    box_audio_saturator_params_t p = { 0.6f, 0.2f, 16, 1,
        (float)BOX_AUDIO_SATURATOR_HARD, 150, 6000, 0.4f, 8000 };
    box_audio_core_t *core = bench_audio_core(&(bench_audio_desc_t){
        .kind = BOX_AUDIO_EFFECT_SATURATOR, .params = &p, .size = sizeof(p), .voices = 0 });
    bench_audio_render(b, core);
    bench_audio_free(core);
}
