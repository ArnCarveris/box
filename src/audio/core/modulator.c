/**
 * @file audio/core/modulator.c
 * @brief The beat clock of the core and the modulators that move the parameters of the buses
 * and the effect slots on their own: LFOs, step sequences and envelope followers.
 *
 * The beat clock is a line of (frame, beat, tempo) that each BEAT command restarts at its
 * frame, so a synced source reads its phase at any frame: phase + fract(beat / sync). The
 * modulators update every BOX_AUDIO_MOD_CONTROL frames, at hard edges and after commands.
 *
 * An update computes the modulators and the maps of the macros for the frame before the next
 * update. The updates of a run of the buses are planned before it as points, at which each bus
 * ramps to them and each effect takes them, so the output does not depend on render sizes.
 */

#include "internal.h"

/** dB of a factor of 2 in level, 20 log10(2) */
#define BOX_AUDIO_MOD_DB_PER_OCTAVE 6.020599913279624

/** Largest octaves the modulators move a parameter by */
#define BOX_AUDIO_MOD_OCTAVES_MAX 20.0f

/** Largest depth in the units of a parameter */
#define BOX_AUDIO_MOD_DEPTH_MAX 1e6f

/** What the caller of box_audio_slot_command does with the settings of a command: nothing */
#define BOX_AUDIO_SLOT_KEEP 0

/** Start the slot on the settings */
#define BOX_AUDIO_SLOT_START 1

/** Take the settings on the target of the slot */
#define BOX_AUDIO_SLOT_SAME 2

/** Keep the settings for when the slot faded out of its target */
#define BOX_AUDIO_SLOT_NEXT 3

/** Frames an edge is looked for at most ahead, so that a slow source does not overflow */
#define BOX_AUDIO_MOD_AHEAD ((uint64_t)1 << 40)

double box_audio_core_beat(
    const box_audio_core_t *core,
    uint64_t frame)
{
    return core->beat_at + (double)(int64_t)(frame - core->beat_frame) * core->beat_tempo /
        (double)core->sample_rate;
}

double box_audio_core_tempo(
    const box_audio_core_t *core)
{
    return core->beat_tempo;
}

int32_t box_audio_core_modulators(
    const box_audio_core_t *core)
{
    uint64_t on = core ? core->mods.on : 0;
    int32_t result = 0;
    while (on) {
        on &= on - 1;
        result ++;
    }

    return result;
}

int32_t box_audio_core_macro_maps(
    const box_audio_core_t *core)
{
    return core ? core->mods.maps : 0;
}

float box_audio_macro_map_value(
    float value,
    float min,
    float max,
    float curve,
    uint32_t scale)
{
    double x = value >= 0 ? (value <= 1 ? (double)value : 1.0) : 0.0, k, result;
    float c = curve != curve ? 0.0f : (curve < -1 ? -1.0f : (curve > 1 ? 1.0f : curve));
    k = (double)c * (double)BOX_AUDIO_MACRO_CURVE;
    if (k > 1e-6 || k < -1e-6) {
        x = (box_audio_exp2(k * x) - 1.0) / (box_audio_exp2(k) - 1.0);
    }

    if (scale == BOX_AUDIO_MOD_OCTAVES && min > 0 && max > 0) {
        result = (double)min * box_audio_exp2(x *
            box_audio_log2((double)max / (double)min));
    } else {
        result = (double)min + ((double)max - (double)min) * x;
    }

    return (float)result;
}

/** Get the index the modulators and the maps use for a parameter of a bus.
 *
 * @param param A box_audio_param_t of a bus: VOLUME, PAN, WIDTH, SEND or SEND_1..3
 * @return The box_audio_mod_bus_param_t
 */
static uint32_t box_audio_mod_bus_param(
    uint32_t param)
{
    return param == BOX_AUDIO_PARAM_VOLUME ? BOX_AUDIO_MOD_BUS_VOLUME :
        (param == BOX_AUDIO_PARAM_PAN ? BOX_AUDIO_MOD_BUS_PAN :
        (param == BOX_AUDIO_PARAM_WIDTH ? BOX_AUDIO_MOD_BUS_WIDTH :
        (param == BOX_AUDIO_PARAM_SEND ? BOX_AUDIO_MOD_BUS_SEND :
        BOX_AUDIO_MOD_BUS_SEND + 1 + (param - BOX_AUDIO_PARAM_SEND_1))));
}

/** Get the value a bus has for a parameter from its commands.
 *
 * @param b The bus
 * @param bus_param A box_audio_mod_bus_param_t
 * @return The value
 */
static float box_audio_mod_bus_value(
    const box_audio_bus_t *b,
    uint32_t bus_param)
{
    float result = b->volume;
    if (bus_param == BOX_AUDIO_MOD_BUS_PAN) {
        result = b->pan;
    } else if (bus_param == BOX_AUDIO_MOD_BUS_WIDTH) {
        result = b->width;
    } else if (bus_param >= BOX_AUDIO_MOD_BUS_SEND && bus_param < BOX_AUDIO_MOD_BUS_PARAMS) {
        result = b->send_level[bus_param - BOX_AUDIO_MOD_BUS_SEND];
    }

    return result;
}

void box_audio_mods_init(
    box_audio_core_t *core)
{
    core->beat_tempo = BOX_AUDIO_SYNTH_TEMPO;
    core->beat_rate = BOX_AUDIO_SYNTH_TEMPO / (double)core->sample_rate;
    core->mods.edge = UINT64_MAX;
}

