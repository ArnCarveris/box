/**
 * @file animation/animator.c
 * @brief Animator playback: advances the time of every Animator, resolves the targets of the
 * tracks of its clip and writes the sampled values into their components.
 */

#include "skin.h"
#include <math.h>

/** A track of the clip of an animator, resolved to the entity it writes */
typedef struct animator_binding_t {
    ecs_entity_t track;         /**< The track */
    ecs_entity_t target;        /**< Entity the track writes */
    AnimationTrackState state;  /**< Component, size, offset and kind of the member */
    ecs_ref_t ref;              /**< AnimationTrack of the track */
} animator_binding_t;

/** The bindings of an animator that write one component of one entity */
typedef struct animator_group_t {
    ecs_entity_t target;        /**< Entity the bindings write */
    ecs_entity_t component;     /**< Component the bindings write */
    ecs_size_t size;            /**< Size of the component */
    int32_t first;              /**< Index of the first binding of the group */
    int32_t count;              /**< Bindings in the group */
    ecs_ref_t ref;              /**< The component of the target, 0 until the first write */
} animator_group_t;

/** Private state of an entity with Animator: the resolved tracks of its clip */
typedef struct AnimatorState {
    ecs_entity_t clip;      /**< Clip the bindings were built for */
    uint32_t version;       /**< Version of the clip at the build */
    float duration;         /**< Duration of the clip at the build */
    float time;             /**< Time of the previous frame */
    bool back;              /**< AnimationPingPong is on its way back */
    bool built;             /**< The bindings were built at least once */
    bool started;           /**< The clip played at least one frame */
    bool dirty;             /**< The hierarchy under the entity changed or a target died */
    bool skinned;           /**< The entity draws a Skin: the clip plays in the vertex stages and
                             *   no track is bound */
    bool paused;            /**< Animator.paused of the previous frame */
    bool unscaled;          /**< The entity had UnscaledTime in the previous frame */
    float speed;            /**< Animator.speed of the previous frame */
    AnimationMode mode;     /**< Animator.mode of the previous frame */
    ecs_entity_t from;      /**< Clip a skinned entity played before it switched to its clip */
    float from_time;        /**< Time of that clip when it switched */
    double switched;        /**< Time of its clock when it switched */
    ecs_vec_t bindings;     /**< animator_binding_t, the valid tracks with a target */
    ecs_vec_t previous;     /**< animator_binding_t, the bindings before the last build */
    ecs_vec_t groups;       /**< animator_group_t, the bindings by target and component */
    ecs_vec_t warned;       /**< ecs_entity_t, tracks whose missing target was reported */
} AnimatorState;

static ECS_COMPONENT_DECLARE(AnimatorState);

/** Initialize an animator state: nothing built and empty vectors.
 *
 * @param s The state
 */
static void box_animator_state_init(
    AnimatorState *s)
{
    *s = (AnimatorState){0};
    ecs_vec_init_t(NULL, &s->bindings, animator_binding_t, 0);
    ecs_vec_init_t(NULL, &s->previous, animator_binding_t, 0);
    ecs_vec_init_t(NULL, &s->groups, animator_group_t, 0);
    ecs_vec_init_t(NULL, &s->warned, ecs_entity_t, 0);
}

/** Free the vectors of an animator state.
 *
 * @param s The state
 */
static void box_animator_state_free(
    AnimatorState *s)
{
    ecs_vec_fini_t(NULL, &s->bindings, animator_binding_t);
    ecs_vec_fini_t(NULL, &s->previous, animator_binding_t);
    ecs_vec_fini_t(NULL, &s->groups, animator_group_t);
    ecs_vec_fini_t(NULL, &s->warned, ecs_entity_t);
}

/** Construct animator states with nothing built and empty vectors.
 *
 * @param ptr The states
 * @param count Number of states
 * @param ti Type info
 */
static void box_animator_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    AnimatorState *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_animator_state_init(&s[i]);
    }
}

/** Destruct animator states.
 *
 * @param ptr The states
 * @param count Number of states
 * @param ti Type info
 */
static void box_animator_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    AnimatorState *s = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_animator_state_free(&s[i]);
    }
}

/** Move animator states, leaving the sources empty.
 *
 * @param dst The destination states
 * @param src The source states
 * @param count Number of states
 * @param ti Type info
 */
static void box_animator_state_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_animator_state_dtor(dst, count, ti);
    ecs_os_memcpy(dst, src, ti->size * count);
    box_animator_state_ctor(src, count, ti);
}

