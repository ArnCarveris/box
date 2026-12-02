/**
 * @file audio/core/voice.c
 * @brief Voices of the audio core: allocation and stealing under the cap, the voice commands,
 * the expression and the low-pass of a voice, and its render into its bus.
 *
 * The expression is the ramps of the bend, the mod and the pressure of a voice, which its
 * source takes every BOX_AUDIO_EXPRESS_FRAMES frames while they move.
 *
 * The low-pass, BOX_AUDIO_PARAM_CUTOFF, is a 12 dB per octave SVF per channel after the source
 * of a voice and before its volume and pan, which a voice whose filter is open skips.
 */

#include "internal.h"

/** Set the gain targets of a voice from its volume and pan.
 *
 * @param core The core
 * @param v The voice
 */
static void box_audio_voice_gains(
    box_audio_core_t *core,
    box_audio_voice_t *v)
{
    float l, r;
    box_audio_pan(v->pan, &l, &r);
    box_audio_ramp_to(&v->left, v->volume * l, core->ramp_frames);
    box_audio_ramp_to(&v->right, v->volume * r, core->ramp_frames);
}

/** The level of a voice for the cap: the larger of its gain targets.
 *
 * @param v The voice
 * @return The level
 */
static float box_audio_voice_level(
    const box_audio_voice_t *v)
{
    return v->left.target > v->right.target ? v->left.target : v->right.target;
}

/** Share of the rate a low-pass of a voice opens to before it stops running, where the
 * response is flat through the audible band */
#define BOX_AUDIO_CUTOFF_OPEN_RATIO 0.49

/** Share of the rate a cutoff of a voice is clamped to */
#define BOX_AUDIO_CUTOFF_MAX_RATIO 0.45f

/** Open the low-pass of a voice and clear it, for a voice that starts.
 *
 * @param v The voice
 */
static void box_audio_voice_filter_reset(
    box_audio_voice_t *v)
{
    v->cutoff = 0;
    v->filtered = false;
    v->fresh = true;
    v->prime = false;
    box_audio_ramp_set(&v->lowpass, 0);
    v->lp[0] = (box_audio_svf_t){ .k = (float)BOX_AUDIO_SQRT2 };
    v->lp[1] = v->lp[0];
}

/** Move the low-pass of a voice to a cutoff of BOX_AUDIO_PARAM_CUTOFF. The log2 of its g
 * ramps linearly over BOX_AUDIO_CUTOFF_RAMP, in octaves at low cutoffs, and the stages stay
 * stable while it moves; an open target ramps to near the Nyquist and stops the filter there.
 *
 * A voice that has not rendered takes the cutoff at once. A filter that starts on a playing
 * voice starts open, with its state at the next input, so it does not click.
 *
 * @param core The core
 * @param v The voice
 * @param value Cutoff in Hz
 */
static void box_audio_voice_cutoff(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    float value)
{
    float rate = core->sample_rate, max = BOX_AUDIO_CUTOFF_MAX_RATIO * rate;
    float open = box_audio_svf_g(BOX_AUDIO_CUTOFF_OPEN_RATIO * (double)rate, rate), g;
    int32_t frames = (int32_t)(BOX_AUDIO_CUTOFF_RAMP * rate);
    bool closed = value > 0 && value < BOX_AUDIO_CUTOFF_OPEN;
    v->cutoff = 0;
    if (closed) {
        v->cutoff = value > BOX_AUDIO_CUTOFF_MIN ? value : BOX_AUDIO_CUTOFF_MIN;
        v->cutoff = v->cutoff < max ? v->cutoff : max;
    }

    g = (float)box_audio_log2(v->cutoff > 0 ? box_audio_svf_g(v->cutoff, rate) : open);
    open = (float)box_audio_log2(open);
    if (v->fresh) {
        box_audio_ramp_set(&v->lowpass, g);
        v->filtered = v->cutoff > 0;
        v->lp[0].ic1 = v->lp[0].ic2 = v->lp[1].ic1 = v->lp[1].ic2 = 0;
    } else if (!v->filtered) {
        if (v->cutoff > 0) {
            box_audio_ramp_set(&v->lowpass, open);
            v->lp[0].ic1 = v->lp[0].ic2 = v->lp[1].ic1 = v->lp[1].ic2 = 0;
            v->prime = true;
            box_audio_ramp_to(&v->lowpass, g, frames > 0 ? frames : 1);
            v->filtered = true;
        }
    } else {
        box_audio_ramp_to(&v->lowpass, g, frames > 0 ? frames : 1);
    }

    box_audio_svf_coefs(&v->lp[0], (float)box_audio_exp2(v->lowpass.value));
    v->lp[1].a1 = v->lp[0].a1;
    v->lp[1].a2 = v->lp[0].a2;
    v->lp[1].a3 = v->lp[0].a3;
}

