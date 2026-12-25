/**
 * @file audio/audio.c
 * @brief Registers the box.audio components, the play and capture functions and their script
 * functions, and writes the WAV files of captures. Sound files are in sample.c, music streams
 * in music.c, song files in song.c.
 */

#define BOX_AUDIO_IMPL
#include "module.h"
#include "../jobs/jobs.h"
#include "commands/commands.h"
#include <stdio.h>
#include <math.h>
#include "../posix.h"

_Static_assert(BOX_AUDIO_MODULATORS == BOX_AUDIO_MOD_MAX,
    "the public and the core count of modulators differ");
_Static_assert(BOX_AUDIO_MODULATORS_PER_TARGET == BOX_AUDIO_MOD_PER_TARGET,
    "the public and the core count of modulators per target differ");
_Static_assert(BOX_AUDIO_MACROS == BOX_AUDIO_MACRO_MAX,
    "the public and the core count of macros differ");
_Static_assert(BOX_AUDIO_MACRO_MAPS == BOX_AUDIO_MACRO_MAP_EACH,
    "the public and the core count of maps of a macro differ");

ECS_COMPONENT_DECLARE(AudioModuleState);
ECS_TAG_DECLARE(AudioListener);
ECS_TAG_DECLARE(AudioEffect);
ECS_COMPONENT_DECLARE(AudioSoundId);
ECS_COMPONENT_DECLARE(AudioBusState);
ECS_COMPONENT_DECLARE(AudioVoice);
ECS_COMPONENT_DECLARE(AudioEffectState);
ECS_COMPONENT_DECLARE(AudioModulatorState);
ECS_COMPONENT_DECLARE(AudioMacroState);
ECS_COMPONENT_DECLARE(AudioMacroMapState);
ECS_COMPONENT_DECLARE(AudioSample);
ECS_COMPONENT_DECLARE(AudioMusic);
ECS_COMPONENT_DECLARE(AudioSynth);
ECS_COMPONENT_DECLARE(AudioWavetable);
ECS_COMPONENT_DECLARE(AudioInstrumentState);
ECS_COMPONENT_DECLARE(AudioTrackState);
ECS_COMPONENT_DECLARE(AudioClipState);