/** Copy animator states: a copy starts empty and builds its own bindings.
 *
 * @param dst The destination states
 * @param src The source states
 * @param count Number of states
 * @param ti Type info
 */
static void box_animator_state_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    box_animator_state_dtor(dst, count, ti);
    box_animator_state_ctor(dst, count, ti);
}

/** Report once that the target of a track of the clip of an animator is missing.
 *
 * @param world The world
 * @param e The animated entity
 * @param s Its state
 * @param track The track
 * @param path The target path of the track
 */
static void box_animator_warn(
    const ecs_world_t *world,
    ecs_entity_t e,
    AnimatorState *s,
    ecs_entity_t track,
    const char *path)
{
    const ecs_entity_t *warned = ecs_vec_first_t(&s->warned, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&s->warned);
    bool found = false;
    for (i = 0; i < count && !found; i ++) {
        found = warned[i] == track;
    }

    if (!found) {
        *ecs_vec_append_t(NULL, &s->warned, ecs_entity_t) = track;
        char *entity = ecs_get_path(world, e);
        char *name = ecs_get_path(world, track);
        ecs_warn("Animator '%s': target '%s' of track '%s' not found, the track is skipped",
            entity, path, name);
        ecs_os_free(entity);
        ecs_os_free(name);
    }
}

/** Bind a child of the clip of an animator when it is a valid track whose target exists.
 *
 * @param world The world
 * @param e The animated entity
 * @param s Its state
 * @param track The child of the clip
 */
static void box_animator_bind(
    const ecs_world_t *world,
    ecs_entity_t e,
    AnimatorState *s,
    ecs_entity_t track)
{
    const AnimationTrackState *state = ecs_get(world, track, AnimationTrackState);
    const AnimationTrack *t = state && state->kind
        ? ecs_get(world, track, AnimationTrack) : NULL;
    ecs_entity_t target = e;
    if (t && t->target && t->target[0]) {
        target = box_animation_lookup(world, e, t->target);
    }

    if (t && target) {
        animator_binding_t *b = ecs_vec_append_t(NULL, &s->bindings, animator_binding_t);
        b->track = track;
        b->target = target;
        b->state = *state;
        b->ref = ecs_ref_init(world, track, AnimationTrack);
    } else if (t) {
        box_animator_warn(world, e, s, track, t->target);
    }
}

/** Whether the bindings of an animator differ from the ones before its last build: a track,
 * its target, its resolved member or its version, so a key edit of a track counts.
 *
 * @param s The state
 * @return True when the bindings changed
 */
static bool box_animator_rebound(
    const AnimatorState *s)
{
    const animator_binding_t *b = ecs_vec_first_t(&s->bindings, animator_binding_t);
    const animator_binding_t *p = ecs_vec_first_t(&s->previous, animator_binding_t);
    int32_t i, count = ecs_vec_count(&s->bindings);
    bool result = count != ecs_vec_count(&s->previous);
    for (i = 0; i < count && !result; i ++) {
        result = b[i].track != p[i].track || b[i].target != p[i].target ||
            b[i].state.component != p[i].state.component ||
            b[i].state.size != p[i].state.size || b[i].state.offset != p[i].state.offset ||
            b[i].state.kind != p[i].state.kind || b[i].state.version != p[i].state.version;
    }

    return result;
}

/** Order bindings by target, then component, then track.
 *
 * @param a The first binding
 * @param b The second binding
 * @return Negative, zero or positive as the first orders before, with or after the second
 */
static int box_animator_binding_compare(
    const void *a,
    const void *b)
{
    const animator_binding_t *x = a, *y = b;
    int result = (x->target > y->target) - (x->target < y->target);
    if (!result) {
        result = (x->state.component > y->state.component) -
            (x->state.component < y->state.component);
    }

    if (!result) {
        result = (x->track > y->track) - (x->track < y->track);
    }

    return result;
}

/** Sort the bindings of an animator and group them by the component of the entity they write.
 *
 * @param s The state
 */
static void box_animator_group(
    AnimatorState *s)
{
    animator_binding_t *b = ecs_vec_first_t(&s->bindings, animator_binding_t);
    int32_t i, count = ecs_vec_count(&s->bindings);
    animator_group_t *g = NULL;
    ecs_vec_clear(&s->groups);
    if (count > 1) {
        qsort(b, (size_t)count, sizeof(animator_binding_t), box_animator_binding_compare);
    }

    for (i = 0; i < count; i ++) {
        if (!g || g->target != b[i].target || g->component != b[i].state.component) {
            g = ecs_vec_append_t(NULL, &s->groups, animator_group_t);
            *g = (animator_group_t){
                .target = b[i].target,
                .component = b[i].state.component,
                .size = b[i].state.size,
                .first = i
            };
        }

        g->count ++;
    }
}

