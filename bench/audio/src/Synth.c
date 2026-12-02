/**
 * @file Synth.c
 * @brief Benchmarks for the synth of the audio core: 64 looping synth voices on the master,
 * one item per sample of the output, with the patch of three layers, the same with two LFOs or
 * one of FM, with curved envelopes, with a driven filter, the ladder filter or the formant
 * filter with its vowel under an LFO and the filter envelope, with subs, hard synced under an
 * LFO, with pink noise, with drift or with the drive of the mix before the filter, 32 voices of
 * a pluck string, steady or under a vibrato, 8 of a unison pluck of 4, 32 of a bowed string
 * under a vibrato and routes to its bow, 64 of a patch of
 * wavetables whose positions an LFO and the envelope move, 64 voices whose bend and pressure
 * ramp, the expression of notes, and 32 through a comb filter, as many as the core has comb
 * lines.
 *
 * Each iteration renders one quantum of 128 stereo frames, so the time per item is the time
 * per sample of the whole mix of 64 voices.
 */

#include <core.h>
#include <module.h>
#include <bake_bench.h>

/** Sample rate of the benchmarks */
#define BENCH_RATE 48000

/** Options of the patch of bench_synth_core, zero for the plain patch.
 *
 * The plain patch has three layers: a saw that sweeps up, a square with its own envelope and
 * noise, into a lowpass of 12 dB per octave.
 */
typedef struct bench_synth_desc_t {
    bool envelope;  /**< A filter envelope moves the cutoff during the whole envelope */
    uint32_t slope; /**< A box_audio_synth_slope_t */
    bool fm;        /**< The patch is four sines instead: two carriers, each phase modulated by
                     *   a modulator with its own envelope, one of them with feedback */
    bool lfo;       /**< Two LFOs move the patch: a sine on the pitch and the level of every
                     *   layer, and a triangle on the cutoff and on the pulse width of the
                     *   square */
    bool curved;    /**< The patch envelope and the envelope of the square are curved */
    float drive;    /**< Drive of the filter, 0..1 */
    bool pre;       /**< The mix of the layers is driven before the filter, asymmetry 0.3 */
    float pre_drive; /**< Drive of the mix before the filter, 0..1, with pre */
    bool sub;       /**< The saw has a sub an octave under, the square two octaves */
    bool sync;      /**< The saw and the square are hard synced, under an LFO of the ratio */
    bool pitch;     /**< A curved pitch envelope of the root, with a sync sweep, moves every
                     *   layer, the synced saw and square of sync when it is set too */
    bool pink;      /**< The noise is pink */
    bool ladder;    /**< The filter is the transistor ladder */
    bool formant;   /**< The filter is the formant filter, its vowel moved by the filter
                     *   envelope and by an LFO */
    bool comb;      /**< The filter is a comb, damped by the cutoff the filter envelope moves,
                     *   with a vibrato of an LFO on its note; the core has comb lines for 32 of
                     *   the voices, the plays of the others are ignored */
    bool drift;     /**< A drift of 15 cents moves the pitch of every layer and the cutoff, and
                     *   the oscillators start at free phases */
    bool express;   /**< Every voice ramps its bend and its pressure for the whole benchmark,
                     *   so it renders in pieces of BOX_AUDIO_EXPRESS_FRAMES */
    bool routes;    /**< 8 modulation routes and the mod envelope on top of lfo: envelopes to
                     *   the cutoff, LFO 2 to the pan, velocity and random to the pitch, the amp
                     *   envelope and LFO 1 to the square, the key to the resonance */
} bench_synth_desc_t;

/** Create a core with 64 looping voices of a patch.
 *
 * @param d The options of the patch
 * @return The core
 */