/** Define a component whose name is not its C name without the Audio prefix. */
#define BOX_AUDIO_COMPONENT_NAMED(world, T, name_)\
    ecs_id(T) = ecs_component(world, {\
        .entity = ecs_entity(world, {\
            .id = ecs_id(T), .name = name_, .symbol = #T, .use_low_id = true }),\
        .type = { .size = ECS_SIZEOF(T), .alignment = ECS_ALIGNOF(T) } })

/** Define a component with reflection whose name is not its C name without the
 * Audio prefix. */
#define BOX_AUDIO_META_COMPONENT_NAMED(world, T, name_)\
    BOX_AUDIO_COMPONENT_NAMED(world, T, name_);\
    ecs_meta_from_desc(world, ecs_id(T), FLECS__##T##_kind, FLECS__##T##_desc)

/** Construct Equalizer values: every band off, at 100, 400, 2000 and 8000 Hz, flat, at a q
 * of 0.7071.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_equalizer_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    static const float frequencies[BOX_AUDIO_EQ_BANDS] = { 100, 400, 2000, 8000 };
    Equalizer *values = ptr;
    int32_t i, b;
    (void)ti;
    for (i = 0; i < count; i ++) {
        for (b = 0; b < BOX_AUDIO_EQ_BANDS; b ++) {
            values[i].bands[b] = (AudioEqBand){
                .kind = AudioEqOff, .frequency = frequencies[b], .gain = 0, .q = 0.7071f };
        }
    }
}

/** Construct PatternGate values: 16 open sixteenths without swing, an attack of 2 ms, a release
 * of 30 ms, half of each step open, a floor of -80 dB and a mix of 1.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_pattern_gate_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PatternGate *values = ptr;
    int32_t i, j;
    (void)ti;
    for (i = 0; i < count; i ++) {
        values[i] = (PatternGate){ .length = BOX_AUDIO_PATTERN_GATE_STEPS, .rate = 0.25f,
            .swing = 0, .attack = 0.002f, .release = 0.03f, .gate = 0.5f, .floor = -80.0f,
            .mix = 1.0f };
        for (j = 0; j < BOX_AUDIO_PATTERN_GATE_STEPS; j ++) {
            values[i].steps[j] = 1.0f;
        }
    }
}

/** Give a curve a copy of its keys of its own, after a copy bit for bit.
 *
 * @param curve The curve
 */
static void box_audio_curve_dup(
    Curve *curve)
{
    if (curve->keys.array) {
        curve->keys = ecs_vec_copy_t(NULL, &curve->keys, CurveKey);
    } else {
        ecs_os_memset_t(&curve->keys, 0, ecs_vec_t);
    }
}

void box_audio_note_dup(
    Note *note)
{
    box_audio_curve_dup(&note->bend);
    box_audio_curve_dup(&note->mod);
    box_audio_curve_dup(&note->pressure);
}

void box_audio_note_fini(
    Note *note)
{
    ecs_vec_fini_t(NULL, &note->bend.keys, CurveKey);
    ecs_vec_fini_t(NULL, &note->mod.keys, CurveKey);
    ecs_vec_fini_t(NULL, &note->pressure.keys, CurveKey);
}

/** Copy what box.audio sent for an entity: a copy starts with nothing sent. A prefab
 * instance or a clone gets a sound, a bus or a voice of its own this way.
 *
 * @param dst The copies
 * @param src The originals
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_track_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    ecs_os_memset(dst, 0, ti->size * count);
}

/** Release the tables of AudioWavetable components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_wavetable_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    AudioWavetable *w = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_audio_buffer_release(w[i].table);
    }
}

/** Move AudioWavetable components: the destinations take the tables of the sources.
 *
 * @param dst The destinations
 * @param src The sources, left without tables
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_wavetable_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_audio_wavetable_dtor(dst, count, ti);
    ecs_os_memcpy(dst, src, ti->size * count);
    ecs_os_memset(src, 0, ti->size * count);
}

/** Copy AudioWavetable components: a copy starts without a table and with nothing sent.
 *
 * @param dst The copies
 * @param src The originals
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_wavetable_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    box_audio_wavetable_dtor(dst, count, ti);
    ecs_os_memset(dst, 0, ti->size * count);
}

/** Register AudioMacro, AudioMacroMap and the states the module adds to them.
 *
 * @param world The world
 */
static void box_audio_macro_components(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, AudioMacro);
    ECS_META_COMPONENT(world, AudioMacroMap);
    box_owned_hooks(world, AudioMacroMap, BOX_OWNED_STR(AudioMacroMap, member));
    box_types_default(world, AudioMacroMap, { .max = 1.0f });
    ECS_COMPONENT_DEFINE(world, AudioMacroState);
    ECS_COMPONENT_DEFINE(world, AudioMacroMapState);
    ecs_set_hooks(world, AudioMacroState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioMacroMapState, { .copy = box_audio_track_copy });
    ecs_add_pair(world, ecs_id(AudioMacro), EcsWith, ecs_id(AudioMacroState));
    ecs_add_pair(world, ecs_id(AudioMacroMap), EcsWith, ecs_id(AudioMacroMapState));
}

box_audio_module_t* box_audio_module_get(
    const ecs_world_t *world)
{
    return box_state(world, AudioModuleState);
}

box_audio_module_stats_t box_audio_module_stats(
    const ecs_world_t *world)
{
    box_audio_module_t *state = box_audio_module_get(world);
    box_audio_module_stats_t result = {0};
    if (state) {
        result = state->stats;
    }

    return result;
}

int32_t box_audio_module_order(
    const ecs_world_t *world,
    ecs_entity_t *buses,
    int32_t max)
{
    box_audio_module_t *state = box_audio_module_get(world);
    int32_t i, result = 0;
    for (i = 0; state && i < state->order_count && result < max; i ++) {
        if (state->order[i]) {
            buses[result ++] = state->bus_entity[state->order[i]];
        }
    }

    return result;
}

int32_t box_audio_module_sounds(
    const ecs_world_t *world)
{
    box_audio_module_t *state = box_audio_module_get(world);
    int32_t i, result = 0;
    for (i = 0; state && i < BOX_AUDIO_SOUND_MAX; i ++) {
        result += state->sound_used[i] != 0;
    }

    return result;
}

int32_t box_audio_module_buses(
    const ecs_world_t *world)
{
    box_audio_module_t *state = box_audio_module_get(world);
    int32_t i, result = 0;
    for (i = 1; state && i < BOX_AUDIO_BUS_MAX; i ++) {
        result += state->bus_entity[i] != 0;
    }

    return result;
}

int32_t box_audio_module_effects(
    const ecs_world_t *world)
{
    box_audio_module_t *state = box_audio_module_get(world);
    int32_t i, result = 0;
    for (i = 0; state && i < BOX_AUDIO_EFFECT_MAX; i ++) {
        result += state->effect_pool.owner[i] != 0;
    }

    return result;
}

int32_t box_audio_module_bus_index(
    const ecs_world_t *world,
    ecs_entity_t bus)
{
    const box_audio_module_t *state = box_audio_module_get(world);

    return state ? box_audio_bus_of(world, state, bus) : 0;
}

uint64_t box_audio_module_clock(
    const ecs_world_t *world)
{
    box_audio_transport_t *t = box_audio_output_transport(world);

    return t ? t->clock(t) : 0;
}

ecs_entity_t box_audio_sound_from_pcm(
    ecs_world_t *world,
    ecs_entity_t sound,
    const float *data,
    int32_t frames,
    int32_t channels,
    float sample_rate)
{
    ecs_entity_t result = 0;
    AudioPcm *pcm;
    if (!data || frames <= 0 || (channels != 1 && channels != 2) || sample_rate < 0) {
        ecs_err("box_audio_sound_from_pcm: invalid samples");
        goto done;
    }

    result = sound ? sound : ecs_new(world);
    pcm = ecs_ensure(world, result, AudioPcm);
    ecs_vec_init_if_t(&pcm->samples, float);
    ecs_vec_set_count_t(NULL, &pcm->samples, float, frames * channels);
    ecs_os_memcpy_n(ecs_vec_first_t(&pcm->samples, float), data, float, frames * channels);
    pcm->channels = channels;
    pcm->sample_rate = sample_rate;
    ecs_modified(world, result, AudioPcm);
done:
    return result;
}

/** Whether an entity is a sound that box_audio_play and box_audio_play_at can play.
 *
 * @param world The world
 * @param sound The entity
 * @return Whether it is alive and has AudioPcm, SoundFile or SynthSound
 */
static bool box_audio_is_sound(
    ecs_world_t *world,
    ecs_entity_t sound)
{
    return sound && ecs_is_alive(world, sound) && (ecs_has(world, sound, AudioPcm) ||
        ecs_has(world, sound, SoundFile) || ecs_has(world, sound, SynthSound));
}

bool box_audio_play(
    ecs_world_t *world,
    ecs_entity_t sound,
    float volume)
{
    box_audio_module_t *state = box_audio_module_get(world);
    bool result = false;
    if (!state || !box_audio_is_sound(world, sound)) {
        goto done;
    }

    box_audio_play_t *play = ecs_vec_append_t(NULL, &state->plays, box_audio_play_t);
    *play = (box_audio_play_t){ .sound = sound, .volume = volume };
    result = true;
done:
    return result;
}

bool box_audio_play_quantized(
    ecs_world_t *world,
    ecs_entity_t sound,
    float volume,
    AudioQuantize quantize)
{
    box_audio_module_t *state = box_audio_module_get(world);
    bool result = false;
    if (!state || !box_audio_is_sound(world, sound)) {
        goto done;
    }

    box_audio_play_t *play = ecs_vec_append_t(NULL, &state->plays, box_audio_play_t);
    *play = (box_audio_play_t){ .sound = sound, .volume = volume,
        .quantize = quantize == AudioQuantizeBeat || quantize == AudioQuantizeBar ?
            quantize : AudioQuantizeNone };
    result = true;
done:
    return result;
}

bool box_audio_play_at(
    ecs_world_t *world,
    ecs_entity_t sound,
    const dvec3 position,
    float volume)
{
    box_audio_module_t *state = box_audio_module_get(world);
    bool result = false;
    if (!state || !position || !box_audio_is_sound(world, sound)) {
        goto done;
    }

    box_audio_play_t *play = ecs_vec_append_t(NULL, &state->plays, box_audio_play_t);
    *play = (box_audio_play_t){ .sound = sound, .volume = volume, .spatial = true,
        .position = { position[0], position[1], position[2] } };
    result = true;
done:
    return result;
}

bool box_audio_play_from(
    ecs_world_t *world,
    ecs_entity_t sound,
    ecs_entity_t source,
    float volume)
{
    box_audio_module_t *state = box_audio_module_get(world);
    WorldTransform buf;
    const WorldTransform *wt = source && ecs_is_alive(world, source)
        ? box_transform_world(world, source, &buf)
        : NULL;
    bool result = wt && box_audio_play_at(world, sound, wt->position, volume);

    if (result) {
        ecs_vec_last_t(&state->plays, box_audio_play_t)->source = source;
    }

    return result;
}

int box_audio_capture(
    ecs_world_t *world,
    float seconds,
    const char *path)
{
    box_audio_module_t *state = box_audio_module_get(world);
    int result = -1;
    if (!state || !path || !path[0]) {
        ecs_err("box.audio: a capture needs a file");
        goto done;
    }

    if (!(seconds > 0) || seconds > BOX_AUDIO_CAPTURE_MAX) {
        ecs_err("box.audio: a capture takes more than 0 and at most %.0f seconds",
            (double)BOX_AUDIO_CAPTURE_MAX);
        goto done;
    }

    if (state->capture.path) {
        ecs_err("box.audio: a capture is already recording");
        goto done;
    }

    state->capture.seconds = seconds;
    state->capture.path = ecs_os_strdup(path);
    state->capture.started = false;
    state->capture.has_song = false;
    result = 0;
done:
    return result;
}

bool box_audio_capture_pending(
    const ecs_world_t *world)
{
    box_audio_module_t *state = box_audio_module_get(world);

    return state && state->capture.path;
}

/** Write a little endian 16 bit value.
 *
 * @param out The bytes
 * @param value The value
 */
static void box_audio_wav_u16(
    uint8_t *out,
    uint32_t value)
{
    out[0] = (uint8_t)(value & 0xFF);
    out[1] = (uint8_t)((value >> 8) & 0xFF);
}

/** Write a little endian 32 bit value.
 *
 * @param out The bytes
 * @param value The value
 */
static void box_audio_wav_u32(
    uint8_t *out,
    uint32_t value)
{
    box_audio_wav_u16(out, value & 0xFFFF);
    box_audio_wav_u16(out + 2, value >> 16);
}

/** Convert a sample to 16 bits, clamped and rounded to the nearest.
 *
 * @param x The sample
 * @return The 16 bit sample
 */
static int16_t box_audio_wav_sample(
    float x)
{
    float v = x != x ? 0.0f : (x < -1.0f ? -1.0f : (x > 1.0f ? 1.0f : x));

    return (int16_t)floorf(v * 32767.0f + 0.5f);
}

/** Write the song chunk of a capture: its id, size, start beat, tempo and bar length.
 *
 * @param out The bytes
 * @param song The song
 */
static void box_audio_wav_song_chunk(
    uint8_t *out,
    const box_audio_wav_song_t *song)
{
    uint64_t beat;
    uint32_t tempo, bar;
    ecs_os_memcpy(&beat, &song->start_beat, 8);
    ecs_os_memcpy(&tempo, &song->tempo, 4);
    ecs_os_memcpy(&bar, &song->bar_beats, 4);
    ecs_os_memcpy(out, BOX_AUDIO_WAV_SONG_CHUNK, 4);
    box_audio_wav_u32(out + 4, BOX_AUDIO_WAV_SONG_BYTES);
    box_audio_wav_u32(out + 8, (uint32_t)(beat & 0xFFFFFFFF));
    box_audio_wav_u32(out + 12, (uint32_t)(beat >> 32));
    box_audio_wav_u32(out + 16, tempo);
    box_audio_wav_u32(out + 20, bar);
}

int box_audio_wav_write(
    const char *path,
    const float *data,
    int32_t frames,
    int32_t sample_rate,
    const box_audio_wav_song_t *song)
{
    uint32_t bytes = (uint32_t)frames * 4;
    uint32_t extra = song ? 8 + BOX_AUDIO_WAV_SONG_BYTES : 0;
    uint32_t total = bytes + 44 + extra;
    uint8_t *wav = ecs_os_malloc((ecs_size_t)total);
    char *tmp = flecs_asprintf("%s.tmp", path);
    FILE *f = NULL;
    int32_t i;
    int result = -1;
    if (!wav) {
        goto done;
    }

    ecs_os_memcpy(wav, "RIFF", 4);
    box_audio_wav_u32(wav + 4, total - 8);
    ecs_os_memcpy(wav + 8, "WAVEfmt ", 8);
    box_audio_wav_u32(wav + 16, 16);
    box_audio_wav_u16(wav + 20, 1);
    box_audio_wav_u16(wav + 22, 2);
    box_audio_wav_u32(wav + 24, (uint32_t)sample_rate);
    box_audio_wav_u32(wav + 28, (uint32_t)sample_rate * 4);
    box_audio_wav_u16(wav + 32, 4);
    box_audio_wav_u16(wav + 34, 16);
    ecs_os_memcpy(wav + 36, "data", 4);
    box_audio_wav_u32(wav + 40, bytes);
    for (i = 0; i < frames * 2; i ++) {
        box_audio_wav_u16(wav + 44 + i * 2, (uint16_t)box_audio_wav_sample(data[i]));
    }

    if (song) {
        box_audio_wav_song_chunk(wav + 44 + bytes, song);
    }

    f = fopen(tmp, "wb");
    if (!f) {
        goto done;
    }

    if (fwrite(wav, 1, (size_t)total, f) != (size_t)total) {
        fclose(f);
        remove(tmp);
        goto done;
    }

    fclose(f);
    if (rename(tmp, path)) {
        remove(tmp);
        goto done;
    }

    result = 0;
done:
    if (result) {
        ecs_err("box.audio: cannot write the capture '%s'", path);
    }

    ecs_os_free(wav);
    ecs_os_free(tmp);

    return result;
}

/** The box.audio.play script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The sound and the volume
 * @param result Receives whether the play was queued
 */
static void box_audio_play_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t sound = *(ecs_entity_t*)argv[0].ptr;
    float volume = *(float*)argv[1].ptr;
    (void)argc;
    *(bool*)result->ptr = box_audio_play(ctx->world, sound, volume);
}

/** The box.audio.play_quantized script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The sound, the volume and the grid
 * @param result Receives whether the play was queued
 */
static void box_audio_play_quantized_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t sound = *(ecs_entity_t*)argv[0].ptr;
    float volume = *(float*)argv[1].ptr;
    AudioQuantize quantize = *(AudioQuantize*)argv[2].ptr;
    (void)argc;
    *(bool*)result->ptr = box_audio_play_quantized(ctx->world, sound, volume, quantize);
}

