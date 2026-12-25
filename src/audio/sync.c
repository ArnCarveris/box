/**
 * @file audio/sync.c
 * @brief The system that turns the changes of the audio components into one command batch per
 * frame: bus parameters and the processing order, sounds (AudioPcm and the decoded samples of
 * sound files), sources, plays, stops and releases.
 *
 * The system remembers what it sent to the output and writes a command only for what differs,
 * so a frame without changes sends nothing. A new output (a new serial) gets everything again.
 */

#include "module.h"
#include <math.h>

_Static_assert(sizeof(box_audio_cmd_synth_t) <= BOX_AUDIO_COMMAND_RESERVE,
    "the reserve of a command batch holds a synth patch");

bool box_audio_reserve(
    box_audio_module_t *state)
{
    box_audio_writer_t *w = &state->writer;
    bool result = true;
    if (w->capacity - w->size < BOX_AUDIO_COMMAND_RESERVE) {
        int32_t capacity = w->capacity ? w->capacity * 2 : 4096;
        uint8_t *data = ecs_os_realloc(w->data, capacity);
        if (data) {
            w->data = data;
            w->capacity = capacity;
        } else {
            result = false;
        }
    }

    state->stats.commands += result;

    return result;
}

void box_audio_voice_set(
    box_audio_module_t *state,
    uint32_t voice,
    box_audio_param_t param,
    float value)
{
    if (box_audio_reserve(state)) {
        box_audio_write_voice_set(&state->writer, voice, param, value, 0);
    }
}

void box_audio_stop(
    box_audio_module_t *state,
    uint32_t voice)
{
    if (box_audio_reserve(state)) {
        box_audio_write_stop(&state->writer, voice, 0);
    }
}

uint32_t box_audio_new_voice(
    box_audio_module_t *state)
{
    uint32_t result = state->next_voice ++;
    if (!state->next_voice) {
        state->next_voice = 1;
    }

    return result;
}

int32_t box_audio_oneshot_find(
    const box_audio_module_t *state,
    uint32_t handle)
{
    ecs_map_val_t *v = ecs_map_get(&state->oneshot_index, handle);

    return v ? (int32_t)v[0] : -1;
}

int32_t box_audio_oneshot_legato(
    const box_audio_module_t *state,
    int32_t channel)
{
    const box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots);
    int32_t i, result = -1;
    for (i = 0; i < ecs_vec_count(&state->oneshots); i ++) {
        if (shots[i].legato && shots[i].channel == channel &&
            (result < 0 || shots[i].age > shots[result].age))
        {
            result = i;
        }
    }

    return result;
}

void box_audio_oneshot_remove(
    ecs_world_t *world,
    box_audio_module_t *state,
    int32_t index)
{
    box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots);
    int32_t last = ecs_vec_count(&state->oneshots) - 1;
    box_audio_oneshot_forget(world, &shots[index]);
    ecs_map_remove(&state->oneshot_index, shots[index].handle);
    if (index != last) {
        shots[index] = shots[last];
        ecs_map_ensure(&state->oneshot_index, shots[index].handle)[0] = (ecs_map_val_t)index;
    }

    ecs_vec_remove_last(&state->oneshots);
}

box_audio_oneshot_t* box_audio_oneshot_add(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_oneshot_t *shot)
{
    box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots), *result;
    int32_t i, oldest = 0, count = ecs_vec_count(&state->oneshots);
    if (count >= BOX_AUDIO_ONESHOT_MAX) {
        for (i = 1; i < count; i ++) {
            oldest = shots[i].age < shots[oldest].age ? i : oldest;
        }

        box_audio_oneshot_remove(world, state, oldest);
    }

    result = ecs_vec_append_t(NULL, &state->oneshots, box_audio_oneshot_t);
    *result = *shot;
    result->age = ++ state->oneshot_age;
    ecs_map_ensure(&state->oneshot_index, result->handle)[0] =
        (ecs_map_val_t)(ecs_vec_count(&state->oneshots) - 1);

    return result;
}

void box_audio_oneshot_replace(
    box_audio_module_t *state,
    int32_t index,
    const box_audio_oneshot_t *shot)
{
    box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots);
    ecs_map_remove(&state->oneshot_index, shots[index].handle);
    shots[index] = *shot;
    shots[index].age = ++ state->oneshot_age;
    ecs_map_ensure(&state->oneshot_index, shot->handle)[0] = (ecs_map_val_t)index;
}

/** Forget what was sent to an output that is gone: the next frame sends everything again.
 *
 * @param world The world
 * @param state The state
 * @param serial Serial of the new output, 0 for none
 */
static void box_audio_reset(
    ecs_world_t *world,
    box_audio_module_t *state,
    uint32_t serial)
{
    box_audio_sample_t **samples = ecs_vec_first(&state->samples);
    ecs_iter_t it = ecs_each(world, AudioSoundId);
    int32_t i;
    while (ecs_each_next(&it)) {
        ecs_os_memset_n(ecs_field(&it, AudioSoundId, 0), 0, AudioSoundId, it.count);
    }

    it = ecs_each(world, AudioVoice);
    while (ecs_each_next(&it)) {
        ecs_os_memset_n(ecs_field(&it, AudioVoice, 0), 0, AudioVoice, it.count);
    }

    it = ecs_each(world, AudioWavetable);
    while (ecs_each_next(&it)) {
        AudioWavetable *w = ecs_field(&it, AudioWavetable, 0);
        for (i = 0; i < it.count; i ++) {
            w[i].id = 0;
            w[i].frames = 0;
            w[i].sent = false;
        }
    }

    it = ecs_each(world, AudioBusState);
    while (ecs_each_next(&it)) {
        AudioBusState *s = ecs_field(&it, AudioBusState, 0);
        for (i = 0; i < it.count; i ++) {
            s[i].sent = false;
        }
    }

    it = ecs_each(world, AudioEmitterState);
    while (ecs_each_next(&it)) {
        AudioEmitterState *s = ecs_field(&it, AudioEmitterState, 0);
        for (i = 0; i < it.count; i ++) {
            s[i].active = 0;
            s[i].running = false;
        }
    }

    for (i = 0; i < ecs_vec_count(&state->samples); i ++) {
        samples[i]->id = 0;
    }

    for (i = 0; i < BOX_AUDIO_EFFECT_MAX; i ++) {
        state->effects[i].sent = false;
        state->effects[i].floats = 0;
    }

    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        state->modulators.slots[i].sent = false;
    }

    for (i = 0; i < BOX_AUDIO_MACRO_MAX; i ++) {
        state->macros.slots[i].sent = false;
    }

    for (i = 0; i < BOX_AUDIO_MACRO_MAP_MAX; i ++) {
        state->macros.maps[i].sent = false;
    }

    box_audio_timeline_forget(world, state);
    state->serial = serial;
    ecs_os_memset_n(state->sound_used, 0, uint8_t, BOX_AUDIO_SOUND_MAX);
    box_audio_voices_clear(&state->voices);
    ecs_vec_clear(&state->oneshots);
    ecs_map_clear(&state->oneshot_index);
    ecs_vec_clear(&state->stops);
    ecs_vec_clear(&state->releases);
    ecs_vec_clear(&state->fades);
    state->settings_sent = false;
    state->order_dirty = true;
    state->voices_stolen = 0;
    state->voices_refused = 0;
    box_audio_music_reset(state);
    state->sources_dirty = true;
    ecs_os_memset_n(state->meters, 0, box_audio_meter_window_t, BOX_AUDIO_BUS_MAX);
    state->song.held_buses = 0;
    ecs_os_memset_n(state->song.held_effects, 0, ecs_entity_t, BOX_AUDIO_EFFECT_MAX);
    ecs_vec_clear(&state->song.held_sounds);
    state->meter_job.loudness = 0;
    if (state->capture.path && state->capture.started) {
        ecs_err("box.audio: the output changed, the capture of '%s' is dropped",
            state->capture.path);
        ecs_os_free(state->capture.path);
        state->capture.path = NULL;
        state->capture.started = false;
    }
}