void box_audio_beat_command(
    box_audio_core_t *core,
    const box_audio_cmd_beat_t *cmd)
{
    float tempo = cmd->tempo > 0 ? box_audio_clamp(cmd->tempo, BOX_AUDIO_SYNTH_TEMPO_MIN,
        BOX_AUDIO_SYNTH_TEMPO_MAX) : BOX_AUDIO_SYNTH_TEMPO;
    uint64_t when = ((uint64_t)cmd->when_hi << 32) | cmd->when_lo;
    core->beat_frame = core->clock;
    core->beat_tempo = (double)tempo;
    core->beat_rate = (double)tempo / (double)core->sample_rate;
    core->beat_at = (double)cmd->whole + (double)box_audio_clamp(cmd->fraction, 0, 1);
    if (when && when < core->clock) {
        core->beat_at += (double)(core->clock - when) * core->beat_rate;
    }

    core->mods.dirty = core->mods.dirty || core->mods.on;
}

/** Get the fade of a modulator or a map at a frame.
 *
 * @param s The slot
 * @param frame The frame, at or after its fade_at
 * @return The fade, 0..1
 */
static float box_audio_slot_gain(
    const box_audio_mod_slot_t *s,
    uint64_t frame)
{
    float g = s->gain0 + s->fade_dir * (float)(int64_t)(frame - s->fade_at);

    return g < 0 ? 0.0f : (g > 1 ? 1.0f : g);
}

/** Get the position of the source of a modulator at a frame: cycles of an LFO, steps of a step
 * modulator. A synced source reads the beat clock, a free one counts from its start.
 *
 * @param core The core
 * @param m The modulator
 * @param frame The frame
 * @return The position
 */
static double box_audio_mod_cycles(
    const box_audio_core_t *core,
    const box_audio_mod_t *m,
    uint64_t frame)
{
    const box_audio_cmd_modulator_t *c = &m->cmd;
    double result;
    if (c->sync > 0) {
        result = box_audio_core_beat(core, frame) / (double)c->sync + (double)c->phase *
            (c->source == BOX_AUDIO_MOD_STEPS ? (double)c->step_count : 1.0);
    } else {
        result = m->cycles0 + (double)(int64_t)(frame - m->cycles_at) * (double)c->rate /
            (double)core->sample_rate;
    }

    return result;
}

/** Get the change of the position of a source per frame.
 *
 * @param core The core
 * @param m The modulator
 * @return Cycles or steps per frame
 */
static double box_audio_mod_speed(
    const box_audio_core_t *core,
    const box_audio_mod_t *m)
{
    return m->cmd.sync > 0 ? core->beat_rate / (double)m->cmd.sync :
        (double)m->cmd.rate / (double)core->sample_rate;
}

/** A random value of a cycle of a sample and hold LFO, the same for the same cycle and slot.
 *
 * @param cycle The cycle
 * @param slot Slot of the modulator
 * @return The value, -1..1
 */
static float box_audio_mod_random(
    double cycle,
    uint32_t slot)
{
    uint64_t z = (uint64_t)(int64_t)cycle * 0x9E3779B97F4A7C15ull +
        ((uint64_t)slot + 1) * 0xD1B54A32D192ED03ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31);

    return (float)((double)(z >> 40) / 8388608.0 - 1.0);
}

/** Get the value of the source of a modulator at a frame; a follower gives the level of its
 * bus as of now.
 *
 * @param core The core
 * @param m The modulator
 * @param frame The frame
 * @return The value, -1..1
 */
static float box_audio_mod_value(
    const box_audio_core_t *core,
    const box_audio_mod_t *m,
    uint64_t frame)
{
    const box_audio_cmd_modulator_t *c = &m->cmd;
    double pos, k, x;
    float v = 0, cur, prev, db;
    int64_t idx, n;
    if (c->source == BOX_AUDIO_MOD_FOLLOWER) {
        if (m->env > 1e-9f) {
            db = (float)(box_audio_log2((double)m->env) * BOX_AUDIO_MOD_DB_PER_OCTAVE);
            v = box_audio_clamp((db - BOX_AUDIO_MOD_FLOOR_DB) / -BOX_AUDIO_MOD_FLOOR_DB,
                0, 1);
        }

        goto done;
    }

    pos = box_audio_mod_cycles(core, m, frame);
    k = box_audio_floor(pos);
    x = pos - k;
    if (c->source == BOX_AUDIO_MOD_STEPS) {
        n = (int64_t)c->step_count;
        idx = (int64_t)k % n;
        idx = idx < 0 ? idx + n : idx;
        cur = c->steps[idx];
        prev = c->steps[(idx + n - 1) % n];
        if (c->smooth > 0 && x < (double)c->smooth) {
            cur = prev + (cur - prev) * (float)(x / (double)c->smooth);
        }

        v = cur;
        goto done;
    }

    switch (c->wave) {
    case BOX_AUDIO_MOD_TRIANGLE:
        v = (float)(x < 0.25 ? 4.0 * x : (x < 0.75 ? 2.0 - 4.0 * x : 4.0 * x - 4.0));
        break;
    case BOX_AUDIO_MOD_SQUARE:
        v = x < 0.5 ? 1.0f : -1.0f;
        break;
    case BOX_AUDIO_MOD_SAW_UP:
        v = (float)(2.0 * x - 1.0);
        break;
    case BOX_AUDIO_MOD_SAW_DOWN:
        v = (float)(1.0 - 2.0 * x);
        break;
    case BOX_AUDIO_MOD_RANDOM:
        v = box_audio_mod_random(k, (uint32_t)(m - core->mods.mod));
        break;
    default:
        v = (float)box_audio_sin(x);
        break;
    }

    if (c->unipolar) {
        v = 0.5f * (v + 1.0f);
    }

done:
    return v;
}