/** Run the low-pass of a voice over a block of its source in core->src_l and src_r, in
 * place, and stop it once it opened.
 *
 * @param core The core
 * @param v The voice, whose filter runs
 * @param stereo Whether the source rendered both channels
 * @param frames Frames of the block
 */
static void box_audio_voice_filter(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    bool stereo,
    int32_t frames)
{
    box_audio_svf_t a = v->lp[0], b = v->lp[1];
    float *l = core->src_l, *r = core->src_r;
    bool open = !(v->cutoff > 0);
    int32_t i;
    if (v->prime && frames > 0) {
        a.ic2 = l[0];
        b.ic2 = stereo ? r[0] : l[0];
        v->prime = false;
    }

    for (i = 0; i < frames && v->filtered; i ++) {
        if (v->lowpass.left > 0) {
            float octaves = box_audio_ramp_next(&v->lowpass);
            if (v->lowpass.left % BOX_AUDIO_MODULATION_CONTROL == 0) {
                box_audio_svf_coefs(&a, (float)box_audio_exp2(octaves));
                b.a1 = a.a1;
                b.a2 = a.a2;
                b.a3 = a.a3;
            }

            v->filtered = !open || v->lowpass.left > 0;
        }

        l[i] = box_audio_svf_next(&a, BOX_AUDIO_SYNTH_LOWPASS, l[i]);
        if (stereo) {
            r[i] = box_audio_svf_next(&b, BOX_AUDIO_SYNTH_LOWPASS, r[i]);
        }
    }

    if (!stereo) {
        b.ic1 = a.ic1;
        b.ic2 = a.ic2;
    }

    v->lp[0] = a;
    v->lp[1] = b;
}

/** Give the expression of a voice to its source: the factor of the bend, the mod and the
 * pressure at the values of its ramps.
 *
 * @param core The core
 * @param v The voice
 */
static void box_audio_voice_express(
    box_audio_core_t *core,
    box_audio_voice_t *v)
{
    double bend = v->bend.value != 0 ?
        box_audio_exp2((double)v->bend.value * (1.0 / 12)) : 1.0;
    box_audio_source_express(core, &v->source, bend, v->mod.value, v->pressure.value);
}

/** Reset the expression of a voice to its defaults: no bend, mod 1, no pressure.
 *
 * @param core The core
 * @param v The voice
 * @param apply Whether the source takes it, for a voice whose expression may have moved
 */
static void box_audio_voice_express_reset(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    bool apply)
{
    bool moved = v->bend.value != 0 || v->mod.value != 1 || v->pressure.value != 0;
    box_audio_ramp_set(&v->bend, 0);
    box_audio_ramp_set(&v->mod, 1);
    box_audio_ramp_set(&v->pressure, 0);
    v->expressive = false;
    if (apply && moved) {
        box_audio_voice_express(core, v);
    }
}

/** Advance the ramps of the expression of a voice by a number of frames and give their
 * values to its source; once none runs the voice renders in one piece again.
 *
 * @param core The core
 * @param v The voice
 * @param frames The frames
 */
static void box_audio_voice_express_next(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    int32_t frames)
{
    box_audio_ramp_t *ramps[3] = { &v->bend, &v->mod, &v->pressure };
    int32_t k;
    for (k = 0; k < 3; k ++) {
        box_audio_ramp_t *r = ramps[k];
        if (r->left > frames) {
            r->left -= frames;
            r->value += r->step * (float)frames;
        } else if (r->left > 0) {
            r->left = 0;
            r->value = r->target;
        }
    }

    box_audio_voice_express(core, v);
    v->expressive = v->bend.left > 0 || v->mod.left > 0 || v->pressure.left > 0;
}

/** Move a parameter of the expression of a voice to a value over a number of frames, from
 * where its ramp stands. A ramp of 0 frames jumps, and the source takes it at once.
 *
 * @param core The core
 * @param v The voice
 * @param param BOX_AUDIO_PARAM_BEND, BOX_AUDIO_PARAM_MOD or BOX_AUDIO_PARAM_PRESSURE
 * @param value The value, clamped
 * @param frames Frames of the ramp
 */
