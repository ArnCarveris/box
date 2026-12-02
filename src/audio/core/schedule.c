/**
 * @file audio/core/schedule.c
 * @brief The schedule of the core: the commands that take effect on a frame of the clock still
 * to come, in a binary heap of their frames whose entries point into a pool of the commands.
 *
 * A stop that applies now cancels the commands of its voice handle lazily: the handle keeps the
 * arrival count of the stop, and a command of the handle that arrived before it is dropped once
 * it leaves the heap. The handles are an open addressed table that counts their commands.
 */

#include "internal.h"

/** Size and voice of a type of command that takes effect on a frame */
typedef struct box_audio_timed_type_t {
    int32_t size;   /**< Bytes of the command, 0 for a type that does not wait in the schedule */
    int32_t voice;  /**< Offset of the voice handle it addresses, 0 when it addresses none */
} box_audio_timed_type_t;

/** The types of command that take effect on a frame, by type */
static const box_audio_timed_type_t box_audio_timed_types[BOX_AUDIO_CMD_MACRO + 1] = {
    [BOX_AUDIO_CMD_PLAY] = { (int32_t)sizeof(box_audio_cmd_play_t),
        (int32_t)offsetof(box_audio_cmd_play_t, voice) },
    [BOX_AUDIO_CMD_STOP] = { (int32_t)sizeof(box_audio_cmd_stop_t),
        (int32_t)offsetof(box_audio_cmd_stop_t, voice) },
    [BOX_AUDIO_CMD_VOICE_SET] = { (int32_t)sizeof(box_audio_cmd_set_t),
        (int32_t)offsetof(box_audio_cmd_set_t, target) },
    [BOX_AUDIO_CMD_BUS_SET] = { (int32_t)sizeof(box_audio_cmd_set_t), 0 },
    [BOX_AUDIO_CMD_RELEASE] = { (int32_t)sizeof(box_audio_cmd_voice_release_t),
        (int32_t)offsetof(box_audio_cmd_voice_release_t, voice) },
    [BOX_AUDIO_CMD_LEGATO] = { (int32_t)sizeof(box_audio_cmd_legato_t),
        (int32_t)offsetof(box_audio_cmd_legato_t, voice) },
    [BOX_AUDIO_CMD_EFFECT_PARAMS] = { (int32_t)sizeof(box_audio_cmd_effect_params_t), 0 },
    [BOX_AUDIO_CMD_VOICE_RAMP] = { (int32_t)sizeof(box_audio_cmd_ramp_t),
        (int32_t)offsetof(box_audio_cmd_ramp_t, voice) },
    [BOX_AUDIO_CMD_BEAT] = { (int32_t)sizeof(box_audio_cmd_beat_t), 0 },
    [BOX_AUDIO_CMD_MACRO] = { (int32_t)sizeof(box_audio_cmd_macro_t), 0 }
};

int32_t box_audio_timed_size(
    uint16_t type)
{
    return type <= BOX_AUDIO_CMD_MACRO ? box_audio_timed_types[type].size : 0;
}

/** Whether a command addresses a voice handle, and which.
 *
 * @param cmd The command
 * @param voice Receives the handle
 * @return Whether it addresses one
 */
static bool box_audio_timed_voice(
    const box_audio_timed_cmd_t *cmd,
    uint32_t *voice)
{
    int32_t at = box_audio_timed_types[cmd->header.type].voice;
    if (at) {
        box_audio_copy(voice, (const uint8_t*)cmd + at, (int32_t)sizeof(*voice));
    }

    return at != 0;
}

/** Slot of a voice handle in the table of the handles of the schedule.
 *
 * @param core The core
 * @param voice The handle
 * @return Its slot, or the empty slot it would take
 */
static int32_t box_audio_schedule_slot(
    const box_audio_core_t *core,
    uint32_t voice)
{
    const int32_t mask = BOX_AUDIO_SCHEDULE_KEYS - 1;
    int32_t at = (int32_t)((voice * 2654435761u) >> 19) & mask;
    while (core->schedule_keys[at].total && core->schedule_keys[at].voice != voice) {
        at = (at + 1) & mask;
    }

    return at;
}

/** Take a command of a voice handle out of the table of handles, and the handle out of it with
 * its last command, moving the handles after it back into the hole.
 *
 * @param core The core
 * @param at Slot of the handle
 */
static void box_audio_schedule_unkey(
    box_audio_core_t *core,
    int32_t at)
{
    const int32_t mask = BOX_AUDIO_SCHEDULE_KEYS - 1;
    box_audio_schedule_key_t *keys = core->schedule_keys;
    int32_t next = at, home;
    if (-- keys[at].total > 0) {
        goto done;
    }

    for (;;) {
        next = (next + 1) & mask;
        if (!keys[next].total) {
            break;
        }

        home = (int32_t)((keys[next].voice * 2654435761u) >> 19) & mask;
        if (((next - home) & mask) >= ((next - at) & mask)) {
            keys[at] = keys[next];
            at = next;
        }
    }

    keys[at] = (box_audio_schedule_key_t){0};

done:
    return;
}