uint8_t box_audio_bus_of(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t bus)
{
    const AudioBusState *s;
    uint8_t result = 0;
    if (!bus || !ecs_is_alive(world, bus) || !ecs_has(world, bus, AudioBus)) {
        goto done;
    }

    s = ecs_get(world, bus, AudioBusState);
    if (s && s->index && state->bus_entity[s->index] == bus) {
        result = s->index;
    }

done:
    return result;
}

int32_t box_audio_target_bus(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t bus)
{
    int32_t result = -1;
    if (bus == state->master) {
        result = 0;
    } else if (bus) {
        result = box_audio_bus_of(world, state, bus);
        result = result ? result : -1;
    }

    return result;
}

/** Take the events of the output: ended voices, steals and freed sounds.
 *
 * @param world The world
 * @param state The state
 * @param t The transport
 */
static void box_audio_events(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_event_t events[64];
    int32_t count, i, k;
    do {
        count = t->read_events(t, events, 64);
        for (i = 0; i < count; i ++) {
            const box_audio_event_t *e = &events[i];
            if (e->type == BOX_AUDIO_EVENT_SOUND_FREE && e->id < BOX_AUDIO_SOUND_MAX) {
                state->sound_used[e->id] = 0;
                box_audio_song_sound_free(state, e->id);
            } else if (e->type == BOX_AUDIO_EVENT_VOICE_STOLEN) {
                state->voices_stolen = e->value;
            } else if (e->type == BOX_AUDIO_EVENT_VOICE_END) {
                const box_audio_voice_t *v = box_audio_voices_get(&state->voices, e->id);
                ecs_entity_t src = v && (v->flags & BOX_AUDIO_VOICE_PLAYING) ? v->entity : 0;
                if (e->value > 0) {
                    state->voices_refused = e->value;
                }

                k = box_audio_oneshot_find(state, e->id);
                if (k >= 0) {
                    box_audio_oneshot_remove(world, state, k);
                }

                if (src) {
                    box_audio_voices_unset(&state->voices, e->id, BOX_AUDIO_VOICE_PLAYING);
                    state->sources_dirty = true;
                }

                AudioVoice *voice = src && ecs_is_alive(world, src) ?
                    ecs_get_mut(world, src, AudioVoice) : NULL;
                AudioSource *source = voice ? ecs_get_mut(world, src, AudioSource) : NULL;
                if (voice && source && voice->handle == e->id) {
                    voice->handle = 0;
                    if (!voice->loop) {
                        source->playing = false;
                        ecs_modified(world, src, AudioSource);
                    }
                }
            }
        }
    } while (count == 64);
}

uint32_t box_audio_sound_id(
    box_audio_module_t *state)
{
    uint32_t id;
    for (id = 1; id < BOX_AUDIO_SOUND_MAX && state->sound_used[id]; id ++) { }
    if (id == BOX_AUDIO_SOUND_MAX) {
        if (!state->sound_overflow) {
            ecs_err("box.audio: more than %d sounds", BOX_AUDIO_SOUND_MAX - 1);
            state->sound_overflow = true;
        }

        id = 0;
    }

    return id;
}

/** Give a sound an id of the core and hand its frames to the output, which takes a reference
 * or copies them.
 *
 * @param state The state
 * @param t The transport
 * @param buffer Frames, interleaved when stereo, may be NULL
 * @param frames Number of frames
 * @param channels 1 or 2
 * @param sample_rate Frames per second, 0 for the rate of the output
 * @return The id, 0 when the output did not take the sound
 */
static uint32_t box_audio_sound_send(
    box_audio_module_t *state,
    box_audio_transport_t *t,
    box_audio_buffer_t *buffer,
    int32_t frames,
    int32_t channels,
    float sample_rate)
{
    uint32_t id = buffer ? box_audio_sound_id(state) : 0, result = 0;
    if (id && t->sound(t, id, buffer, frames, channels, sample_rate)) {
        state->sound_used[id] = 1;
        result = id;
    }

    return result;
}

/** Compile the synth sounds that changed and send their patches: a new one gets an id of the
 * core, a changed one replaces the patch of its id, which the next play takes.
 *
 * @param world The world
 * @param state The state
 */
static void box_audio_synths(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    ecs_iter_t it = ecs_query_iter(world, state->synths);
    int32_t i;
    while (ecs_query_next(&it)) {
        AudioSynth *synth = ecs_field(&it, AudioSynth, 1);
        AudioSoundId *s = ecs_field(&it, AudioSoundId, 2);
        for (i = 0; i < it.count; i ++) {
            if (!synth[i].compiled &&
                box_audio_synth_compile(world, state, it.entities[i], &synth[i]))
            {
                synth[i].pending = true;
            }

            if (synth[i].table_layers && box_audio_synth_tables(world, &synth[i])) {
                synth[i].pending = true;
            }

            if (s[i].id && !synth[i].pending) {
                continue;
            }

            if (!s[i].id) {
                s[i].id = box_audio_sound_id(state);
                if (!s[i].id) {
                    continue;
                }

                state->sound_used[s[i].id] = 1;
                state->sources_dirty = true;
            }

            if (box_audio_reserve(state)) {
                box_audio_write_synth(&state->writer, s[i].id, &synth[i].patch);
            }

            synth[i].pending = false;
        }
    }
}

