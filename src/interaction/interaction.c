/**
 * @file interaction/interaction.c
 * @brief Registers box.interaction and fires the triggers of interactions: clicks and hovers
 * from box.picking, Use from an input action, ranges and timers once per frame.
 *
 * Clicks and hovers cost nothing until they happen. The frame checks the actions of the Use
 * triggers, the Timer triggers of the states that have one, and the ranges when an interactor
 * moved or an Interaction changed.
 *
 * It runs in PreStore after box.transform, so it reads the world transforms of this frame.
 */

#define BOX_INTERACTION_IMPL
#include "interaction.h"
#include <math.h>

ECS_COMPONENT_DECLARE(InteractionContext);
ECS_TAG_DECLARE(Interactor);

box_interaction_ctx_t* box_interaction_ctx(
    const ecs_world_t *world)
{
    const InteractionContext *c = ecs_id(InteractionContext) ?
        ecs_singleton_get(world, InteractionContext) : NULL;

    return c ? c->ctx : NULL;
}

/** Free the state of the module.
 *
 * @param ptr The state
 */
static void box_interaction_ctx_free(
    void *ptr)
{
    box_interaction_ctx_t *ctx = ptr;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&ctx->sounds); i ++) {
        ecs_os_free(ecs_vec_get_t(&ctx->sounds, box_interaction_sound_t, i)->file);
    }

    ecs_vec_fini_t(NULL, &ctx->sounds, box_interaction_sound_t);
    ecs_vec_fini_t(NULL, &ctx->actions, ecs_entity_t);
    ecs_vec_fini_t(NULL, &ctx->near, box_interactor_t);
    ecs_vec_fini_t(NULL, &ctx->last, box_interactor_t);
    ecs_vec_fini_t(NULL, &ctx->armed, ecs_entity_t);
    ecs_os_free(ctx);
}

/** Check whether the game stands still for an entity: the GameClock is paused and the entity
 * does not have UnscaledTime.
 *
 * @param world The world
 * @param e The entity
 * @return Whether its triggers wait
 */
static bool box_interaction_paused(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const GameClock *clock = ecs_singleton_get(world, GameClock);

    return clock && clock->paused && !ecs_has_id(world, e, UnscaledTime);
}

/** Check whether a trigger fires in the state a machine is in.
 *
 * @param in The Interaction
 * @param state Index of the state it is in
 * @param trigger The trigger
 * @return Whether from is empty or names the state
 */
static bool box_interaction_from(
    const Interaction *in,
    int32_t state,
    const InteractionTrigger *trigger)
{
    const InteractionState *s = state >= 0 ?
        ecs_vec_get_t(&in->states, InteractionState, state) : NULL;

    return !trigger->from || !trigger->from[0] ||
        (s && s->name && !ecs_os_strcmp(s->name, trigger->from));
}

/** Collect the interactors of the frame.
 *
 * @param world The world
 * @param ctx The module state, whose near vector receives them
 */
static void box_interaction_collect(
    const ecs_world_t *world,
    box_interaction_ctx_t *ctx)
{
    const box_portal_index_t *index = box_portal_index(ECS_CONST_CAST(ecs_world_t*, world));
    ecs_iter_t it = ecs_query_iter(world, ctx->interactors);
    ecs_vec_clear(&ctx->near);
    while (ecs_query_next(&it)) {
        const WorldTransform *wt = ecs_field(&it, WorldTransform, 0);
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_interactor_t *who = ecs_vec_append_t(NULL, &ctx->near, box_interactor_t);
            who->entity = it.entities[i];
            box_dvec3_copy(wt[i].position, who->position);
            glm_vec3_negate_to(ECS_CONST_CAST(float*, wt[i].basis[2]), who->forward);
            glm_vec3_normalize(who->forward);
            who->scene = box_view_scene_of(world, it.entities[i]);
            vec3 at = {
                (float)who->position[0], (float)who->position[1], (float)who->position[2]
            };
            who->sector = index
                ? box_portal_sector_standing(world, index, who->scene, it.entities[i], at)
                : -1;
        }
    }
}

/** Check whether a trigger has a range.
 *
 * @param trigger The trigger
 * @return Whether it has an extent or a radius
 */
static bool box_interaction_ranged(
    const InteractionTrigger *trigger)
{
    return trigger->radius > 0 || trigger->extent[0] > 0 || trigger->extent[1] > 0 ||
        trigger->extent[2] > 0;
}