/** Get the next frame after a frame at which the source of a modulator jumps: a step, or an
 * edge of a square, a saw or a sample and hold.
 *
 * @param core The core
 * @param m The modulator
 * @param from The frame
 * @return The frame, UINT64_MAX for none
 */
static uint64_t box_audio_mod_edge(
    const box_audio_core_t *core,
    const box_audio_mod_t *m,
    uint64_t from)
{
    const box_audio_cmd_modulator_t *c = &m->cmd;
    double unit = 1.0, speed = box_audio_mod_speed(core, m), pos, target, df;
    uint64_t result = UINT64_MAX, f;
    int32_t i;
    bool hard = c->source == BOX_AUDIO_MOD_STEPS || (c->source == BOX_AUDIO_MOD_LFO &&
        (c->wave == BOX_AUDIO_MOD_SQUARE || c->wave == BOX_AUDIO_MOD_SAW_UP ||
        c->wave == BOX_AUDIO_MOD_SAW_DOWN || c->wave == BOX_AUDIO_MOD_RANDOM));
    if (!hard || !(speed > 0)) {
        goto done;
    }

    unit = c->source == BOX_AUDIO_MOD_LFO && c->wave == BOX_AUDIO_MOD_SQUARE ? 0.5 : 1.0;
    pos = box_audio_mod_cycles(core, m, from);
    target = (box_audio_floor(pos / unit) + 1.0) * unit;
    df = (target - pos) / speed;
    if (!(df < (double)BOX_AUDIO_MOD_AHEAD)) {
        goto done;
    }

    f = from + (uint64_t)df;
    f = f > from ? f : from + 1;
    for (i = 0; i < 4 && box_audio_mod_cycles(core, m, f) < target; i ++) {
        f ++;
    }

    for (i = 0; i < 4 && f > from + 1 && box_audio_mod_cycles(core, m, f - 1) >= target; i ++) {
        f --;
    }

    result = f;
done:
    return result;
}

/** Set the coefficients of the envelope of a follower.
 *
 * @param core The core
 * @param m The modulator
 */
static void box_audio_mod_follow_coefs(
    const box_audio_core_t *core,
    box_audio_mod_t *m)
{
    double rate = (double)core->sample_rate;
    m->env_rise = (float)(1.0 - box_audio_exp2(-BOX_AUDIO_LOG2E /
        ((double)m->cmd.attack * rate)));
    m->env_fall = (float)(1.0 - box_audio_exp2(-BOX_AUDIO_LOG2E /
        ((double)m->cmd.release * rate)));
}

/** Recompute the buses the followers measure.
 *
 * @param core The core
 */
static void box_audio_mods_keys(
    box_audio_core_t *core)
{
    box_audio_mods_t *ms = &core->mods;
    int32_t i;
    ms->keys = 0;
    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        const box_audio_mod_t *m = &ms->mod[i];
        if (m->slot.on && m->cmd.source == BOX_AUDIO_MOD_FOLLOWER &&
            m->cmd.key < BOX_AUDIO_BUS_MAX)
        {
            ms->keys |= (uint64_t)1 << m->cmd.key;
        }
    }
}

/** Start a slot on a target: it fades in from 0 at a frame.
 *
 * @param core The core
 * @param s The slot
 * @param aim Its target, checked
 * @param now The frame
 */
static void box_audio_slot_start(
    const box_audio_core_t *core,
    box_audio_mod_slot_t *s,
    const box_audio_mod_aim_t *aim,
    uint64_t now)
{
    float fade = BOX_AUDIO_MOD_FADE * core->sample_rate;
    s->aim = *aim;
    s->on = true;
    s->pending = false;
    s->gain0 = 0;
    s->fade_at = now;
    s->fade_dir = 1.0f / (fade > 1 ? fade : 1.0f);
}

/** Fade a slot in or out from where its fade stands at the clock.
 *
 * @param core The core
 * @param s The slot
 * @param dir 1 to fade in, -1 to fade out
 */
static void box_audio_slot_fade(
    const box_audio_core_t *core,
    box_audio_mod_slot_t *s,
    float dir)
{
    float fade = BOX_AUDIO_MOD_FADE * core->sample_rate;
    s->gain0 = box_audio_slot_gain(s, core->clock);
    s->fade_at = core->clock;
    s->fade_dir = dir / (fade > 1 ? fade : 1.0f);
}

/** Check the target of a modulator or a map and clamp what it does not use: a bus takes a
 * volume, pan, width or send, an effect a parameter of a kind, a macro only a modulator.
 *
 * @param aim The target, its kind, param and scale clamped
 * @param macro Whether a macro is a valid target
 * @return Whether the target is valid, NONE included
 */
