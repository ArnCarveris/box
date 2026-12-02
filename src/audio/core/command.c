/**
 * @file audio/core/command.c
 * @brief Commands of the audio core: the writers that put them into a byte buffer, as a
 * transport sends them, and the decode that applies a buffer of them to a core.
 */

#include "internal.h"

void box_audio_writer_init(
    box_audio_writer_t *writer,
    void *data,
    int32_t capacity)
{
    writer->data = data;
    writer->size = 0;
    writer->capacity = data && capacity > 0 ? capacity : 0;
}

bool box_audio_write_bytes(
    box_audio_writer_t *writer,
    const void *data,
    int32_t size)
{
    const uint8_t *bytes = data;
    bool result = size >= 0 && writer->size + size <= writer->capacity;
    int32_t i;
    if (result) {
        for (i = 0; i < size; i ++) {
            writer->data[writer->size + i] = bytes[i];
        }

        writer->size += size;
    }

    return result;
}

/** Fill the header of a command.
 *
 * @param header The header
 * @param type A box_audio_cmd_type_t
 * @param size Bytes of the command
 */
static void box_audio_write_header(
    box_audio_cmd_header_t *header,
    box_audio_cmd_type_t type,
    size_t size)
{
    header->type = (uint16_t)type;
    header->size = (uint16_t)size;
}

bool box_audio_write_play(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    uint32_t flags,
    uint64_t when)
{
    return box_audio_write_play_priority(writer, voice, sound, bus, volume, pan, pitch, 1.0f,
        flags, 0, when);
}

bool box_audio_write_play_priority(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    float velocity,
    uint32_t flags,
    uint32_t priority,
    uint64_t when)
{
    return box_audio_write_play_note(writer, voice, sound, bus, volume, pan, pitch, velocity,
        0.0f, 0.0f, flags, priority, when);
}

