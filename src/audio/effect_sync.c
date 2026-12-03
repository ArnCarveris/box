/**
 * @file audio/effect_sync.c
 * @brief The effects of the module: the entities that the insert slots of the channels name,
 * their slots of the pool of the core, their memory and their commands.
 *
 * An effect entity is any entity with an effect component, the first of them in the order of
 * the table of the effect components, which also maps each parameter to the member of its
 * component it is read from.
 *
 * The module sends an EFFECT command when the kind, the channel, the slot or a parameter of an
 * effect changes and takes it off when no slot names it. A compressor and a vocoder get the key
 * bus the order compile accepted; a pattern gate and a beat repeat ask for the beat clock.
 */

#include "module.h"
#include <stddef.h>

/** Tempo of a synced delay without a Transport, in quarter notes per minute */
#define BOX_AUDIO_DELAY_TEMPO 120.0f

/** Get the time of a delay in seconds: sync beats at the tempo of the Transport when sync is
 * positive, else time. A change of the tempo changes this parameter, which sends a new time.
 *
 * @param world The world
 * @param delay The delay
 * @return Seconds, clamped to 0..BOX_AUDIO_DELAY_MAX
 */
static float box_audio_delay_time(
    const ecs_world_t *world,
    const Delay *delay)
{
    const Transport *tr = NULL;
    float tempo = BOX_AUDIO_DELAY_TEMPO, result = delay->time;
    if (delay->sync > 0) {
        tr = ecs_singleton_get(world, Transport);
        tempo = tr ? tr->tempo : BOX_AUDIO_DELAY_TEMPO;
        tempo = tempo >= BOX_AUDIO_TEMPO_MIN ? (tempo < BOX_AUDIO_TEMPO_MAX ?
            tempo : BOX_AUDIO_TEMPO_MAX) : BOX_AUDIO_TEMPO_MIN;
        result = delay->sync * 60.0f / tempo;
    }

    if (!(result >= 0)) {
        result = 0;
    } else if (result > BOX_AUDIO_DELAY_MAX) {
        result = BOX_AUDIO_DELAY_MAX;
    }

    return result;
}

int32_t box_audio_module_effect_slot(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    box_audio_module_t *state = box_audio_module_get(world);
    const AudioEffectState *s = NULL;
    int32_t result = -1;
    if (!state || !e || !ecs_is_alive(world, e)) {
        goto done;
    }

    s = ecs_get(world, e, AudioEffectState);
    result = box_audio_slots_owned(&state->effect_pool, e, s ? &s->hold : NULL);

done:
    return result;
}

/** Set the parameters of an AudioFilter that are no copy of a member: its kind, the kind of
 * the core, with a formant filter as a lowpass.
 *
 * @param world The world
 * @param ptr The AudioFilter
 * @param params The parameters, with the members copied
 */
static void box_audio_filter_derive(
    const ecs_world_t *world,
    const void *ptr,
    float *params)
{
    const AudioFilter *filter = ptr;
    (void)world;
    params[0] = filter->kind >= SynthFormant ? (float)BOX_AUDIO_SYNTH_LOWPASS :
        (float)((uint32_t)filter->kind + 1);
}

/** Set the parameters of a Delay that are no copy of a member: its time, from the sync at the
 * tempo of the Transport when the sync is positive.
 *
 * @param world The world
 * @param ptr The Delay
 * @param params The parameters, with the members copied
 */
static void box_audio_delay_derive(
    const ecs_world_t *world,
    const void *ptr,
    float *params)
{
    params[0] = box_audio_delay_time(world, ptr);
}

/** Check whether a parameter of a Delay is a copy of its member as the Delay is: the time is
 * not while the sync is positive.
 *
 * @param ptr The Delay
 * @param param Index of the parameter
 * @return Whether the parameter follows its member
 */
static bool box_audio_delay_reaches(
    const void *ptr,
    int32_t param)
{
    const Delay *delay = ptr;

    return param != 0 || !(delay->sync > 0);
}

/** Set the parameters of a FrequencyShifter that are no copy of a member: its mode, 1 for a
 * ring modulator.
 *
 * @param world The world
 * @param ptr The FrequencyShifter
 * @param params The parameters, with the members copied
 */
