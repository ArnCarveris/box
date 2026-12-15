/**
 * @file audio/members.c
 * @brief The ranges and units of the members of the audio components, on their member
 * entities.
 */

#include "module.h"
#include <math.h>

/** The units of box.audio.units: their names and symbols, by box_audio_unit_t from
 * BOX_AUDIO_UNIT_BEATS */
static const struct {
    const char *name;
    const char *symbol;
} box_audio_units[] = {
    { "Beats", "beats" },
    { "Semitones", "st" },
    { "Cents", "ct" },
    { "Octaves", "oct" },
    { "MidiNote", NULL },
    { "Gain", NULL }
};

void box_audio_units_init(
    ecs_world_t *world)
{
    ecs_entity_t scope = ecs_entity(world, { .name = "units" });
    int32_t i;
    for (i = 0; i < BOX_AUDIO_UNIT_COUNT - BOX_AUDIO_UNIT_BEATS; i ++) {
        ecs_unit_init(world, &(ecs_unit_desc_t){
            .entity = ecs_entity(world, { .name = box_audio_units[i].name, .parent = scope }),
            .symbol = box_audio_units[i].symbol
        });
    }
}

/** Get the Flecs unit of a box_audio_unit_t.
 *
 * @param world The world
 * @param unit A box_audio_unit_t
 * @return The unit entity, 0 for none
 */
static ecs_entity_t box_audio_unit(
    const ecs_world_t *world,
    box_audio_unit_t unit)
{
    ecs_entity_t result = 0;
    switch (unit) {
    case BOX_AUDIO_UNIT_SECONDS: result = EcsSeconds; break;
    case BOX_AUDIO_UNIT_MILLISECONDS: result = EcsMilliSeconds; break;
    case BOX_AUDIO_UNIT_HERTZ: result = EcsHertz; break;
    case BOX_AUDIO_UNIT_DECIBELS: result = EcsDeciBel; break;
    case BOX_AUDIO_UNIT_METERS: result = EcsMeters; break;
    case BOX_AUDIO_UNIT_RADIANS: result = EcsRadians; break;
    case BOX_AUDIO_UNIT_BEATS:
    case BOX_AUDIO_UNIT_SEMITONES:
    case BOX_AUDIO_UNIT_CENTS:
    case BOX_AUDIO_UNIT_OCTAVES:
    case BOX_AUDIO_UNIT_MIDI_NOTE:
    case BOX_AUDIO_UNIT_GAIN:
        result = ecs_lookup_child(world, ecs_lookup(world, "box.audio.units"),
            box_audio_units[unit - BOX_AUDIO_UNIT_BEATS].name);
        ecs_assert(result != 0, ECS_INVALID_OPERATION, "box_audio_units_init not called");
        break;
    case BOX_AUDIO_UNIT_NONE:
    case BOX_AUDIO_UNIT_COUNT:
        break;
    }

    return result;
}

/** Check whether a type is a number a range applies to.
 *
 * @param world The world
 * @param type The type
 * @return Whether it is an integer or a float primitive
 */
static bool box_audio_member_is_number(
    const ecs_world_t *world,
    ecs_entity_t type)
{
    const EcsPrimitive *p = ecs_get(world, type, EcsPrimitive);
    bool result = false;
    if (p) {
        switch (p->kind) {
        case EcsU8: case EcsU16: case EcsU32: case EcsU64:
        case EcsI8: case EcsI16: case EcsI32: case EcsI64:
        case EcsF32: case EcsF64:
            result = true;
            break;
        default:
            break;
        }
    }

    return result;
}

void box_audio_member_set(
    ecs_world_t *world,
    ecs_entity_t member,
    float min,
    float max,
    box_audio_unit_t unit)
{
    const EcsMember *m = member ? ecs_get(world, member, EcsMember) : NULL;
    EcsMember with_unit;
    if (!m || !box_audio_member_is_number(world, m->type)) {
        goto done;
    }

    with_unit = *m;
    if (min != max) {
        ecs_set(world, member, EcsMemberRanges, { .value = { min, max } });
    }

    if (unit != BOX_AUDIO_UNIT_NONE) {
        with_unit.unit = box_audio_unit(world, unit);
        ecs_set_ptr(world, member, EcsMember, &with_unit);
    }

done:
    return;
}