/** Rebuild the bindings of an animator: the target of each track of its clip.
 *
 * @param world The world
 * @param e The animated entity
 * @param a Its animator
 * @param s Its state
 * @param version The current version of the clip
 * @return True when the clip, its duration or the bindings changed, so the values are written
 */
static bool box_animator_build(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Animator *a,
    AnimatorState *s,
    uint32_t version)
{
    bool result = !s->built || s->clip != a->clip;
    if (s->clip != a->clip) {
        ecs_vec_clear(&s->warned);
        s->back = false;
        s->started = false;
    }

    ecs_vec_t previous = s->previous;
    s->previous = s->bindings;
    s->bindings = previous;
    ecs_vec_clear(&s->bindings);

    float duration = box_animation_clip_duration(world, a->clip);
    result = result || duration != s->duration;
    s->clip = a->clip;
    s->version = version;
    s->dirty = false;
    s->built = true;
    s->duration = duration;

    s->skinned = ecs_has(world, e, Skin);
    ecs_iter_t it = ecs_children(world, a->clip);
    while (!s->skinned && ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_animator_bind(world, e, s, it.entities[i]);
        }
    }

    box_animator_group(s);

    return result || box_animator_rebound(s);
}

/** Advance the time of an animator by a step and wrap it by its mode.
 *
 * @param a The animator
 * @param s Its state, whose ping pong direction is updated
 * @param time The time before the step
 * @param step Seconds to advance, negative to play back
 * @return The time after the step, in 0..duration
 */
static float box_animator_advance(
    const Animator *a,
    AnimatorState *s,
    float time,
    float step)
{
    float d = s->duration;
    float result = 0.0f;
    if (d <= 0.0f) {
        result = 0.0f;
    } else if (a->mode == AnimationOnce) {
        result = glm_clamp(time + step, 0.0f, d);
    } else if (a->mode == AnimationPingPong) {
        float period = 2.0f * d;
        float t = glm_clamp(time, 0.0f, d);
        float x = fmodf((s->back ? period - t : t) + step, period);
        x = x < 0.0f ? x + period : x;
        x = x >= period ? 0.0f : x;
        s->back = x > d;
        result = s->back ? period - x : x;
    } else {
        float t = fmodf(time + step, d);
        t = t < 0.0f ? t + d : t;
        result = t >= d ? 0.0f : t;
    }

    return result;
}

/** Whether an animator in AnimationOnce reached the end it plays towards.
 *
 * @param a The animator, with its new time
 * @param duration The duration of its clip
 * @return True when the clip in AnimationOnce is at its end
 */
static bool box_animator_finished(
    const Animator *a,
    float duration)
{
    bool result = false;
    if (a->mode == AnimationOnce) {
        result = duration <= 0.0f || (a->speed < 0.0f ? a->time <= 0.0f : a->time >= duration);
    }

    return result;
}

/** Sample every bound track at a time and write the values into the targets, one component at
 * a time with one OnSet per changed component. A component whose members already hold the
 * values of its tracks is not written and emits no OnSet.
 *
 * @param world The world
 * @param stage The stage the system writes through
 * @param s The state of the animator
 * @param time The time
 */
static void box_animator_write(
    const ecs_world_t *world,
    ecs_world_t *stage,
    AnimatorState *s,
    float time)
{
    animator_binding_t *b = ecs_vec_first_t(&s->bindings, animator_binding_t);
    animator_group_t *g = ecs_vec_first_t(&s->groups, animator_group_t);
    int32_t i, j, count = ecs_vec_count(&s->groups);
    for (i = 0; i < count; i ++) {
        if (!ecs_is_alive(world, g[i].target)) {
            s->dirty = true;
            continue;
        }

        if (!ecs_is_alive(world, g[i].component)) {
            continue;
        }

        if (!g[i].ref.entity && ecs_get_table(world, g[i].target)) {
            g[i].ref = ecs_ref_init_id(world, g[i].target, g[i].component);
        }

        void *ptr = g[i].ref.entity ? ecs_ref_get_id(world, &g[i].ref, g[i].component) : NULL;
        const void *cur = ptr ? ptr : ecs_get_id(world, g[i].target, g[i].component);
        bool changed = false;
        for (j = g[i].first; j < g[i].first + g[i].count; j ++) {
            const AnimationTrack *t = ecs_ref_get(world, &b[j].ref, AnimationTrack);
            if (!t || !ecs_vec_count(&t->curve.keys)) {
                continue;
            }

            float value = box_curve_value(&t->curve, time, 0.0f);
            if (cur && box_animation_equals(b[j].state.kind,
                ECS_OFFSET(cur, b[j].state.offset), value))
            {
                continue;
            }

            if (!ptr) {
                ptr = ecs_ensure_id(stage, g[i].target, g[i].component, (size_t)g[i].size);
                cur = ptr;
            }

            box_animation_store(b[j].state.kind, ECS_OFFSET(ptr, b[j].state.offset), value);
            changed = true;
        }

        if (changed) {
            ecs_modified_id(stage, g[i].target, g[i].component);
        }
    }
}

