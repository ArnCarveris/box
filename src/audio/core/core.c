/**
 * @file audio/core/core.c
 * @brief The audio core: voices into buses, buses in a checked order, a limiter on the master.
 * This file holds its memory, events, sounds and the render loop; the voices are in voice.c,
 * the buses in bus.c and the decode of commands in command.c.
 *
 * Every gain is a pair of ramps, left and right, that holds volume, pan, mute and fades, so a
 * change never jumps. Render works in blocks of BOX_AUDIO_CORE_BLOCK frames with per frame
 * ramps, so its output does not depend on how the caller splits the frames.
 */

#include "internal.h"

#ifndef BOX_AUDIO_CORE_WASM
#include <stdlib.h>
#endif

#ifndef BOX_AUDIO_CORE_WASM

/** Default allocator of native builds.
 *
 * @param size Bytes
 * @param ctx Unused
 * @return The memory
 */
static void* box_audio_core_malloc(
    size_t size,
    void *ctx)
{
    (void)ctx;

    return malloc(size);
}

/** Default free of native builds.
 *
 * @param ptr The memory
 * @param ctx Unused
 */
static void box_audio_core_mfree(
    void *ptr,
    void *ctx)
{
    (void)ctx;
    free(ptr);
}

#endif

void box_audio_copy(
    void *dst,
    const void *src,
    int32_t size)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    int32_t i;
    for (i = 0; i < size; i ++) {
        d[i] = s[i];
    }
}

float box_audio_core_sin(
    double turns)
{
    return (float)box_audio_sin(turns);
}

/** Push an event into the next slot of the ring, which has room.
 *
 * @param core The core
 * @param type A box_audio_event_type_t
 * @param id Id of the event
 * @param value Value of the event
 * @return Slot of the event
 */
static int32_t box_audio_core_push(
    box_audio_core_t *core,
    int32_t type,
    uint32_t id,
    int32_t value)
{
    int32_t at = (core->event_head + core->event_count) % BOX_AUDIO_EVENT_MAX;
    box_audio_event_t *e = &core->events[at];
    e->type = type;
    e->id = id;
    e->value = value;
    core->event_count ++;

    return at;
}

void box_audio_core_event(
    box_audio_core_t *core,
    int32_t type,
    uint32_t id,
    int32_t value)
{
    if (core->event_count < BOX_AUDIO_EVENT_MAX - 1) {
        box_audio_core_push(core, type, id, value);
    } else if (type == BOX_AUDIO_EVENT_SOUND_FREE && id < BOX_AUDIO_SOUND_MAX) {
        if (core->sounds[id].state != BOX_AUDIO_SOUND_PENDING) {
            core->sounds[id].state = BOX_AUDIO_SOUND_PENDING;
            core->free_pending ++;
        }
    } else {
        core->events_lost ++;
        if (core->event_lost_at >= 0) {
            core->events[core->event_lost_at].value = core->events_lost;
        } else {
            core->event_lost_at = box_audio_core_push(core, BOX_AUDIO_EVENT_LOST, 0,
                core->events_lost);
        }
    }
}

/** Push the SOUND_FREE events that waited for room, as many as the ring takes.
 *
 * @param core The core
 */
static void box_audio_core_flush_free(
    box_audio_core_t *core)
{
    uint32_t i;
    for (i = 0; i < BOX_AUDIO_SOUND_MAX && core->free_pending > 0 &&
        core->event_count < BOX_AUDIO_EVENT_MAX - 1; i ++)
    {
        if (core->sounds[i].state == BOX_AUDIO_SOUND_PENDING) {
            core->sounds[i].state = BOX_AUDIO_SOUND_FREE;
            core->free_pending --;
            box_audio_core_push(core, BOX_AUDIO_EVENT_SOUND_FREE, i, 0);
        }
    }
}

void box_audio_cmd_release(
    box_audio_core_t *core,
    const box_audio_cmd_release_t *cmd)
{
    box_audio_sound_t *s;
    if (cmd->sound >= BOX_AUDIO_SOUND_MAX ||
        core->sounds[cmd->sound].state != BOX_AUDIO_SOUND_READY)
    {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_SOUND_RELEASE, 0);
        goto done;
    }

    s = &core->sounds[cmd->sound];
    if (s->synth) {
        core->synths[s->synth - 1].used = false;
        s->synth = 0;
    }

    if (s->users > 0) {
        s->state = BOX_AUDIO_SOUND_RELEASED;
    } else {
        s->state = BOX_AUDIO_SOUND_FREE;
        s->data = NULL;
        box_audio_core_event(core, BOX_AUDIO_EVENT_SOUND_FREE, cmd->sound, 0);
    }