ecs_entity_t box_audio_member_at(
    const ecs_world_t *world,
    ecs_entity_t type,
    int32_t offset)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    int32_t i, count = st ? ecs_vec_count(&st->members) : 0;
    ecs_entity_t result = 0;
    for (i = 0; i < count && !result; i ++) {
        const ecs_member_t *m = &members[i];
        const EcsComponent *c = ecs_get(world, m->type, EcsComponent);
        int32_t size = c ? c->size : 0, n = m->count > 0 ? m->count : 1;
        if (size <= 0 || offset < m->offset || offset >= m->offset + size * n) {
            continue;
        }

        if (ecs_has(world, m->type, EcsStruct)) {
            result = box_audio_member_at(world, m->type, (offset - m->offset) % size);
        } else if ((offset - m->offset) % size == 0) {
            result = m->member;
        }

        break;
    }

    return result;
}

void box_audio_members_set(
    ecs_world_t *world,
    ecs_entity_t type,
    const box_audio_member_t *members,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        const box_audio_member_t *m = &members[i];
        ecs_entity_t member = ecs_lookup_child(world, type, m->name);
        ecs_assert(member != 0, ECS_INVALID_PARAMETER, "%s", m->name);
        box_audio_member_set(world, member, m->min, m->max, (box_audio_unit_t)m->unit);
    }
}

/** The members of an envelope of a synth, of SynthEnvelope, SynthFilterEnvelope and
 * SynthModEnvelope */
#define BOX_AUDIO_SYNTH_ENVELOPE_MEMBERS \
    { "attack", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS }, \
    { "decay", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS }, \
    { "sustain", 0, 1 }, \
    { "release", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS }, \
    { "hold", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS }, \
    { "curve", -BOX_AUDIO_SYNTH_CURVE_MAX, BOX_AUDIO_SYNTH_CURVE_MAX }, \
    { "attack_curve", -BOX_AUDIO_SYNTH_CURVE_MAX, BOX_AUDIO_SYNTH_CURVE_MAX }