/** Give the entities the tracks of an animator move their own DynamicTransform, so each one
 * is a mover of the spatial index and its transform is computed every frame.
 *
 * @param world The world
 * @param stage The stage the system writes through
 * @param s The state of the animator
 */
static void box_animator_dynamic(
    const ecs_world_t *world,
    ecs_world_t *stage,
    const AnimatorState *s)
{
    const animator_group_t *g = ecs_vec_first_t(&s->groups, animator_group_t);
    int32_t i, count = ecs_vec_count(&s->groups);
    for (i = 0; i < count; i ++) {
        ecs_entity_t c = g[i].component;
        bool transform = c == ecs_id(Position) || c == ecs_id(Rotation) || c == ecs_id(Scale);
        if (transform && !ecs_owns_id(world, g[i].target, DynamicTransform)) {
            ecs_add_id(stage, g[i].target, DynamicTransform);
        }
    }
}

/** Play one frame of an animator.
 *
 * @param world The world
 * @param stage The stage the system writes through
 * @param e The animated entity
 * @param a Its animator
 * @param s Its state
 * @param dt The delta time of the frame
 * @param unscaled The entity has UnscaledTime, dt is the delta of the world
 */
static void box_animator_play(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t e,
    Animator *a,
    AnimatorState *s,
    float dt,
    bool unscaled)
{
    ecs_entity_t clip = a->clip;
    if (clip && ecs_is_alive(world, clip) && ecs_has(world, clip, AnimationClip)) {
        uint32_t version = box_animation_clip_version(world, clip);
        bool rebuild = !s->built || s->clip != clip || s->version != version || s->dirty;
        bool changed = false;
        if (s->skinned && s->started && s->clip && s->clip != clip) {
            s->from = s->clip;
            s->from_time = s->time;
            s->switched = unscaled ? (double)ecs_get_world_info(world)->world_time_total
                : box_game_time(world);
        }

        if (rebuild) {
            changed = box_animator_build(world, e, a, s, version);
            box_animator_dynamic(world, stage, s);
        }

        float time = a->time;
        bool write = changed || !s->started || time != s->time;
        if (!s->started && a->speed < 0.0f && time <= 0.0f) {
            time = s->duration;
        }

        if (!a->paused) {
            time = box_animator_advance(a, s, time, dt * a->speed);
        }

        if (s->skinned && (write || a->speed != s->speed || a->mode != s->mode ||
            a->paused != s->paused || unscaled != s->unscaled))
        {
            ecs_modified(stage, e, Animator);
        }

        s->speed = a->speed;
        s->mode = a->mode;
        s->paused = a->paused;
        s->unscaled = unscaled;
        write = write || time != s->time;
        a->time = time;
        a->finished = box_animator_finished(a, s->duration);
        if (write) {
            box_animator_write(world, stage, s, time);
        }

        s->time = time;
        s->started = true;
    }
}

bool box_animator_playback(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_animator_playback_t *out)
{
    const Animator *a = ecs_get(world, e, Animator);
    const AnimatorState *s = a ? ecs_get(world, e, AnimatorState) : NULL;
    bool result = a && a->clip && ecs_is_alive(world, a->clip) &&
        ecs_has(world, a->clip, AnimationClip);
    if (result) {
        float d = box_animation_clip_duration(world, a->clip);
        float t = glm_clamp(a->time, 0.0f, d);
        bool back = s && s->clip == a->clip && s->back;
        out->clip = a->clip;
        out->mode = a->mode;
        out->duration = d;
        out->phase = a->mode == AnimationPingPong && back ? 2.0f * d - t : t;
        out->rate = a->paused ? 0.0f : a->speed;
        out->unscaled = ecs_owns_id(world, e, UnscaledTime);
        out->from = s && s->clip == a->clip ? s->from : 0;
        out->from_time = s ? s->from_time : 0.0f;
        out->switched = s ? s->switched : 0.0;
    }

    return result;
}