static void box_audio_voice_ramp(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    uint32_t param,
    float value,
    uint32_t frames)
{
    box_audio_ramp_t *r = param == BOX_AUDIO_PARAM_BEND ? &v->bend :
        (param == BOX_AUDIO_PARAM_MOD ? &v->mod : &v->pressure);
    int32_t n = frames < (uint32_t)INT32_MAX ? (int32_t)frames : INT32_MAX;
    float lo = param == BOX_AUDIO_PARAM_BEND ? -BOX_AUDIO_BEND_MAX : 0.0f;
    float hi = param == BOX_AUDIO_PARAM_BEND ? BOX_AUDIO_BEND_MAX : 1.0f;
    if (value != value) {
        value = param == BOX_AUDIO_PARAM_MOD ? 1.0f : 0.0f;
    }

    value = value < lo ? lo : (value > hi ? hi : value);
    if (n > 0) {
        box_audio_ramp_to(r, value, n);
    } else {
        box_audio_ramp_set(r, value);
    }

    box_audio_voice_express(core, v);
    v->expressive = v->bend.left > 0 || v->mod.left > 0 || v->pressure.left > 0;
}

/** End a voice: report it, then free its slot and give back its source, so the end comes
 * before the SOUND_FREE it can cause.
 *
 * @param core The core
 * @param slot Slot of the voice
 */
static void box_audio_voice_end(
    box_audio_core_t *core,
    int32_t slot)
{
    if (core->voice_state[slot] == BOX_AUDIO_VOICE_PLAYING) {
        core->playing --;
    }

    box_audio_core_event(core, BOX_AUDIO_EVENT_VOICE_END, core->voice_handle[slot], 0);
    box_audio_source_end(core, &core->voices[slot].source);
    core->voice_state[slot] = BOX_AUDIO_VOICE_FREE;
}

/** Fade a voice out over a number of frames, after which it ends.
 *
 * @param core The core
 * @param slot Slot of the voice
 * @param frames Frames of the fade
 */
static void box_audio_voice_fade(
    box_audio_core_t *core,
    int32_t slot,
    int32_t frames)
{
    box_audio_voice_t *v = &core->voices[slot];
    if (core->voice_state[slot] == BOX_AUDIO_VOICE_PLAYING) {
        core->playing --;
    }

    core->voice_state[slot] = BOX_AUDIO_VOICE_STOPPING;
    box_audio_ramp_to(&v->left, 0, frames);
    box_audio_ramp_to(&v->right, 0, frames);
}

/** Find the playing voice of a handle.
 *
 * @param core The core
 * @param handle The handle
 * @return The slot of the voice, -1 when none plays with the handle and for handle 0, which
 *     orphaned voices have
 */
static int32_t box_audio_voice_find(
    const box_audio_core_t *core,
    uint32_t handle)
{
    int32_t result = -1, i;
    for (i = 0; i < BOX_AUDIO_VOICE_SLOTS && handle && result < 0; i ++) {
        if (core->voice_handle[i] == handle &&
            core->voice_state[i] == BOX_AUDIO_VOICE_PLAYING)
        {
            result = i;
        }
    }

    return result;
}

/** The level of a voice to pick a victim by: the gain it fades from for a fading voice, the
 * larger of its gain targets for a playing one.
 *
 * @param core The core
 * @param slot Slot of the voice
 * @return The level
 */
static float box_audio_voice_victim_level(
    const box_audio_core_t *core,
    int32_t slot)
{
    const box_audio_voice_t *v = &core->voices[slot];

    return core->voice_state[slot] == BOX_AUDIO_VOICE_STOPPING ?
        (v->left.value > v->right.value ? v->left.value : v->right.value) :
        box_audio_voice_level(v);
}

/** Whether a voice can give up what a play needs: any voice for a slot, a synth voice with
 * parts for parts, and of a playing voice only one of at most the priority of the play.
 *
 * @param core The core
 * @param slot Slot of the voice
 * @param parts Whether the play needs synth parts
 * @param priority Priority of the play
 * @return Whether it can be the victim
 */