static void box_audio_frequency_shifter_derive(
    const ecs_world_t *world,
    const void *ptr,
    float *params)
{
    const FrequencyShifter *shifter = ptr;
    (void)world;
    params[1] = shifter->mode == FrequencyRing ? 1.0f : 0.0f;
}

/** A parameter copied from a float member */
#define BOX_AUDIO_FLOAT(T, m) \
    { (uint16_t)offsetof(T, m), BOX_AUDIO_EFFECT_FLOAT, false, BOX_AUDIO_UNIT_NONE }

/** A parameter copied from a float member in a unit */
#define BOX_AUDIO_UNIT(T, m, unit) \
    { (uint16_t)offsetof(T, m), BOX_AUDIO_EFFECT_FLOAT, false, BOX_AUDIO_UNIT_##unit }

/** A parameter copied from a float member that is a frequency, which AudioModOctaves applies
 * to */
#define BOX_AUDIO_HZ(T, m) \
    { (uint16_t)offsetof(T, m), BOX_AUDIO_EFFECT_FLOAT, true, BOX_AUDIO_UNIT_HERTZ }

/** A parameter copied from an int32_t or an enum member */
#define BOX_AUDIO_INT(T, m) \
    { (uint16_t)offsetof(T, m), BOX_AUDIO_EFFECT_INT, false, BOX_AUDIO_UNIT_NONE }

/** A parameter copied from a bool member, 1 or 0 */
#define BOX_AUDIO_BOOL(T, m) \
    { (uint16_t)offsetof(T, m), BOX_AUDIO_EFFECT_BOOL, false, BOX_AUDIO_UNIT_NONE }

/** The parameters of a band of an Equalizer */
#define BOX_AUDIO_EQ_BAND(i) BOX_AUDIO_INT(Equalizer, bands[i].kind), \
    BOX_AUDIO_HZ(Equalizer, bands[i].frequency), \
    BOX_AUDIO_UNIT(Equalizer, bands[i].gain, DECIBELS), BOX_AUDIO_FLOAT(Equalizer, bands[i].q)

/** The parameters of four steps of a PatternGate */
#define BOX_AUDIO_GATE_STEPS(i) BOX_AUDIO_FLOAT(PatternGate, steps[i]), \
    BOX_AUDIO_FLOAT(PatternGate, steps[i + 1]), BOX_AUDIO_FLOAT(PatternGate, steps[i + 2]), \
    BOX_AUDIO_FLOAT(PatternGate, steps[i + 3])

/** The effect components, in the order an entity that has several takes the first of */
static const box_audio_effect_desc_t box_audio_effect_table[] = {
    { &ecs_id(Reverb), BOX_AUDIO_EFFECT_REVERB, 7, {
        BOX_AUDIO_UNIT(Reverb, decay, SECONDS), BOX_AUDIO_FLOAT(Reverb, damping),
        BOX_AUDIO_UNIT(Reverb, predelay, SECONDS), BOX_AUDIO_FLOAT(Reverb, size),
        BOX_AUDIO_FLOAT(Reverb, mix), BOX_AUDIO_FLOAT(Reverb, shimmer),
        BOX_AUDIO_UNIT(Reverb, shimmer_pitch, SEMITONES) }, NULL, NULL },
    { &ecs_id(Equalizer), BOX_AUDIO_EFFECT_EQ, 4 * BOX_AUDIO_EQ_BANDS, {
        BOX_AUDIO_EQ_BAND(0), BOX_AUDIO_EQ_BAND(1), BOX_AUDIO_EQ_BAND(2),
        BOX_AUDIO_EQ_BAND(3) }, NULL, NULL },
    { &ecs_id(AudioFilter), BOX_AUDIO_EFFECT_FILTER, 6, {
        BOX_AUDIO_INT(AudioFilter, kind), BOX_AUDIO_HZ(AudioFilter, cutoff),
        BOX_AUDIO_FLOAT(AudioFilter, resonance), BOX_AUDIO_INT(AudioFilter, slope),
        BOX_AUDIO_FLOAT(AudioFilter, mix), BOX_AUDIO_FLOAT(AudioFilter, drive) },
        box_audio_filter_derive, NULL },
    { &ecs_id(Compressor), BOX_AUDIO_EFFECT_COMPRESSOR, 7, {
        BOX_AUDIO_UNIT(Compressor, threshold, DECIBELS), BOX_AUDIO_FLOAT(Compressor, ratio),
        BOX_AUDIO_UNIT(Compressor, attack, SECONDS),
        BOX_AUDIO_UNIT(Compressor, release, SECONDS),
        BOX_AUDIO_UNIT(Compressor, knee, DECIBELS), BOX_AUDIO_UNIT(Compressor, makeup, DECIBELS),
        BOX_AUDIO_FLOAT(Compressor, mix) }, NULL, NULL, true },
    { &ecs_id(Gate), BOX_AUDIO_EFFECT_GATE, 5, {
        BOX_AUDIO_UNIT(Gate, threshold, DECIBELS), BOX_AUDIO_UNIT(Gate, attack, SECONDS),
        BOX_AUDIO_UNIT(Gate, hold, SECONDS), BOX_AUDIO_UNIT(Gate, release, SECONDS),
        BOX_AUDIO_UNIT(Gate, range, DECIBELS) }, NULL, NULL, true },
    { &ecs_id(Delay), BOX_AUDIO_EFFECT_DELAY, 5, {
        BOX_AUDIO_UNIT(Delay, time, SECONDS), BOX_AUDIO_FLOAT(Delay, feedback),
        BOX_AUDIO_HZ(Delay, damping), BOX_AUDIO_BOOL(Delay, ping_pong),
        BOX_AUDIO_FLOAT(Delay, mix) }, box_audio_delay_derive, box_audio_delay_reaches },
    { &ecs_id(Phaser), BOX_AUDIO_EFFECT_PHASER, 7, {
        BOX_AUDIO_INT(Phaser, stages), BOX_AUDIO_UNIT(Phaser, rate, HERTZ),
        BOX_AUDIO_FLOAT(Phaser, depth), BOX_AUDIO_HZ(Phaser, center),
        BOX_AUDIO_FLOAT(Phaser, feedback), BOX_AUDIO_FLOAT(Phaser, mix),
        BOX_AUDIO_FLOAT(Phaser, stereo) }, NULL, NULL },
    { &ecs_id(Chorus), BOX_AUDIO_EFFECT_CHORUS, 7, {
        BOX_AUDIO_INT(Chorus, voices), BOX_AUDIO_UNIT(Chorus, rate, HERTZ),
        BOX_AUDIO_UNIT(Chorus, depth, MILLISECONDS), BOX_AUDIO_UNIT(Chorus, delay, MILLISECONDS),
        BOX_AUDIO_FLOAT(Chorus, mix), BOX_AUDIO_FLOAT(Chorus, spread),
        BOX_AUDIO_FLOAT(Chorus, feedback) }, NULL, NULL },
    { &ecs_id(Saturator), BOX_AUDIO_EFFECT_SATURATOR, 9, {
        BOX_AUDIO_FLOAT(Saturator, drive), BOX_AUDIO_FLOAT(Saturator, asymmetry),
        BOX_AUDIO_FLOAT(Saturator, bits), BOX_AUDIO_FLOAT(Saturator, mix),
        BOX_AUDIO_INT(Saturator, mode), BOX_AUDIO_UNIT(Saturator, low_cut, HERTZ),
        BOX_AUDIO_UNIT(Saturator, high_cut, HERTZ), BOX_AUDIO_FLOAT(Saturator, tone),
        BOX_AUDIO_UNIT(Saturator, rate, HERTZ) }, NULL, NULL, true },
    { &ecs_id(TransientShaper), BOX_AUDIO_EFFECT_TRANSIENT_SHAPER, 2, {
        BOX_AUDIO_FLOAT(TransientShaper, attack), BOX_AUDIO_FLOAT(TransientShaper, sustain) },
        NULL, NULL },
    { &ecs_id(FrequencyShifter), BOX_AUDIO_EFFECT_FREQUENCY_SHIFTER, 5, {
        BOX_AUDIO_UNIT(FrequencyShifter, shift, HERTZ), BOX_AUDIO_INT(FrequencyShifter, mode),
        BOX_AUDIO_FLOAT(FrequencyShifter, stereo), BOX_AUDIO_FLOAT(FrequencyShifter, feedback),
        BOX_AUDIO_FLOAT(FrequencyShifter, mix) }, box_audio_frequency_shifter_derive, NULL },
    { &ecs_id(PitchShifter), BOX_AUDIO_EFFECT_PITCH_SHIFTER, 6, {
        BOX_AUDIO_UNIT(PitchShifter, semitones, SEMITONES),
        BOX_AUDIO_UNIT(PitchShifter, cents, CENTS),
        BOX_AUDIO_FLOAT(PitchShifter, stereo),
        BOX_AUDIO_UNIT(PitchShifter, window, MILLISECONDS),
        BOX_AUDIO_FLOAT(PitchShifter, feedback), BOX_AUDIO_FLOAT(PitchShifter, mix) },
        NULL, NULL },
    { &ecs_id(PatternGate), BOX_AUDIO_EFFECT_PATTERN_GATE, BOX_AUDIO_PATTERN_GATE_STEPS + 8, {
        BOX_AUDIO_GATE_STEPS(0), BOX_AUDIO_GATE_STEPS(4), BOX_AUDIO_GATE_STEPS(8),
        BOX_AUDIO_GATE_STEPS(12), BOX_AUDIO_INT(PatternGate, length),
        BOX_AUDIO_UNIT(PatternGate, rate, BEATS), BOX_AUDIO_FLOAT(PatternGate, swing),
        BOX_AUDIO_UNIT(PatternGate, attack, SECONDS),
        BOX_AUDIO_UNIT(PatternGate, release, SECONDS),
        BOX_AUDIO_FLOAT(PatternGate, gate), BOX_AUDIO_UNIT(PatternGate, floor, DECIBELS),
        BOX_AUDIO_FLOAT(PatternGate, mix) }, NULL, NULL, true },
    { &ecs_id(Rotary), BOX_AUDIO_EFFECT_ROTARY, 10, {
        BOX_AUDIO_FLOAT(Rotary, speed), BOX_AUDIO_UNIT(Rotary, horn_slow, HERTZ),
        BOX_AUDIO_UNIT(Rotary, horn_fast, HERTZ), BOX_AUDIO_UNIT(Rotary, drum_slow, HERTZ),
        BOX_AUDIO_UNIT(Rotary, drum_fast, HERTZ), BOX_AUDIO_UNIT(Rotary, acceleration, SECONDS),
        BOX_AUDIO_FLOAT(Rotary, balance), BOX_AUDIO_FLOAT(Rotary, spread),
        BOX_AUDIO_FLOAT(Rotary, drive), BOX_AUDIO_FLOAT(Rotary, mix) }, NULL, NULL },
    { &ecs_id(BeatRepeat), BOX_AUDIO_EFFECT_BEAT_REPEAT, 8, {
        BOX_AUDIO_FLOAT(BeatRepeat, active), BOX_AUDIO_UNIT(BeatRepeat, slice, BEATS),
        BOX_AUDIO_UNIT(BeatRepeat, grid, BEATS), BOX_AUDIO_FLOAT(BeatRepeat, decay),
        BOX_AUDIO_UNIT(BeatRepeat, pitch, SEMITONES), BOX_AUDIO_FLOAT(BeatRepeat, reverse),
        BOX_AUDIO_FLOAT(BeatRepeat, gate), BOX_AUDIO_FLOAT(BeatRepeat, mix) }, NULL, NULL },
    { &ecs_id(TapeStop), BOX_AUDIO_EFFECT_TAPE_STOP, 4, {
        BOX_AUDIO_FLOAT(TapeStop, active), BOX_AUDIO_UNIT(TapeStop, stop_time, SECONDS),
        BOX_AUDIO_UNIT(TapeStop, start_time, SECONDS), BOX_AUDIO_FLOAT(TapeStop, curve) },
        NULL, NULL },
    { &ecs_id(Vocoder), BOX_AUDIO_EFFECT_VOCODER, 9, {
        BOX_AUDIO_INT(Vocoder, bands), BOX_AUDIO_UNIT(Vocoder, low, HERTZ),
        BOX_AUDIO_UNIT(Vocoder, high, HERTZ), BOX_AUDIO_FLOAT(Vocoder, q),
        BOX_AUDIO_UNIT(Vocoder, attack, SECONDS), BOX_AUDIO_UNIT(Vocoder, release, SECONDS),
        BOX_AUDIO_FLOAT(Vocoder, shift), BOX_AUDIO_FLOAT(Vocoder, unvoiced),
        BOX_AUDIO_FLOAT(Vocoder, mix) }, NULL, NULL }
};

const box_audio_effect_desc_t* box_audio_effect_descs(
    int32_t *count)
{
    *count = (int32_t)(sizeof(box_audio_effect_table) / sizeof(box_audio_effect_table[0]));

    return box_audio_effect_table;
}

const box_audio_effect_desc_t* box_audio_effect_desc(
    ecs_entity_t component)
{
    const box_audio_effect_desc_t *result = NULL;
    int32_t i, count;
    const box_audio_effect_desc_t *descs = box_audio_effect_descs(&count);
    for (i = 0; i < count && component && !result; i ++) {
        if (*descs[i].component == component) {
            result = &descs[i];
        }
    }

    return result;
}

uint32_t box_audio_module_effect_params(
    const ecs_world_t *world,
    ecs_entity_t component,
    const void *ptr,
    float *params)
{
    const box_audio_effect_desc_t *desc = box_audio_effect_desc(component);
    int32_t i;
    for (i = 0; params && i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        params[i] = 0;
    }

    for (i = 0; desc && params && ptr && i < desc->count; i ++) {
        const box_audio_effect_param_desc_t *p = &desc->params[i];
        const void *member = (const char*)ptr + p->offset;
        if (p->value == BOX_AUDIO_EFFECT_INT) {
            params[i] = (float)*(const int32_t*)member;
        } else if (p->value == BOX_AUDIO_EFFECT_BOOL) {
            params[i] = *(const bool*)member ? 1.0f : 0.0f;
        } else {
            params[i] = *(const float*)member;
        }
    }

    if (desc && params && ptr && desc->derive) {
        desc->derive(world, ptr, params);
    }

    return desc ? desc->kind : BOX_AUDIO_EFFECT_NONE;
}

int32_t box_audio_effect_member_param(
    ecs_entity_t component,
    const void *ptr,
    int32_t offset,
    bool *frequency)
{
    const box_audio_effect_desc_t *desc = box_audio_effect_desc(component);
    int32_t i, result = -1;
    *frequency = false;
    for (i = 0; desc && i < desc->count && result < 0; i ++) {
        const box_audio_effect_param_desc_t *p = &desc->params[i];
        if (p->offset == offset && p->value == BOX_AUDIO_EFFECT_FLOAT &&
            (!desc->reaches || desc->reaches(ptr, i)))
        {
            result = i;
            *frequency = p->frequency;
        }
    }

    return result;
}

ecs_entity_t box_audio_module_effect_component(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const AudioEffectState *es = e && ecs_is_alive(world, e) ?
        ecs_get(world, e, AudioEffectState) : NULL;

    return es ? es->component : 0;
}

uint32_t box_audio_module_effect_kind(
    const ecs_world_t *world,
    ecs_entity_t e,
    float *params)
{
    const AudioEffectState *es = e && ecs_is_alive(world, e) ?
        ecs_get(world, e, AudioEffectState) : NULL;
    uint32_t result = es ? es->kind : BOX_AUDIO_EFFECT_NONE;
    if (params) {
        result = box_audio_module_effect_params(world, es ? es->component : 0,
            es && es->component ? ecs_get_id(world, e, es->component) : NULL, params);
    }

    return result;
}

/** Keep the effect component and kind of AudioEffectState: the first effect component the
 * entity has, without the one that is removed, and mark the sidechains dirty.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioEffectKind(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    ecs_entity_t removed = it->event == EcsOnRemove ? ecs_field_id(it, 0) : 0;
    const box_audio_effect_desc_t *descs;
    int32_t i, j, count;
    descs = box_audio_effect_descs(&count);
    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        AudioEffectState *es = ecs_get_mut(it->world, e, AudioEffectState);
        if (!es) {
            continue;
        }

        es->component = 0;
        es->kind = BOX_AUDIO_EFFECT_NONE;
        for (j = 0; j < count && !es->component; j ++) {
            ecs_entity_t c = *descs[j].component;
            if (c != removed && ecs_has_id(it->world, e, c)) {
                es->component = c;
                es->kind = (uint8_t)descs[j].kind;
            }
        }
    }

    state->sidechains_dirty = true;
}

/** Set the range of each member of an effect component to the range its parameter clamps to
 * in the core, at the default sample rate where it is a share of the rate, and its unit.
 *
 * @param world The world
 * @param desc The effect component
 */
static void box_audio_effect_members_init(
    ecs_world_t *world,
    const box_audio_effect_desc_t *desc)
{
    int32_t i;
    for (i = 0; i < desc->count; i ++) {
        const box_audio_effect_param_desc_t *p = &desc->params[i];
        float min = 0, max = 0;
        box_audio_effect_param_range(desc->kind, i, 0, &min, &max);
        box_audio_member_set(world, box_audio_member_at(world, *desc->component, p->offset),
            min, max, (box_audio_unit_t)p->unit);
    }
}

void box_audio_effect_kinds_init(
    ecs_world_t *world)
{
    const box_audio_effect_desc_t *descs;
    int32_t i, count;
    descs = box_audio_effect_descs(&count);
    box_audio_members(world, Delay,
        { "sync", 0, BOX_AUDIO_DELAY_MAX * BOX_AUDIO_TEMPO_MAX / 60.0f,
            BOX_AUDIO_UNIT_BEATS });
    for (i = 0; i < count; i ++) {
        box_audio_effect_members_init(world, &descs[i]);
        box_state_observer(world, AudioModuleState, {
            .query.flags = EcsQueryMatchDisabled | EcsQueryMatchPrefab,
            .query.terms = {{ .id = *descs[i].component, .src.id = EcsSelf }},
            .events = { EcsOnAdd, EcsOnRemove },
            .yield_existing = true,
            .callback = BoxAudioEffectKind
        });
    }
}

/** Write an effect command and remember what it sent.
 *
 * @param state The state
 * @param slot Slot of the effect
 * @param kind Kind, BOX_AUDIO_EFFECT_NONE to take the effect off
 * @param bus Bus index
 * @param index Insert slot within the bus
 * @param key Sidechain bus, BOX_AUDIO_BUS_NONE for none
 * @param params The parameters
 */
static void box_audio_effect_send(
    box_audio_module_t *state,
    uint32_t slot,
    uint32_t kind,
    uint32_t bus,
    uint32_t index,
    uint32_t key,
    const float *params)
{
    box_audio_effect_sent_t *sent = &state->effects[slot];
    if (box_audio_reserve(state)) {
        box_audio_write_effect(&state->writer, slot, kind,
            kind ? bus : BOX_AUDIO_BUS_NONE, index, key, params);
        state->stats.effects ++;
    }

    sent->sent = true;
    sent->kind = kind;
    sent->bus = bus;
    sent->index = index;
    sent->key = key;
    ecs_os_memcpy_n(sent->params, params, float, BOX_AUDIO_EFFECT_PARAMS);
}

/** Note the effect entities the insert slots of a bus name this frame. An entity that an
 * earlier slot of the frame named logs one error that names both channels, and this slot stays
 * empty.
 *
 * @param world The world
 * @param state The state
 * @param channel The bus entity
 * @param bus The bus
 * @param index Index of the bus in the core
 * @param claimed Receives the entities named for the first time this frame
 * @param count Entities in claimed
 */
static void box_audio_effect_claims(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t channel,
    const AudioBus *bus,
    uint8_t index,
    ecs_entity_t *claimed,
    int32_t *count)
{
    int32_t j;
    for (j = 0; j < BOX_AUDIO_EFFECT_SLOTS; j ++) {
        ecs_entity_t e = bus->effects[j];
        AudioEffectState *es = e && ecs_is_alive(world, e) ?
            ecs_get_mut(world, e, AudioEffectState) : NULL;
        if (!es || es->kind == BOX_AUDIO_EFFECT_NONE) {
            continue;
        }

        if (es->hold.frame == state->effect_pool.frame) {
            es->twice_frame = state->effect_pool.frame;
            if (!es->twice) {
                char *path = ecs_get_path(world, e);
                char *first = ecs_get_path(world, es->channel);
                char *second = ecs_get_path(world, channel);
                ecs_err("box.audio: the effect '%s' is in an insert slot of '%s' and of '%s', "
                    "the slot of '%s' stays empty", path, first, second, second);
                ecs_os_free(path);
                ecs_os_free(first);
                ecs_os_free(second);
                es->twice = true;
            }

            continue;
        }

        es->hold.frame = state->effect_pool.frame;
        es->hold.status = BOX_AUDIO_SLOT_RUNS;
        es->channel = channel;
        es->bus = index;
        es->index = (uint8_t)j;
        if (*count < BOX_AUDIO_BUS_MAX * BOX_AUDIO_EFFECT_SLOTS) {
            claimed[(*count) ++] = e;
        }
    }
}

/** What an effect that takes a slot of the pool needs of it */
typedef struct box_audio_effect_need_t {
    const box_audio_module_t *state; /**< The state */
    int32_t floats;         /**< Floats of memory its kind needs */
    uint64_t freed;         /**< Slots freed this frame, a bit each */
} box_audio_effect_need_t;

/** Take off the effect of a slot the sweep frees, so its tail fades out, and note that the
 * slot was freed this frame.
 *
 * @param world The world
 * @param ctx The box_audio_effect_need_t of the frame
 * @param slot The slot
 * @param hold What its effect holds of it, NULL for one that is deleted
 */
static void box_audio_effect_release(
    ecs_world_t *world,
    void *ctx,
    int32_t slot,
    box_audio_slot_hold_t *hold)
{
    box_audio_effect_need_t *need = ctx;
    box_audio_module_t *state = (box_audio_module_t*)need->state;
    box_audio_effect_sent_t *sent = &state->effects[slot];
    (void)world;
    if (sent->sent && sent->kind != BOX_AUDIO_EFFECT_NONE) {
        box_audio_effect_send(state, (uint32_t)slot, BOX_AUDIO_EFFECT_NONE, sent->bus,
            sent->index, BOX_AUDIO_BUS_NONE, sent->params);
    }

    if (hold) {
        ((AudioEffectState*)hold)->twice = false;
    }

    sent->sent = false;
    need->freed |= (uint64_t)1 << slot;
}

/** Rank a free slot of the pool for an effect: first a slot whose memory holds its kind, then
 * one that never had memory, then any slot that was not freed this frame, so a tail that fades
 * out keeps its slot when it can.
 *
 * @param ctx The box_audio_effect_need_t of the effect
 * @param slot The slot
 * @return The rank
 */
static int32_t box_audio_effect_rank(
    const void *ctx,
    int32_t slot)
{
    const box_audio_effect_need_t *need = ctx;
    const box_audio_effect_sent_t *sent = &need->state->effects[slot];
    int32_t result = 3;
    if (!(need->freed & ((uint64_t)1 << slot))) {
        result = sent->floats > 0 && sent->floats >= need->floats ? 0 :
            (!sent->floats ? 1 : 2);
    }

    return result;
}

/** Give an effect its slot of the pool, or log once that every slot is taken.
 *
 * @param world The world
 * @param state The state
 * @param e The entity
 * @param es What was done for it
 * @param need What it needs of the slot
 * @return The slot, -1 when the pool is full
 */
static int32_t box_audio_effect_alloc(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioEffectState *es,
    const box_audio_effect_need_t *need)
{
    int32_t result = box_audio_slots_acquire(&state->effect_pool, e, &es->hold,
        box_audio_effect_rank, need);
    if (result >= 0) {
        es->hold.logged = false;
    } else if (!es->hold.logged) {
        char *path = ecs_get_path(world, e);
        ecs_err("box.audio: more than %d effects, '%s' does nothing", BOX_AUDIO_EFFECT_MAX,
            path);
        ecs_os_free(path);
        es->hold.logged = true;
    }

    if (result < 0) {
        es->hold.status = BOX_AUDIO_SLOT_FULL;
    }

    return result;
}

/** Log once that a vocoder has no modulator, by the names of the vocoder and its channel: its
 * modulator is 0, deleted or no channel.
 *
 * A modulator refused for a cycle logged its error in the order compile already. The error is
 * logged again once the vocoder had a key or another modulator in between.
 *
 * @param world The world
 * @param state The state
 * @param e The vocoder entity
 * @param es What was done for it
 * @param key The key bus it gets, BOX_AUDIO_BUS_NONE for none
 */
static void box_audio_vocoder_unkeyed(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioEffectState *es,
    uint32_t key)
{
    const Vocoder *v = ecs_get(world, e, Vocoder);
    ecs_entity_t modulator = v ? v->modulator : 0;
    char *path, *channel;
    if (key != BOX_AUDIO_BUS_NONE || !v || state->sidechain_refused[es->bus][es->index]) {
        es->unkeyed = false;
        goto done;
    }

    if (es->unkeyed && es->modulator == modulator) {
        goto done;
    }

    path = ecs_get_path(world, e);
    channel = ecs_get_path(world, es->channel);
    if (!modulator) {
        ecs_err("box.audio: the vocoder '%s' on '%s' has no modulator, it passes its input",
            path, channel);
    } else if (!ecs_is_alive(world, modulator)) {
        ecs_err("box.audio: the modulator of the vocoder '%s' on '%s' is deleted, it passes its "
            "input", path, channel);
    } else {
        char *name = ecs_get_path(world, modulator);
        ecs_err("box.audio: the modulator '%s' of the vocoder '%s' on '%s' is no channel, it "
            "passes its input", name, path, channel);
        ecs_os_free(name);
    }

    ecs_os_free(path);
    ecs_os_free(channel);
    es->unkeyed = true;
    es->modulator = modulator;

done:
    return;
}

void box_audio_effects_sync(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    ecs_entity_t claimed[BOX_AUDIO_BUS_MAX * BOX_AUDIO_EFFECT_SLOTS];
    ecs_iter_t it = ecs_query_iter(world, state->buses);
    box_audio_effect_need_t need = { .state = state };
    int32_t count = 0, i;
    box_audio_slots_begin(&state->effect_pool);

    while (ecs_query_next(&it)) {
        const AudioBus *bus = ecs_field(&it, AudioBus, 0);
        const AudioBusState *s = ecs_field(&it, AudioBusState, 1);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (e == state->master) {
                box_audio_effect_claims(world, state, e, &bus[i], 0, claimed, &count);
            } else if (s[i].index && state->bus_entity[s[i].index] == e) {
                box_audio_effect_claims(world, state, e, &bus[i], s[i].index, claimed, &count);
            }
        }
    }

    box_audio_slots_sweep(world, &state->effect_pool, box_audio_effect_release, &need);
    state->effect_beat = false;
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = claimed[i];
        AudioEffectState *es = ecs_get_mut(world, e, AudioEffectState);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        uint32_t kind = box_audio_module_effect_params(world, es->component,
            ecs_get_id(world, e, es->component), params), send, key;
        int32_t slot;
        box_audio_effect_sent_t *sent;
        need.floats = box_audio_effect_floats(kind, t->sample_rate);
        if (es->twice_frame != state->effect_pool.frame) {
            es->twice = false;
        }

        slot = box_audio_effect_alloc(world, state, e, es, &need);
        if (slot < 0) {
            continue;
        }

        sent = &state->effects[slot];
        if (need.floats > 0 && sent->floats < need.floats && t->sample_rate > 0 &&
            t->effect_memory(t, (uint32_t)slot, need.floats))
        {
            sent->floats = need.floats;
        }

        send = ecs_has_id(world, e, EcsDisabled) ? BOX_AUDIO_EFFECT_NONE : kind;
        state->effect_beat = state->effect_beat || send == BOX_AUDIO_EFFECT_PATTERN_GATE ||
            send == BOX_AUDIO_EFFECT_BEAT_REPEAT;
        key = send == BOX_AUDIO_EFFECT_COMPRESSOR || send == BOX_AUDIO_EFFECT_VOCODER ?
            state->keys[es->bus][es->index] : BOX_AUDIO_BUS_NONE;
        if (send == BOX_AUDIO_EFFECT_VOCODER) {
            box_audio_vocoder_unkeyed(world, state, e, es, key);
        }

        if (!sent->sent || sent->kind != send || sent->bus != es->bus ||
            sent->index != es->index || sent->key != key ||
            ecs_os_memcmp(sent->params, params, ECS_SIZEOF(float) * BOX_AUDIO_EFFECT_PARAMS))
        {
            box_audio_effect_send(state, (uint32_t)slot, send, es->bus, es->index, key,
                params);
        }
    }
}