/** Play every animator for one frame by the game delta, or the world delta with UnscaledTime.
 *
 * @param it The iterator
 */
static void BoxAnimatorPlay(
    ecs_iter_t *it)
{
    Animator *a = ecs_field(it, Animator, 0);
    AnimatorState *s = ecs_field(it, AnimatorState, 1);
    bool unscaled = ecs_field_is_set(it, 2);
    float dt = unscaled ? it->delta_time : box_game_delta(it->world);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (s) {
            box_animator_play(it->world, it->stage, it->entities[i], &a[i], &s[i], dt,
                unscaled);
        } else {
            ecs_add(it->stage, it->entities[i], AnimatorState);
        }
    }
}

/** Mark an animator and the animators above it for a rebuild of their targets.
 *
 * @param world The world
 * @param e The nearest animator above an entity whose place in the hierarchy changed
 */
static void box_animator_mark(
    ecs_world_t *world,
    ecs_entity_t e)
{
    while (e && ecs_is_alive(world, e)) {
        AnimatorState *s = ecs_get_mut(world, e, AnimatorState);
        if (s) {
            s->dirty = true;
        }

        e = ecs_get_parent(world, e);
    }
}

/** Mark the animators above entities that entered or left the hierarchy under an animator,
 * or that were renamed there.
 *
 * @param it The iterator
 */
static void BoxAnimatorOnTree(
    ecs_iter_t *it)
{
    box_animator_mark(it->world, ecs_field_src(it, it->field_count - 1));
}

/** Add the private state to an instance that gained Animator without it, remove it with
 * Animator unless the entity is deleted. Every other entity gains it with Animator through
 * With. The changes go through the stage, the entity is mid table move.
 *
 * @param it The iterator
 */
static void BoxAnimatorOnAnimator(
    ecs_iter_t *it)
{
    bool deleted = !it->other_table || !ecs_table_get_type(it->other_table)->count;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (it->event == EcsOnAdd) {
            if (!ecs_has(it->world, it->entities[i], AnimatorState)) {
                ecs_add(it->stage, it->entities[i], AnimatorState);
            }
        } else if (!deleted) {
            ecs_remove(it->stage, it->entities[i], AnimatorState);
        }
    }
}

void box_animator_import(
    ecs_world_t *world)
{
    box_types_default(world, Animator, { .speed = 1.0f, .mode = AnimationLoop });
    ecs_add_pair(world, ecs_id(Animator), EcsOnInstantiate, EcsCopy);

    ECS_COMPONENT_DEFINE(world, AnimatorState);
    ecs_set_hooks(world, AnimatorState, {
        .ctor = box_animator_state_ctor,
        .dtor = box_animator_state_dtor,
        .move = box_animator_state_move,
        .copy = box_animator_state_copy
    });
    ecs_add_pair(world, ecs_id(AnimatorState), EcsOnInstantiate, EcsDontInherit);
    ecs_add_pair(world, ecs_id(Animator), EcsWith, ecs_id(AnimatorState));

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "AnimatorOnAnimator" }),
        .query.terms = {{ .id = ecs_id(Animator), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxAnimatorOnAnimator
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "AnimatorOnTree" }),
        .query.terms = {{ .id = ecs_id(AnimatorState), .src.id = EcsUp, .trav = EcsChildOf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxAnimatorOnTree
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "AnimatorOnName" }),
        .query.terms = {
            { .id = ecs_pair(ecs_id(EcsIdentifier), EcsName), .src.id = EcsSelf },
            { .id = ecs_id(AnimatorState), .src.id = EcsUp, .trav = EcsChildOf,
              .inout = EcsInOutFilter }
        },
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = BoxAnimatorOnTree
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "AnimatorPlay" }),
        .query.terms = {
            { .id = ecs_id(Animator), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(AnimatorState), .src.id = EcsSelf, .inout = EcsInOut,
              .oper = EcsOptional },
            { .id = UnscaledTime, .src.id = EcsSelf, .oper = EcsOptional,
              .inout = EcsInOutNone },
            { .id = EcsWildcard, .src.id = EcsIsEntity, .inout = EcsOut }
        },
        .phase = EcsOnUpdate,
        .callback = BoxAnimatorPlay
    });
}