/** The box.audio.play_note script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The instrument, the pitch, the velocity and the duration
 * @param result Receives whether the note was queued
 */
static void box_audio_play_note_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t instrument = *(ecs_entity_t*)argv[0].ptr;
    float pitch = *(float*)argv[1].ptr;
    float velocity = *(float*)argv[2].ptr;
    float duration = *(float*)argv[3].ptr;
    (void)argc;
    *(bool*)result->ptr = box_audio_play_note(ctx->world, instrument, pitch, velocity,
        duration);
}

/** The box.audio.play_at script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The sound, the position and the volume
 * @param result Receives whether the play was queued
 */
static void box_audio_play_at_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t sound = *(ecs_entity_t*)argv[0].ptr;
    const double *position = argv[1].ptr;
    float volume = *(float*)argv[2].ptr;
    (void)argc;
    *(bool*)result->ptr = box_audio_play_at(ctx->world, sound, position, volume);
}

/** The box.audio.capture script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The seconds and the file
 * @param result Receives whether the capture was queued
 */
static void box_audio_capture_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    float seconds = *(float*)argv[0].ptr;
    const char *path = *(const char**)argv[1].ptr;
    (void)argc;
    *(bool*)result->ptr = box_audio_capture(ctx->world, seconds, path) == 0;
}

