/**
 * @file bench_audio.c
 * @brief Helpers of the audio benchmarks: a core with an effect on a bus, the render loop and
 * freeing the core with the memory of its effect.
 */

#include "bench_audio.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** Mono sound of the cores */
static float bench_sound[BENCH_SOUND];

/** Memory of the effect of the last core, when its kind needs it */
static float *bench_memory;

box_audio_core_t* bench_audio_new(
    uint32_t kind,
    bool dry)
{
    box_audio_core_desc_t desc = { .sample_rate = BENCH_RATE };
    box_audio_core_t *core = box_audio_core_new(&desc);
    int32_t floats = box_audio_effect_floats(kind, BENCH_RATE);
    uint32_t i;
    for (i = 0; i < BENCH_SOUND; i ++) {
        bench_sound[i] = 0.3f * (float)sin(i * 0.023) + 0.1f * (float)sin(i * 0.31);
    }

    box_audio_core_sound(core, 1, bench_sound, BENCH_SOUND, 1, BENCH_RATE);
    bench_memory = NULL;
    if (floats > 0 && !dry) {
        bench_memory = calloc((size_t)floats, sizeof(float));
        box_audio_core_effect_memory(core, 0, bench_memory, floats);
    }

    return core;
}

box_audio_core_t* bench_audio_core(
    const bench_audio_desc_t *desc)
{
    static uint8_t bytes[8192];
    box_audio_route_t sent[] = {
        BOX_AUDIO_ROUTE(2, 0, 1), BOX_AUDIO_ROUTE_OUT(1, 0), BOX_AUDIO_ROUTE_MASTER
    };
    box_audio_route_t direct[] = { BOX_AUDIO_ROUTE_OUT(1, 0), BOX_AUDIO_ROUTE_MASTER };
    float fx[BOX_AUDIO_EFFECT_PARAMS] = {0};
    box_audio_core_t *core = bench_audio_new(desc->kind, desc->dry);
    uint8_t bus = desc->send ? 2 : 1;
    box_audio_writer_t w;
    uint32_t i;
    box_audio_writer_init(&w, bytes, sizeof(bytes));
    if (desc->send) {
        box_audio_write_order(&w, sent, 3);
        box_audio_write_bus_set(&w, 2, BOX_AUDIO_PARAM_SEND, 0.3f, 0);
    } else {
        box_audio_write_order(&w, direct, 2);
    }

    memcpy(fx, desc->params, desc->size);
    box_audio_write_effect(&w, 0, desc->kind, 1, 0, BOX_AUDIO_BUS_NONE, fx);
    for (i = 0; i < desc->voices; i ++) {
        box_audio_write_play(&w, i, 1, bus, 0.02f, -0.9f + 0.05f * (float)i,
            0.75f + 0.01f * (float)i, BOX_AUDIO_PLAY_LOOP, 0);
    }

    box_audio_core_apply(core, w.data, w.size);

    return core;
}

void bench_audio_render(
    bench_t *b,
    box_audio_core_t *core)
{
    static float left[BOX_AUDIO_CORE_QUANTUM], right[BOX_AUDIO_CORE_QUANTUM];
    box_audio_event_t events[64];
    int32_t i;
    for (i = 0; i < 64; i ++) {
        box_audio_core_render(core, left, right, BOX_AUDIO_CORE_QUANTUM);
    }

    bench_set_items(b, BOX_AUDIO_CORE_QUANTUM);
    while (bench_iter(b)) {
        box_audio_core_render(core, left, right, BOX_AUDIO_CORE_QUANTUM);
        box_audio_core_read_events(core, events, 64);
        bench_keep(left);
    }
}

void bench_audio_free(
    box_audio_core_t *core)
{
    box_audio_core_free(core);
    free(bench_memory);
    bench_memory = NULL;
}