static box_audio_core_t* bench_synth_core(
    const bench_synth_desc_t *d)
{
    static uint8_t bytes[16384];
    box_audio_core_desc_t desc = { .sample_rate = BENCH_RATE };
    box_audio_core_t *core = box_audio_core_new(&desc);
    box_audio_synth_patch_t p = {0};
    box_audio_writer_t w;
    uint32_t i;
    p.layers = 3;
    p.seed = 3;
    p.envelope = (box_audio_synth_envelope_t){
        .attack = 0.01f, .decay = 0.1f, .sustain = 0.6f, .hold = 2.0f, .release = 0.2f };
    p.filter = BOX_AUDIO_SYNTH_LOWPASS;
    p.cutoff = 400;
    p.resonance = 0.6f;
    p.slope = d->slope;
    p.drive = d->drive;
    if (d->pre) {
        p.has_drive = 1;
        p.pre_drive = d->pre_drive;
        p.pre_asymmetry = 0.3f;
    }

    p.filter_amount = d->envelope ? 4.5f : 0;
    p.filter_envelope = (box_audio_synth_envelope_t){
        .attack = 1.0f, .decay = 0.5f, .sustain = 0.7f, .hold = 0.6f, .release = 0.2f };
    p.layer[0] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_SAW, .frequency = 110,
        .frequency_end = 220, .sweep = 2.0f, .level = 0.4f };
    p.layer[1] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_SQUARE, .frequency = 330,
        .level = 0.2f, .has_envelope = 1,
        .envelope = { .attack = 0.005f, .decay = 0.3f, .sustain = 0.3f, .hold = 2.0f,
            .release = 0.1f } };
    p.layer[2] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_NOISE, .level = 0.1f };
    if (d->curved) {
        p.envelope.curve = 4;
        p.envelope.attack_curve = 1.5f;
        p.layer[1].envelope.curve = 4;
        p.layer[1].envelope.attack_curve = 1.5f;
    }

    if (d->ladder) {
        p.model = BOX_AUDIO_SYNTH_LADDER;
    }

    if (d->formant) {
        p.filter = BOX_AUDIO_SYNTH_FORMANT;
        p.vowel = 1;
        p.filter_vowel = d->envelope ? 2 : 0;
        p.lfos = 1;
        p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 3,
            .vowel = 1 };
    }

    if (d->comb) {
        p.filter = BOX_AUDIO_SYNTH_COMB;
        p.feedback = 0.9f;
        p.tune = 1;
        p.lfos = 1;
        p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 5,
            .pitch = 20 };
    }

    if (d->sub) {
        p.layer[0].sub = 0.6f;
        p.layer[0].sub_octave = 1;
        p.layer[1].sub = 0.4f;
        p.layer[1].sub_octave = 2;
    }

    if (d->sync) {
        p.layer[0].sync = 2.5f;
        p.layer[1].sync = 3.2f;
        p.lfos = 1;
        p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_TRIANGLE, .rate = 0.5f,
            .hard_sync = 12 };
    }

    if (d->pitch) {
        p.pitch_envelope = (box_audio_synth_pitch_envelope_t){ .amount = 12, .decay = 1.5f,
            .curve = 4, .release_amount = -5, .sync = 12 };
    }

    if (d->pink) {
        p.layer[2].color = BOX_AUDIO_SYNTH_PINK;
    }

    if (d->drift) {
        p.drift = 15;
        p.free_phase = 1;
    }

    if (d->fm) {
        box_audio_synth_envelope_t decay = {
            .attack = 0.002f, .decay = 1.5f, .sustain = 0.2f, .hold = 2.0f, .release = 0.1f };
        p.layers = 4;
        p.layer[0] = (box_audio_synth_layer_t){ .frequency = 220, .level = 0.4f };
        p.layer[1] = (box_audio_synth_layer_t){ .frequency = 308, .level = 1,
            .modulates = 1, .index = 3, .has_envelope = 1, .envelope = decay };
        p.layer[2] = (box_audio_synth_layer_t){ .frequency = 440, .level = 0.2f };
        p.layer[3] = (box_audio_synth_layer_t){ .frequency = 440, .level = 1,
            .modulates = 3, .index = 1.5f, .feedback = 0.8f, .has_envelope = 1,
            .envelope = decay };
    }

    if (d->lfo) {
        p.lfos = 2;
        p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 5.5f,
            .delay = 0.1f, .fade = 0.2f, .pitch = 15, .amplitude = 0.1f };
        p.lfo[1] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_TRIANGLE, .rate = 0.3f,
            .random_phase = 1, .cutoff = 1.5f, .pulse_width = 0.3f };
    }

    if (d->routes) {
        p.mod_envelope = (box_audio_synth_envelope_t){
            .attack = 0.5f, .decay = 1.0f, .sustain = 0.3f, .hold = 1.0f, .release = 0.2f };
        p.routes = 8;
        p.route[0] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_MOD_ENV,
            .target = BOX_AUDIO_SYNTH_TO_CUTOFF, .amount = 2 };
        p.route[1] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_LFO2,
            .target = BOX_AUDIO_SYNTH_TO_PAN, .amount = 0.5f };
        p.route[2] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_VELOCITY,
            .target = BOX_AUDIO_SYNTH_TO_PITCH, .amount = 0.1f };
        p.route[3] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_RANDOM,
            .target = BOX_AUDIO_SYNTH_TO_PITCH, .amount = 0.05f };
        p.route[4] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_AMP,
            .target = BOX_AUDIO_SYNTH_TO_LEVEL, .layer = 2, .amount = -0.3f };
        p.route[5] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_LFO1,
            .target = BOX_AUDIO_SYNTH_TO_PULSE_WIDTH, .layer = 2, .amount = 0.2f };
        p.route[6] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_KEY,
            .target = BOX_AUDIO_SYNTH_TO_RESONANCE, .amount = 0.1f };
        p.route[7] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_FILTER,
            .target = BOX_AUDIO_SYNTH_TO_CUTOFF, .amount = 1 };
    }

    box_audio_writer_init(&w, bytes, sizeof(bytes));
    box_audio_write_synth(&w, 1, &p);
    for (i = 0; i < BOX_AUDIO_VOICE_MAX; i ++) {
        box_audio_write_play(&w, i, 1, 0, 0.02f, -0.9f + 0.03f * (float)i,
            0.75f + 0.01f * (float)i, BOX_AUDIO_PLAY_LOOP, 0);
        if (d->express) {
            box_audio_write_voice_ramp(&w, i, BOX_AUDIO_PARAM_BEND, 7, BENCH_RATE * 3600, 0);
            box_audio_write_voice_ramp(&w, i, BOX_AUDIO_PARAM_PRESSURE, 1, BENCH_RATE * 3600, 0);
        }
    }

    box_audio_core_apply(core, w.data, w.size);

    return core;
}