/** Free the state of the module.
 *
 * @param ctx The state
 */
static void box_audio_module_free(
    void *ctx)
{
    box_audio_module_t *state = ctx;
    ecs_os_free(state->writer.data);
    box_audio_voices_fini(&state->voices);
    ecs_vec_fini_t(NULL, &state->oneshots, box_audio_oneshot_t);
    ecs_map_fini(&state->oneshot_index);
    ecs_vec_fini_t(NULL, &state->plays, box_audio_play_t);
    ecs_vec_fini_t(NULL, &state->notes, box_audio_note_t);
    ecs_vec_fini_t(NULL, &state->stops, uint32_t);
    ecs_vec_fini_t(NULL, &state->releases, uint32_t);
    box_audio_music_fini(state);
    ecs_vec_fini_t(NULL, &state->moved, ecs_entity_t);
    box_audio_sectors_fini(&state->sectors);
    box_audio_sample_fini(state);
    box_audio_sequencer_fini(state);
    box_audio_automation_fini(state);
    box_audio_modulators_fini(state);
    box_audio_macros_fini(state);
    box_audio_timeline_fini(state);
    box_audio_song_fini(state);
    ecs_os_free(state->capture.path);
    box_audio_meter_job_fini(state);
    ecs_os_free(state);
}

ecs_entity_t box_audio_synth_scope_push(
    ecs_world_t *world)
{
    ecs_entity_t scope = ecs_get_scope(world);
    ecs_entity_t synth = ecs_lookup_child(world, scope, "synth");
    if (!synth) {
        synth = ecs_entity(world, { .name = "synth", .parent = scope });
        ecs_add_id(world, synth, EcsModule);
    }

    ecs_set_scope(world, synth);
    ecs_set_name_prefix(world, "Synth");

    return scope;
}

void box_audio_synth_scope_pop(
    ecs_world_t *world,
    ecs_entity_t scope)
{
    ecs_set_scope(world, scope);
    ecs_set_name_prefix(world, "Audio");
}

/** Give SynthWavetable its script name Wavetable. The reflection of a C enum strips the
 * name of the enum from its constants, which would leave it as "table" in scripts. Setting
 * the value of the constant again stores the new name in the constants of the enum.
 *
 * @param world The world
 */