/** Check whether an interactor is in the range of a trigger.
 *
 * @param trigger The trigger
 * @param wt World transform of the entity of the trigger
 * @param who The interactor
 * @param distance Receives the distance of the interactor from the entity
 * @return Whether it is in the range
 */
static bool box_interaction_in_range(
    const InteractionTrigger *trigger,
    const WorldTransform *wt,
    const box_interactor_t *who,
    float *distance)
{
    vec3 rel, local;
    mat3 inv;
    bool result;
    rel[0] = (float)(who->position[0] - wt->position[0]);
    rel[1] = (float)(who->position[1] - wt->position[1]);
    rel[2] = (float)(who->position[2] - wt->position[2]);
    *distance = glm_vec3_norm(rel);
    if (trigger->extent[0] > 0 || trigger->extent[1] > 0 || trigger->extent[2] > 0) {
        glm_mat3_inv(ECS_CONST_CAST(vec3*, wt->basis), inv);
        glm_mat3_mulv(inv, rel, local);
        result = fabsf(local[0]) <= trigger->extent[0] * 0.5f &&
            fabsf(local[1]) <= trigger->extent[1] * 0.5f &&
            fabsf(local[2]) <= trigger->extent[2] * 0.5f;
    } else {
        result = trigger->radius <= 0 || *distance <= trigger->radius;
    }

    return result;
}

/** Check whether an entity is on the path of a hit: the hit or one of its ancestors.
 *
 * @param world The world
 * @param e The entity
 * @param hit The hit
 * @return Whether e is the hit or an ancestor of it
 */
static bool box_interaction_on_path(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t hit)
{
    int32_t depth = 0;
    bool result = false;
    for (; hit && !result && depth < 256; depth ++) {
        result = hit == e;
        hit = ecs_get_parent(world, hit);
    }

    return result;
}

/** Find the interactor nearest to an entity that meets a trigger: in its range, and looking at
 * the entity when the trigger asks for it. The ray it looks along passes from sector to sector
 * through their portals; without one the entity is in the place of the sector of the interactor.
 *
 * @param world The world
 * @param ctx The module state with the interactors of the frame
 * @param e The entity
 * @param wt Its world transform, NULL when it has none
 * @param trigger The trigger
 * @param distance Receives the distance of the interactor, 0 for a trigger without range
 * @return Whether an interactor meets the trigger
 */
static bool box_interaction_reach(
    const ecs_world_t *world,
    const box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const WorldTransform *wt,
    const InteractionTrigger *trigger,
    float *distance)
{
    const box_interactor_t *who = ecs_vec_first_t(&ctx->near, box_interactor_t);
    int32_t i, count = ecs_vec_count(&ctx->near);
    bool needs = box_interaction_ranged(trigger) || trigger->look;
    bool result = !needs;
    *distance = needs ? INFINITY : 0;
    for (i = 0; needs && wt && i < count; i ++) {
        float d;
        bool ok = box_interaction_in_range(trigger, wt, &who[i], &d);
        if (ok && trigger->look) {
            PickHit hit;
            vec3 origin = {
                (float)who[i].position[0], (float)who[i].position[1], (float)who[i].position[2]
            };
            ok = box_pick_ray(world, who[i].scene, origin, who[i].forward,
                trigger->radius > 0 ? trigger->radius : 0, who[i].entity, &hit) &&
                box_interaction_on_path(world, e, hit.entity);
        } else if (ok) {
            ok = box_portal_place_admits(world, who[i].scene, who[i].sector, e);
        }

        if (ok && d < *distance) {
            *distance = d;
            result = true;
        }
    }

    return result;
}

/** Fire the first trigger of an event that meets the state and the interactors.
 *
 * @param world The world
 * @param ctx The module state
 * @param e The entity
 * @param event The event
 */