done:
    return;
}

box_audio_core_t* box_audio_core_new(
    const box_audio_core_desc_t *desc)
{
    box_audio_core_t *core = NULL;
    void* (*alloc)(size_t, void*) = desc ? desc->alloc : NULL;
    void (*release)(void*, void*) = desc ? desc->free : NULL;
    float sample_rate = desc ? desc->sample_rate : 0;
    int32_t i;
#ifndef BOX_AUDIO_CORE_WASM
    if (!alloc || !release) {
        alloc = box_audio_core_malloc;
        release = box_audio_core_mfree;
    }
#endif

    if (!alloc || !release) {
        goto done;
    }

    core = alloc(sizeof(box_audio_core_t), desc ? desc->ctx : NULL);
    if (!core) {
        goto done;
    }

    for (i = 0; i < (int32_t)sizeof(box_audio_core_t); i ++) {
        ((uint8_t*)core)[i] = 0;
    }

    core->alloc = alloc;
    core->free = release;
    core->ctx = desc ? desc->ctx : NULL;
    core->sample_rate = sample_rate > 0 && sample_rate < 1e7f ? sample_rate : 48000.0f;
    core->ramp_frames = (int32_t)(BOX_AUDIO_CORE_RAMP * core->sample_rate);
    core->steal_frames = (int32_t)(BOX_AUDIO_CORE_STEAL_FADE * core->sample_rate);
    core->ramp_frames = core->ramp_frames > 0 ? core->ramp_frames : 1;
    core->steal_frames = core->steal_frames > 0 ? core->steal_frames : 1;
    box_audio_buses_init(core);
    core->event_lost_at = -1;
    box_audio_effects_init(core);
    box_audio_synth_parts_init(core);
    box_audio_mods_init(core);

done:
    return core;
}

void box_audio_core_free(
    box_audio_core_t *core)
{
    if (core) {
        core->free(core, core->ctx);
    }
}

float box_audio_core_sample_rate(
    const box_audio_core_t *core)
{
    return core->sample_rate;
}

int32_t box_audio_core_voice_count(
    const box_audio_core_t *core)
{
    return core->playing;
}

int32_t box_audio_core_refused(
    const box_audio_core_t *core)
{
    return core->refused;
}

bool box_audio_core_sound(
    box_audio_core_t *core,
    uint32_t id,
    const float *data,
    int32_t frames,
    int32_t channels,
    float sample_rate)
{
    bool result = false;
    box_audio_sound_t *s;
    if (!core || id >= BOX_AUDIO_SOUND_MAX || !data || frames <= 0 ||
        (channels != 1 && channels != 2) || core->sounds[id].state != BOX_AUDIO_SOUND_FREE)
    {
        goto done;
    }

    s = &core->sounds[id];
    s->data = data;
    s->frames = frames;
    s->channels = channels;
    s->rate = sample_rate > 0 && sample_rate < 1e7f ?
        (double)sample_rate / (double)core->sample_rate : 1.0;
    s->users = 0;
    s->state = BOX_AUDIO_SOUND_READY;
    s->synth = 0;
    s->table = box_audio_table_frames(data, frames, channels);
    result = true;

done:
    return result;
}

bool box_audio_core_stream_chunk(
    box_audio_core_t *core,
    uint32_t stream,
    const float *data,
    int32_t frames,
    bool last)
{
    bool result = false;
    box_audio_stream_t *s;
    box_audio_chunk_t *c;
    if (!core || stream >= BOX_AUDIO_STREAM_MAX || !data || frames <= 0 ||
        frames > BOX_AUDIO_STREAM_CHUNK)
    {
        goto done;
    }

    s = &core->streams[stream];
    if (!s->open || s->last || s->count >= BOX_AUDIO_STREAM_CHUNKS) {
        goto done;
    }

    c = &s->chunks[(s->head + s->count) % BOX_AUDIO_STREAM_CHUNKS];
    c->data = data;
    c->frames = frames;
    s->count ++;
    s->avail += frames;
    s->last = last;
    result = true;

done:
    return result;
}