static bool box_audio_aim_check(
    box_audio_mod_aim_t *aim,
    bool macro)
{
    bool result;
    aim->bus_param = 0;
    if (aim->target == BOX_AUDIO_MOD_TARGET_BUS) {
        result = aim->index < BOX_AUDIO_BUS_MAX && (aim->param == BOX_AUDIO_PARAM_VOLUME ||
            aim->param == BOX_AUDIO_PARAM_PAN || aim->param == BOX_AUDIO_PARAM_WIDTH ||
            aim->param == BOX_AUDIO_PARAM_SEND || (aim->param >= BOX_AUDIO_PARAM_SEND_1 &&
            aim->param <= BOX_AUDIO_PARAM_SEND_3));
        aim->kind = 0;
        aim->scale = BOX_AUDIO_MOD_LINEAR;
        aim->bus_param = box_audio_mod_bus_param(aim->param);
    } else if (aim->target == BOX_AUDIO_MOD_TARGET_EFFECT) {
        result = aim->index < BOX_AUDIO_EFFECT_MAX && aim->param < BOX_AUDIO_EFFECT_PARAMS &&
            aim->kind > BOX_AUDIO_EFFECT_NONE && aim->kind < BOX_AUDIO_EFFECT_KINDS;
        aim->scale = aim->scale == BOX_AUDIO_MOD_OCTAVES ? BOX_AUDIO_MOD_OCTAVES :
            BOX_AUDIO_MOD_LINEAR;
    } else if (macro && aim->target == BOX_AUDIO_MOD_TARGET_MACRO) {
        result = aim->index < BOX_AUDIO_MACRO_MAX;
        aim->param = 0;
        aim->kind = 0;
        aim->scale = BOX_AUDIO_MOD_LINEAR;
    } else {
        result = aim->target == BOX_AUDIO_MOD_TARGET_NONE;
    }

    return result;
}

/** Run a command through the states of a slot. A free slot starts on a target; a target of
 * NONE fades it out; the same target, and source, takes the new settings and fades back in;
 * another target waits for the fade out.
 *
 * @param core The core
 * @param s The slot
 * @param aim The target of the command, checked
 * @param same Whether the source of the command is the one of the slot
 * @return A BOX_AUDIO_SLOT_ action for the settings of the command
 */
static int32_t box_audio_slot_command(
    const box_audio_core_t *core,
    box_audio_mod_slot_t *s,
    const box_audio_mod_aim_t *aim,
    bool same)
{
    int32_t result = BOX_AUDIO_SLOT_KEEP;
    if (!s->on) {
        result = aim->target != BOX_AUDIO_MOD_TARGET_NONE ? BOX_AUDIO_SLOT_START :
            BOX_AUDIO_SLOT_KEEP;
    } else if (aim->target == BOX_AUDIO_MOD_TARGET_NONE) {
        s->pending = false;
        if (s->fade_dir > 0) {
            box_audio_slot_fade(core, s, -1);
        }
    } else if (same && aim->target == s->aim.target && aim->index == s->aim.index &&
        aim->param == s->aim.param && aim->kind == s->aim.kind)
    {
        s->aim = *aim;
        s->pending = false;
        if (s->fade_dir < 0) {
            box_audio_slot_fade(core, s, 1);
        }

        result = BOX_AUDIO_SLOT_SAME;
    } else {
        s->pending = true;
        if (s->fade_dir > 0) {
            box_audio_slot_fade(core, s, -1);
        }

        result = BOX_AUDIO_SLOT_NEXT;
    }

    return result;
}

/** End a slot that faded out by a frame.
 *
 * @param s The slot
 * @param now The frame
 * @return Whether it ended
 */
static bool box_audio_slot_retire(
    box_audio_mod_slot_t *s,
    uint64_t now)
{
    bool result = s->on && s->fade_dir < 0 && box_audio_slot_gain(s, now) <= 0;
    if (result) {
        s->on = false;
    }

    return result;
}

/** Start a modulator on its target: it fades in from 0 at a frame, a free source from its
 * phase.
 *
 * @param core The core
 * @param slot Slot of the modulator
 * @param cmd Its settings, clamped
 * @param aim Its target, checked
 * @param now The frame
 */
static void box_audio_mod_start(
    box_audio_core_t *core,
    uint32_t slot,
    const box_audio_cmd_modulator_t *cmd,
    const box_audio_mod_aim_t *aim,
    uint64_t now)
{
    box_audio_mod_t *m = &core->mods.mod[slot];
    m->cmd = *cmd;
    box_audio_slot_start(core, &m->slot, aim, now);
    m->cycles0 = (double)cmd->phase *
        (cmd->source == BOX_AUDIO_MOD_STEPS ? (double)cmd->step_count : 1.0);
    m->cycles_at = now;
    m->env = 0;
    box_audio_mod_follow_coefs(core, m);
    core->mods.on |= (uint64_t)1 << slot;
}

/** Clamp the settings of a modulator command.
 *
 * @param cmd The command
 * @param out Receives the clamped settings
 * @param aim Receives its target
 * @return Whether the target is valid, NONE included
 */