void box_audio_synth_members_init(
    ecs_world_t *world)
{
    box_audio_members(world, SynthOscillator,
        { "frequency", BOX_AUDIO_SYNTH_FREQUENCY_MIN, BOX_AUDIO_SYNTH_FREQUENCY_MAX,
            BOX_AUDIO_UNIT_HERTZ },
        { "frequency_end", 0, BOX_AUDIO_SYNTH_FREQUENCY_MAX, BOX_AUDIO_UNIT_HERTZ },
        { "sweep", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS },
        { "level", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "index", 0, BOX_AUDIO_SYNTH_INDEX_MAX },
        { "feedback", 0, BOX_AUDIO_SYNTH_FEEDBACK_MAX, BOX_AUDIO_UNIT_RADIANS },
        { "pulse_width", BOX_AUDIO_SYNTH_PULSE_MIN, 1 - BOX_AUDIO_SYNTH_PULSE_MIN },
        { "sub", 0, 1 },
        { "sub_octave", 1, 2 },
        { "velocity", 0, 1 },
        { "sync", 1, BOX_AUDIO_SYNTH_SYNC_MAX });
    box_audio_members(world, SynthString,
        { "decay", BOX_AUDIO_SYNTH_PLUCK_DECAY_MIN, BOX_AUDIO_SYNTH_PLUCK_DECAY_MAX,
            BOX_AUDIO_UNIT_SECONDS },
        { "brightness", 0, 1 },
        { "hardness", 0, 1 },
        { "velocity", 0, 1 });
    box_audio_members(world, SynthBow,
        { "pressure", 0, 1 },
        { "speed", 0, 1 },
        { "position", BOX_AUDIO_SYNTH_BOW_POSITION_MIN, BOX_AUDIO_SYNTH_BOW_POSITION_MAX },
        { "brightness", 0, 1 },
        { "noise", 0, 1 },
        { "velocity", 0, 1 });
    box_audio_members(world, Wavetable,
        { "frame_size", BOX_AUDIO_WAVETABLE_FRAME_SIZE_MIN, BOX_AUDIO_WAVETABLE_FRAME_SIZE_MAX });
    box_audio_members(world, SynthTable,
        { "position", 0, BOX_AUDIO_TABLE_FRAMES_MAX - 1 },
        { "envelope", -BOX_AUDIO_TABLE_FRAMES_MAX, BOX_AUDIO_TABLE_FRAMES_MAX });
    box_audio_members(world, SynthEnvelope,
        BOX_AUDIO_SYNTH_ENVELOPE_MEMBERS,
        { "key_scale", 0, 1 });
    box_audio_members(world, SynthModEnvelope,
        BOX_AUDIO_SYNTH_ENVELOPE_MEMBERS,
        { "key_scale", 0, 1 });
    box_audio_members(world, SynthFilterEnvelope,
        BOX_AUDIO_SYNTH_ENVELOPE_MEMBERS,
        { "amount", -BOX_AUDIO_SYNTH_OCTAVES_MAX, BOX_AUDIO_SYNTH_OCTAVES_MAX,
            BOX_AUDIO_UNIT_OCTAVES },
        { "velocity", 0, 1 },
        { "vowel", -BOX_AUDIO_SYNTH_VOWEL_MAX, BOX_AUDIO_SYNTH_VOWEL_MAX });
    box_audio_members(world, SynthUnison,
        { "voices", 1, BOX_AUDIO_SYNTH_UNISON_MAX },
        { "detune", 0, BOX_AUDIO_SYNTH_DETUNE_MAX, BOX_AUDIO_UNIT_CENTS },
        { "width", 0, 1 });
    box_audio_members(world, SynthFilter,
        { "cutoff", BOX_AUDIO_SYNTH_CUTOFF_MIN, BOX_AUDIO_SYNTH_FREQUENCY_MAX,
            BOX_AUDIO_UNIT_HERTZ },
        { "resonance", 0, 1 },
        { "drive", 0, 1 },
        { "velocity", -BOX_AUDIO_SYNTH_OCTAVES_MAX, BOX_AUDIO_SYNTH_OCTAVES_MAX,
            BOX_AUDIO_UNIT_OCTAVES },
        { "keytrack", 0, 1 },
        { "vowel", 0, BOX_AUDIO_SYNTH_VOWEL_MAX },
        { "feedback", -BOX_AUDIO_SYNTH_COMB_FEEDBACK_MAX, BOX_AUDIO_SYNTH_COMB_FEEDBACK_MAX },
        { "tune", BOX_AUDIO_SYNTH_TUNE_MIN, BOX_AUDIO_SYNTH_TUNE_MAX });
    box_audio_members(world, SynthPitchEnvelope,
        { "amount", -BOX_AUDIO_SYNTH_PITCH_SEMITONES, BOX_AUDIO_SYNTH_PITCH_SEMITONES,
            BOX_AUDIO_UNIT_SEMITONES },
        { "decay", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS },
        { "curve", -BOX_AUDIO_SYNTH_CURVE_MAX, BOX_AUDIO_SYNTH_CURVE_MAX },
        { "release_amount", -BOX_AUDIO_SYNTH_PITCH_SEMITONES,
            BOX_AUDIO_SYNTH_PITCH_SEMITONES, BOX_AUDIO_UNIT_SEMITONES },
        { "sync", -BOX_AUDIO_SYNTH_PITCH_SEMITONES, BOX_AUDIO_SYNTH_PITCH_SEMITONES,
            BOX_AUDIO_UNIT_SEMITONES });
    box_audio_members(world, SynthDrive,
        { "drive", 0, 1 },
        { "asymmetry", 0, 1 });
    box_audio_members(world, SynthGlide,
        { "time", 0, BOX_AUDIO_SYNTH_GLIDE_MAX, BOX_AUDIO_UNIT_SECONDS });
    box_audio_members(world, SynthLfo,
        { "rate", 0, BOX_AUDIO_SYNTH_LFO_RATE_MAX, BOX_AUDIO_UNIT_HERTZ },
        { "delay", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS },
        { "fade", 0, BOX_AUDIO_SYNTH_LENGTH_MAX, BOX_AUDIO_UNIT_SECONDS },
        { "phase", 0, 1 },
        { "pitch", -BOX_AUDIO_SYNTH_CENTS_MAX, BOX_AUDIO_SYNTH_CENTS_MAX, BOX_AUDIO_UNIT_CENTS },
        { "amplitude", 0, 1 },
        { "cutoff", -BOX_AUDIO_SYNTH_OCTAVES_MAX, BOX_AUDIO_SYNTH_OCTAVES_MAX,
            BOX_AUDIO_UNIT_OCTAVES },
        { "pulse_width", BOX_AUDIO_SYNTH_PULSE_MIN - 0.5f, 0.5f - BOX_AUDIO_SYNTH_PULSE_MIN },
        { "hard_sync", -BOX_AUDIO_SYNTH_SYNC_SEMITONES, BOX_AUDIO_SYNTH_SYNC_SEMITONES,
            BOX_AUDIO_UNIT_SEMITONES },
        { "vowel", -BOX_AUDIO_SYNTH_VOWEL_MAX, BOX_AUDIO_SYNTH_VOWEL_MAX },
        { "position", -BOX_AUDIO_TABLE_FRAMES_MAX, BOX_AUDIO_TABLE_FRAMES_MAX },
        { "sync", 0, BOX_AUDIO_SYNTH_LFO_SYNC_MAX, BOX_AUDIO_UNIT_BEATS });
    box_audio_members(world, SynthSound,
        { "pitch_variance", 0, 1 },
        { "level_variance", 0, 1 },
        { "drift", 0, BOX_AUDIO_SYNTH_DRIFT_MAX, BOX_AUDIO_UNIT_CENTS });
}