/** Submit the builds of the wavetables that have no table and none in flight, with or without
 * an output. A table whose sound still decodes is checked again each frame until it is ready.
 *
 * @param world The world
 * @param state The state
 */
static void box_audio_wavetables_build(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    ecs_iter_t it = ecs_query_iter(world, state->wavetables);
    int32_t i;
    while (ecs_query_next(&it)) {
        const Wavetable *table = ecs_field(&it, Wavetable, 0);
        AudioWavetable *w = ecs_field(&it, AudioWavetable, 1);
        for (i = 0; i < it.count; i ++) {
            if (!w[i].built && !w[i].building) {
                box_audio_wavetable_submit(world, state, it.entities[i], &table[i], &w[i]);
            }
        }
    }
}

/** Hand the built tables the output does not have over as sounds; a new output gets the table
 * that was built. A table that is not built yet stays without frames.
 *
 * @param world The world
 * @param state The state
 * @param t The transport
 */
static void box_audio_wavetables(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    ecs_iter_t it = ecs_query_iter(world, state->wavetables);
    int32_t i;
    while (ecs_query_next(&it)) {
        AudioWavetable *w = ecs_field(&it, AudioWavetable, 1);
        for (i = 0; i < it.count; i ++) {
            if (w[i].sent || !w[i].built) {
                continue;
            }

            w[i].id = w[i].table ? box_audio_sound_send(state, t, w[i].table,
                w[i].table->count, 1, 0) : 0;
            w[i].frames = w[i].id ? w[i].table_frames : 0;
            w[i].sent = true;
        }
    }
}

/** Send the sounds the output does not have yet: AudioPcm, decoded files, wavetables and synth
 * patches.
 *
 * @param world The world
 * @param state The state
 * @param t The transport
 */
static void box_audio_sounds(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    ecs_iter_t it = ecs_query_iter(world, state->sounds);
    box_audio_sample_t **samples = ecs_vec_first(&state->samples);
    int32_t i;
    while (ecs_query_next(&it)) {
        const AudioPcm *pcm = ecs_field(&it, AudioPcm, 0);
        AudioSoundId *s = ecs_field(&it, AudioSoundId, 1);
        for (i = 0; i < it.count; i ++) {
            int32_t channels = pcm[i].channels ? pcm[i].channels : 1;
            int32_t frames = ecs_vec_count(&pcm[i].samples) / (channels > 0 ? channels : 1);
            if (s[i].id || frames <= 0 ||
                (channels != 1 && channels != 2))
            {
                continue;
            }

            box_audio_buffer_t *buffer = box_audio_buffer_copy(
                ecs_vec_first_t(&pcm[i].samples, float), frames * channels);
            s[i].id = box_audio_sound_send(state, t, buffer, frames, channels,
                pcm[i].sample_rate);
            box_audio_buffer_release(buffer);
            state->sources_dirty |= s[i].id != 0;
        }
    }

    for (i = 0; i < ecs_vec_count(&state->samples); i ++) {
        box_audio_sample_t *sample = samples[i];
        if (sample->state != LoadReady || sample->id) {
            continue;
        }

        sample->id = box_audio_sound_send(state, t, sample->buffer, sample->frames,
            sample->channels, sample->sample_rate);
        state->sources_dirty |= sample->id != 0;
    }

    box_audio_wavetables(world, state, t);
    box_audio_synths(world, state);
}

uint32_t box_audio_sound_of(
    ecs_world_t *world,
    ecs_entity_t sound)
{
    const box_audio_sample_t *sample = box_audio_sample_of(world, sound);
    const AudioSoundId *s = !sample && sound && ecs_is_alive(world, sound) ?
        ecs_get(world, sound, AudioSoundId) : NULL;
    uint32_t result = 0;
    if (sample) {
        result = sample->id;
    } else if (s) {
        result = s->id;
    }

    return result;
}

bool box_audio_sound_loading(
    ecs_world_t *world,
    ecs_entity_t sound)
{
    const box_audio_sample_t *sample = box_audio_sample_of(world, sound);

    return sample && sample->state == LoadPending;
}

uint8_t box_audio_sound_bus(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t sound)
{
    const AudioOutput *out = ecs_get(world, sound, AudioOutput);

    return out ? box_audio_bus_of(world, state, out->bus) : 0;
}

/** The pitch ratio the core plays at.
 *
 * @param pitch The pitch of a source
 * @return The pitch, clamped as the core clamps it
 */
static double box_audio_pitch_of(
    float pitch)
{
    return pitch > BOX_AUDIO_PITCH_MIN ?
        (pitch < BOX_AUDIO_PITCH_MAX ? pitch : BOX_AUDIO_PITCH_MAX) : BOX_AUDIO_PITCH_MIN;
}

/** Get the position of a parked voice in frames of its sound: where it would play now had it
 * kept its voice.
 *
 * @param world The world
 * @param state The state
 * @param sound The sound entity
 * @param v What was sent for the source
 * @return The position, wrapped into the sound
 */
static float box_audio_resume_position(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t sound,
    const AudioVoice *v)
{
    const box_audio_sample_t *sample = box_audio_sample_of(world, sound);
    const AudioPcm *pcm = sample ? NULL : ecs_get(world, sound, AudioPcm);
    int32_t channels = pcm && pcm->channels ? pcm->channels : 1;
    double frames = sample ? (double)sample->frames :
        pcm ? (double)(ecs_vec_count(&pcm->samples) / channels) : 0;
    double rate = sample && sample->sample_rate > 0 ? sample->sample_rate :
        pcm && pcm->sample_rate > 0 ? pcm->sample_rate : state->rate;
    double result = (state->time - v->origin) * box_audio_pitch_of(v->pitch) * rate;
    if (frames > 0 && result > 0) {
        result = fmod(result, frames);
    } else {
        result = 0;
    }

    return (float)result;
}

bool box_audio_legato_of(
    ecs_world_t *world,
    ecs_entity_t sound,
    int32_t *channel)
{
    const SynthGlide *glide = sound && ecs_is_alive(world, sound) &&
        ecs_has(world, sound, SynthSound) ? ecs_get(world, sound, SynthGlide) : NULL;
    bool result = glide && glide->legato;
    if (channel) {
        *channel = result ? glide->channel : 0;
    }

    return result;
}

/** Start, stop and update the voice of a source.
 *
 * A new pitch moves the origin so the source keeps its place in time. A looping spatial source
 * out of range gives its voice back while the time of its sound runs on, and starts at that
 * place when it comes back; one that does not loop does not start out of range.
 *
 * A new legato synth sound follows the voice that plays with a legato command, which moves the
 * voice to a new handle, so an end of the old voice that is still on its way does not end it.
 *
 * @param world The world
 * @param state The state
 * @param e The source entity
 * @param src The source
 * @param out Its AudioOutput, NULL for none
 * @param v What was sent for it
 * @param muted Whether the source is Disabled
 * @param waiting Whether the page waits for a gesture
 * @param place Gain and pan from the listener of a spatial source, NULL for others
 */