static void box_audio_synth_wave_names(
    ecs_world_t *world)
{
    ecs_entity_t c = ecs_lookup_child(world, ecs_id(SynthWave), "table");
    ecs_assert(c != 0, ECS_INTERNAL_ERROR, NULL);
    ecs_set_name(world, c, "Wavetable");
    ecs_set_pair_second(world, c, EcsConstant, ecs_i32_t, {SynthWavetable});
}

/** Register the script functions of the module.
 *
 * @param world The world
 */
static void box_audio_functions_init(
    ecs_world_t *world)
{
    ecs_function(world, {
        .name = "play",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "sound", .type = ecs_id(ecs_entity_t) },
            { .name = "volume", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_audio_play_function
    });

    ecs_function(world, {
        .name = "play_quantized",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "sound", .type = ecs_id(ecs_entity_t) },
            { .name = "volume", .type = ecs_id(ecs_f32_t) },
            { .name = "quantize", .type = ecs_id(AudioQuantize) }
        },
        .callback = box_audio_play_quantized_function
    });

    ecs_function(world, {
        .name = "play_note",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "instrument", .type = ecs_id(ecs_entity_t) },
            { .name = "pitch", .type = ecs_id(ecs_f32_t) },
            { .name = "velocity", .type = ecs_id(ecs_f32_t) },
            { .name = "duration", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_audio_play_note_function
    });

    ecs_function(world, {
        .name = "play_at",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "sound", .type = ecs_id(ecs_entity_t) },
            { .name = "position", .type = ecs_id(dvec3) },
            { .name = "volume", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_audio_play_at_function
    });

    ecs_function(world, {
        .name = "capture",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "seconds", .type = ecs_id(ecs_f32_t) },
            { .name = "path", .type = ecs_id(ecs_string_t) }
        },
        .callback = box_audio_capture_function
    });
}

/** Register the components of the output, the mixer, sounds, sources, streams,
 * spatial audio, the reverb and the equalizer.
 *
 * @param world The world
 */
static void box_audio_mixer_register(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, AudioState);
    ECS_META_COMPONENT(world, AudioChannelKind);
    ECS_META_COMPONENT(world, AudioSend);
    ECS_META_COMPONENT(world, AudioBus);
    box_owned_hooks(world, AudioBus, BOX_OWNED_VEC(AudioBus, sends, AudioSend));
    box_types_default(world, AudioBus, { .volume = 1.0f, .width = 1.0f });
    ECS_META_COMPONENT(world, AudioMeter);
    ECS_META_COMPONENT(world, AudioOutput);
    ECS_META_COMPONENT(world, AudioPcm);
    box_owned_hooks(world, AudioPcm, BOX_OWNED_VEC(AudioPcm, samples, float));
    ECS_META_COMPONENT(world, SoundFile);
    box_owned_hooks(world, SoundFile, BOX_OWNED_STR(SoundFile, path));
    ECS_META_COMPONENT(world, SoundStatus);
    ecs_add_id(world, ecs_id(SoundStatus), RuntimeState);
    box_owned_hooks(world, SoundStatus, BOX_OWNED_STR(SoundStatus, load.error));
    ECS_META_COMPONENT(world, AudioSource);
    box_types_default(world, AudioSource, { .volume = 1.0f, .pitch = 1.0f, .playing = true });
    ECS_META_COMPONENT(world, AudioStream);
    box_owned_hooks(world, AudioStream, BOX_OWNED_STR(AudioStream, path));
    box_types_default(world, AudioStream, { .volume = 1.0f, .loop = true, .playing = true });
    ECS_META_COMPONENT(world, AudioStreamState);
    ECS_META_COMPONENT(world, AudioStreamStatus);
    ecs_add_id(world, ecs_id(AudioStreamStatus), RuntimeState);
    box_owned_hooks(world, AudioStreamStatus, BOX_OWNED_STR(AudioStreamStatus, error));
    ECS_TAG_DEFINE(world, AudioListener);
    ECS_META_COMPONENT(world, AudioSpatial);
    box_types_default(world, AudioSpatial, {
        .min_distance = 1.0f, .max_distance = 50.0f, .rolloff = 1.0f });
    ECS_META_COMPONENT(world, AudioEmitterShape);
    ECS_META_COMPONENT(world, AudioEmitter);
    box_types_default(world, AudioEmitter, { .interval_min = 1.0f, .interval_max = 4.0f,
        .volume_min = 1.0f, .volume_max = 1.0f, .pitch_min = 1.0f, .pitch_max = 1.0f,
        .playing = true });
    ECS_META_COMPONENT(world, Reverb);
    box_types_default(world, Reverb, {
        .decay = 1.5f, .damping = 0.5f, .predelay = 0.02f, .size = 0.5f, .mix = 1.0f,
        .shimmer = 0.0f, .shimmer_pitch = 12.0f });
    ECS_META_COMPONENT(world, AudioEqKind);
    ECS_META_COMPONENT(world, AudioEqBand);
    ECS_META_COMPONENT(world, Equalizer);
    ecs_set_hooks(world, Equalizer, { .ctor = box_audio_equalizer_ctor });
}

/** Register the components of synth sounds in box.audio.synth: the waves, oscillators,
 * strings, bows, wavetables, envelopes, filters, LFOs, routes, SynthSound and the
 * components the module keeps the state of synths and wavetables in.
 *
 * @param world The world
 */