static bool box_audio_voice_victim_fits(
    const box_audio_core_t *core,
    int32_t slot,
    bool parts,
    uint32_t priority)
{
    const box_audio_voice_t *v = &core->voices[slot];

    return (core->voice_state[slot] != BOX_AUDIO_VOICE_PLAYING || v->priority <= priority) &&
        (!parts || (v->source.kind == BOX_AUDIO_SOURCE_SYNTH &&
            v->source.data.synth->layers > 0));
}

/** Pick the voice to take from for a new play: the quietest voice of a state, the first of
 * equals, of the playing voices only those of at most the priority of the play. Every steal,
 * of a slot, of the cap or of synth parts, picks here.
 *
 * @param core The core
 * @param state BOX_AUDIO_VOICE_PLAYING or BOX_AUDIO_VOICE_STOPPING
 * @param parts Whether only synth voices that hold parts qualify
 * @param priority Priority of the play
 * @return The slot of the voice, -1 when none qualifies
 */
static int32_t box_audio_voice_victim(
    const box_audio_core_t *core,
    int32_t state,
    bool parts,
    uint32_t priority)
{
    int32_t quietest = -1, i;
    for (i = 0; i < BOX_AUDIO_VOICE_SLOTS; i ++) {
        if (core->voice_state[i] == state &&
            box_audio_voice_victim_fits(core, i, parts, priority) && (quietest < 0 ||
            box_audio_voice_victim_level(core, i) < box_audio_voice_victim_level(core, quietest)))
        {
            quietest = i;
        }
    }

    return quietest;
}

/** Report the steal of a playing voice.
 *
 * @param core The core
 * @param slot Slot of the voice
 */
static void box_audio_voice_stolen(
    box_audio_core_t *core,
    int32_t slot)
{
    core->steals ++;
    box_audio_core_event(core, BOX_AUDIO_EVENT_VOICE_STOLEN, core->voice_handle[slot],
        core->steals);
}

/** Steal the playing voice with the lowest level of at most a priority, the first of equals,
 * with a short fade.
 *
 * @param core The core
 * @param priority Priority of the play
 */
static void box_audio_voice_steal(
    box_audio_core_t *core,
    uint32_t priority)
{
    int32_t quietest = box_audio_voice_victim(core, BOX_AUDIO_VOICE_PLAYING, false, priority);
    if (quietest >= 0) {
        box_audio_voice_stolen(core, quietest);
        box_audio_voice_fade(core, quietest, core->steal_frames);
    }
}

/** Get a free voice slot; when every slot is taken, end the quietest fading voice.
 *
 * @param core The core
 * @return The slot, -1 when none is free and none fades
 */
static int32_t box_audio_voice_slot(
    box_audio_core_t *core)
{
    int32_t result = -1, i;
    for (i = 0; i < BOX_AUDIO_VOICE_SLOTS && result < 0; i ++) {
        if (core->voice_state[i] == BOX_AUDIO_VOICE_FREE) {
            result = i;
        }
    }

    if (result < 0) {
        result = box_audio_voice_victim(core, BOX_AUDIO_VOICE_STOPPING, false, 0);
        if (result >= 0) {
            box_audio_voice_end(core, result);
        }
    }

    return result;
}

/** Whether a new play finds a voice slot: a free one, a fading one to end, or one the cap
 * steal makes fade.
 *
 * @param core The core
 * @return Whether box_audio_voice_slot finds one after the steal of the cap
 */
static bool box_audio_voice_slot_fits(
    const box_audio_core_t *core)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < BOX_AUDIO_VOICE_SLOTS && !result; i ++) {
        result = core->voice_state[i] != BOX_AUDIO_VOICE_PLAYING ||
            core->playing >= BOX_AUDIO_VOICE_MAX;
    }

    return result;
}

/** Whether the parts of the synth voices, free and held by voices that a play of a priority
 * can take from, hold the layers of a synth sound.
 *
 * @param core The core
 * @param sound Id of a ready synth sound
 * @param priority Priority of the play, BOX_AUDIO_PRIORITY_MAX for every voice
 * @return Whether box_audio_voice_reclaim frees enough
 */