static void box_interaction_event(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    InteractionEvent event)
{
    const Interaction *in = ecs_get(world, e, Interaction);
    const InteractionTrigger *triggers = in ?
        ecs_vec_first_t(&in->triggers, InteractionTrigger) : NULL;
    WorldTransform buf;
    const WorldTransform *wt = in ? box_transform_world(world, e, &buf) : NULL;
    int32_t i, state, count = in ? ecs_vec_count(&in->triggers) : 0;
    if (!in || box_interaction_paused(world, e)) {
        goto done;
    }

    state = box_interaction_current(in, ecs_get(world, e, InteractionStatus));
    box_interaction_collect(world, ctx);
    for (i = 0; i < count; i ++) {
        float d;
        if (triggers[i].event == event && box_interaction_from(in, state, &triggers[i]) &&
            box_interaction_reach(world, ctx, e, wt, &triggers[i], &d))
        {
            box_interaction_fire(world, ctx, e, in, &triggers[i]);
            break;
        }
    }

done:
    return;
}

/** Fire the Click triggers of the entity box.picking emitted Clicked on.
 *
 * @param it Iterator of the observer, whose ctx is the module state
 */
static void box_interaction_on_click(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_interaction_event(it->world, it->ctx, it->entities[i], InteractionClick);
    }
}

/** Fire the Hover triggers of an entity that gets Hovered, the Unhover triggers of one that
 * loses it.
 *
 * @param it Iterator of the observer, whose ctx is the module state
 */
static void box_interaction_on_hover(
    ecs_iter_t *it)
{
    InteractionEvent event = it->event == EcsOnAdd ? InteractionHover : InteractionUnhover;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_interaction_event(it->world, it->ctx, it->entities[i], event);
    }
}

/** Find the Timer trigger that fires in the state an entity is in.
 *
 * @param world The world
 * @param e The entity
 * @return The trigger, NULL when no Timer trigger fires in its state
 */
static const InteractionTrigger* box_interaction_timer(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const Interaction *in = ecs_get(world, e, Interaction);
    const InteractionTrigger *triggers = in ?
        ecs_vec_first_t(&in->triggers, InteractionTrigger) : NULL;
    int32_t i, state, count = in ? ecs_vec_count(&in->triggers) : 0;
    const InteractionTrigger *result = NULL;
    if (!in || !ecs_has(world, e, InteractionStatus) || ecs_has_id(world, e, EcsPrefab)) {
        goto done;
    }

    state = box_interaction_current(in, ecs_get(world, e, InteractionStatus));
    for (i = 0; i < count && !result; i ++) {
        if (triggers[i].event == InteractionTimer &&
            box_interaction_from(in, state, &triggers[i]))
        {
            result = &triggers[i];
        }
    }

done:
    return result;
}

/** Add an entity to the waiting Timer triggers when its state has one.
 *
 * @param ctx The module state
 * @param world The world
 * @param e The entity
 */
static void box_interaction_arm(
    box_interaction_ctx_t *ctx,
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const ecs_entity_t *armed = ecs_vec_first_t(&ctx->armed, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&ctx->armed);
    bool found = false;
    for (i = 0; i < count && !found; i ++) {
        found = armed[i] == e;
    }

    if (!found && box_interaction_timer(world, e)) {
        ecs_vec_append_t(NULL, &ctx->armed, ecs_entity_t)[0] = e;
    }
}

/** Follow a changed InteractionStatus: its state may wait for a Timer.
 *
 * @param it Iterator of the observer, whose ctx is the module state
 */
static void box_interaction_on_status(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_interaction_arm(it->ctx, it->world, it->entities[i]);
    }
}

/** Follow a changed Interaction: collect the actions and check the ranges again, load the
 * sound files of its states and arm its Timer.
 *
 * @param it Iterator of the observer, whose ctx is the module state
 */
static void box_interaction_on_set(
    ecs_iter_t *it)
{
    box_interaction_ctx_t *ctx = it->ctx;
    const Interaction *in = ecs_field(it, Interaction, 0);
    int32_t i, s, k;
    ctx->dirty = true;
    for (i = 0; it->event == EcsOnSet && i < it->count; i ++) {
        const Interaction *cur = ecs_field_is_self(it, 0) ? &in[i] : in;
        for (s = 0; s < ecs_vec_count(&cur->states); s ++) {
            const InteractionState *st = ecs_vec_get_t(&cur->states, InteractionState, s);
            for (k = 0; k < ecs_vec_count(&st->sounds); k ++) {
                const InteractionSound *snd = ecs_vec_get_t(&st->sounds, InteractionSound, k);
                if (!snd->sound) {
                    box_interaction_sound(it->world, ctx, snd->file);
                }
            }
        }

        box_interaction_arm(ctx, it->world, it->entities[i]);
    }
}