/** Create a core with looping voices of a pluck string through a lowpass, which ring for 4
 * seconds, each at its own pitch, that take every string of BOX_AUDIO_SYNTH_STRINGS: one each,
 * or with unison a string per voice, detuned across the whole width, in stereo.
 *
 * With vibrato a sine LFO of 25 cents at 5.5 Hz moves the pitch of every string.
 *
 * @param voices Unison voices of the pluck, a string each
 * @param vibrato Whether an LFO moves the pitch of the strings
 * @return The core
 */
static box_audio_core_t* bench_pluck_core(
    uint32_t voices,
    bool vibrato)
{
    static uint8_t bytes[8192];
    box_audio_core_desc_t desc = { .sample_rate = BENCH_RATE };
    box_audio_core_t *core = box_audio_core_new(&desc);
    box_audio_synth_patch_t p = {0};
    box_audio_writer_t w;
    uint32_t i;
    p.layers = 1;
    p.seed = 3;
    p.filter = BOX_AUDIO_SYNTH_LOWPASS;
    p.cutoff = 3500;
    p.layer[0] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_PLUCK, .frequency = 110,
        .level = 0.4f, .decay = 4.0f, .brightness = 0.5f, .hardness = 0.8f, .rings_free = 1,
        .voices = voices, .detune = 12, .width = 1 };
    if (vibrato) {
        p.lfos = 1;
        p.lfo[0] = (box_audio_synth_lfo_t){
            .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 5.5f, .pitch = 25 };
    }

    box_audio_writer_init(&w, bytes, sizeof(bytes));
    box_audio_write_synth(&w, 1, &p);
    for (i = 0; i < BOX_AUDIO_SYNTH_STRINGS / voices; i ++) {
        box_audio_write_play(&w, i, 1, 0, 0.02f, -0.9f + 0.05f * (float)i,
            0.75f + 0.05f * (float)i, BOX_AUDIO_PLAY_LOOP, 0);
    }

    box_audio_core_apply(core, w.data, w.size);

    return core;
}

/** Render quanta of a core until the benchmark ends.
 *
 * @param b The benchmark
 * @param core The core
 */