static bool box_audio_voice_reclaim_fits(
    const box_audio_core_t *core,
    uint32_t sound,
    uint32_t priority)
{
    int32_t parts = core->synth_free_count, i;
    for (i = 0; i < BOX_AUDIO_VOICE_SLOTS; i ++) {
        const box_audio_voice_t *v = &core->voices[i];
        if (core->voice_state[i] != BOX_AUDIO_VOICE_FREE &&
            v->source.kind == BOX_AUDIO_SOURCE_SYNTH &&
            (core->voice_state[i] != BOX_AUDIO_VOICE_PLAYING || v->priority <= priority))
        {
            parts += v->source.data.synth->layers;
        }
    }

    return box_audio_synth_parts(core, sound) <= parts;
}

/** End synth voices until the free parts hold the layers of a synth sound: the quietest fading
 * ones first, then the quietest playing ones of at most a priority, which report a steal.
 *
 * @param core The core
 * @param sound Id of a ready synth sound, which box_audio_voice_reclaim_fits found
 * @param priority Priority of the play
 */
static void box_audio_voice_reclaim(
    box_audio_core_t *core,
    uint32_t sound,
    uint32_t priority)
{
    int32_t need = box_audio_synth_parts(core, sound);
    while (core->synth_free_count < need) {
        int32_t v = box_audio_voice_victim(core, BOX_AUDIO_VOICE_STOPPING, true, 0);
        if (v < 0) {
            v = box_audio_voice_victim(core, BOX_AUDIO_VOICE_PLAYING, true, priority);
            if (v < 0) {
                break;
            }

            box_audio_voice_stolen(core, v);
        }

        box_audio_voice_end(core, v);
    }
}

/** Clamp the priority of a command.
 *
 * @param priority The priority of the command
 * @return The priority, at most BOX_AUDIO_PRIORITY_MAX
 */
static uint32_t box_audio_priority(
    uint32_t priority)
{
    return priority < BOX_AUDIO_PRIORITY_MAX ? priority : BOX_AUDIO_PRIORITY_MAX;
}

/** Refuse a new voice because every playing voice ranks higher: count it and report the end
 * of its handle, so the sender forgets it.
 *
 * @param core The core
 * @param handle Handle of the voice
 */
static void box_audio_voice_refuse(
    box_audio_core_t *core,
    uint32_t handle)
{
    core->refused ++;
    box_audio_core_event(core, BOX_AUDIO_EVENT_VOICE_END, handle, core->refused);
}

/** Whether a play of a priority finds a voice under the cap: one plays below it, or the
 * steal of the cap finds a voice of at most the priority.
 *
 * @param core The core
 * @param priority Priority of the play
 * @return Whether the play is not refused
 */
static bool box_audio_voice_priority_fits(
    box_audio_core_t *core,
    uint32_t priority)
{
    return core->playing < BOX_AUDIO_VOICE_MAX ||
        box_audio_voice_victim(core, BOX_AUDIO_VOICE_PLAYING, false, priority) >= 0;
}

void box_audio_cmd_play(
    box_audio_core_t *core,
    const box_audio_cmd_play_t *cmd)
{
    box_audio_voice_t *v;
    uint32_t priority = box_audio_priority(cmd->priority);
    int32_t slot;
    bool synth;
    if (cmd->sound >= BOX_AUDIO_SOUND_MAX || cmd->bus >= BOX_AUDIO_BUS_MAX ||
        core->sounds[cmd->sound].state != BOX_AUDIO_SOUND_READY)
    {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_PLAY, 0);
        goto done;
    }

    synth = core->sounds[cmd->sound].synth != 0;
    if (!box_audio_voice_slot_fits(core) || (synth && (!box_audio_synth_strings_fit(core,
        cmd->sound) || !box_audio_voice_reclaim_fits(core, cmd->sound,
            BOX_AUDIO_PRIORITY_MAX))))
    {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_PLAY, 0);
        goto done;
    }

    if (!box_audio_voice_priority_fits(core, priority) ||
        (synth && !box_audio_voice_reclaim_fits(core, cmd->sound, priority)))
    {
        box_audio_voice_refuse(core, cmd->voice);
        goto done;
    }

    if (synth) {
        box_audio_voice_reclaim(core, cmd->sound, priority);
    }

    if (core->playing >= BOX_AUDIO_VOICE_MAX) {
        box_audio_voice_steal(core, priority);
    }

    slot = box_audio_voice_slot(core);
    if (slot < 0 || (synth && !box_audio_synth_fits(core, cmd->sound))) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_PLAY, 0);
        goto done;
    }

    v = &core->voices[slot];
    core->voice_state[slot] = BOX_AUDIO_VOICE_PLAYING;
    core->voice_handle[slot] = cmd->voice;
    v->bus = cmd->bus;
    v->volume = box_audio_clamp(cmd->volume, 0, BOX_AUDIO_VOLUME_MAX);
    v->pan = box_audio_clamp(cmd->pan, -1, 1);
    v->pitch = box_audio_clamp(cmd->pitch, BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX);
    v->priority = priority;
    box_audio_ramp_set(&v->left, 0);
    box_audio_ramp_set(&v->right, 0);
    box_audio_voice_express_reset(core, v, false);
    box_audio_voice_filter_reset(v);
    box_audio_voice_gains(core, v);
    if (core->sounds[cmd->sound].synth) {
        box_audio_ramp_set(&v->left, v->left.target);
        box_audio_ramp_set(&v->right, v->right.target);
        box_audio_source_synth(core, &v->source, &core->synth_sources[slot], cmd->sound,
            v->pitch, box_audio_clamp(cmd->velocity, 0, 1), cmd->beat, cmd->tempo,
            (cmd->flags & BOX_AUDIO_PLAY_LOOP) != 0,
            (cmd->flags & BOX_AUDIO_PLAY_GATE) != 0);
    } else {
        if (cmd->flags & BOX_AUDIO_PLAY_ATTACK) {
            box_audio_ramp_set(&v->left, v->left.target);
            box_audio_ramp_set(&v->right, v->right.target);
        }

        box_audio_source_sample(core, &v->source, cmd->sound, v->pitch,
            (cmd->flags & BOX_AUDIO_PLAY_LOOP) != 0);
    }

    core->playing ++;