static void box_audio_synth_register(
    ecs_world_t *world)
{
    ecs_entity_t scope = box_audio_synth_scope_push(world);
    ECS_META_COMPONENT(world, SynthWave);
    box_audio_synth_wave_names(world);
    ECS_META_COMPONENT(world, SynthFilterKind);
    ECS_META_COMPONENT(world, SynthFilterSlope);
    ECS_META_COMPONENT(world, SynthFilterModel);
    ECS_META_COMPONENT(world, SynthModulation);
    ECS_META_COMPONENT(world, SynthNoiseColor);
    ECS_META_COMPONENT(world, SynthOscillator);
    box_types_default(world, SynthOscillator, {
        .wave = SynthSine, .frequency = 440.0f, .level = 1.0f, .index = 1.0f,
        .pulse_width = 0.5f, .sub_octave = 1 });
    ECS_META_COMPONENT(world, SynthUnison);
    box_types_default(world, SynthUnison, { .voices = 3, .detune = 10.0f, .width = 0.0f });
    ECS_META_COMPONENT(world, SynthString);
    box_types_default(world, SynthString, { .decay = 2.0f, .brightness = 0.5f, .hardness = 0.8f });
    ECS_META_COMPONENT(world, SynthBow);
    box_types_default(world, SynthBow, { .pressure = 0.5f, .speed = 0.5f, .position = 0.12f,
        .brightness = 0.5f, .noise = 0.1f });
    ECS_META_COMPONENT(world, WavetableKind);
    ECS_META_COMPONENT(world, Wavetable);
    box_types_default(world, Wavetable, { .kind = WavetableBasic,
        .frame_size = BOX_AUDIO_WAVETABLE_FRAME_SIZE });
    ECS_META_COMPONENT(world, SynthTable);
    ECS_META_COMPONENT(world, SynthEnvelope);
    ECS_META_COMPONENT(world, SynthFilter);
    box_types_default(world, SynthFilter, { .kind = SynthLowPass, .cutoff = 1000.0f,
        .feedback = 0.5f, .tune = 1.0f });
    ECS_META_COMPONENT(world, SynthFilterEnvelope);
    ECS_META_COMPONENT(world, SynthPitchEnvelope);
    ECS_META_COMPONENT(world, SynthGlide);
    ECS_META_COMPONENT(world, SynthDrive);
    box_types_default(world, SynthDrive, { .drive = 0.3f, .asymmetry = 0 });
    ECS_META_COMPONENT(world, SynthLfoWave);
    ECS_META_COMPONENT(world, SynthLfo);
    box_types_default(world, SynthLfo, { .wave = SynthLfoSine, .rate = 5.0f });
    ECS_META_COMPONENT(world, SynthModSource);
    ECS_META_COMPONENT(world, SynthModTarget);
    ECS_META_COMPONENT(world, SynthModRoute);
    ECS_META_COMPONENT(world, SynthModEnvelope);
    ECS_META_COMPONENT(world, SynthSound);
    BOX_AUDIO_COMPONENT_NAMED(world, AudioSynth, "State");
    BOX_AUDIO_COMPONENT_NAMED(world, AudioWavetable, "WavetableState");
    box_audio_synth_members_init(world);
    box_audio_synth_scope_pop(world, scope);
}

/** Register the effect components from AudioFilter to TapeStop.
 *
 * @param world The world
 */
static void box_audio_effects_register(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, AudioFilter);
    box_types_default(world, AudioFilter, {
        .kind = SynthLowPass, .cutoff = 1000.0f, .slope = SynthSlope12, .mix = 1.0f });
    ECS_META_COMPONENT(world, Compressor);
    box_types_default(world, Compressor, { .threshold = -18.0f, .ratio = 4.0f, .attack = 0.01f,
        .release = 0.15f, .knee = 6.0f, .makeup = 0, .mix = 1.0f, .sidechain = 0 });
    ECS_META_COMPONENT(world, Gate);
    box_types_default(world, Gate, { .threshold = -50.0f, .attack = 0.001f, .hold = 0.05f,
        .release = 0.1f, .range = -80.0f });
    ECS_META_COMPONENT(world, Delay);
    box_types_default(world, Delay, { .time = 0.25f, .feedback = 0.35f, .mix = 0.3f,
        .damping = 6000.0f });
    ECS_META_COMPONENT(world, Phaser);
    box_types_default(world, Phaser, { .stages = 4, .rate = 0.5f, .depth = 0.7f, .center = 800.0f,
        .feedback = 0, .mix = 0.5f, .stereo = 0.5f });
    ECS_META_COMPONENT(world, Chorus);
    box_types_default(world, Chorus, { .voices = 2, .rate = 0.8f, .depth = 3.0f, .delay = 12.0f,
        .mix = 0.5f, .spread = 0.5f, .feedback = 0.0f });
    ECS_META_COMPONENT(world, SaturatorMode);
    ECS_META_COMPONENT(world, Saturator);
    box_types_default(world, Saturator, { .drive = 0.3f, .asymmetry = 0, .bits = 16.0f, .mix = 1.0f,
        .mode = SaturatorTanh, .low_cut = 0, .high_cut = 0, .tone = 0, .rate = 0 });
    ECS_META_COMPONENT(world, TransientShaper);
    box_types_default(world, TransientShaper, { .attack = 0, .sustain = 0 });
    ECS_META_COMPONENT(world, Vocoder);
    box_types_default(world, Vocoder, { .modulator = 0, .bands = BOX_AUDIO_VOCODER_BANDS,
        .low = 100.0f, .high = 8000.0f, .q = 1.0f, .attack = 0.005f, .release = 0.05f,
        .shift = 0, .unvoiced = 0, .mix = 1.0f });
    ECS_META_COMPONENT(world, FrequencyShifterMode);
    ECS_META_COMPONENT(world, FrequencyShifter);
    box_types_default(world, FrequencyShifter, { .shift = 0, .mode = FrequencyShift, .stereo = 0,
        .feedback = 0, .mix = 1.0f });
    ECS_META_COMPONENT(world, PitchShifter);
    box_types_default(world, PitchShifter, {
        .semitones = 0,
        .cents = 0,
        .stereo = 0,
        .window = 40.0f,
        .feedback = 0,
        .mix = 0.5f
    });
    ECS_META_COMPONENT(world, PatternGate);
    ecs_set_hooks(world, PatternGate, { .ctor = box_audio_pattern_gate_ctor });
    ECS_META_COMPONENT(world, Rotary);
    box_types_default(world, Rotary, { .speed = 0, .horn_slow = 0.8f, .horn_fast = 6.7f,
        .drum_slow = 0.7f, .drum_fast = 5.9f, .acceleration = 1.0f, .balance = 0,
        .spread = 1.0f, .drive = 0, .mix = 1.0f });
    ECS_META_COMPONENT(world, BeatRepeat);
    box_types_default(world, BeatRepeat, {
        .active = 0,
        .slice = 0.25f,
        .grid = -1.0f,
        .decay = 1.0f,
        .pitch = 0,
        .reverse = 0,
        .gate = 1.0f,
        .mix = 1.0f
    });
    ECS_META_COMPONENT(world, TapeStop);
    box_types_default(world, TapeStop, { .active = 0, .stop_time = 0.5f, .start_time = 0.2f,
        .curve = 0 });
}