static void box_audio_source(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    AudioSource *src,
    const AudioOutput *out,
    AudioVoice *v,
    bool muted,
    bool waiting,
    const box_audio_place_t *place)
{
    uint32_t sound = src->playing ? box_audio_sound_of(world, src->sound) : 0;
    float volume = muted ? 0.0f : src->volume * (place ? place->gain : 1.0f);
    float pan = place ? place->pan : 0.0f, beat, tempo;
    float cutoff = place ? place->cutoff : 0.0f;
    bool away = place && !(place->gain > 0), resume;
    uint32_t handle;
    uint8_t bus;
    if (v->handle && sound && v->sound != sound && v->loop == src->loop && !away &&
        box_audio_legato_of(world, src->sound, NULL))
    {
        bus = out ? box_audio_bus_of(world, state, out->bus) :
            box_audio_sound_bus(world, state, src->sound);
        handle = box_audio_new_voice(state);
        if (box_audio_reserve(state)) {
            box_audio_timeline_grid(world, state, 0, &beat, &tempo);
            box_audio_write_legato_note(&state->writer, handle, v->handle, sound, bus, volume,
                pan, src->pitch, 1.0f, beat, tempo, src->loop ? BOX_AUDIO_PLAY_LOOP : 0, 0, 0);
        }

        if (cutoff != 0 || v->cutoff != 0) {
            box_audio_voice_set(state, handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
        }

        box_audio_voices_unset(&state->voices, v->handle, BOX_AUDIO_VOICE_PLAYING);
        box_audio_voices_add(&state->voices, handle, BOX_AUDIO_VOICE_SOURCE,
            BOX_AUDIO_VOICE_PLAYING)->entity = e;
        v->handle = handle;
        v->sound = sound;
        v->volume = volume;
        v->pan = pan;
        v->cutoff = cutoff;
        v->pitch = src->pitch;
        v->bus = bus;
        v->origin = state->time;
        goto done;
    }

    if ((v->handle || v->parked) && (!sound || v->sound != sound || v->loop != src->loop)) {
        if (v->handle) {
            box_audio_stop(state, v->handle);
            box_audio_voices_unset(&state->voices, v->handle, BOX_AUDIO_VOICE_PLAYING);
            v->handle = 0;
        }

        v->parked = false;
    }

    if (!sound && src->playing && !src->loop && box_audio_sound_loading(world, src->sound)) {
        src->playing = false;
        state->stats.not_ready ++;
    }

    if (!sound) {
        goto done;
    }

    if (v->pitch != src->pitch && (v->handle || v->parked)) {
        double played = (state->time - v->origin) * box_audio_pitch_of(v->pitch);
        v->origin = state->time - played / box_audio_pitch_of(src->pitch);
        if (v->handle) {
            box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_PITCH, src->pitch);
        }

        v->pitch = src->pitch;
    }

    if (away && src->loop) {
        if (v->handle) {
            box_audio_stop(state, v->handle);
            box_audio_voices_unset(&state->voices, v->handle, BOX_AUDIO_VOICE_PLAYING);
            v->handle = 0;
            v->parked = true;
        } else if (!v->parked) {
            v->parked = true;
            v->origin = state->time;
            v->sound = sound;
            v->loop = true;
            v->pitch = src->pitch;
        }

        goto done;
    }

    if (away && !v->handle) {
        src->playing = false;
        state->stats.out_of_range ++;
        goto done;
    }

    bus = out ? box_audio_bus_of(world, state, out->bus) :
        box_audio_sound_bus(world, state, src->sound);
    if (!v->handle) {
        if (waiting && !src->loop) {
            src->playing = false;
            state->stats.dropped ++;
            goto done;
        }

        resume = v->parked;
        v->handle = box_audio_new_voice(state);
        v->sound = sound;
        v->loop = src->loop;
        v->volume = volume;
        v->pan = pan;
        v->cutoff = cutoff;
        v->pitch = src->pitch;
        v->bus = bus;
        v->parked = false;
        if (!resume) {
            v->origin = state->time;
        }

        box_audio_voices_add(&state->voices, v->handle, BOX_AUDIO_VOICE_SOURCE,
            BOX_AUDIO_VOICE_PLAYING)->entity = e;
        if (box_audio_reserve(state)) {
            box_audio_timeline_grid(world, state, 0, &beat, &tempo);
            box_audio_write_play_note(&state->writer, v->handle, sound, bus, volume, pan,
                src->pitch, 1.0f, beat, tempo, src->loop ? BOX_AUDIO_PLAY_LOOP : 0, 0, 0);
        }

        if (cutoff != 0) {
            box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
        }

        if (resume) {
            box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_POSITION,
                box_audio_resume_position(world, state, src->sound, v));
        }

        goto done;
    }

    if (v->volume != volume) {
        box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_VOLUME, volume);
        v->volume = volume;
    }

    if (v->pan != pan) {
        box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_PAN, pan);
        v->pan = pan;
    }

    if (v->cutoff != cutoff) {
        box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
        v->cutoff = cutoff;
    }

    if (v->pitch != src->pitch) {
        box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_PITCH, src->pitch);
        v->pitch = src->pitch;
    }

    if (v->bus != bus) {
        box_audio_voice_set(state, v->handle, BOX_AUDIO_PARAM_BUS, (float)bus);
        v->bus = bus;
    }

done:
    return;
}

/** Compute where a spatial source is heard from the listener.
 *
 * @param world The world
 * @param state The state
 * @param e The source
 * @param spatial Its distances
 * @param wt Its world transform, NULL for none
 * @return The gain, the pan and the cutoff, unity, centered and open without a listener or a
 *     transform
 */
static box_audio_place_t box_audio_place(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t e,
    const AudioSpatial *spatial,
    const WorldTransform *wt)
{
    box_audio_place_t result = { .gain = 1.0f };
    state->stats.spatial_updates ++;
    if (wt && state->listener.entity) {
        int32_t sector = box_audio_sectors_of(world, state, e, wt->position);
        result.gain = box_audio_sectors_place(state, spatial, sector, wt->position,
            &result.pan, &result.cutoff);
    }

    return result;
}

/** Update the voices of the sources whose table changed, every one when the listener moved
 * or something they depend on changed, and the spatial ones whose static transform moved.
 *
 * @param world The world
 * @param state The state
 * @param waiting Whether the page waits for a gesture
 */