static bool box_audio_mod_check(
    const box_audio_cmd_modulator_t *cmd,
    box_audio_cmd_modulator_t *out,
    box_audio_mod_aim_t *aim)
{
    bool result;
    float phase;
    int32_t i;
    *out = *cmd;
    *aim = (box_audio_mod_aim_t){ cmd->target, cmd->index, cmd->param, cmd->kind, cmd->scale };
    result = box_audio_aim_check(aim, true);
    out->param = aim->param;
    out->kind = aim->kind;
    out->scale = aim->scale;
    out->source = cmd->source <= BOX_AUDIO_MOD_FOLLOWER ? cmd->source : BOX_AUDIO_MOD_LFO;
    out->wave = cmd->wave <= BOX_AUDIO_MOD_RANDOM ? cmd->wave : BOX_AUDIO_MOD_SINE;
    out->unipolar = cmd->unipolar ? 1u : 0u;
    out->key = cmd->key < BOX_AUDIO_BUS_MAX ? cmd->key : BOX_AUDIO_BUS_NONE;
    out->step_count = cmd->step_count < 1 ? 1u : (cmd->step_count > BOX_AUDIO_MOD_STEP_MAX ?
        BOX_AUDIO_MOD_STEP_MAX : cmd->step_count);
    out->depth = cmd->depth == cmd->depth ? box_audio_clamp(cmd->depth,
        -BOX_AUDIO_MOD_DEPTH_MAX, BOX_AUDIO_MOD_DEPTH_MAX) : 0.0f;
    out->rate = box_audio_clamp(cmd->rate, 0, BOX_AUDIO_SYNTH_LFO_RATE_MAX);
    out->sync = box_audio_clamp(cmd->sync, 0, BOX_AUDIO_SYNTH_LFO_SYNC_MAX);
    phase = box_audio_clamp(cmd->phase, -1e6f, 1e6f);
    phase = phase - (float)box_audio_floor((double)phase);
    out->phase = phase < 1.0f ? phase : 0.0f;
    out->smooth = box_audio_clamp(cmd->smooth, 0, 1);
    out->attack = box_audio_clamp(cmd->attack, BOX_AUDIO_MOD_FOLLOW_MIN,
        BOX_AUDIO_MOD_FOLLOW_MAX);
    out->release = box_audio_clamp(cmd->release, BOX_AUDIO_MOD_FOLLOW_MIN,
        BOX_AUDIO_MOD_FOLLOW_MAX);
    for (i = 0; i < BOX_AUDIO_MOD_STEP_MAX; i ++) {
        out->steps[i] = cmd->steps[i] == cmd->steps[i] ?
            box_audio_clamp(cmd->steps[i], -1, 1) : 0.0f;
    }

    return result;
}

void box_audio_mod_command(
    box_audio_core_t *core,
    const box_audio_cmd_modulator_t *cmd)
{
    box_audio_cmd_modulator_t c;
    box_audio_mod_aim_t aim;
    box_audio_mod_t *m;
    if (cmd->slot >= BOX_AUDIO_MOD_MAX || !box_audio_mod_check(cmd, &c, &aim)) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_MODULATOR, 0);
        goto done;
    }

    m = &core->mods.mod[cmd->slot];
    switch (box_audio_slot_command(core, &m->slot, &aim, c.source == m->cmd.source)) {
    case BOX_AUDIO_SLOT_START:
        box_audio_mod_start(core, cmd->slot, &c, &aim, core->clock);
        break;
    case BOX_AUDIO_SLOT_SAME:
        if (c.sync <= 0) {
            m->cycles0 = box_audio_mod_cycles(core, m, core->clock);
            m->cycles_at = core->clock;
        }

        m->cmd = c;
        box_audio_mod_follow_coefs(core, m);
        break;
    case BOX_AUDIO_SLOT_NEXT:
        m->next = c;
        break;
    default:
        break;
    }

    box_audio_mods_keys(core);
    core->mods.dirty = true;
done:
    return;
}

void box_audio_macro_command(
    box_audio_core_t *core,
    const box_audio_cmd_macro_t *cmd)
{
    if (cmd->macro >= BOX_AUDIO_MACRO_MAX) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_MACRO, 0);
        goto done;
    }

    core->mods.macro_value[cmd->macro] = box_audio_clamp(cmd->value, 0, 1);
    core->mods.dirty = true;
done:
    return;
}

/** Get the value of the macro of a map, 0..1: the value of its commands plus what its
 * modulators added at the last update, or the one it held when it was released.
 *
 * @param ms The modulators
 * @param m The map
 * @return The value
 */
static float box_audio_map_macro(
    const box_audio_mods_t *ms,
    const box_audio_macro_map_t *m)
{
    return m->held ? m->hold : box_audio_clamp(ms->macro_value[m->cmd.macro] +
        ms->macro_add[m->cmd.macro], 0, 1);
}

/** Clamp the settings of a map command.
 *
 * @param cmd The command
 * @param out Receives the clamped settings
 * @param aim Receives its target
 * @return Whether the target is valid, NONE included
 */
static bool box_audio_map_check(
    const box_audio_cmd_macro_map_t *cmd,
    box_audio_cmd_macro_map_t *out,
    box_audio_mod_aim_t *aim)
{
    bool result;
    *out = *cmd;
    *aim = (box_audio_mod_aim_t){ cmd->target, cmd->index, cmd->param, cmd->kind, cmd->scale };
    result = box_audio_aim_check(aim, false);
    out->param = aim->param;
    out->kind = aim->kind;
    out->scale = aim->scale;
    result = result && (cmd->target == BOX_AUDIO_MOD_TARGET_NONE ||
        cmd->macro < BOX_AUDIO_MACRO_MAX);
    out->macro = cmd->macro < BOX_AUDIO_MACRO_MAX ? cmd->macro : 0;
    out->min = cmd->min == cmd->min ? box_audio_clamp(cmd->min, -BOX_AUDIO_MOD_DEPTH_MAX,
        BOX_AUDIO_MOD_DEPTH_MAX) : 0.0f;
    out->max = cmd->max == cmd->max ? box_audio_clamp(cmd->max, -BOX_AUDIO_MOD_DEPTH_MAX,
        BOX_AUDIO_MOD_DEPTH_MAX) : 0.0f;
    out->curve = cmd->curve == cmd->curve ? box_audio_clamp(cmd->curve, -1, 1) : 0.0f;

    return result;
}

