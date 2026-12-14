/**
 * @file audio/slots.c
 * @brief The slot pools of the modulators, macros, macro maps and effects: who owns each slot
 * of the core, the sweep of the slots no entity took this frame, the error an entity logs once
 * and the send of a command that changed.
 */

#include "slots.h"

void box_audio_slots_init(
    box_audio_slots_t *pool,
    int32_t count,
    ecs_entity_t component)
{
    ecs_assert(count <= BOX_AUDIO_SLOTS_MAX, ECS_INVALID_PARAMETER, NULL);
    ecs_os_zeromem(pool);
    pool->count = count;
    pool->component = component;
}

uint32_t box_audio_slots_begin(
    box_audio_slots_t *pool)
{
    pool->frame ++;
    pool->frame = pool->frame ? pool->frame : 1;

    return pool->frame;
}

int32_t box_audio_slots_owned(
    const box_audio_slots_t *pool,
    ecs_entity_t e,
    const box_audio_slot_hold_t *hold)
{
    int32_t result = -1;
    if (hold && hold->slot && hold->slot <= pool->count && pool->owner[hold->slot - 1] == e) {
        result = hold->slot - 1;
    }

    return result;
}

int32_t box_audio_slots_acquire(
    box_audio_slots_t *pool,
    ecs_entity_t e,
    box_audio_slot_hold_t *hold,
    box_audio_slot_rank_t rank,
    const void *ctx)
{
    int32_t i, r, best = 0, result = box_audio_slots_owned(pool, e, hold);
    if (result >= 0) {
        goto done;
    }

    for (i = 0; i < pool->count; i ++) {
        if (pool->owner[i]) {
            continue;
        }

        r = rank ? rank(ctx, i) : 0;
        if (result < 0 || r < best) {
            result = i;
            best = r;
        }

        if (!r) {
            break;
        }
    }

    hold->slot = 0;
    if (result >= 0) {
        pool->owner[result] = e;
        hold->slot = (uint16_t)(result + 1);
    }

done:
    return result;
}

void box_audio_slots_sweep(
    ecs_world_t *world,
    box_audio_slots_t *pool,
    box_audio_slot_release_t release,
    void *ctx)
{
    int32_t i;
    for (i = 0; i < pool->count; i ++) {
        ecs_entity_t e = pool->owner[i];
        box_audio_slot_hold_t *hold = e && ecs_is_alive(world, e) ?
            ecs_get_mut_id(world, e, pool->component) : NULL;
        if (!e) {
            continue;
        }

        if (hold && hold->slot != i + 1) {
            hold = NULL;
        }

        if (hold && hold->frame == pool->frame && hold->status == BOX_AUDIO_SLOT_RUNS) {
            continue;
        }

        release(world, ctx, i, hold);
        if (hold) {
            hold->slot = 0;
        }

        pool->owner[i] = 0;
    }
}

bool box_audio_slot_error(
    ecs_world_t *world,
    ecs_entity_t e,
    box_audio_slot_hold_t *hold,
    const char *what,
    const char *error)
{
    bool result = !hold->logged;
    char *path;
    if (result) {
        path = ecs_get_path(world, e);
        ecs_err("box.audio: %s '%s' does nothing: %s", what, path, error);
        ecs_os_free(path);
        hold->logged = true;
    }

    return result;
}

bool box_audio_slot_changed(
    bool *sent,
    void *last,
    const void *cmd,
    ecs_size_t size,
    bool release)
{
    bool result = false;
    if (*sent && !ecs_os_memcmp(last, cmd, size)) {
        goto done;
    }

    result = *sent || !release;
    *sent = true;
    ecs_os_memcpy(last, cmd, size);
done:
    return result;
}

const char* box_audio_slot_status(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t component)
{
    const box_audio_slot_hold_t *hold = e && ecs_is_alive(world, e) ?
        ecs_get_id(world, e, component) : NULL;
    const char *result = "not looked at yet";
    switch (hold ? hold->status : BOX_AUDIO_SLOT_NONE) {
    case BOX_AUDIO_SLOT_RUNS:
        result = "runs";
        break;
    case BOX_AUDIO_SLOT_WAITS:
        result = "waits: its target or its macro is not in the output";
        break;
    case BOX_AUDIO_SLOT_ERROR:
        result = "does nothing: see the error it logged";
        break;
    case BOX_AUDIO_SLOT_FULL:
        result = "does nothing: every slot of the core is taken";
        break;
    case BOX_AUDIO_SLOT_CROWDED:
        result = "does nothing: too many modulators move its member";
        break;
    case BOX_AUDIO_SLOT_EXCESS:
        result = "does nothing: its macro has too many maps";
        break;
    case BOX_AUDIO_SLOT_TAKEN:
        result = "does nothing: a newer map moves its member";
        break;
    case BOX_AUDIO_SLOT_DISABLED:
        result = "disabled";
        break;
    default:
        break;
    }

    return result;
}