static void box_audio_sources(
    ecs_world_t *world,
    box_audio_module_t *state,
    bool waiting)
{
    ecs_iter_t it = ecs_query_iter(world, state->sources);
    ecs_entity_t *moved = ecs_vec_first(&state->moved);
    int32_t i;
    while (ecs_query_next(&it)) {
        const AudioSpatial *spatial = ecs_field(&it, AudioSpatial, 3);
        bool spread = spatial && box_transform_spread(world, it.table);
        if (!state->sources_dirty && !ecs_iter_changed(&it) && !spread) {
            ecs_iter_skip(&it);
            continue;
        }

        AudioSource *src = ecs_field(&it, AudioSource, 0);
        AudioVoice *v = ecs_field(&it, AudioVoice, 1);
        const AudioOutput *out = ecs_field(&it, AudioOutput, 2);
        const WorldTransform *wt = ecs_field(&it, WorldTransform, 4);
        bool muted = ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; i < it.count; i ++) {
            WorldTransform buf;
            box_audio_place_t place;
            if (spatial) {
                place = box_audio_place(world, state, it.entities[i], &spatial[i], spread ?
                    box_transform_world(world, it.entities[i], &buf) : wt ? &wt[i] : NULL);
            }

            box_audio_source(world, state, it.entities[i], &src[i], out ? &out[i] : NULL,
                &v[i], muted, waiting, spatial ? &place : NULL);
        }
    }

    for (i = 0; !state->sources_dirty && i < ecs_vec_count(&state->moved); i ++) {
        ecs_entity_t e = moved[i];
        if (!ecs_is_alive(world, e) || ecs_has_id(world, e, EcsPrefab)) {
            continue;
        }

        AudioSource *src = ecs_get_mut(world, e, AudioSource);
        AudioVoice *v = ecs_get_mut(world, e, AudioVoice);
        const AudioSpatial *spatial = ecs_get(world, e, AudioSpatial);
        if (!src || !v || !spatial) {
            continue;
        }

        bool playing = src->playing;
        WorldTransform buf;
        box_audio_place_t place = box_audio_place(world, state, e, spatial,
            box_transform_world(world, e, &buf));
        box_audio_source(world, state, e, src, ecs_get(world, e, AudioOutput), v,
            ecs_has_id(world, e, EcsDisabled), waiting, &place);
        if (src->playing != playing) {
            ecs_modified(world, e, AudioSource);
        }
    }

    ecs_vec_clear(&state->moved);
}

/** Follow the listener, and the covers of the portals between, with the volume and pan of the one
 * shots of box_audio_play_at.
 *
 * @param state The state
 */
static void box_audio_spatial_oneshots(
    box_audio_module_t *state)
{
    box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&state->oneshots); i ++) {
        box_audio_oneshot_t *shot = &shots[i];
        float pan = 0, gain = 1.0f, cutoff = 0;
        if (!shot->spatial) {
            continue;
        }

        state->stats.spatial_updates ++;
        if (state->listener.entity) {
            gain = box_audio_sectors_place(state, &shot->distances, shot->sector,
                shot->position, &pan, &cutoff);
        }

        if (shot->sent_volume != shot->volume * gain) {
            shot->sent_volume = shot->volume * gain;
            box_audio_voice_set(state, shot->handle, BOX_AUDIO_PARAM_VOLUME, shot->sent_volume);
        }

        if (shot->sent_pan != pan) {
            shot->sent_pan = pan;
            box_audio_voice_set(state, shot->handle, BOX_AUDIO_PARAM_PAN, pan);
        }

        if (shot->sent_cutoff != cutoff) {
            shot->sent_cutoff = cutoff;
            box_audio_voice_set(state, shot->handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
        }
    }
}