void box_audio_modulator_members_init(
    ecs_world_t *world)
{
    box_audio_members(world, AudioModulator,
        { "rate", 0, BOX_AUDIO_SYNTH_LFO_RATE_MAX, BOX_AUDIO_UNIT_HERTZ },
        { "sync", 0, BOX_AUDIO_SYNTH_LFO_SYNC_MAX, BOX_AUDIO_UNIT_BEATS },
        { "phase", 0, 1 },
        { "steps", -1, 1 },
        { "step_count", 1, BOX_AUDIO_MOD_STEP_MAX },
        { "smooth", 0, 1 },
        { "attack", BOX_AUDIO_MOD_FOLLOW_MIN, BOX_AUDIO_MOD_FOLLOW_MAX, BOX_AUDIO_UNIT_SECONDS },
        { "release", BOX_AUDIO_MOD_FOLLOW_MIN, BOX_AUDIO_MOD_FOLLOW_MAX,
            BOX_AUDIO_UNIT_SECONDS });
    box_audio_members(world, AudioMacro,
        { "value", 0, 1 });
    box_audio_members(world, AudioMacroMap,
        { "curve", -1, 1 });
}

void box_audio_sequencer_members_init(
    ecs_world_t *world)
{
    float beat_max = (float)BOX_AUDIO_BEAT_MAX;
    box_audio_members(world, Transport,
        { "tempo", BOX_AUDIO_TEMPO_MIN, BOX_AUDIO_TEMPO_MAX },
        { "beats_per_bar", 1, BOX_AUDIO_SIGNATURE_MAX },
        { "beat_unit", 1, BOX_AUDIO_SIGNATURE_MAX },
        { "position", -beat_max, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "loop_start", -beat_max, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "loop_end", -beat_max, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "lookahead", (float)BOX_AUDIO_LOOKAHEAD_MIN, (float)BOX_AUDIO_LOOKAHEAD_MAX,
            BOX_AUDIO_UNIT_SECONDS });
    box_audio_members(world, Song,
        { "tempo", BOX_AUDIO_TEMPO_MIN, BOX_AUDIO_TEMPO_MAX },
        { "beats_per_bar", 1, BOX_AUDIO_SIGNATURE_MAX },
        { "beat_unit", 1, BOX_AUDIO_SIGNATURE_MAX },
        { "beats", 0, beat_max, BOX_AUDIO_UNIT_BEATS });
    box_audio_members(world, Instrument,
        { "root", 0, BOX_AUDIO_MIDI_NOTE_MAX, BOX_AUDIO_UNIT_MIDI_NOTE },
        { "velocity_curve", 0, BOX_AUDIO_NOTE_CURVE_MAX },
        { "release", BOX_AUDIO_RELEASE_FADE_MIN, BOX_AUDIO_RELEASE_FADE_MAX,
            BOX_AUDIO_UNIT_SECONDS },
        { "spread", 0, 1 });
    box_audio_members(world, Note,
        { "start", 0, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "duration", 0, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "pitch", 0, BOX_AUDIO_MIDI_NOTE_MAX, BOX_AUDIO_UNIT_MIDI_NOTE },
        { "velocity", 0, 1 },
        { "pan", -1, 1 });
    box_audio_members(world, NoteClip,
        { "length", (float)BOX_AUDIO_CLIP_LENGTH_MIN, beat_max, BOX_AUDIO_UNIT_BEATS });
    box_audio_members(world, AudioClip,
        { "offset", 0, 0, BOX_AUDIO_UNIT_SECONDS },
        { "length", (float)BOX_AUDIO_CLIP_LENGTH_MIN, beat_max, BOX_AUDIO_UNIT_BEATS });
    box_audio_members(world, AutomationClip,
        { "length", (float)BOX_AUDIO_CLIP_LENGTH_MIN, beat_max, BOX_AUDIO_UNIT_BEATS });
    box_audio_members(world, TrackHumanize,
        { "timing", 0, (float)BOX_AUDIO_SEQ_TIMING_MAX, BOX_AUDIO_UNIT_MILLISECONDS },
        { "velocity", 0, 1 });
    box_audio_members(world, Track,
        { "priority", 0, (float)BOX_AUDIO_PRIORITY_MAX },
        { "swing", 0, (float)BOX_AUDIO_SEQ_SWING_MAX });
    box_audio_members(world, ClipPlacement,
        { "start", -beat_max, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "duration", 0, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "offset", 0, beat_max, BOX_AUDIO_UNIT_BEATS },
        { "gain", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "transpose", 12.0f * log2f(BOX_AUDIO_PITCH_MIN), 12.0f * log2f(BOX_AUDIO_PITCH_MAX),
            BOX_AUDIO_UNIT_SEMITONES });
}