/** Whether a command of the heap is cancelled: one of a voice handle that arrived before the
 * last stop of the handle that applied at once.
 *
 * @param core The core
 * @param e The entry of the command
 * @param key Receives the slot of its handle, -1 when it addresses none
 * @return Whether it is cancelled
 */
static bool box_audio_schedule_dead(
    const box_audio_core_t *core,
    const box_audio_scheduled_t *e,
    int32_t *key)
{
    uint32_t voice;
    bool result = false;
    *key = -1;
    if (box_audio_timed_voice(&core->schedule_cmds[e->slot], &voice)) {
        *key = box_audio_schedule_slot(core, voice);
        result = e->order < core->schedule_keys[*key].cancel;
    }

    return result;
}

/** Rank of a command among the commands of its frame: the ramps after the others, so a ramp
 * at the frame of a play applies to the voice it starts, and the releases last.
 *
 * @param type The type of the command
 * @return The rank, lower first
 */
static int32_t box_audio_schedule_rank(
    uint16_t type)
{
    return type == BOX_AUDIO_CMD_RELEASE ? 2 : (type == BOX_AUDIO_CMD_VOICE_RAMP ? 1 : 0);
}

/** Whether a command of the schedule comes before another: an earlier frame, or the same
 * frame and a lower rank, or the same rank and an earlier arrival. The releases come last, so a
 * legato note on the frame where the note it follows ends glides on instead of restarting.
 *
 * @param a A command
 * @param b Another command
 * @return Whether a comes first
 */
static bool box_audio_schedule_before(
    const box_audio_scheduled_t *a,
    const box_audio_scheduled_t *b)
{
    return a->when < b->when || (a->when == b->when && (a->rank != b->rank ?
        a->rank < b->rank : a->order < b->order));
}

/** Move a command of the schedule down the heap to its place.
 *
 * @param core The core
 * @param at Index of the command
 */
static void box_audio_schedule_down(
    box_audio_core_t *core,
    int32_t at)
{
    box_audio_scheduled_t *heap = core->schedule, e = heap[at];
    int32_t count = core->schedule_count;
    for (;;) {
        int32_t child = at * 2 + 1;
        if (child >= count) {
            break;
        }

        if (child + 1 < count && box_audio_schedule_before(&heap[child + 1], &heap[child])) {
            child ++;
        }

        if (!box_audio_schedule_before(&heap[child], &e)) {
            break;
        }

        heap[at] = heap[child];
        at = child;
    }

    heap[at] = e;
}

/** Put a command into the schedule, which has room.
 *
 * @param core The core
 * @param when Frame it applies at
 * @param cmd The command
 */
static void box_audio_schedule_push(
    box_audio_core_t *core,
    uint64_t when,
    const box_audio_timed_cmd_t *cmd)
{
    box_audio_scheduled_t *heap = core->schedule, e;
    int32_t at = core->schedule_count ++, key;
    uint32_t voice;
    e.when = when;
    e.order = core->schedule_order ++;
    e.rank = box_audio_schedule_rank(cmd->header.type);
    e.slot = core->schedule_free_count ? core->schedule_free[-- core->schedule_free_count] :
        core->schedule_count - 1;
    core->schedule_cmds[e.slot] = *cmd;
    core->schedule_live ++;
    if (box_audio_timed_voice(cmd, &voice)) {
        key = box_audio_schedule_slot(core, voice);
        core->schedule_keys[key].voice = voice;
        core->schedule_keys[key].total ++;
        core->schedule_keys[key].live ++;
    }

    while (at > 0) {
        int32_t parent = (at - 1) / 2;
        if (!box_audio_schedule_before(&e, &heap[parent])) {
            break;
        }

        heap[at] = heap[parent];
        at = parent;
    }

    heap[at] = e;
}

/** Take a command out of the pool and the table of handles, as it leaves the heap.
 *
 * @param core The core
 * @param e The entry of the command
 * @param key Slot of its handle, -1 when it addresses none
 * @param live Whether it is live, which counts as a command that waits until now
 */
static void box_audio_schedule_drop(
    box_audio_core_t *core,
    const box_audio_scheduled_t *e,
    int32_t key,
    bool live)
{
    core->schedule_free[core->schedule_free_count ++] = e->slot;
    if (live) {
        core->schedule_live --;
        if (key >= 0) {
            core->schedule_keys[key].live --;
        }
    }

    if (key >= 0) {
        box_audio_schedule_unkey(core, key);
    }
}

