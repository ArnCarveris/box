/**
 * @file interaction/effects.c
 * @brief Entering a state: the status of the machine and the effects of the state, in the order
 * enable, remove, set, send, sounds.
 */

#include "interaction.h"

int32_t box_interaction_find(
    const Interaction *in,
    const char *name)
{
    int32_t i, count = ecs_vec_count(&in->states);
    const InteractionState *states = ecs_vec_first_t(&in->states, InteractionState);
    int32_t result = -1;
    for (i = 0; name && name[0] && i < count && result < 0; i ++) {
        result = states[i].name && !ecs_os_strcmp(states[i].name, name) ? i : -1;
    }

    return result;
}

int32_t box_interaction_current(
    const Interaction *in,
    const InteractionStatus *status)
{
    int32_t result = status ? box_interaction_find(in, status->state) : -1;
    if (result < 0) {
        result = box_interaction_find(in, in->initial);
    }

    if (result < 0 && ecs_vec_count(&in->states)) {
        result = 0;
    }

    return result;
}

ecs_entity_t box_interaction_target(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t target,
    const char *path)
{
    ecs_entity_t result = target ? target : e;
    if (!ecs_is_valid(world, result) || !ecs_is_alive(world, result)) {
        result = 0;
    } else if (path && path[0]) {
        result = box_animation_lookup(world, result, path);
    }

    return result;
}

ecs_entity_t box_interaction_sound(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    const char *file)
{
    box_interaction_sound_t *sounds = ecs_vec_first_t(&ctx->sounds, box_interaction_sound_t);
    int32_t i, count = ecs_vec_count(&ctx->sounds);
    ecs_entity_t result = 0;
    for (i = 0; file && file[0] && i < count && !result; i ++) {
        result = !ecs_os_strcmp(sounds[i].file, file) &&
            ecs_is_alive(world, sounds[i].entity) ? sounds[i].entity : 0;
    }

    if (file && file[0] && !result) {
        box_interaction_sound_t *s = ecs_vec_append_t(NULL, &ctx->sounds,
            box_interaction_sound_t);
        result = ecs_entity(world, { .parent = ctx->sounds_scope });
        ecs_set(world, result, SoundFile, { .path = ECS_CONST_CAST(char*, file) });
        s->file = ecs_os_strdup(file);
        s->entity = result;
    }

    return result;
}

/** Name an entity in an error, its path or its id.
 *
 * @param world The world
 * @param e The entity
 * @return The name, freed by the caller
 */
static char* box_interaction_name(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return e && ecs_is_alive(world, e) ? ecs_get_path(world, e) : ecs_os_strdup("0");
}

/** Find a target and log when it does not exist.
 *
 * @param world The world
 * @param e The entity of the interaction
 * @param target The target of the effect, 0 for e
 * @param path Path of a descendant of the target
 * @return The target, 0 when it does not exist
 */
static ecs_entity_t box_interaction_resolve(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t target,
    const char *path)
{
    ecs_entity_t result = box_interaction_target(world, e, target, path);
    if (!result) {
        char *name = box_interaction_name(world, e);
        ecs_err("Interaction '%s': target '%s' not found", name, path ? path : "");
        ecs_os_free(name);
    }

    return result;
}

/** Set a member of a component of a target, the other members kept from its value.
 *
 * @param world The world
 * @param t The target
 * @param component The component
 * @param set The effect
 * @return Whether the member was set
 */
static bool box_interaction_set_member(
    ecs_world_t *world,
    ecs_entity_t t,
    ecs_entity_t component,
    const InteractionSet *set)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    const ecs_type_info_t *ti = ecs_get_type_info(world, component);
    const void *current = ti ? ecs_get_id(world, t, component) : NULL;
    void *value = ti ? ecs_ptr_new(real, component) : NULL;
    bool result = false;
    if (value) {
        ecs_meta_cursor_t cur = ecs_meta_cursor(real, component, value);
        if (current) {
            ecs_ptr_copy(real, component, value, current);
        }

        result = !ecs_meta_push(&cur) && !ecs_meta_try_dotmember(&cur, set->member) &&
            !ecs_meta_set_value(&cur, &set->value);
    }

    if (result) {
        ecs_set_id(world, t, component, (size_t)ti->size, value);
    }

    if (value) {
        ecs_ptr_free(real, component, value);
    }

    return result;
}

/** Apply a set effect.
 *
 * @param world The world
 * @param e The entity of the interaction
 * @param set The effect
 */
static void box_interaction_apply_set(
    ecs_world_t *world,
    ecs_entity_t e,
    const InteractionSet *set)
{
    ecs_entity_t t = box_interaction_resolve(world, e, set->target, set->path);
    ecs_entity_t component = set->component ? set->component : set->value.type;
    const ecs_type_info_t *ti = component ? ecs_get_type_info(world, component) : NULL;
    bool ok = false;
    if (!t) {
        goto done;
    }

    if (set->member && set->member[0]) {
        ok = set->value.ptr && box_interaction_set_member(world, t, component, set);
    } else if (ti && set->value.ptr && set->value.type == component) {
        ecs_set_id(world, t, component, (size_t)ti->size, set->value.ptr);
        ok = true;
    }

    if (!ok) {
        char *name = box_interaction_name(world, e);
        char *what = box_interaction_name(world, component);
        ecs_err("Interaction '%s': cannot set '%s'%s%s", name, what,
            set->member && set->member[0] ? " member " : "", set->member ? set->member : "");
        ecs_os_free(what);
        ecs_os_free(name);
    }

done:
    return;
}