/** Keep the strings of an Interaction that is added or set non-NULL, so that its value as text
 * is script an editor can write back.
 *
 * @param it Iterator of the observer
 */
static void box_interaction_on_fill(
    ecs_iter_t *it)
{
    Interaction *in = ecs_field(it, Interaction, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_interaction_fill(&in[i]);
    }
}

/** Advance the Timer triggers that wait and fire the ones whose delay passed.
 *
 * @param world The world
 * @param ctx The module state
 * @param game_dt Seconds the game advanced this frame
 * @param world_dt Seconds the world advanced this frame
 */
static void box_interaction_timers(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    float game_dt,
    float world_dt)
{
    int32_t i = 0;
    while (i < ecs_vec_count(&ctx->armed)) {
        ecs_entity_t e = *ecs_vec_get_t(&ctx->armed, ecs_entity_t, i);
        const InteractionTrigger *t = ecs_is_alive(world, e) &&
            ecs_owns(world, e, InteractionStatus) ? box_interaction_timer(world, e) : NULL;
        InteractionStatus *st;
        if (!t) {
            ecs_vec_remove_t(&ctx->armed, ecs_entity_t, i);
            continue;
        }

        st = ecs_get_mut(world, e, InteractionStatus);
        st->time += ecs_has_id(world, e, UnscaledTime) ? world_dt : game_dt;
        if (st->time >= t->delay && !box_interaction_paused(world, e)) {
            box_interaction_fire(world, ctx, e, ecs_get(world, e, Interaction), t);
        }

        i ++;
    }
}

/** Collect the actions of the Use triggers of every Interaction.
 *
 * @param world The world
 * @param ctx The module state
 */
static void box_interaction_actions(
    const ecs_world_t *world,
    box_interaction_ctx_t *ctx)
{
    ecs_iter_t it = ecs_query_iter(world, ctx->interactables);
    ecs_vec_clear(&ctx->actions);
    while (ecs_query_next(&it)) {
        const Interaction *in = ecs_field(&it, Interaction, 0);
        int32_t i, k, j, n = ecs_field_is_self(&it, 0) ? it.count : 1;
        for (i = 0; i < n; i ++) {
            for (k = 0; k < ecs_vec_count(&in[i].triggers); k ++) {
                const InteractionTrigger *t = ecs_vec_get_t(&in[i].triggers,
                    InteractionTrigger, k);
                ecs_entity_t action = t->action ? t->action : ctx->use;
                bool found = false;
                for (j = 0; j < ecs_vec_count(&ctx->actions) && !found; j ++) {
                    found = *ecs_vec_get_t(&ctx->actions, ecs_entity_t, j) == action;
                }

                if (t->event == InteractionUse && !found) {
                    ecs_vec_append_t(NULL, &ctx->actions, ecs_entity_t)[0] = action;
                }
            }
        }
    }
}

/** Enable the Use action while a Use trigger takes it, so it binds E only then.
 *
 * @param world The world
 * @param ctx The module state with the actions of the Use triggers
 */
static void box_interaction_use_enable(
    ecs_world_t *world,
    const box_interaction_ctx_t *ctx)
{
    const ecs_entity_t *actions = ecs_vec_first_t(&ctx->actions, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&ctx->actions);
    bool used = false;
    for (i = 0; i < count && !used; i ++) {
        used = actions[i] == ctx->use;
    }

    if (used == ecs_has_id(world, ctx->use, EcsDisabled)) {
        ecs_enable(world, ctx->use, used);
    }
}

/** Fire the Use trigger of an action that the nearest interactor meets.
 *
 * @param world The world
 * @param ctx The module state with the interactors of the frame
 * @param action The action that was pressed
 */