done:
    return;
}

void box_audio_cmd_legato(
    box_audio_core_t *core,
    const box_audio_cmd_legato_t *cmd)
{
    box_audio_cmd_play_t play = {
        .voice = cmd->voice, .sound = cmd->sound, .bus = cmd->bus, .volume = cmd->volume,
        .pan = cmd->pan, .pitch = cmd->pitch, .flags = cmd->flags,
        .priority = cmd->priority, .velocity = cmd->velocity, .beat = cmd->beat,
        .tempo = cmd->tempo };
    int32_t slot = box_audio_voice_find(core, cmd->from);
    box_audio_voice_t *v = slot >= 0 ? &core->voices[slot] : NULL;
    float pitch = box_audio_clamp(cmd->pitch, BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX);
    bool ready = cmd->sound < BOX_AUDIO_SOUND_MAX && cmd->bus < BOX_AUDIO_BUS_MAX &&
        core->sounds[cmd->sound].state == BOX_AUDIO_SOUND_READY;
    bool synth = ready && v && v->source.kind == BOX_AUDIO_SOURCE_SYNTH &&
        core->sounds[cmd->sound].synth;
    if (!ready) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_LEGATO, 0);
        if (v) {
            core->voice_handle[slot] = cmd->voice;
        }
    } else if (synth && box_audio_synth_legato(core, v->source.data.synth, cmd->sound, pitch)) {
        core->voice_handle[slot] = cmd->voice;
        v->bus = cmd->bus;
        v->volume = box_audio_clamp(cmd->volume, 0, BOX_AUDIO_VOLUME_MAX);
        v->pan = box_audio_clamp(cmd->pan, -1, 1);
        v->pitch = pitch;
        v->priority = box_audio_priority(cmd->priority);
        box_audio_voice_gains(core, v);
        box_audio_synth_gate(v->source.data.synth, (cmd->flags & BOX_AUDIO_PLAY_GATE) != 0);
        box_audio_voice_express_reset(core, v, true);
    } else {
        if (v && v->source.kind == BOX_AUDIO_SOURCE_SYNTH) {
            v->source.data.synth->loop = false;
        } else if (v) {
            box_audio_voice_fade(core, slot, core->ramp_frames);
        }

        if (v) {
            core->voice_handle[slot] = 0;
        }

        box_audio_cmd_play(core, &play);
    }
}

void box_audio_cmd_voice_release(
    box_audio_core_t *core,
    const box_audio_cmd_voice_release_t *cmd)
{
    int32_t slot = box_audio_voice_find(core, cmd->voice);
    float fade;
    if (slot < 0) {
        goto done;
    }

    if (core->voices[slot].source.kind == BOX_AUDIO_SOURCE_SYNTH) {
        box_audio_synth_release(core->voices[slot].source.data.synth);
    } else {
        fade = box_audio_clamp(cmd->fade, BOX_AUDIO_RELEASE_FADE_MIN,
            BOX_AUDIO_RELEASE_FADE_MAX);
        box_audio_voice_fade(core, slot, (int32_t)(fade * core->sample_rate + 0.5f));
    }

done:
    return;
}