/** Play a sound effect at the place of its target.
 *
 * @param world The world
 * @param ctx The module state
 * @param e The entity of the interaction
 * @param sound The effect
 */
static void box_interaction_apply_sound(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const InteractionSound *sound)
{
    ecs_entity_t t = box_interaction_resolve(world, e, sound->target, sound->path);
    ecs_entity_t s = sound->sound ? sound->sound : box_interaction_sound(world, ctx, sound->file);
    WorldTransform buf;
    const WorldTransform *wt = t ? box_transform_world(world, t, &buf) : NULL;
    if (!s || !ecs_is_alive(world, s)) {
        goto done;
    }

    if (wt) {
        box_audio_play_at(world, s, wt->position, sound->volume);
    } else {
        box_audio_play(world, s, sound->volume);
    }

done:
    return;
}

/** Apply the effects of a state.
 *
 * @param world The world
 * @param ctx The module state
 * @param e The entity
 * @param state The state
 * @param depth Sends that led to this state
 */
static void box_interaction_apply(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const InteractionState *state,
    int32_t depth)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&state->enable); i ++) {
        const InteractionEnable *en = ecs_vec_get_t(&state->enable, InteractionEnable, i);
        ecs_entity_t t = box_interaction_resolve(world, e, en->target, en->path);
        if (t) {
            ecs_enable(world, t, en->enabled);
        }
    }

    for (i = 0; i < ecs_vec_count(&state->remove); i ++) {
        const InteractionRemove *rm = ecs_vec_get_t(&state->remove, InteractionRemove, i);
        ecs_entity_t t = box_interaction_resolve(world, e, rm->target, rm->path);
        if (t && rm->component && ecs_is_valid(world, rm->component)) {
            ecs_remove_id(world, t, rm->component);
        }
    }

    for (i = 0; i < ecs_vec_count(&state->set); i ++) {
        box_interaction_apply_set(world, e, ecs_vec_get_t(&state->set, InteractionSet, i));
    }

    for (i = 0; i < ecs_vec_count(&state->send); i ++) {
        const InteractionSend *send = ecs_vec_get_t(&state->send, InteractionSend, i);
        ecs_entity_t t = box_interaction_resolve(world, e, send->target, send->path);
        const Interaction *in = t ? ecs_get(world, t, Interaction) : NULL;
        int32_t next = in ? box_interaction_find(in, send->state) : -1;
        if (in && next < 0 && (!send->state || !send->state[0])) {
            int32_t cur = box_interaction_current(in, ecs_get(world, t, InteractionStatus));
            next = ecs_vec_count(&in->states) ? (cur + 1) % ecs_vec_count(&in->states) : -1;
        }

        if (next >= 0 && depth < BOX_INTERACTION_DEPTH) {
            box_interaction_enter(world, ctx, t, next, depth + 1);
        }
    }

    for (i = 0; i < ecs_vec_count(&state->sounds); i ++) {
        box_interaction_apply_sound(world, ctx, e,
            ecs_vec_get_t(&state->sounds, InteractionSound, i));
    }
}

void box_interaction_enter(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    int32_t state,
    int32_t depth)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    const Interaction *in = ecs_get(world, e, Interaction);
    const InteractionState *s = in && state >= 0 && state < ecs_vec_count(&in->states) ?
        ecs_vec_get_t(&in->states, InteractionState, state) : NULL;
    InteractionState *copy = s ? ecs_ptr_new(real, ecs_id(InteractionState)) : NULL;
    if (!copy) {
        goto done;
    }

    ecs_ptr_copy(real, ecs_id(InteractionState), copy, s);
    if (ecs_stage_is_readonly(world)) {
        world = ecs_get_stage(world, 0);
    }

    if (ecs_owns(world, e, InteractionStatus)) {
        InteractionStatus *st = ecs_get_mut(world, e, InteractionStatus);
        ecs_os_free(st->state);
        st->state = ecs_os_strdup(copy->name);
        st->time = 0;
        st->entered ++;
        ecs_modified(world, e, InteractionStatus);
    } else {
        ecs_set(world, e, InteractionStatus, { .state = copy->name, .entered = 1 });
    }

    box_interaction_apply(world, ctx, e, copy, depth);
    ecs_ptr_free(real, ecs_id(InteractionState), copy);

done:
    return;
}

void box_interaction_fire(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const Interaction *in,
    const InteractionTrigger *trigger)
{
    int32_t count = ecs_vec_count(&in->states);
    int32_t next = box_interaction_find(in, trigger->to);
    if (next < 0 && (!trigger->to || !trigger->to[0]) && count) {
        next = (box_interaction_current(in, ecs_get(world, e, InteractionStatus)) + 1) % count;
    }

    if (next < 0) {
        char *name = box_interaction_name(world, e);
        ecs_err("Interaction '%s': no state '%s'", name, trigger->to ? trigger->to : "");
        ecs_os_free(name);
    } else {
        box_interaction_enter(world, ctx, e, next, 0);
    }
}