uint32_t box_audio_play_send(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_play_t *play,
    bool waiting,
    uint64_t when)
{
    box_audio_oneshot_t *shot, next;
    uint32_t sound = box_audio_sound_of(world, play->sound), held, result = 0;
    const AudioSpatial *spatial = NULL;
    float gain = 1.0f, pan = 0, cutoff = 0, held_cutoff, beat, tempo;
    float pitch = play->pitch > 0 ? play->pitch : 1.0f;
    int32_t k = -1, channel = 0, sector = -1;
    bool legato;
    if (!sound) {
        state->stats.not_ready += box_audio_sound_loading(world, play->sound);
        goto done;
    }

    if (waiting) {
        state->stats.dropped ++;
        goto done;
    }

    if (play->spatial) {
        spatial = play->has_distances ? &play->distances :
            ecs_get(world, play->sound, AudioSpatial);
        state->stats.spatial_updates ++;
        if (state->listener.entity) {
            sector = box_audio_sectors_of(world, state, play->source, play->position);
            gain = box_audio_sectors_place(state, spatial, sector, play->position, &pan,
                &cutoff);
        }

        if (!(gain > 0)) {
            state->stats.out_of_range ++;
            goto done;
        }
    }

    legato = !play->emitter && box_audio_legato_of(world, play->sound, &channel);
    if (legato && !when) {
        k = box_audio_oneshot_legato(state, channel);
    }

    next = (box_audio_oneshot_t){
        .legato = legato,
        .channel = channel,
        .handle = box_audio_new_voice(state),
        .sound = sound,
        .bus = play->routed ? box_audio_bus_of(world, state, play->output) :
            box_audio_sound_bus(world, state, play->sound),
        .spatial = play->spatial,
        .position = { play->position[0], play->position[1], play->position[2] },
        .sector = sector,
        .distances = spatial ? *spatial :
            (AudioSpatial){ .min_distance = 1.0f, .max_distance = 50.0f, .rolloff = 1.0f },
        .volume = play->volume,
        .sent_volume = play->volume * gain,
        .sent_pan = pan,
        .sent_cutoff = cutoff,
        .emitter = play->emitter,
        .pitch = pitch,
        .when = when
    };

    result = next.handle;
    if (k >= 0) {
        shot = ecs_vec_get_t(&state->oneshots, box_audio_oneshot_t, k);
        held = shot->handle;
        held_cutoff = shot->sent_cutoff;
        box_audio_oneshot_replace(state, k, &next);
        if (box_audio_reserve(state)) {
            box_audio_timeline_grid(world, state, 0, &beat, &tempo);
            box_audio_write_legato_note(&state->writer, next.handle, held, sound, next.bus,
                next.sent_volume, pan, pitch, 1.0f, beat, tempo, 0, 0, 0);
        }

        if (cutoff != 0 || held_cutoff != 0) {
            box_audio_voice_set(state, next.handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
        }

        goto done;
    }

    shot = box_audio_oneshot_add(world, state, &next);
    if (box_audio_reserve(state)) {
        box_audio_timeline_grid(world, state, when, &beat, &tempo);
        box_audio_write_play_note(&state->writer, shot->handle, sound, shot->bus,
            shot->sent_volume, pan, pitch, 1.0f, beat, tempo, 0, 0, when);
    }

    if (cutoff != 0) {
        box_audio_voice_set(state, shot->handle, BOX_AUDIO_PARAM_CUTOFF, cutoff);
    }

done:
    return result;
}

/** Send the plays of box_audio_play and box_audio_play_at, the stops of deleted sources and
 * the releases of sounds, and reroute the one shots of deleted buses to the master. The plays
 * of box_audio_play_quantized wait for box_audio_timeline_quantized.
 *
 * @param world The world
 * @param state The state
 * @param waiting Whether the page waits for a gesture
 */
static void box_audio_queued(
    ecs_world_t *world,
    box_audio_module_t *state,
    bool waiting)
{
    box_audio_play_t *plays = ecs_vec_first(&state->plays);
    box_audio_oneshot_t *shots = ecs_vec_first(&state->oneshots);
    uint32_t *stops = ecs_vec_first(&state->stops);
    uint32_t *releases = ecs_vec_first(&state->releases);
    uint32_t *fades = ecs_vec_first(&state->fades);
    int32_t i, k;
    for (i = 0; state->bus_freed && i < ecs_vec_count(&state->oneshots); i ++) {
        if (shots[i].bus && (state->bus_freed & ((uint64_t)1 << shots[i].bus))) {
            box_audio_voice_set(state, shots[i].handle, BOX_AUDIO_PARAM_BUS, 0.0f);
            shots[i].bus = 0;
        }
    }

    for (i = 0; i < ecs_vec_count(&state->plays); i ++) {
        if (plays[i].quantize == AudioQuantizeNone) {
            box_audio_play_send(world, state, &plays[i], waiting, 0);
        }
    }

    for (i = 0; i < ecs_vec_count(&state->stops); i ++) {
        box_audio_stop(state, stops[i]);
    }

    for (k = 0; k < ecs_vec_count(&state->fades); k ++) {
        shots = ecs_vec_first(&state->oneshots);
        for (i = ecs_vec_count(&state->oneshots) - 1; i >= 0; i --) {
            if (shots[i].sound == fades[k]) {
                box_audio_stop(state, shots[i].handle);
                box_audio_oneshot_remove(world, state, i);
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&state->releases); i ++) {
        if (box_audio_reserve(state)) {
            box_audio_write_release(&state->writer, releases[i]);
        }
    }

    ecs_vec_clear(&state->stops);
    ecs_vec_clear(&state->releases);
    ecs_vec_clear(&state->fades);
}

/** Send the master volume and mute of AudioSettings, and the volume, mute, pan and width of
 * the AudioBus of the master, when they changed. The two volumes multiply and either mute
 * mutes; the output, sends, solo and kind of the master are ignored.
 *
 * @param world The world
 * @param state The state
 */
static void box_audio_settings(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    const AudioSettings *s = ecs_singleton_get(world, AudioSettings);
    const AudioBus *mb = state->master && ecs_is_alive(world, state->master) &&
        !ecs_has_id(world, state->master, EcsDisabled) ?
            ecs_get(world, state->master, AudioBus) : NULL;
    AudioSettings settings = s ? *s : (AudioSettings){ .master_volume = 1.0f };
    AudioBus bus = { .volume = mb ? mb->volume : 1.0f, .pan = mb ? mb->pan : 0.0f,
        .width = mb ? mb->width : 1.0f, .mute = mb ? mb->mute : false };
    const AudioBus *sent = &state->master_bus;
    bool all = !state->settings_sent;
    if (all || settings.master_volume != state->settings.master_volume ||
        bus.volume != sent->volume)
    {
        box_audio_bus_set(state, 0, BOX_AUDIO_PARAM_VOLUME, settings.master_volume * bus.volume);
    }

    if (all || settings.mute != state->settings.mute || bus.mute != sent->mute) {
        box_audio_bus_set(state, 0, BOX_AUDIO_PARAM_MUTE,
            settings.mute || bus.mute ? 1.0f : 0.0f);
    }

    if (all || bus.pan != sent->pan) {
        box_audio_bus_set(state, 0, BOX_AUDIO_PARAM_PAN, bus.pan);
    }

    if (all || bus.width != sent->width) {
        box_audio_bus_set(state, 0, BOX_AUDIO_PARAM_WIDTH, bus.width);
    }

    state->master_bus = bus;
    state->settings = settings;
    state->settings_sent = true;
}

/** Map the state of a transport to the state of AudioStatus.
 *
 * @param state The state of the transport
 * @return The AudioState
 */
static AudioState box_audio_state_of(
    box_audio_state_t state)
{
    AudioState result = AudioOff;
    switch (state) {
    case BOX_AUDIO_STATE_OFF: result = AudioOff; break;
    case BOX_AUDIO_STATE_NO_DEVICE: result = AudioNoDevice; break;
    case BOX_AUDIO_STATE_STARTING: result = AudioStarting; break;
    case BOX_AUDIO_STATE_RUNNING: result = AudioRunning; break;
    case BOX_AUDIO_STATE_LOST: result = AudioNoDevice; break;
    case BOX_AUDIO_STATE_FAILED: result = AudioFailed; break;
    case BOX_AUDIO_STATE_WAITING: result = AudioWaitingForGesture; break;
    case BOX_AUDIO_STATE_SUSPENDED: result = AudioSuspended; break;
    }

    return result;
}

/** Write AudioStatus when it changed.
 *
 * @param world The world
 * @param state The state
 * @param t The transport, NULL for none
 */
static void box_audio_status(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_transport_stats_t stats = {0};
    AudioStatus status = {0};
    const AudioStatus *prev = ecs_singleton_get(world, AudioStatus);
    if (t) {
        t->stats(t, &stats);
        status.state = box_audio_state_of(t->state(t));
        status.sample_rate = (int32_t)t->sample_rate;
        status.voices = stats.voices;
        status.voices_stolen = state->voices_stolen;
        status.voices_refused = state->voices_refused;
        status.load = stats.load;
        status.clock = (int64_t)t->clock(t);
    }

    status.buses = t ? state->order_count : 0;
    if (!prev || ecs_os_memcmp_t(prev, &status, AudioStatus)) {
        ecs_singleton_set_ptr(world, AudioStatus, &status);
    }
}

/** Note the beat, tempo and bar length a capture starts at while a song that is ready plays,
 * so the WAV of the capture tells where its bars are.
 *
 * @param world The world
 * @param job The capture that starts
 */
static void box_audio_capture_song(
    ecs_world_t *world,
    box_audio_capture_job_t *job)
{
    const AudioSongStatus *status = ecs_singleton_get(world, AudioSongStatus);
    const Transport *tr = ecs_singleton_get(world, Transport);
    job->has_song = false;
    if (status && status->state == SongReady && tr && tr->playing && tr->tempo > 0 &&
        tr->beats_per_bar > 0 && tr->beat_unit > 0)
    {
        job->has_song = true;
        job->song.start_beat = tr->position;
        job->song.tempo = tr->tempo;
        job->song.bar_beats = (float)tr->beats_per_bar * 4.0f / (float)tr->beat_unit;
    }
}

/** Start the capture that waits and write the file of a capture that is complete.
 *
 * @param world The world
 * @param state The state
 * @param t The transport, NULL for none
 */
static void box_audio_capture_update(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t)
{
    box_audio_capture_job_t *job = &state->capture;
    int32_t frames = 0;
    float *data;
    if (!job->path) {
        goto done;
    }

    if (!t) {
        ecs_err("box.audio: the world has no audio output, the capture of '%s' is dropped",
            job->path);
        goto drop;
    }

    if (!job->started) {
        if (t->sample_rate <= 0) {
            goto done;
        }

        frames = (int32_t)ceilf(job->seconds * t->sample_rate);
        if (!t->capture(t, frames)) {
            ecs_err("box.audio: the output cannot record the capture of '%s'", job->path);
            goto drop;
        }

        job->started = true;
        box_audio_capture_song(world, job);
        goto done;
    }

    data = t->capture_take(t, &frames);
    if (data) {
        box_audio_wav_write(job->path, data, frames, (int32_t)t->sample_rate,
            job->has_song ? &job->song : NULL);
        ecs_os_free(data);
        goto drop;
    }

    goto done;
drop:
    ecs_os_free(job->path);
    job->path = NULL;
    job->started = false;
done:
    return;
}

/** Keep the master out of the scripts that set its AudioBus: a script owns the entities it
 * declares and deletes them when it reloads, which would delete the master.
 *
 * @param world The world
 * @param state The state
 */
static void box_audio_master_unown(
    ecs_world_t *world,
    const box_audio_module_t *state)
{
    ecs_entity_t owners[8], owner;
    int32_t count = 0, i;
    while (count < 8 &&
        (owner = ecs_get_target(world, state->master, ecs_id(EcsScript), count)))
    {
        owners[count ++] = owner;
    }

    for (i = 0; i < count; i ++) {
        ecs_remove_pair(world, state->master, ecs_id(EcsScript), owners[i]);
    }
}

/** The sync system: once per frame, at the end of the frame, one batch of what changed.
 *
 * @param it The iterator of the system
 */
static void BoxAudioSync(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_audio_module_t *state = it->ctx;
    box_audio_transport_t *t = box_audio_output_transport(world);
    uint32_t serial = t ? box_audio_output_serial(world) : 0;
    box_audio_listener_t listener;
    bool waiting, listener_moved = false;
    if (serial != state->serial) {
        box_audio_reset(world, state, serial);
    }

    if (t) {
        box_audio_events(world, state, t);
    }

    waiting = t && t->state(t) == BOX_AUDIO_STATE_WAITING;
    if (waiting != state->waiting) {
        state->waiting = waiting;
        state->sources_dirty = true;
    }

    box_audio_listener_find(world, state, &listener);
    if (listener.entity != state->listener.entity ||
        !box_transform_equal(&listener.t, &state->listener.t))
    {
        state->listener = listener;
        state->sources_dirty = true;
        listener_moved = true;
    }

    if (box_audio_sectors_update(world, state)) {
        state->sources_dirty = true;
        listener_moved = true;
    }

    box_audio_master_unown(world, state);
    box_audio_buses(world, state);
    box_audio_sidechains_check(world, state);
    if (state->order_dirty) {
        box_audio_compile(world, state);
    }

    box_audio_solo(state);
    box_audio_buses_send(world, state);
    box_audio_wavetables_build(world, state);

    if (t) {
        box_audio_settings(world, state);
        box_audio_effects_sync(world, state, t);
        box_audio_sounds(world, state, t);
        state->rate = t->sample_rate;
        box_audio_music_update(world, state, t, waiting);
        box_audio_sources(world, state, waiting);
        if (listener_moved) {
            box_audio_spatial_oneshots(state);
        }

        box_audio_queued(world, state, waiting);
        box_audio_emitters_update(world, state, t, waiting, it->delta_time);
        box_audio_notes_send(world, state, waiting);
        box_audio_macros_sync(world, state, t);
        box_audio_modulators_sync(world, state, t);
        box_audio_timeline_update(world, state, t, waiting);
        box_audio_timeline_quantized(world, state, waiting);
        box_audio_meter_job_sync(state);
        state->sources_dirty = false;
    } else {
        box_audio_music_update(world, state, NULL, false);
        ecs_vec_clear(&state->moved);
        ecs_vec_clear(&state->plays);
        ecs_vec_clear(&state->notes);
        ecs_vec_clear(&state->stops);
        ecs_vec_clear(&state->releases);
        ecs_vec_clear(&state->fades);
    }

    if (t && state->writer.size) {
        t->commands(t, state->writer.data, state->writer.size);
        state->stats.batches ++;
        state->stats.bytes += state->writer.size;
    }

    state->writer.size = 0;
    state->bus_freed = 0;
    box_audio_music_send(world, state, t);
    box_audio_meters_update(world, state, t);
    box_audio_status(world, state, t);
    box_audio_capture_update(world, state, t);
    state->time += (double)it->delta_time;
}

/** Place every spatial source again after an entity, which may be an ancestor of one, changed
 * sector.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioSectorChanged(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    state->sources_dirty = true;
}

/** Free the bus index of a deleted bus; its users go to the master.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioBusRemove(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        const AudioBusState *s = ecs_get(it->world, it->entities[i], AudioBusState);
        if (s && s->index && state->bus_entity[s->index] == it->entities[i]) {
            state->bus_entity[s->index] = 0;
            state->bus_freed |= (uint64_t)1 << s->index;
            state->song.silenced &= ~((uint64_t)1 << s->index);
            state->order_dirty = true;
        }
    }

done:
    return;
}

/** Stop the voice of a deleted source, with the fade of a stop.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioSourceRemove(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        const AudioVoice *v = ecs_get(it->world, it->entities[i], AudioVoice);
        if (v && v->handle) {
            ecs_vec_append_t(NULL, &state->stops, uint32_t)[0] = v->handle;
            box_audio_voices_unset(&state->voices, v->handle, BOX_AUDIO_VOICE_PLAYING);
        }
    }

done:
    return;
}

/** Update every source when the AudioOutput of an entity that is not a source changes, such as
 * the one of a sound its sources play on.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioOutputChange(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    if (!ecs_is_fini(it->world)) {
        state->sources_dirty = true;
    }
}

/** Release the sound of changed or removed samples, and of removed synth sounds. Voices that
 * play changed samples finish first, one shots of removed ones fade out as sources of a
 * deleted sound do.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioPcmChange(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        AudioSoundId *s = ecs_get_mut(it->world, it->entities[i], AudioSoundId);
        if (s && s->id) {
            ecs_vec_append_t(NULL, &state->releases, uint32_t)[0] = s->id;
            if (it->event == EcsOnRemove) {
                ecs_vec_append_t(NULL, &state->fades, uint32_t)[0] = s->id;
            }
        }

        if (s) {
            s->id = 0;
        }
    }

    state->sources_dirty = true;

done:
    return;
}

/** Release the sound of a changed or removed Wavetable, which voices that play it keep until
 * they end; a changed one is built again, and the synth sounds that name it take the new id.
 *
 * @param it The iterator of the observer
 */
static void BoxAudioWavetableChange(
    ecs_iter_t *it)
{
    box_audio_module_t *state = it->ctx;
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        AudioWavetable *w = ecs_get_mut(it->world, it->entities[i], AudioWavetable);
        if (w) {
            box_audio_wavetable_reset(state, w);
        }
    }

done:
    return;
}

/** Remember the spatial sources whose static transform moved, a box_transform_moved_t.
 *
 * @param world The world
 * @param entities The entities
 * @param count Number of entities
 * @param ctx The state
 */
static void box_audio_on_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    box_audio_module_t *state = ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (ecs_has(world, entities[i], AudioSpatial) &&
            ecs_has(world, entities[i], AudioSource))
        {
            ecs_vec_append_t(NULL, &state->moved, ecs_entity_t)[0] = entities[i];
        }
    }
}