void box_audio_mixer_members_init(
    ecs_world_t *world)
{
    float interval_min = (float)BOX_AUDIO_EMITTER_INTERVAL_MIN;
    float interval_max = (float)BOX_AUDIO_EMITTER_INTERVAL_MAX;
    box_audio_members(world, AudioSend,
        { "level", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN });
    box_audio_members(world, AudioBus,
        { "volume", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "pan", -1, 1 },
        { "width", 0, BOX_AUDIO_WIDTH_MAX });
    box_audio_members(world, AudioSettings,
        { "master_volume", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN });
    box_audio_members(world, AudioSource,
        { "volume", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "pitch", BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX });
    box_audio_members(world, AudioStream,
        { "volume", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN });
    box_audio_members(world, AudioPcm,
        { "channels", 1, 2 },
        { "sample_rate", 0, 0, BOX_AUDIO_UNIT_HERTZ });
    box_audio_members(world, AudioMeter,
        { "peak_left", 0, 0, BOX_AUDIO_UNIT_GAIN },
        { "peak_right", 0, 0, BOX_AUDIO_UNIT_GAIN },
        { "rms_left", 0, 0, BOX_AUDIO_UNIT_GAIN },
        { "rms_right", 0, 0, BOX_AUDIO_UNIT_GAIN },
        { "reduction", 0, 0, BOX_AUDIO_UNIT_DECIBELS });
    box_audio_members(world, SoundStatus,
        { "sample_rate", 0, 0, BOX_AUDIO_UNIT_HERTZ });
    box_audio_members(world, AudioStreamStatus,
        { "sample_rate", 0, 0, BOX_AUDIO_UNIT_HERTZ },
        { "position", 0, 0, BOX_AUDIO_UNIT_SECONDS },
        { "buffered", 0, 0, BOX_AUDIO_UNIT_SECONDS },
        { "decode_ms", 0, 0, BOX_AUDIO_UNIT_MILLISECONDS },
        { "decode_max_ms", 0, 0, BOX_AUDIO_UNIT_MILLISECONDS });
    box_audio_members(world, AudioStatus,
        { "sample_rate", 0, 0, BOX_AUDIO_UNIT_HERTZ });
    box_audio_members(world, AudioSpatial,
        { "min_distance", 0, 0, BOX_AUDIO_UNIT_METERS },
        { "max_distance", 0, 0, BOX_AUDIO_UNIT_METERS },
        { "cutoff", BOX_AUDIO_SPATIAL_CUTOFF_MIN, BOX_AUDIO_SPATIAL_OPEN,
            BOX_AUDIO_UNIT_HERTZ });
    box_audio_members(world, AudioEmitter,
        { "interval_min", interval_min, interval_max, BOX_AUDIO_UNIT_SECONDS },
        { "interval_max", interval_min, interval_max, BOX_AUDIO_UNIT_SECONDS },
        { "radius", 0, 0, BOX_AUDIO_UNIT_METERS },
        { "volume_min", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "volume_max", 0, BOX_AUDIO_VOLUME_MAX, BOX_AUDIO_UNIT_GAIN },
        { "pitch_min", BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX },
        { "pitch_max", BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX });
}