void box_audio_core_stream_status(
    const box_audio_core_t *core,
    uint32_t stream,
    box_audio_stream_status_t *status)
{
    const box_audio_stream_t *s;
    *status = (box_audio_stream_status_t){0};
    if (!core || stream >= BOX_AUDIO_STREAM_MAX) {
        goto done;
    }

    s = &core->streams[stream];
    status->voice = s->voice;
    status->open = s->open;
    status->ended = s->ended;
    status->consumed = s->consumed;
    status->at = s->at;
    status->underruns = s->underruns;
    status->starved = s->starved;

done:
    return;
}

int32_t box_audio_core_read_events(
    box_audio_core_t *core,
    box_audio_event_t *events,
    int32_t max)
{
    int32_t count = 0;
    while (core && events && count < max) {
        if (core->event_count == 0) {
            box_audio_core_flush_free(core);
        }

        if (core->event_count == 0) {
            break;
        }

        events[count] = core->events[core->event_head];
        if (core->event_head == core->event_lost_at) {
            core->event_lost_at = -1;
            core->events_lost = 0;
        }

        core->event_head = (core->event_head + 1) % BOX_AUDIO_EVENT_MAX;
        core->event_count --;
        count ++;
    }

    if (core) {
        box_audio_core_flush_free(core);
    }

    return count;
}

int32_t box_audio_core_events_lost(
    const box_audio_core_t *core)
{
    return core->events_lost;
}

uint64_t box_audio_core_clock(
    const box_audio_core_t *core)
{
    return core ? core->clock : 0;
}

int32_t box_audio_core_scheduled(
    const box_audio_core_t *core)
{
    return core ? core->schedule_live : 0;
}

int32_t box_audio_core_meters(
    box_audio_core_t *core,
    box_audio_meter_t *meters,
    int32_t max)
{
    int32_t i, result = 0;
    if (!core || !meters || max <= 0) {
        goto done;
    }

    result = max < BOX_AUDIO_BUS_MAX ? max : BOX_AUDIO_BUS_MAX;
    for (i = 0; i < result; i ++) {
        meters[i] = core->meters[i];
        core->meters[i] = (box_audio_meter_t){0};
    }

done:
    return result;
}

int32_t box_audio_core_effect_meters(
    box_audio_core_t *core,
    box_audio_effect_meter_t *meters,
    int32_t max)
{
    int32_t i, result = 0;
    if (!core || !meters || max <= 0) {
        goto done;
    }

    result = max < BOX_AUDIO_EFFECT_MAX ? max : BOX_AUDIO_EFFECT_MAX;
    for (i = 0; i < result; i ++) {
        meters[i] = core->effect_meters[i];
        core->effect_meters[i] = (box_audio_effect_meter_t){0};
    }

done:
    return result;
}

void box_audio_core_render(
    box_audio_core_t *core,
    float *left,
    float *right,
    int32_t frames)
{
    int32_t at = 0, i, k, run, m;
    if (!core || !left || !right) {
        goto done;
    }

    while (at < frames) {
        int32_t n = frames - at < BOX_AUDIO_CORE_BLOCK ? frames - at : BOX_AUDIO_CORE_BLOCK;
        box_audio_bus_t *master = &core->buses[0];
        if (core->schedule_count) {
            box_audio_schedule_run(core);
            if (core->schedule_count && core->schedule[0].when - core->clock < (uint64_t)n) {
                n = (int32_t)(core->schedule[0].when - core->clock);
            }
        }

        for (k = 0; k < core->order_count; k ++) {
            box_audio_bus_t *b = &core->buses[core->order[k].bus];
            for (i = 0; i < n; i ++) {
                b->l[i] = 0;
                b->r[i] = 0;
            }
        }

        box_audio_voices_render(core, n);

        for (run = 0; run < n; run += m) {
            m = n - run;
            if (core->mods.on || core->mods.maps || core->mods.buses || core->mods.effects) {
                m = box_audio_mods_plan(core, run, m);
            }

            box_audio_buses_render(core, run, m);
            box_audio_mods_finish(core);
            box_audio_limit(core, master->l + run, master->r + run, left + at + run,
                right + at + run, m);
            core->clock += (uint64_t)m;
            core->now = core->clock;
        }

        at += n;
    }

    if (core->schedule_count) {
        box_audio_schedule_run(core);
    }

done:
    return;
}