void box_audio_cmd_stream(
    box_audio_core_t *core,
    const box_audio_cmd_stream_t *cmd)
{
    box_audio_voice_t *v;
    box_audio_stream_t *s;
    uint32_t priority = box_audio_priority(cmd->priority);
    int32_t slot, i;
    if (cmd->stream >= BOX_AUDIO_STREAM_MAX || cmd->bus >= BOX_AUDIO_BUS_MAX ||
        (cmd->channels != 1 && cmd->channels != 2) || core->streams[cmd->stream].open)
    {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_STREAM, 0);
        goto done;
    }

    if (!box_audio_voice_priority_fits(core, priority)) {
        box_audio_voice_refuse(core, cmd->voice);
        goto done;
    }

    if (core->playing >= BOX_AUDIO_VOICE_MAX) {
        box_audio_voice_steal(core, priority);
    }

    slot = box_audio_voice_slot(core);
    if (slot < 0) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_STREAM, 0);
        goto done;
    }

    s = &core->streams[cmd->stream];
    for (i = 0; i < BOX_AUDIO_STREAM_CHUNKS; i ++) {
        s->chunks[i].data = NULL;
        s->chunks[i].frames = 0;
    }

    s->head = 0;
    s->count = 0;
    s->at = 0;
    s->avail = 0;
    s->channels = (int32_t)cmd->channels;
    s->rate = cmd->sample_rate > 0 && cmd->sample_rate < 1e7f ?
        (double)cmd->sample_rate / (double)core->sample_rate : 1.0;
    s->voice = cmd->voice;
    s->open = true;
    s->last = false;
    s->ended = false;
    s->consumed = 0;
    s->underruns = 0;
    s->starved = false;

    v = &core->voices[slot];
    core->voice_state[slot] = BOX_AUDIO_VOICE_PLAYING;
    core->voice_handle[slot] = cmd->voice;
    v->bus = cmd->bus;
    v->volume = box_audio_clamp(cmd->volume, 0, BOX_AUDIO_VOLUME_MAX);
    v->pan = 0;
    v->pitch = 1;
    v->priority = priority;
    box_audio_ramp_set(&v->left, 0);
    box_audio_ramp_set(&v->right, 0);
    box_audio_voice_express_reset(core, v, false);
    box_audio_voice_filter_reset(v);
    box_audio_voice_gains(core, v);
    box_audio_source_stream(core, &v->source, cmd->stream);
    core->playing ++;

done:
    return;
}

void box_audio_cmd_voice_ramp(
    box_audio_core_t *core,
    const box_audio_cmd_ramp_t *cmd)
{
    int32_t slot = box_audio_voice_find(core, cmd->voice);
    if (slot < 0) {
        goto done;
    }

    if (cmd->param == BOX_AUDIO_PARAM_BEND || cmd->param == BOX_AUDIO_PARAM_MOD ||
        cmd->param == BOX_AUDIO_PARAM_PRESSURE)
    {
        box_audio_voice_ramp(core, &core->voices[slot], cmd->param, cmd->value, cmd->frames);
    } else {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_VOICE_RAMP, 0);
    }

done:
    return;
}