/** Register the settings, the status, the transport, songs, instruments, clips,
 * modulators, macros and tracks.
 *
 * @param world The world
 */
static void box_audio_music_register(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, AudioSettings);
    box_types_default(world, AudioSettings, { .master_volume = 1.0f });
    ECS_META_COMPONENT(world, AudioStatus);
    ecs_add_id(world, ecs_id(AudioStatus), RuntimeState);
    ECS_META_COMPONENT(world, Transport);
    ECS_META_COMPONENT(world, AudioQuantize);
    box_types_default(world, Transport, {
        .tempo = 120.0f, .beats_per_bar = 4, .beat_unit = 4, .lookahead = 0.15f });
    ECS_META_COMPONENT(world, SongLane);
    ECS_META_COMPONENT(world, Song);
    BOX_AUDIO_META_COMPONENT_NAMED(world, AudioSong, "SongFile");
    ECS_META_COMPONENT(world, SongState);
    ECS_META_COMPONENT(world, AudioSongStatus);
    ecs_add_id(world, ecs_id(AudioSongStatus), RuntimeState);
    box_audio_song_hooks(world);
    ECS_META_COMPONENT(world, InstrumentSpreadMode);
    ECS_META_COMPONENT(world, Instrument);
    box_types_default(world, Instrument, {
        .root = 69.0f, .velocity_curve = 2.0f, .gate = true, .release = 0.05f });
    ECS_META_COMPONENT(world, Note);
    box_owned_hooks(world, Note, BOX_OWNED_CURVE(Note, bend), BOX_OWNED_CURVE(Note, mod),
        BOX_OWNED_CURVE(Note, pressure));
    box_types_default(world, Note, { .velocity = 1.0f });
    ECS_META_COMPONENT(world, NoteClip);
    box_owned_hooks(world, NoteClip, BOX_OWNED_VEC_OF(NoteClip, notes, Note));
    box_types_default(world, NoteClip, { .length = 4.0f });
    ECS_META_COMPONENT(world, AudioClip);
    box_types_default(world, AudioClip, { .length = 4.0f });
    ECS_META_COMPONENT(world, AutomationClip);
    box_owned_hooks(world, AutomationClip, BOX_OWNED_STR(AutomationClip, member),
        BOX_OWNED_CURVE(AutomationClip, curve));
    box_types_default(world, AutomationClip, { .length = 4.0f });
    ECS_META_COMPONENT(world, AudioModSource);
    ECS_META_COMPONENT(world, AudioModWave);
    ECS_META_COMPONENT(world, AudioModScale);
    ECS_META_COMPONENT(world, AudioModulator);
    box_owned_hooks(world, AudioModulator, BOX_OWNED_STR(AudioModulator, member));
    box_types_default(world, AudioModulator, { .rate = 1.0f, .step_count = 16, .attack = 0.01f,
        .release = 0.1f });
    box_audio_macro_components(world);
    box_audio_modulator_members_init(world);
    ECS_META_COMPONENT(world, TrackSwingGrid);
    ECS_META_COMPONENT(world, TrackHumanize);
    ECS_META_COMPONENT(world, Track);
    box_types_default(world, Track, { .priority = BOX_AUDIO_TRACK_PRIORITY });
    ECS_META_COMPONENT(world, ClipPlacement);
    box_types_default(world, ClipPlacement, { .gain = 1.0f });
    box_audio_sequencer_members_init(world);
}

/** Copy an AudioEffectState: the copy keeps the effect component and its kind, which the
 * copied entity has as well, and has no slot.
 *
 * @param dst The destination
 * @param src The source
 * @param count Number of components
 * @param ti Type info
 */
static void box_audio_effect_state_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    AudioEffectState *d = dst;
    const AudioEffectState *s = src;
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_entity_t component = s[i].component;
        uint8_t kind = s[i].kind;
        ecs_os_memset(&d[i], 0, ti->size);
        d[i].component = component;
        d[i].kind = kind;
    }
}

/** Mark every effect component with AudioEffect and give it the AudioEffectState of its slot.
 *
 * @param world The world
 */
static void box_audio_effects_with_state(
    ecs_world_t *world)
{
    int32_t i, count;
    const box_audio_effect_desc_t *effects = box_audio_effect_descs(&count);
    for (i = 0; i < count; i ++) {
        ecs_add(world, *effects[i].component, AudioEffect);
        ecs_add_pair(world, *effects[i].component, EcsWith, ecs_id(AudioEffectState));
    }
}

/** Register the components the module keeps its state in, and add them with the
 * With trait to the components they belong to.
 *
 * @param world The world
 */