static void box_interaction_use(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t action)
{
    ecs_iter_t it = ecs_query_iter(world, ctx->interactables);
    ecs_entity_t best = 0;
    const InteractionTrigger *fire = NULL;
    float nearest = INFINITY;
    while (ecs_query_next(&it)) {
        const Interaction *field = ecs_field(&it, Interaction, 0);
        const InteractionStatus *status = ecs_field(&it, InteractionStatus, 1);
        int32_t i, k;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const Interaction *in = ecs_field_is_self(&it, 0) ? &field[i] : field;
            int32_t state = box_interaction_current(in, &status[i]);
            WorldTransform buf;
            const WorldTransform *wt = box_transform_world(world, e, &buf);
            for (k = 0; k < ecs_vec_count(&in->triggers); k ++) {
                const InteractionTrigger *t = ecs_vec_get_t(&in->triggers, InteractionTrigger, k);
                float d;
                if (t->event == InteractionUse && (t->action ? t->action : ctx->use) == action &&
                    box_interaction_from(in, state, t) && !box_interaction_paused(world, e) &&
                    box_interaction_reach(world, ctx, e, wt, t, &d) &&
                    (d < nearest || (d == nearest && e < best)))
                {
                    nearest = d;
                    best = e;
                    fire = t;
                }
            }
        }
    }

    if (best) {
        box_interaction_fire(world, ctx, best, ecs_get(world, best, Interaction), fire);
    }
}

/** Check whether the interactors moved since the last range check.
 *
 * @param ctx The module state
 * @return Whether one moved, came or went, or changed sector
 */
static bool box_interaction_moved(
    const box_interaction_ctx_t *ctx)
{
    const box_interactor_t *a = ecs_vec_first_t(&ctx->near, box_interactor_t);
    const box_interactor_t *b = ecs_vec_first_t(&ctx->last, box_interactor_t);
    int32_t i, count = ecs_vec_count(&ctx->near);
    bool result = count != ecs_vec_count(&ctx->last);
    for (i = 0; i < count && !result; i ++) {
        result = a[i].entity != b[i].entity || a[i].sector != b[i].sector ||
            a[i].position[0] != b[i].position[0] ||
            a[i].position[1] != b[i].position[1] || a[i].position[2] != b[i].position[2];
    }

    return result;
}

/** Check the ranges of the Enter and Leave triggers of an entity, keep which ones hold an
 * interactor and fire the first trigger whose range was entered or left.
 *
 * @param world The world
 * @param ctx The module state with the interactors of the frame
 * @param e The entity
 * @param in Its Interaction
 * @param status Its status
 */
static void box_interaction_ranges(
    ecs_world_t *world,
    box_interaction_ctx_t *ctx,
    ecs_entity_t e,
    const Interaction *in,
    const InteractionStatus *status)
{
    const InteractionTrigger *t = ecs_vec_first_t(&in->triggers, InteractionTrigger);
    int32_t i, state, count = ecs_vec_count(&in->triggers);
    WorldTransform buf;
    const WorldTransform *wt = box_transform_world(world, e, &buf);
    uint32_t inside = 0, changed;
    float d;
    count = count < BOX_INTERACTION_RANGES ? count : BOX_INTERACTION_RANGES;
    for (i = 0; wt && i < count; i ++) {
        if ((t[i].event == InteractionEnter || t[i].event == InteractionLeave) &&
            box_interaction_ranged(&t[i]) && box_interaction_reach(world, ctx, e, wt, &t[i], &d))
        {
            inside |= 1u << i;
        }
    }

    changed = inside ^ status->inside;
    if (!changed || box_interaction_paused(world, e) || !ecs_owns(world, e, InteractionStatus)) {
        goto done;
    }

    state = box_interaction_current(in, status);
    ecs_get_mut(world, e, InteractionStatus)->inside = inside;
    ecs_modified(world, e, InteractionStatus);
    for (i = 0; i < count; i ++) {
        uint32_t bit = 1u << i;
        bool fires = (changed & bit) && box_interaction_from(in, state, &t[i]) &&
            ((t[i].event == InteractionEnter && (inside & bit)) ||
             (t[i].event == InteractionLeave && !(inside & bit)));
        if (fires) {
            box_interaction_fire(world, ctx, e, in, &t[i]);
            break;
        }
    }

done:
    return;
}

/** Fire the triggers of the frame: the timers, the Use triggers of the actions pressed this
 * frame and the ranges when an interactor moved, an Interaction changed or the game paused or
 * went on.
 *
 * @param it Iterator of the system, which has no terms; its ctx is the module state
 */