static void bench_synth_render(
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

void Synth_voices_64(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){0});
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_filter_envelope(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .envelope = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_filter_24(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .envelope = true, .slope = BOX_AUDIO_SYNTH_SLOPE_24 });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_ladder(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .envelope = true, .slope = BOX_AUDIO_SYNTH_SLOPE_24, .ladder = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_formant(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .envelope = true, .formant = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_32_comb(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .envelope = true, .comb = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_drive(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .drive = 1 });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_filter_24_drive(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .envelope = true, .slope = BOX_AUDIO_SYNTH_SLOPE_24, .drive = 1 });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_pre_drive(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){
        .pre = true, .pre_drive = 0.6f });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_lfo(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .lfo = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_fm(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .fm = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_curved(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .curved = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_sub(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .sub = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_drift(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .drift = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_sync(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .sync = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_pink(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .pink = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_pitch(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .pitch = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_pitch_sync(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .sync = true, .pitch = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_express(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .express = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_routes(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_synth_core(&(bench_synth_desc_t){ .lfo = true, .routes = true });
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_32_pluck(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_pluck_core(1, false);
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_32_pluck_vibrato(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_pluck_core(1, true);
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_8_pluck_unison(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_pluck_core(4, false);
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

/** Create a core with looping voices of a bowed string that takes every string of
 * BOX_AUDIO_SYNTH_STRINGS, each at its own pitch, bowing for 4 seconds under a vibrato of 25
 * cents at 5.5 Hz, with the noise of the hair, the pressure of the note and an LFO routed to
 * its bow, through a lowpass.
 *
 * @return The core
 */
static box_audio_core_t* bench_bowed_core(void)
{
    static uint8_t bytes[8192];
    box_audio_core_desc_t desc = { .sample_rate = BENCH_RATE };
    box_audio_core_t *core = box_audio_core_new(&desc);
    box_audio_synth_patch_t p = {0};
    box_audio_writer_t w;
    uint32_t i;
    p.layers = 1;
    p.seed = 3;
    p.envelope = (box_audio_synth_envelope_t){
        .attack = 0.08f, .sustain = 0.9f, .hold = 4.0f, .release = 0.2f };
    p.filter = BOX_AUDIO_SYNTH_LOWPASS;
    p.cutoff = 6000;
    p.layer[0] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_BOWED, .frequency = 196,
        .level = 0.4f, .brightness = 0.5f, .bow_pressure = 0.5f, .bow_speed = 0.6f,
        .bow_position = 0.12f, .bow_noise = 0.1f };
    p.lfos = 1;
    p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 5.5f,
        .pitch = 25 };
    p.routes = 2;
    p.route[0] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_PRESSURE,
        .target = BOX_AUDIO_SYNTH_TO_BOW_PRESSURE, .amount = 0.3f };
    p.route[1] = (box_audio_synth_route_t){ .source = BOX_AUDIO_SYNTH_FROM_LFO1,
        .target = BOX_AUDIO_SYNTH_TO_BOW_SPEED, .amount = 0.05f };
    box_audio_writer_init(&w, bytes, sizeof(bytes));
    box_audio_write_synth(&w, 1, &p);
    for (i = 0; i < BOX_AUDIO_SYNTH_STRINGS; i ++) {
        box_audio_write_play(&w, i, 1, 0, 0.02f, -0.9f + 0.05f * (float)i,
            0.75f + 0.05f * (float)i, BOX_AUDIO_PLAY_LOOP, 0);
    }

    box_audio_core_apply(core, w.data, w.size);

    return core;
}

/** Create a core with 64 looping voices of a patch of two wavetable layers of
 * WavetableHarmonics into a lowpass: one whose position the envelope opens and an LFO moves,
 * one that sweeps up between two frames, so every frame mixes two frames of a mip level and,
 * in the upper half of an octave, two levels.
 *
 * @param table Receives the floats of the table, which the caller frees after the core
 * @return The core
 */
static box_audio_core_t* bench_wavetable_core(
    float **table)
{
    static uint8_t bytes[8192];
    box_audio_core_desc_t desc = { .sample_rate = BENCH_RATE };
    box_audio_core_t *core = box_audio_core_new(&desc);
    box_audio_synth_patch_t p = {0};
    box_audio_writer_t w;
    int32_t floats = 0;
    uint32_t i;
    ecs_os_set_api_defaults();
    *table = box_audio_wavetable_kind(WavetableHarmonics, &floats);
    box_audio_core_sound(core, 2, *table, floats, 1, 0);
    p.layers = 2;
    p.seed = 3;
    p.envelope = (box_audio_synth_envelope_t){
        .attack = 0.01f, .decay = 0.1f, .sustain = 0.6f, .hold = 2.0f, .release = 0.2f };
    p.filter = BOX_AUDIO_SYNTH_LOWPASS;
    p.cutoff = 2000;
    p.resonance = 0.3f;
    p.layer[0] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_WAVETABLE,
        .frequency = 110, .level = 0.4f, .table = 2, .position = 4.5f,
        .position_envelope = 12 };
    p.layer[1] = (box_audio_synth_layer_t){ .wave = BOX_AUDIO_SYNTH_WAVETABLE,
        .frequency = 330, .frequency_end = 660, .sweep = 2.0f, .level = 0.2f, .table = 2,
        .position = 20.5f };
    p.lfos = 1;
    p.lfo[0] = (box_audio_synth_lfo_t){ .wave = BOX_AUDIO_SYNTH_LFO_SINE, .rate = 0.7f,
        .position = 6 };
    box_audio_writer_init(&w, bytes, sizeof(bytes));
    box_audio_write_synth(&w, 1, &p);
    for (i = 0; i < BOX_AUDIO_VOICE_MAX; i ++) {
        box_audio_write_play(&w, i, 1, 0, 0.02f, -0.9f + 0.03f * (float)i,
            0.75f + 0.01f * (float)i, BOX_AUDIO_PLAY_LOOP, 0);
    }

    box_audio_core_apply(core, w.data, w.size);

    return core;
}

void Synth_voices_32_bowed(
    bench_t *b)
{
    // audio/synth
    box_audio_core_t *core = bench_bowed_core();
    bench_synth_render(b, core);
    box_audio_core_free(core);
}

void Synth_voices_64_wavetable(
    bench_t *b)
{
    // audio/synth
    float *table = NULL;
    box_audio_core_t *core = bench_wavetable_core(&table);
    bench_synth_render(b, core);
    box_audio_core_free(core);
    ecs_os_free(table);
}