void box_audio_macro_map_command(
    box_audio_core_t *core,
    const box_audio_cmd_macro_map_t *cmd)
{
    box_audio_cmd_macro_map_t c;
    box_audio_mod_aim_t aim;
    box_audio_macro_map_t *m;
    if (cmd->slot >= BOX_AUDIO_MACRO_MAP_MAX || !box_audio_map_check(cmd, &c, &aim)) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_MACRO_MAP, 0);
        goto done;
    }

    m = &core->mods.map[cmd->slot];
    switch (box_audio_slot_command(core, &m->slot, &aim, c.macro == m->cmd.macro)) {
    case BOX_AUDIO_SLOT_START:
        m->cmd = c;
        m->held = false;
        box_audio_slot_start(core, &m->slot, &aim, core->clock);
        core->mods.maps ++;
        break;
    case BOX_AUDIO_SLOT_SAME:
        m->cmd = c;
        break;
    case BOX_AUDIO_SLOT_NEXT:
        m->next = c;
        break;
    default:
        break;
    }

    if (m->slot.on && m->slot.fade_dir < 0 && !m->held) {
        m->hold = box_audio_map_macro(&core->mods, m);
        m->held = true;
    } else if (m->slot.fade_dir > 0) {
        m->held = false;
    }

    core->mods.dirty = true;
done:
    return;
}

/** Retire the modulators and maps that faded out by a frame: a pending one starts on its new
 * target, another frees its slot.
 *
 * @param core The core
 * @param now The frame
 */
static void box_audio_mods_retire(
    box_audio_core_t *core,
    uint64_t now)
{
    box_audio_mods_t *ms = &core->mods;
    box_audio_cmd_modulator_t next;
    box_audio_cmd_macro_map_t map;
    box_audio_mod_aim_t aim;
    uint32_t i;
    bool changed = false;
    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        box_audio_mod_t *m = &ms->mod[i];
        if (!box_audio_slot_retire(&m->slot, now)) {
            continue;
        }

        ms->on &= ~((uint64_t)1 << i);
        changed = true;
        if (m->slot.pending) {
            box_audio_mod_check(&m->next, &next, &aim);
            box_audio_mod_start(core, i, &next, &aim, now);
        }
    }

    if (changed) {
        box_audio_mods_keys(core);
    }

    for (i = 0; i < BOX_AUDIO_MACRO_MAP_MAX && ms->maps; i ++) {
        box_audio_macro_map_t *m = &ms->map[i];
        if (!box_audio_slot_retire(&m->slot, now)) {
            continue;
        }

        ms->maps --;
        if (m->slot.pending) {
            box_audio_map_check(&m->next, &map, &aim);
            m->cmd = map;
            m->held = false;
            box_audio_slot_start(core, &m->slot, &aim, now);
            ms->maps ++;
        }
    }
}

/** Clear what the modulators and the maps add to the parameters of an effect slot, the first
 * time an update moves it.
 *
 * @param ms The modulators
 * @param slot Slot of the effect
 */
static void box_audio_mods_effect_clear(
    box_audio_mods_t *ms,
    int32_t slot)
{
    int32_t j;
    for (j = 0; j < BOX_AUDIO_EFFECT_PARAMS; j ++) {
        ms->fx_add[slot][j] = 0;
        ms->fx_octaves[slot][j] = 0;
        ms->fx_macro[slot][j] = 0;
    }
}

/** Get what an update adds the value of a slot to: a parameter of its bus, or one of its effect
 * when the effect slot holds its kind; the first time an update moves a bus or an effect, what
 * it added to it before is cleared.
 *
 * @param core The core
 * @param aim The target of the slot, a bus or an effect
 * @param fx What the update adds to the parameters of the effects in, a row of
 * BOX_AUDIO_EFFECT_PARAMS per slot
 * @param buses The buses the update moved so far, a bit each
 * @param effects The effect slots it moved so far
 * @return The sum to add to, NULL when it moves nothing
 */
static float* box_audio_mods_aim(
    box_audio_core_t *core,
    const box_audio_mod_aim_t *aim,
    float *fx,
    uint64_t *buses,
    uint64_t *effects)
{
    box_audio_mods_t *ms = &core->mods;
    uint64_t bit = (uint64_t)1 << aim->index;
    float *result = NULL;
    int32_t j;
    if (aim->target == BOX_AUDIO_MOD_TARGET_BUS) {
        if (!(*buses & bit)) {
            for (j = 0; j < BOX_AUDIO_MOD_BUS_PARAMS; j ++) {
                ms->bus_add[aim->index][j] = 0;
            }
        }

        *buses |= bit;
        result = &ms->bus_add[aim->index][aim->bus_param];
    } else if (core->effects[aim->index].target_kind == aim->kind) {
        if (!(*effects & bit)) {
            box_audio_mods_effect_clear(ms, (int32_t)aim->index);
        }

        *effects |= bit;
        result = &fx[aim->index * BOX_AUDIO_EFFECT_PARAMS + aim->param];
    }

    return result;
}