static void BoxInteractionUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_interaction_ctx_t *ctx = it->ctx;
    const GameClock *clock;
    bool paused, moved;
    int32_t i;
    if (ecs_stage_is_readonly(world)) {
        world = ecs_get_stage(world, 0);
    }

    clock = ecs_singleton_get(world, GameClock);
    paused = clock && clock->paused;
    ctx->dirty |= paused != ctx->paused;
    ctx->paused = paused;
    box_interaction_timers(world, ctx, box_game_delta(world), it->delta_time);
    box_interaction_collect(world, ctx);
    if (ctx->dirty) {
        box_interaction_actions(world, ctx);
        box_interaction_use_enable(world, ctx);
    }

    for (i = 0; i < ecs_vec_count(&ctx->actions); i ++) {
        ecs_entity_t action = *ecs_vec_get_t(&ctx->actions, ecs_entity_t, i);
        const ActionState *as = ecs_is_alive(world, action) ?
            ecs_get(world, action, ActionState) : NULL;
        if (as && as->pressed) {
            box_interaction_use(world, ctx, action);
        }
    }

    moved = box_interaction_moved(ctx);
    if (moved || ctx->dirty) {
        ecs_iter_t qit = ecs_query_iter(world, ctx->interactables);
        while (ecs_query_next(&qit)) {
            const Interaction *in = ecs_field(&qit, Interaction, 0);
            const InteractionStatus *status = ecs_field(&qit, InteractionStatus, 1);
            bool self = ecs_field_is_self(&qit, 0);
            int32_t k;
            for (k = 0; k < qit.count; k ++) {
                box_interaction_ranges(world, ctx, qit.entities[k], self ? &in[k] : in,
                    &status[k]);
            }
        }

        ecs_vec_fini_t(NULL, &ctx->last, box_interactor_t);
        ctx->last = ecs_vec_copy_t(NULL, &ctx->near, box_interactor_t);
    }

    ctx->dirty = false;
}

bool box_interaction_go(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *state)
{
    box_interaction_ctx_t *ctx = box_interaction_ctx(world);
    const Interaction *in = ctx && e && ecs_is_alive(world, e) ?
        ecs_get(world, e, Interaction) : NULL;
    int32_t count = in ? ecs_vec_count(&in->states) : 0;
    int32_t next = in ? box_interaction_find(in, state) : -1;
    if (next < 0 && (!state || !state[0]) && count) {
        next = (box_interaction_current(in, ecs_get(world, e, InteractionStatus)) + 1) % count;
    }

    if (next >= 0) {
        box_interaction_enter(world, ctx, e, next, 0);
    }

    return next >= 0;
}

int32_t box_interaction_state(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const Interaction *in = e && ecs_is_alive(world, e) ? ecs_get(world, e, Interaction) : NULL;

    return in ? box_interaction_current(in, ecs_get(world, e, InteractionStatus)) : -1;
}

/** Register the components of the module and their hooks.
 *
 * @param world The world
 */
static void box_interaction_components(
    ecs_world_t *world)
{
    ECS_META_COMPONENT(world, InteractionEvent);
    ECS_META_COMPONENT(world, InteractionTrigger);
    box_owned_hooks(world, InteractionTrigger, BOX_OWNED_STR(InteractionTrigger, from),
        BOX_OWNED_STR(InteractionTrigger, to));
    ECS_META_COMPONENT(world, InteractionSet);
    box_owned_hooks(world, InteractionSet, BOX_OWNED_STR(InteractionSet, path),
        BOX_OWNED_STR(InteractionSet, member),
        BOX_OWNED_ONE_OF(InteractionSet, value, ecs_value_t));
    ECS_META_COMPONENT(world, InteractionRemove);
    box_owned_hooks(world, InteractionRemove, BOX_OWNED_STR(InteractionRemove, path));
    ECS_META_COMPONENT(world, InteractionEnable);
    box_owned_hooks(world, InteractionEnable, BOX_OWNED_STR(InteractionEnable, path));
    ECS_META_COMPONENT(world, InteractionSound);
    box_owned_hooks(world, InteractionSound, BOX_OWNED_STR(InteractionSound, path),
        BOX_OWNED_STR(InteractionSound, file));
    box_types_default(world, InteractionSound, { .volume = 1.0f });
    ECS_META_COMPONENT(world, InteractionSend);
    box_owned_hooks(world, InteractionSend, BOX_OWNED_STR(InteractionSend, path),
        BOX_OWNED_STR(InteractionSend, state));
    ECS_META_COMPONENT(world, InteractionState);
    box_owned_hooks(world, InteractionState, BOX_OWNED_STR(InteractionState, name),
        BOX_OWNED_VEC_OF(InteractionState, enable, InteractionEnable),
        BOX_OWNED_VEC_OF(InteractionState, remove, InteractionRemove),
        BOX_OWNED_VEC_OF(InteractionState, set, InteractionSet),
        BOX_OWNED_VEC_OF(InteractionState, send, InteractionSend),
        BOX_OWNED_VEC_OF(InteractionState, sounds, InteractionSound));
    ECS_META_COMPONENT(world, Interaction);
    box_owned_hooks(world, Interaction, BOX_OWNED_STR(Interaction, initial),
        BOX_OWNED_VEC_OF(Interaction, triggers, InteractionTrigger),
        BOX_OWNED_VEC_OF(Interaction, states, InteractionState));
    ECS_META_COMPONENT(world, InteractionStatus);
    ecs_add_id(world, ecs_id(InteractionStatus), RuntimeState);
    ecs_add_id(world, ecs_id(InteractionStatus), GameState);
    box_owned_hooks(world, InteractionStatus, BOX_OWNED_STR(InteractionStatus, state));
    ECS_TAG_DEFINE(world, Interactor);

    ecs_add_pair(world, ecs_id(Interaction), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(Interaction), EcsWith, Interactive);
    box_types_status(world, ecs_id(Interaction), ecs_id(InteractionStatus));
}

void BoxInteractionImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxInteraction);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxInput);
    ECS_IMPORT(world, BoxControllers);
    ECS_IMPORT(world, BoxAudio);
    ECS_IMPORT(world, BoxPicking);

    box_interaction_components(world);

    ecs_set_name_prefix(world, "Interaction");
    ECS_COMPONENT_DEFINE(world, InteractionContext);
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, InteractionContext, box_interaction_ctx_free);

    box_interaction_ctx_t *ctx = ecs_os_calloc_t(box_interaction_ctx_t);
    ecs_vec_init_t(NULL, &ctx->sounds, box_interaction_sound_t, 0);
    ecs_vec_init_t(NULL, &ctx->actions, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &ctx->near, box_interactor_t, 0);
    ecs_vec_init_t(NULL, &ctx->last, box_interactor_t, 0);
    ecs_vec_init_t(NULL, &ctx->armed, ecs_entity_t, 0);
    ctx->sounds_scope = ecs_entity(world, { .name = "sounds" });
    ctx->use = ecs_entity(world, { .name = "Use" });
    ecs_set(world, ctx->use, Action, { .description = "Use: the Use triggers of interactions" });
    ecs_set(world, ctx->use, Binding, { .key = KeyE });
    ecs_enable(world, ctx->use, false);
    ecs_singleton_ensure(world, InteractionContext)->ctx = ctx;

    ctx->interactables = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Interactables" }),
        .terms = {
            { .id = ecs_id(Interaction), .inout = EcsIn },
            { .id = ecs_id(InteractionStatus), .src.id = EcsSelf, .inout = EcsIn }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ctx->interactors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Interactors" }),
        .terms = {
            { .id = ecs_id(WorldTransform), .inout = EcsIn },
            { .id = ecs_id(FirstPersonController), .oper = EcsOr, .inout = EcsInOutNone },
            { .id = Interactor, .inout = EcsInOutNone }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "Fill" }),
        .query.terms = {{ .id = ecs_id(Interaction), .src.id = EcsSelf }},
        .events = { EcsOnAdd, EcsOnSet },
        .callback = box_interaction_on_fill
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "InteractionChanged" }),
        .query.terms = {{ .id = ecs_id(Interaction) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_interaction_on_set,
        .ctx = ctx
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StatusChanged" }),
        .query.terms = {{ .id = ecs_id(InteractionStatus), .src.id = EcsSelf }},
        .events = { EcsOnSet },
        .callback = box_interaction_on_status,
        .ctx = ctx
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "Click" }),
        .query.terms = {{ .id = Interactive, .src.id = EcsSelf }},
        .events = { Clicked },
        .callback = box_interaction_on_click,
        .ctx = ctx
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "Hover" }),
        .query.terms = {{ .id = Hovered, .src.id = EcsSelf }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = box_interaction_on_hover,
        .ctx = ctx
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsPreStore,
        .run = BoxInteractionUpdate,
        .ctx = ctx
    });

    box_interaction_functions_init(world);
}