static void box_audio_state_register(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, AudioSoundId);
    ECS_COMPONENT_DEFINE(world, AudioBusState);
    ECS_COMPONENT_DEFINE(world, AudioVoice);
    ECS_COMPONENT_DEFINE(world, AudioEffectState);
    ECS_TAG_DEFINE(world, AudioEffect);
    ECS_COMPONENT_DEFINE(world, AudioModulatorState);
    ECS_COMPONENT_DEFINE(world, AudioSample);
    ECS_COMPONENT_DEFINE(world, AudioMusic);
    ECS_COMPONENT_DEFINE(world, AudioInstrumentState);
    ECS_COMPONENT_DEFINE(world, AudioTrackState);
    ECS_COMPONENT_DEFINE(world, AudioClipState);
    box_owned_hooks(world, AudioClipState, BOX_OWNED_VEC(AudioClipState, order,
        box_audio_clip_note_t));
    ECS_COMPONENT_DEFINE(world, AudioEmitterState);
    ecs_set_hooks(world, AudioEmitterState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioTrackState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioSoundId, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioInstrumentState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioSynth, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioWavetable, {
        .dtor = box_audio_wavetable_dtor,
        .move = box_audio_wavetable_move,
        .copy = box_audio_wavetable_copy
    });
    ecs_set_hooks(world, AudioBusState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioVoice, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioEffectState, { .copy = box_audio_effect_state_copy });
    ecs_set_hooks(world, AudioModulatorState, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioSample, { .copy = box_audio_track_copy });
    ecs_set_hooks(world, AudioMusic, { .copy = box_audio_track_copy });
    ecs_add_pair(world, ecs_id(AudioPcm), EcsWith, ecs_id(AudioSoundId));
    ecs_add_pair(world, ecs_id(AudioBus), EcsWith, ecs_id(AudioBusState));
    ecs_add_pair(world, ecs_id(AudioSource), EcsWith, ecs_id(AudioVoice));
    ecs_add_pair(world, ecs_id(AudioEmitter), EcsWith, ecs_id(AudioEmitterState));
    box_audio_effects_with_state(world);
    ecs_add_pair(world, ecs_id(AudioModulator), EcsWith, ecs_id(AudioModulatorState));
    ecs_add_pair(world, ecs_id(SoundFile), EcsWith, ecs_id(AudioSample));
    ecs_add_pair(world, ecs_id(AudioStream), EcsWith, ecs_id(AudioMusic));
    ecs_add_pair(world, ecs_id(SynthSound), EcsWith, ecs_id(AudioSoundId));
    ecs_add_pair(world, ecs_id(SynthSound), EcsWith, ecs_id(AudioSynth));
    ecs_add_pair(world, ecs_id(Wavetable), EcsWith, ecs_id(AudioWavetable));
    ecs_add_pair(world, ecs_id(Instrument), EcsWith, ecs_id(AudioInstrumentState));
    ecs_add_pair(world, ecs_id(Track), EcsWith, ecs_id(AudioBus));
    ecs_add_pair(world, ecs_id(Track), EcsWith, ecs_id(AudioTrackState));
    ecs_add_pair(world, ecs_id(NoteClip), EcsWith, ecs_id(AudioClipState));
    ecs_add_pair(world, ecs_id(AudioClip), EcsWith, ecs_id(AudioClipState));
    ecs_add_pair(world, ecs_id(AutomationClip), EcsWith, ecs_id(AudioClipState));
}

void BoxAudioImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxAudio);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxJobs);
    ECS_IMPORT(world, BoxCurve);
    ECS_IMPORT(world, BoxCommand);
    ECS_IMPORT(world, FlecsUnits);

    ecs_set_name_prefix(world, "Audio");

    box_audio_units_init(world);
    box_audio_mixer_register(world);
    box_audio_synth_register(world);
    box_audio_effects_register(world);
    box_audio_music_register(world);
    box_audio_state_register(world);
    box_audio_mixer_members_init(world);

    ecs_entity_t master = ecs_entity(world, { .name = "master" });
    ecs_singleton_add(world, AudioSettings);
    ecs_singleton_set(world, AudioStatus, {0});
    ecs_singleton_add(world, Transport);

    box_audio_module_t *state = ecs_os_calloc_t(box_audio_module_t);
    state->next_voice = 1;
    state->master = master;
    box_audio_slots_init(&state->effect_pool, BOX_AUDIO_EFFECT_MAX, ecs_id(AudioEffectState));
    ecs_os_memset(state->keys, BOX_AUDIO_BUS_NONE, ECS_SIZEOF(state->keys));
    box_audio_voices_init(&state->voices);
    ecs_vec_init_t(NULL, &state->oneshots, box_audio_oneshot_t, 0);
    ecs_map_init(&state->oneshot_index, NULL);
    ecs_vec_init_t(NULL, &state->plays, box_audio_play_t, 0);
    ecs_vec_init_t(NULL, &state->notes, box_audio_note_t, 0);
    ecs_vec_init_t(NULL, &state->stops, uint32_t, 0);
    ecs_vec_init_t(NULL, &state->releases, uint32_t, 0);
    ecs_vec_init_t(NULL, &state->moved, ecs_entity_t, 0);
    box_audio_sectors_init(&state->sectors);
    box_audio_timeline_init(state);
    ECS_COMPONENT_DEFINE(world, AudioModuleState);
    box_state_hooks(world, AudioModuleState, box_audio_module_free);
    ecs_singleton_set(world, AudioModuleState, { .state = state });

    box_audio_sync_init(world, state);
    box_audio_sidechains_init(world);
    box_audio_effect_kinds_init(world);
    box_audio_emitter_init(world, state);
    box_audio_sample_init(world, state);
    box_audio_music_init(world, state);
    box_audio_synth_init(world);
    box_audio_sequencer_init(world, state);
    box_audio_automation_init(world, state);
    box_audio_modulators_init(world, state);
    box_audio_macros_init(world, state);
    box_audio_song_init(world, state);
    box_audio_functions_init(world);

    ecs_set_name_prefix(world, NULL);
    box_cmd_audio_init(world);
}