/** Update the modulators at a frame of the run of the buses: sum what they add to each
 * parameter and macro at the frame before the next update, shape the macros into their maps,
 * and give the buses gains that ramp to it and the effects params, as points of the run.
 *
 * A bus or an effect nothing moves any more gets its own values again.
 *
 * @param core The core
 * @param t0 The frame
 * @param at Frame of the update in the run
 */
static void box_audio_mods_update(
    box_audio_core_t *core,
    uint64_t t0,
    int32_t at)
{
    box_audio_mods_t *ms = &core->mods;
    uint64_t t1, e = UINT64_MAX, f, buses = 0, effects = 0, macro_buses = 0;
    uint64_t mask, bit;
    float *add;
    int32_t i, j, frames, ramp;
    bool edge = t0 >= ms->edge;
    box_audio_mods_retire(core, t0);
    for (i = 0; i < BOX_AUDIO_MACRO_MAX; i ++) {
        ms->macro_add[i] = 0;
    }

    t1 = ((t0 + (edge ? BOX_AUDIO_MOD_EDGE : 0)) / BOX_AUDIO_MOD_CONTROL + 1) *
        BOX_AUDIO_MOD_CONTROL;
    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        if (ms->mod[i].slot.on) {
            f = box_audio_mod_edge(core, &ms->mod[i], t0);
            e = f < e ? f : e;
        }
    }

    t1 = e < t1 ? e : t1;
    f = t1 - 1;
    for (i = 0; i < BOX_AUDIO_MOD_MAX; i ++) {
        const box_audio_mod_t *m = &ms->mod[i];
        const box_audio_cmd_modulator_t *c = &m->cmd;
        float a;
        if (!m->slot.on) {
            continue;
        }

        a = box_audio_slot_gain(&m->slot, f) * c->depth * box_audio_mod_value(core, m, f);
        if (m->slot.aim.target == BOX_AUDIO_MOD_TARGET_MACRO) {
            ms->macro_add[m->slot.aim.index] += a;
        } else {
            add = box_audio_mods_aim(core, &m->slot.aim, m->slot.aim.scale ==
                BOX_AUDIO_MOD_OCTAVES ? ms->fx_octaves[0] : ms->fx_add[0], &buses, &effects);
            if (add) {
                *add += a;
            }
        }
    }

    for (i = 0; i < BOX_AUDIO_MACRO_MAP_MAX && ms->maps; i ++) {
        const box_audio_macro_map_t *m = &ms->map[i];
        const box_audio_cmd_macro_map_t *c = &m->cmd;
        float g, value;
        if (!m->slot.on) {
            continue;
        }

        g = box_audio_slot_gain(&m->slot, f);
        value = box_audio_macro_map_value(box_audio_map_macro(ms, m), c->min, c->max, c->curve,
            c->scale);
        add = box_audio_mods_aim(core, &m->slot.aim, ms->fx_macro[0], &buses, &effects);
        if (add && m->slot.aim.target == BOX_AUDIO_MOD_TARGET_BUS) {
            macro_buses |= (uint64_t)1 << m->slot.aim.index;
            *add += g * (value - box_audio_mod_bus_value(&core->buses[m->slot.aim.index],
                m->slot.aim.bus_param));
        } else if (add) {
            *add += g * (value - core->effects[m->slot.aim.index].base[m->slot.aim.param]);
        }
    }

    frames = (int32_t)(t1 - t0);
    mask = buses | ms->buses;
    for (i = 0; mask >> i; i ++) {
        box_audio_bus_point_t *point;
        bit = (uint64_t)1 << i;
        if (!(mask & bit)) {
            continue;
        }

        point = &ms->bus_point[i][ms->bus_points[i] ++];
        point->at = at;
        point->frames = (macro_buses & bit) && core->ramp_frames > frames ?
            core->ramp_frames : frames;
        point->add = (buses & bit) != 0;
        for (j = 0; j < BOX_AUDIO_MOD_BUS_PARAMS; j ++) {
            point->value[j] = ms->bus_add[i][j];
        }
    }

    ms->point_buses |= mask;
    mask = effects | ms->effects;
    for (i = 0; mask >> i; i ++) {
        box_audio_effect_t *fx = &core->effects[i];
        box_audio_effect_point_t *point;
        bit = (uint64_t)1 << i;
        if (!(mask & bit)) {
            continue;
        }

        point = &ms->fx_point[i][ms->fx_points[i] ++];
        point->at = at;
        for (j = 0; j < BOX_AUDIO_EFFECT_PARAMS; j ++) {
            float p = fx->base[j], oct;
            if (effects & bit) {
                p += ms->fx_macro[i][j];
                oct = box_audio_clamp(ms->fx_octaves[i][j], -BOX_AUDIO_MOD_OCTAVES_MAX,
                    BOX_AUDIO_MOD_OCTAVES_MAX);
                if (oct != 0 && p > 0) {
                    p = (float)((double)p * box_audio_exp2((double)oct));
                }

                p += ms->fx_add[i][j];
            }

            point->params[j] = p;
        }
    }

    ms->point_effects |= mask;
    ms->buses = buses;
    ms->effects = effects;
    ms->macro_buses = macro_buses;
    ms->next = t1;
    ms->edge = e;
    ms->dirty = false;
}