void box_audio_cmd_voice_set(
    box_audio_core_t *core,
    const box_audio_cmd_set_t *cmd)
{
    int32_t slot = box_audio_voice_find(core, cmd->target);
    box_audio_voice_t *v;
    float value = cmd->value;
    if (slot < 0) {
        goto done;
    }

    v = &core->voices[slot];

    if (cmd->param == BOX_AUDIO_PARAM_VOLUME) {
        v->volume = box_audio_clamp(value, 0, BOX_AUDIO_VOLUME_MAX);
        box_audio_voice_gains(core, v);
    } else if (cmd->param == BOX_AUDIO_PARAM_PAN) {
        v->pan = box_audio_clamp(value, -1, 1);
        box_audio_voice_gains(core, v);
    } else if (cmd->param == BOX_AUDIO_PARAM_PITCH) {
        v->pitch = box_audio_clamp(value, BOX_AUDIO_PITCH_MIN, BOX_AUDIO_PITCH_MAX);
        box_audio_source_pitch(&v->source, v->pitch);
    } else if (cmd->param == BOX_AUDIO_PARAM_BEND || cmd->param == BOX_AUDIO_PARAM_MOD ||
        cmd->param == BOX_AUDIO_PARAM_PRESSURE)
    {
        box_audio_voice_ramp(core, v, cmd->param, value, 0);
    } else if (cmd->param == BOX_AUDIO_PARAM_BUS && value >= 0 && value < BOX_AUDIO_BUS_MAX) {
        v->bus = (uint32_t)value;
    } else if (cmd->param == BOX_AUDIO_PARAM_POSITION) {
        box_audio_source_seek(core, &v->source, value);
    } else if (cmd->param == BOX_AUDIO_PARAM_CUTOFF) {
        box_audio_voice_cutoff(core, v, value);
    } else {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_VOICE_SET, 0);
    }

done:
    return;
}

void box_audio_cmd_stop(
    box_audio_core_t *core,
    const box_audio_cmd_stop_t *cmd)
{
    int32_t slot = box_audio_voice_find(core, cmd->voice);
    if (slot >= 0) {
        box_audio_voice_fade(core, slot, core->ramp_frames);
    }
}

/** Render frames of the source of a voice into its bus from a frame of the block, through
 * its low-pass when that runs.
 *
 * @param core The core
 * @param v The voice
 * @param b The bus
 * @param active Whether the bus is active, else the frames only advance the gains
 * @param at First frame of the block
 * @param frames Frames to render
 * @return Frames the source rendered
 */
static int32_t box_audio_voice_mix(
    box_audio_core_t *core,
    box_audio_voice_t *v,
    box_audio_bus_t *b,
    bool active,
    int32_t at,
    int32_t frames)
{
    bool stereo;
    int32_t result = box_audio_source_render(core, &v->source, frames, &stereo);
    const float *sl = core->src_l, *sr = stereo ? core->src_r : core->src_l;
    if (v->filtered) {
        box_audio_voice_filter(core, v, stereo, frames);
    }

    if (active) {
        box_audio_ramp_mix(&v->left, b->l + at, sl, frames);
        box_audio_ramp_mix(&v->right, b->r + at, sr, frames);
    } else {
        box_audio_ramp_skip(&v->left, frames);
        box_audio_ramp_skip(&v->right, frames);
    }

    return result;
}

/** Render a block of a voice into its bus, and end it when its source ends or its fade does.
 * While a ramp of its expression runs, the source renders in pieces of
 * BOX_AUDIO_EXPRESS_FRAMES and takes the values of the ramps after each.
 *
 * @param core The core
 * @param slot Slot of the voice
 * @param frames Frames of the block
 */
static void box_audio_voice_render(
    box_audio_core_t *core,
    int32_t slot,
    int32_t frames)
{
    box_audio_voice_t *v = &core->voices[slot];
    bool active = v->bus < BOX_AUDIO_BUS_MAX && core->bus_active[v->bus];
    box_audio_bus_t *b = &core->buses[active ? v->bus : 0];
    int32_t done, at, n, k;
    v->fresh = false;
    if (!v->expressive) {
        done = box_audio_voice_mix(core, v, b, active, 0, frames);
    } else {
        for (at = 0, done = 0; at < frames; at += n) {
            n = frames - at < BOX_AUDIO_EXPRESS_FRAMES ? frames - at : BOX_AUDIO_EXPRESS_FRAMES;
            k = box_audio_voice_mix(core, v, b, active, at, n);
            done += k;
            if (v->expressive) {
                box_audio_voice_express_next(core, v, n);
            }

            if (k < n) {
                break;
            }
        }
    }

    if (done < frames || (core->voice_state[slot] == BOX_AUDIO_VOICE_STOPPING &&
        v->left.left == 0 && v->right.left == 0 && v->left.value == 0 && v->right.value == 0))
    {
        box_audio_voice_end(core, slot);
    }
}

void box_audio_voices_render(
    box_audio_core_t *core,
    int32_t frames)
{
    int32_t k;
    for (k = 0; k < BOX_AUDIO_VOICE_SLOTS; k ++) {
        if (core->voice_state[k] != BOX_AUDIO_VOICE_FREE) {
            box_audio_voice_render(core, k, frames);
        }
    }
}