void box_audio_sync_init(
    ecs_world_t *world,
    box_audio_module_t *state)
{
    state->buses = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Buses" }),
        .terms = {
            { .id = ecs_id(AudioBus), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioBusState), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    state->sources = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Sources" }),
        .terms = {
            { .id = ecs_id(AudioSource), .src.id = EcsSelf },
            { .id = ecs_id(AudioVoice), .src.id = EcsSelf },
            { .id = ecs_id(AudioOutput), .inout = EcsIn, .oper = EcsOptional },
            { .id = ecs_id(AudioSpatial), .inout = EcsIn, .src.id = EcsSelf,
                .oper = EcsOptional },
            { .id = ecs_id(WorldTransform), .inout = EcsIn, .src.id = EcsSelf,
                .oper = EcsOptional }
        },
        .flags = EcsQueryMatchDisabled | EcsQueryDetectChanges,
        .cache_kind = EcsQueryCacheAuto
    });

    state->listeners = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Listeners" }),
        .terms = {
            { .id = ecs_id(WorldTransform), .inout = EcsIn, .src.id = EcsSelf },
            { .id = AudioListener, .src.id = EcsSelf }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    state->views = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Views" }),
        .terms = {{ .id = ecs_id(View), .inout = EcsIn, .src.id = EcsSelf }},
        .cache_kind = EcsQueryCacheAuto
    });

    box_transform_on_moved(world, box_audio_on_moved, state, NULL);

    state->sounds = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Sounds" }),
        .terms = {
            { .id = ecs_id(AudioPcm), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioSoundId), .src.id = EcsSelf }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_entity_t scope = box_audio_synth_scope_push(world);
    state->synths = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Sounds" }),
        .terms = {
            { .id = ecs_id(SynthSound), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioSynth), .src.id = EcsSelf },
            { .id = ecs_id(AudioSoundId), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchPrefab,
        .cache_kind = EcsQueryCacheAuto
    });

    state->wavetables = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Wavetables" }),
        .terms = {
            { .id = ecs_id(Wavetable), .inout = EcsIn, .src.id = EcsSelf },
            { .id = ecs_id(AudioWavetable), .src.id = EcsSelf }
        },
        .flags = EcsQueryMatchPrefab,
        .cache_kind = EcsQueryCacheAuto
    });
    box_audio_synth_scope_pop(world, scope);

    state->meter_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Meters" }),
        .terms = {
            { .id = ecs_id(AudioMeter), .inout = EcsOut, .src.id = EcsSelf },
            { .id = ecs_id(AudioBusState), .inout = EcsIn, .src.id = EcsSelf,
                .oper = EcsOptional },
            { .id = ecs_id(AudioEffectState), .inout = EcsIn, .src.id = EcsSelf,
                .oper = EcsOptional }
        },
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Sync" }),
        .phase = EcsPreStore,
        .run = BoxAudioSync,
        .ctx = state,
        .immediate = true
    });

    if (InSector) {
        box_state_observer(world, AudioModuleState, {
            .entity = ecs_entity(world, { .name = "SectorChanged" }),
            .query.terms = {{ .id = ecs_pair(InSector, EcsWildcard) }},
            .events = { EcsOnAdd, EcsOnRemove },
            .callback = BoxAudioSectorChanged
        });
    }

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "BusRemove" }),
        .query.flags = EcsQueryMatchDisabled,
        .query.terms = {{ .id = ecs_id(AudioBus), .src.id = EcsSelf }},
        .events = { EcsOnRemove },
        .callback = BoxAudioBusRemove
    });

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "SourceRemove" }),
        .query.flags = EcsQueryMatchDisabled,
        .query.terms = {{ .id = ecs_id(AudioSource), .src.id = EcsSelf }},
        .events = { EcsOnRemove },
        .callback = BoxAudioSourceRemove
    });

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "OutputChange" }),
        .query.flags = EcsQueryMatchPrefab,
        .query.terms = {{ .id = ecs_id(AudioOutput), .src.id = EcsSelf },
            { .id = ecs_id(AudioSource), .src.id = EcsSelf, .oper = EcsNot }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxAudioOutputChange
    });

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "PcmChange" }),
        .query.terms = {{ .id = ecs_id(AudioPcm), .src.id = EcsSelf }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxAudioPcmChange
    });

    scope = box_audio_synth_scope_push(world);
    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "WavetableChange" }),
        .query.flags = EcsQueryMatchPrefab,
        .query.terms = {{ .id = ecs_id(Wavetable), .src.id = EcsSelf }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxAudioWavetableChange
    });

    box_audio_wavetable_init(world, state);

    box_state_observer(world, AudioModuleState, {
        .entity = ecs_entity(world, { .name = "SoundRemove" }),
        .query.flags = EcsQueryMatchPrefab,
        .query.terms = {{ .id = ecs_id(SynthSound), .src.id = EcsSelf }},
        .events = { EcsOnRemove },
        .callback = BoxAudioPcmChange
    });

    box_audio_synth_scope_pop(world, scope);
}