void box_audio_schedule_run(
    box_audio_core_t *core)
{
    while (core->schedule_count && core->schedule[0].when <= core->clock) {
        box_audio_scheduled_t e = core->schedule[0];
        box_audio_timed_cmd_t cmd = core->schedule_cmds[e.slot];
        int32_t key;
        bool dead = box_audio_schedule_dead(core, &e, &key);
        core->schedule_count --;
        if (core->schedule_count) {
            core->schedule[0] = core->schedule[core->schedule_count];
            box_audio_schedule_down(core, 0);
        }

        box_audio_schedule_drop(core, &e, key, !dead);
        if (!dead) {
            box_audio_cmd_timed(core, &cmd);
        }
    }
}

/** Whether a cancel command names a command of the schedule: a set of a parameter of a bus,
 * the parameters of an effect slot, the ramps of a voice, the values of a macro or the beats
 * from a frame on.
 *
 * @param cancel The cancel command
 * @param e The entry of the command
 * @param cmd The command
 * @return Whether the cancel names it
 */
static bool box_audio_schedule_named(
    const box_audio_cmd_cancel_t *cancel,
    const box_audio_scheduled_t *e,
    const box_audio_timed_cmd_t *cmd)
{
    uint16_t type = cmd->header.type;
    bool result = false;
    if (type != cancel->type) {
        goto done;
    }

    if (type == BOX_AUDIO_CMD_BEAT) {
        result = e->when >= (((uint64_t)cancel->param << 32) | cancel->target);
    } else if (type == BOX_AUDIO_CMD_BUS_SET) {
        result = cmd->set.target == cancel->target && cmd->set.param == cancel->param;
    } else if (type == BOX_AUDIO_CMD_EFFECT_PARAMS) {
        result = cmd->effect.slot == cancel->target;
    } else if (type == BOX_AUDIO_CMD_VOICE_RAMP) {
        result = cmd->ramp.voice == cancel->target;
    } else if (type == BOX_AUDIO_CMD_MACRO) {
        result = cmd->macro.macro == cancel->target;
    }

done:
    return result;
}

/** Drop the commands of the schedule that are cancelled, and those a cancel command names, and
 * restore the heap over the rest.
 *
 * @param core The core
 * @param cancel The cancel command, NULL to drop only the cancelled commands
 */
static void box_audio_schedule_filter(
    box_audio_core_t *core,
    const box_audio_cmd_cancel_t *cancel)
{
    int32_t i, kept = 0, key;
    for (i = 0; i < core->schedule_count; i ++) {
        box_audio_scheduled_t e = core->schedule[i];
        bool dead = box_audio_schedule_dead(core, &e, &key);
        if (dead || (cancel && box_audio_schedule_named(cancel, &e,
            &core->schedule_cmds[e.slot])))
        {
            box_audio_schedule_drop(core, &e, key, !dead);
        } else {
            core->schedule[kept ++] = e;
        }
    }

    if (kept != core->schedule_count) {
        core->schedule_count = kept;
        for (i = kept / 2 - 1; i >= 0; i --) {
            box_audio_schedule_down(core, i);
        }
    }
}

void box_audio_schedule_cancel_sets(
    box_audio_core_t *core,
    const box_audio_cmd_cancel_t *cmd)
{
    box_audio_schedule_filter(core, cmd);
}

/** Cancel the commands of the schedule for a voice handle: its plays, stops, sets, releases,
 * ramps and the legato notes that would give it the handle, all that arrived until now.
 *
 * @param core The core
 * @param voice The handle
 */
static void box_audio_schedule_cancel(
    box_audio_core_t *core,
    uint32_t voice)
{
    int32_t key = box_audio_schedule_slot(core, voice);
    box_audio_schedule_key_t *k = &core->schedule_keys[key];
    if (k->total) {
        core->schedule_live -= k->live;
        k->live = 0;
        k->cancel = core->schedule_order;
    }
}

void box_audio_schedule_take(
    box_audio_core_t *core,
    const uint8_t *bytes,
    int32_t size)
{
    box_audio_timed_cmd_t cmd;
    uint64_t when;
    box_audio_copy(&cmd, bytes, size);
    when = ((uint64_t)cmd.timed.when_hi << 32) | cmd.timed.when_lo;
    if (when > core->clock && core->schedule_count == BOX_AUDIO_SCHEDULE_MAX &&
        core->schedule_live < core->schedule_count)
    {
        box_audio_schedule_filter(core, NULL);
    }

    if (when <= core->clock) {
        if (cmd.header.type == BOX_AUDIO_CMD_STOP && core->schedule_live) {
            box_audio_schedule_cancel(core, cmd.stop.voice);
        }

        box_audio_cmd_timed(core, &cmd);
    } else if (core->schedule_count < BOX_AUDIO_SCHEDULE_MAX) {
        box_audio_schedule_push(core, when, &cmd);
    } else {
        box_audio_core_event(core, BOX_AUDIO_EVENT_LATE, cmd.header.type, 0);
        box_audio_cmd_timed(core, &cmd);
    }
}