bool box_audio_write_play_note(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    float velocity,
    float beat,
    float tempo,
    uint32_t flags,
    uint32_t priority,
    uint64_t when)
{
    box_audio_cmd_play_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_PLAY, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.voice = voice;
    cmd.sound = sound;
    cmd.bus = bus;
    cmd.volume = volume;
    cmd.pan = pan;
    cmd.pitch = pitch;
    cmd.flags = flags;
    cmd.priority = priority;
    cmd.velocity = velocity;
    cmd.beat = beat;
    cmd.tempo = tempo;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_legato(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t from,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    uint32_t flags)
{
    return box_audio_write_legato_at(writer, voice, from, sound, bus, volume, pan, pitch, flags,
        0);
}

bool box_audio_write_legato_at(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t from,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    uint32_t flags,
    uint64_t when)
{
    return box_audio_write_legato_priority(writer, voice, from, sound, bus, volume, pan, pitch,
        1.0f, flags, 0, when);
}

bool box_audio_write_legato_priority(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t from,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    float velocity,
    uint32_t flags,
    uint32_t priority,
    uint64_t when)
{
    return box_audio_write_legato_note(writer, voice, from, sound, bus, volume, pan, pitch,
        velocity, 0.0f, 0.0f, flags, priority, when);
}

bool box_audio_write_legato_note(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t from,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pan,
    float pitch,
    float velocity,
    float beat,
    float tempo,
    uint32_t flags,
    uint32_t priority,
    uint64_t when)
{
    box_audio_cmd_legato_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_LEGATO, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.voice = voice;
    cmd.from = from;
    cmd.sound = sound;
    cmd.bus = bus;
    cmd.volume = volume;
    cmd.pan = pan;
    cmd.pitch = pitch;
    cmd.flags = flags;
    cmd.priority = priority;
    cmd.velocity = velocity;
    cmd.beat = beat;
    cmd.tempo = tempo;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_stop(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint64_t when)
{
    box_audio_cmd_stop_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_STOP, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.voice = voice;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_voice_release(
    box_audio_writer_t *writer,
    uint32_t voice,
    float fade,
    uint64_t when)
{
    box_audio_cmd_voice_release_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_RELEASE, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.voice = voice;
    cmd.fade = fade;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

/** Write a set command of a voice or a bus.
 *
 * @param writer The writer
 * @param type BOX_AUDIO_CMD_VOICE_SET or BOX_AUDIO_CMD_BUS_SET
 * @param target Handle of the voice or index of the bus
 * @param param A box_audio_param_t
 * @param value The value
 * @param when Frame of the core clock it applies at, 0 for now
 * @return Whether the command fit
 */
static bool box_audio_write_set(
    box_audio_writer_t *writer,
    box_audio_cmd_type_t type,
    uint32_t target,
    box_audio_param_t param,
    float value,
    uint64_t when)
{
    box_audio_cmd_set_t cmd;
    box_audio_write_header(&cmd.header, type, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.target = target;
    cmd.param = (uint32_t)param;
    cmd.value = value;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_voice_set(
    box_audio_writer_t *writer,
    uint32_t voice,
    box_audio_param_t param,
    float value,
    uint64_t when)
{
    return box_audio_write_set(writer, BOX_AUDIO_CMD_VOICE_SET, voice, param, value, when);
}

bool box_audio_write_bus_set(
    box_audio_writer_t *writer,
    uint32_t bus,
    box_audio_param_t param,
    float value,
    uint64_t when)
{
    return box_audio_write_set(writer, BOX_AUDIO_CMD_BUS_SET, bus, param, value, when);
}

bool box_audio_write_order(
    box_audio_writer_t *writer,
    const box_audio_route_t *routes,
    int32_t count)
{
    box_audio_cmd_order_t cmd;
    int32_t bytes = count * (int32_t)sizeof(box_audio_route_t);
    bool result = false;
    if (count < 0 || count > BOX_AUDIO_BUS_MAX || (count && !routes) ||
        writer->size + (int32_t)sizeof(cmd) + bytes > writer->capacity)
    {
        goto done;
    }

    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_ORDER, sizeof(cmd) + (size_t)bytes);
    cmd.count = (uint32_t)count;
    result = box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd)) &&
        box_audio_write_bytes(writer, routes, bytes);

done:
    return result;
}

bool box_audio_write_stream(
    box_audio_writer_t *writer,
    uint32_t voice,
    uint32_t stream,
    uint32_t bus,
    float volume,
    uint32_t channels,
    float sample_rate,
    uint32_t priority)
{
    box_audio_cmd_stream_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_STREAM, sizeof(cmd));
    cmd.voice = voice;
    cmd.stream = stream;
    cmd.bus = bus;
    cmd.volume = volume;
    cmd.channels = channels;
    cmd.sample_rate = sample_rate;
    cmd.priority = priority;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_release(
    box_audio_writer_t *writer,
    uint32_t sound)
{
    box_audio_cmd_release_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_SOUND_RELEASE, sizeof(cmd));
    cmd.sound = sound;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_effect(
    box_audio_writer_t *writer,
    uint32_t slot,
    uint32_t kind,
    uint32_t bus,
    uint32_t index,
    uint32_t key,
    const float *params)
{
    box_audio_cmd_effect_t cmd;
    int32_t i;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_EFFECT, sizeof(cmd));
    cmd.slot = slot;
    cmd.kind = kind;
    cmd.bus = bus;
    cmd.index = index;
    cmd.key = key;
    for (i = 0; i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        cmd.params[i] = params ? params[i] : 0.0f;
    }

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_effect_params(
    box_audio_writer_t *writer,
    uint32_t slot,
    uint32_t kind,
    const float *params,
    uint64_t when)
{
    box_audio_cmd_effect_params_t cmd;
    int32_t i;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_EFFECT_PARAMS, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.slot = slot;
    cmd.kind = kind;
    for (i = 0; i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        cmd.params[i] = params ? params[i] : 0.0f;
    }

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_voice_ramp(
    box_audio_writer_t *writer,
    uint32_t voice,
    box_audio_param_t param,
    float value,
    uint32_t frames,
    uint64_t when)
{
    box_audio_cmd_ramp_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_VOICE_RAMP, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.voice = voice;
    cmd.param = (uint32_t)param;
    cmd.value = value;
    cmd.frames = frames;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_cancel(
    box_audio_writer_t *writer,
    uint32_t type,
    uint32_t target,
    uint32_t param)
{
    box_audio_cmd_cancel_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_CANCEL, sizeof(cmd));
    cmd.type = type;
    cmd.target = target;
    cmd.param = param;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_beat(
    box_audio_writer_t *writer,
    double beat,
    float tempo,
    uint64_t when)
{
    box_audio_cmd_beat_t cmd;
    double whole;
    beat = beat >= -2147483648.0 ? (beat < 2147483647.0 ? beat : 2147483647.0) :
        -2147483648.0;
    whole = (double)(int64_t)beat;
    whole = whole > beat ? whole - 1.0 : whole;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_BEAT, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.whole = (int32_t)whole;
    cmd.fraction = (float)(beat - whole);
    cmd.fraction = cmd.fraction < 1.0f ? cmd.fraction : 0.99999994f;
    cmd.tempo = tempo;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_modulator(
    box_audio_writer_t *writer,
    const box_audio_cmd_modulator_t *cmd)
{
    box_audio_cmd_modulator_t c = *cmd;
    box_audio_write_header(&c.header, BOX_AUDIO_CMD_MODULATOR, sizeof(c));

    return box_audio_write_bytes(writer, &c, (int32_t)sizeof(c));
}

bool box_audio_write_macro(
    box_audio_writer_t *writer,
    uint32_t macro,
    float value,
    uint64_t when)
{
    box_audio_cmd_macro_t cmd;
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_MACRO, sizeof(cmd));
    cmd.when_lo = (uint32_t)when;
    cmd.when_hi = (uint32_t)(when >> 32);
    cmd.macro = macro;
    cmd.value = value;

    return box_audio_write_bytes(writer, &cmd, (int32_t)sizeof(cmd));
}

bool box_audio_write_macro_map(
    box_audio_writer_t *writer,
    const box_audio_cmd_macro_map_t *cmd)
{
    box_audio_cmd_macro_map_t c = *cmd;
    box_audio_write_header(&c.header, BOX_AUDIO_CMD_MACRO_MAP, sizeof(c));

    return box_audio_write_bytes(writer, &c, (int32_t)sizeof(c));
}

bool box_audio_write_synth(
    box_audio_writer_t *writer,
    uint32_t sound,
    const box_audio_synth_patch_t *patch)
{
    box_audio_cmd_synth_t cmd;
    uint32_t layers = patch->layers < BOX_AUDIO_SYNTH_LAYERS ? patch->layers :
        BOX_AUDIO_SYNTH_LAYERS;
    int32_t size = BOX_AUDIO_CMD_SYNTH_SIZE(layers);
    box_audio_write_header(&cmd.header, BOX_AUDIO_CMD_SYNTH, (size_t)size);
    cmd.sound = sound;
    cmd.patch = *patch;

    return box_audio_write_bytes(writer, &cmd, size);
}

void box_audio_cmd_timed(
    box_audio_core_t *core,
    const box_audio_timed_cmd_t *cmd)
{
    if (cmd->header.type == BOX_AUDIO_CMD_PLAY) {
        box_audio_cmd_play(core, &cmd->play);
    } else if (cmd->header.type == BOX_AUDIO_CMD_STOP) {
        box_audio_cmd_stop(core, &cmd->stop);
    } else if (cmd->header.type == BOX_AUDIO_CMD_VOICE_SET) {
        box_audio_cmd_voice_set(core, &cmd->set);
    } else if (cmd->header.type == BOX_AUDIO_CMD_RELEASE) {
        box_audio_cmd_voice_release(core, &cmd->release);
    } else if (cmd->header.type == BOX_AUDIO_CMD_LEGATO) {
        box_audio_cmd_legato(core, &cmd->legato);
    } else if (cmd->header.type == BOX_AUDIO_CMD_EFFECT_PARAMS) {
        box_audio_effect_params_command(core, &cmd->effect);
    } else if (cmd->header.type == BOX_AUDIO_CMD_VOICE_RAMP) {
        box_audio_cmd_voice_ramp(core, &cmd->ramp);
    } else if (cmd->header.type == BOX_AUDIO_CMD_BEAT) {
        box_audio_beat_command(core, &cmd->beat);
    } else if (cmd->header.type == BOX_AUDIO_CMD_MACRO) {
        box_audio_macro_command(core, &cmd->macro);
    } else {
        box_audio_cmd_bus_set(core, &cmd->set);
    }
}

/** Apply one command whose bytes are all within the batch.
 *
 * @param core The core
 * @param bytes The command, header included
 * @param type Its type
 * @param size Its size
 */
static void box_audio_cmd(
    box_audio_core_t *core,
    const uint8_t *bytes,
    uint16_t type,
    int32_t size)
{
    box_audio_cmd_release_t release;
    box_audio_cmd_stream_t stream;
    box_audio_cmd_effect_t effect;
    box_audio_cmd_cancel_t cancel;
    box_audio_cmd_synth_t synth;
    box_audio_cmd_modulator_t modulator;
    box_audio_cmd_macro_map_t map;
    uint32_t layers;
    int32_t timed = box_audio_timed_size(type);
    if (timed && size >= timed) {
        box_audio_schedule_take(core, bytes, timed);
    } else if (type == BOX_AUDIO_CMD_MODULATOR && size >= (int32_t)sizeof(modulator)) {
        box_audio_copy(&modulator, bytes, (int32_t)sizeof(modulator));
        box_audio_mod_command(core, &modulator);
    } else if (type == BOX_AUDIO_CMD_MACRO_MAP && size >= (int32_t)sizeof(map)) {
        box_audio_copy(&map, bytes, (int32_t)sizeof(map));
        box_audio_macro_map_command(core, &map);
    } else if (type == BOX_AUDIO_CMD_CANCEL && size >= (int32_t)sizeof(cancel)) {
        box_audio_copy(&cancel, bytes, (int32_t)sizeof(cancel));
        box_audio_schedule_cancel_sets(core, &cancel);
    } else if (type == BOX_AUDIO_CMD_ORDER && size >= (int32_t)sizeof(box_audio_cmd_order_t)) {
        box_audio_cmd_order(core, bytes, size);
    } else if (type == BOX_AUDIO_CMD_SOUND_RELEASE && size >= (int32_t)sizeof(release)) {
        box_audio_copy(&release, bytes, (int32_t)sizeof(release));
        box_audio_cmd_release(core, &release);
    } else if (type == BOX_AUDIO_CMD_STREAM && size >= (int32_t)sizeof(stream)) {
        box_audio_copy(&stream, bytes, (int32_t)sizeof(stream));
        box_audio_cmd_stream(core, &stream);
    } else if (type == BOX_AUDIO_CMD_EFFECT && size >= (int32_t)sizeof(effect)) {
        box_audio_copy(&effect, bytes, (int32_t)sizeof(effect));
        box_audio_effect_command(core, &effect);
    } else if (type == BOX_AUDIO_CMD_SYNTH && size >= BOX_AUDIO_CMD_SYNTH_SIZE(0)) {
        box_audio_copy(&synth, bytes, BOX_AUDIO_CMD_SYNTH_SIZE(0));
        layers = synth.patch.layers < BOX_AUDIO_SYNTH_LAYERS ? synth.patch.layers :
            BOX_AUDIO_SYNTH_LAYERS;
        if (size >= BOX_AUDIO_CMD_SYNTH_SIZE(layers)) {
            box_audio_copy(synth.patch.layer, bytes + BOX_AUDIO_CMD_SYNTH_SIZE(0),
                BOX_AUDIO_CMD_SYNTH_SIZE(layers) - BOX_AUDIO_CMD_SYNTH_SIZE(0));
            box_audio_synth_command(core, &synth);
        } else {
            box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, type, size);
        }
    } else {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, type, size);
    }
}

void box_audio_core_apply(
    box_audio_core_t *core,
    const void *commands,
    int32_t size)
{
    const uint8_t *bytes = commands;
    int32_t at = 0;
    if (!core || !bytes) {
        goto done;
    }

    while (at + (int32_t)sizeof(box_audio_cmd_header_t) <= size) {
        box_audio_cmd_header_t header;
        box_audio_copy(&header, bytes + at, (int32_t)sizeof(header));
        if (header.size < sizeof(header) || at + (int32_t)header.size > size) {
            box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, header.type, header.size);
            break;
        }

        box_audio_cmd(core, bytes + at, header.type, header.size);
        at += header.size;
    }

done:
    return;
}