/** Let the followers of the buses no other bus feeds take a stretch of their input, which the
 * voices rendered.
 *
 * @param core The core
 * @param at First frame of the stretch in the buffers of the buses
 * @param frames Frames of the stretch
 */
static void box_audio_mods_follow_voiced(
    box_audio_core_t *core,
    int32_t at,
    int32_t frames)
{
    uint64_t mask = core->mods.keys & core->bus_voiced;
    uint32_t i;
    for (i = 0; frames > 0 && (mask >> i); i ++) {
        if ((mask >> i) & 1) {
            box_audio_mods_follow(core, i, core->buses[i].l + at, core->buses[i].r + at,
                frames);
        }
    }
}

int32_t box_audio_mods_plan(
    box_audio_core_t *core,
    int32_t at,
    int32_t frames)
{
    box_audio_mods_t *ms = &core->mods;
    uint64_t t = core->clock, end = core->clock + (uint64_t)frames;
    int32_t count = 0, followed = 0, offset;
    ms->keyed_from = 0;
    while (t < end) {
        offset = (int32_t)(t - core->clock);
        if (ms->dirty || t >= ms->next) {
            if (count == BOX_AUDIO_MOD_POINTS || (offset && (ms->keys & core->bus_fed))) {
                break;
            }

            box_audio_mods_follow_voiced(core, at + followed, offset - followed);
            followed = offset;
            box_audio_mods_update(core, t, offset);
            ms->keyed_from = offset;
            count ++;
        }

        t = (ms->on || ms->maps || ms->buses || ms->effects) && ms->next < end ? ms->next : end;
    }

    offset = (int32_t)(t - core->clock);
    box_audio_mods_follow_voiced(core, at + followed, offset - followed);

    return offset;
}

int32_t box_audio_mods_bus_next(
    const box_audio_core_t *core,
    uint32_t bus)
{
    const box_audio_mods_t *ms = &core->mods;

    return ms->bus_taken[bus] < ms->bus_points[bus] ?
        ms->bus_point[bus][ms->bus_taken[bus]].at : INT32_MAX;
}

void box_audio_mods_bus_take(
    box_audio_core_t *core,
    uint32_t bus)
{
    box_audio_mods_t *ms = &core->mods;
    const box_audio_bus_point_t *point = &ms->bus_point[bus][ms->bus_taken[bus] ++];
    box_audio_bus_gains_to(core, &core->buses[bus], point->add ? point->value : NULL,
        point->frames);
}

int32_t box_audio_mods_effect_next(
    const box_audio_core_t *core,
    uint32_t slot)
{
    const box_audio_mods_t *ms = &core->mods;

    return ms->fx_taken[slot] < ms->fx_points[slot] ?
        ms->fx_point[slot][ms->fx_taken[slot]].at : INT32_MAX;
}

void box_audio_mods_effect_take(
    box_audio_core_t *core,
    uint32_t slot)
{
    box_audio_mods_t *ms = &core->mods;
    const box_audio_effect_point_t *point = &ms->fx_point[slot][ms->fx_taken[slot] ++];
    uint64_t now = core->now;
    box_audio_copy(core->effects[slot].params, point->params,
        (int32_t)sizeof(point->params));
    core->now = core->clock + (uint64_t)point->at;
    box_audio_effect_changed(core, slot);
    core->now = now;
}

void box_audio_mods_finish(
    box_audio_core_t *core)
{
    box_audio_mods_t *ms = &core->mods;
    uint32_t i;
    for (i = 0; ms->point_buses >> i; i ++) {
        while (ms->bus_taken[i] < ms->bus_points[i]) {
            box_audio_mods_bus_take(core, i);
        }

        ms->bus_points[i] = 0;
        ms->bus_taken[i] = 0;
    }

    for (i = 0; ms->point_effects >> i; i ++) {
        while (ms->fx_taken[i] < ms->fx_points[i]) {
            box_audio_mods_effect_take(core, i);
        }

        ms->fx_points[i] = 0;
        ms->fx_taken[i] = 0;
    }

    ms->point_buses = 0;
    ms->point_effects = 0;
}

void box_audio_mods_follow(
    box_audio_core_t *core,
    uint32_t bus,
    const float *l,
    const float *r,
    int32_t frames)
{
    box_audio_mods_t *ms = &core->mods;
    int32_t i, k;
    for (k = 0; k < BOX_AUDIO_MOD_MAX; k ++) {
        box_audio_mod_t *m = &ms->mod[k];
        float env, rise, fall;
        if (!m->slot.on || m->cmd.source != BOX_AUDIO_MOD_FOLLOWER || m->cmd.key != bus) {
            continue;
        }

        env = m->env;
        rise = m->env_rise;
        fall = m->env_fall;
        for (i = 0; i < frames; i ++) {
            float a = l[i] < 0 ? -l[i] : l[i], b = r[i] < 0 ? -r[i] : r[i];
            float x = a > b ? a : b;
            env += (x > env ? rise : fall) * (x - env);
        }

        m->env = env > 1e-12f && env <= BOX_AUDIO_HUGE ? env : 0.0f;
    }
}

void box_audio_mods_changed(
    box_audio_core_t *core,
    int32_t effect,
    int32_t bus)
{
    box_audio_mods_t *ms = &core->mods;
    if (ms->on || ms->maps || (effect >= 0 && ((ms->effects >> effect) & 1)) ||
        (bus >= 0 && ((ms->buses >> bus) & 1)))
    {
        ms->dirty = true;
    }
}
