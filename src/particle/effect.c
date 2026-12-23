/**
 * @file particle/effect.c
 * @brief Plays effect templates once at a point from a pool of instances per template, within
 * the budgets of ParticleSettings, and returns an instance to its pool once it played out.
 *
 * An instance is a root with an (EffectOf, template) pair, deleted with its template, and an
 * EffectPlay; its emitters hold an EffectLayer and its flashes an EffectLight. A free instance
 * is disabled, so the queries of the effects match only the instances that play.
 *
 * Flashes are written at a play and after each step of its clock, for the light extract of the
 * next frame. A burst from a deferred system makes its instance when the commands merge, and it
 * is collected before the transforms, so it plays in that frame like any other burst.
 */

#include "effect.h"
#include "simulate.h"
#include "../portal/portal.h"
#include "../render/particles.h"

/** The play of an instance, on its root next to its ParticleEffect */
typedef struct EffectPlay {
    bool playing;           /**< Plays, else waits disabled in the pool */
    bool collected;         /**< Its layers and flashes were collected */
    bool held;              /**< Recycled in this frame: the clock holds while the layers reset */
    bool busy;              /**< A layer emits or has particles, found by the advance */
    int64_t frame;          /**< Frame of the effects the play started in */
    uint64_t time;          /**< Microseconds into the play */
    uint64_t emit;          /**< Microseconds into the play the last layer stops emitting */
    uint64_t retire;        /**< emit plus the longest lifetime of the layers, or the longest
                             *   flash when that is later */
    uint64_t flash;         /**< Microseconds of the longest flash */
    dvec3 position;         /**< World position of the play */
} EffectPlay;

/** An emitter of an instance and when its emission ends */
typedef struct EffectLayer {
    uint64_t emit;          /**< Microseconds into the play its last burst goes off */
    uint64_t life;          /**< Longest lifetime of its particles in microseconds */
    bool stopped;           /**< Its emission ended in this play */
} EffectLayer;

/** A light an EffectFlash of an instance flashes */
typedef struct EffectLight {
    float own;              /**< Intensity of its light before the first flash */
} EffectLight;

/** The pool of instances of one template */
typedef struct box_particle_effect_t {
    ecs_entity_t template_; /**< The template */
    bool prefab;            /**< The template is a prefab, else a script template */
    bool empty;             /**< The prefab holds no emitter, or an instance of the script
                             *   template had none */
    int32_t playing;        /**< Instances playing */
} box_particle_effect_t;

/** An entity of a walk of an instance and the nearest emitter at or above it */
typedef struct box_particle_walk_t {
    ecs_entity_t entity;    /**< The entity */
    ecs_entity_t layer;     /**< The emitter, 0 for none */
} box_particle_walk_t;

/** A layer a collect found */
typedef struct box_particle_found_t {
    ecs_entity_t entity;    /**< The emitter */
    uint64_t emit;          /**< Microseconds into the play its last burst goes off */
    uint64_t life;          /**< Longest lifetime of its particles in microseconds */
} box_particle_found_t;

/** State of the effects of a world */
typedef struct box_particle_effects_t {
    ecs_map_t by_template;  /**< Template to box_particle_effect_t* */
    ecs_vec_t effects;      /**< box_particle_effect_t* */
    int32_t playing;        /**< Instances of every template playing */
    int32_t recycled;       /**< Bursts recycled since the last frame */
    int32_t merged;         /**< Bursts merged since the last frame */
    int32_t dropped;        /**< Bursts dropped since the last frame */
    int32_t pending;        /**< Instances made while the world was deferred, whose layers
                             *   were not collected yet */
    int64_t frame;          /**< Frames the effects ran */
    ecs_query_t *views;     /**< View, for EffectSkip */
    ecs_query_t *surfaces;  /**< Surface and an optional SurfaceStatus, for EffectSkip */
    ecs_query_t *roots;     /**< EffectPlay and ParticleEffect of the instances that play */
    ecs_query_t *layers;    /**< EffectLayer and ParticlePlayback of the layers of the instances
                             *   that play, and the EffectPlay of their instance */
    ecs_query_t *lights;    /**< EffectFlash, PointLight and EffectLight of the flashes of the
                             *   instances that play, and the EffectPlay of their instance */
    ecs_query_t *free;      /**< EffectPlay of the disabled instances of $template */
    int32_t free_template;  /**< Variable of the template of free */
    const box_render_particles_t *extract; /**< State of the particle extract, NULL for none */
    ecs_vec_t stack;        /**< box_particle_walk_t, scratch of the walks */
    ecs_vec_t found;        /**< box_particle_found_t, scratch of a collect */
    ecs_vec_t later;        /**< ecs_entity_t, roots that collect or retire after a query */
} box_particle_effects_t;

/** Singleton that owns the state of the particle effects */
typedef struct ParticleEffectState {
    box_particle_effects_t *state; /**< The state */
} ParticleEffectState;

static ECS_COMPONENT_DECLARE(ParticleEffectState);
static ECS_COMPONENT_DECLARE(EffectPlay);
static ECS_COMPONENT_DECLARE(EffectLayer);
static ECS_COMPONENT_DECLARE(EffectLight);
static ECS_TAG_DECLARE(EffectOf);

/** Check whether an entity is a script template.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it is
 */
static bool box_particle_is_template(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const EcsScript *script = ecs_get(world, e, EcsScript);

    return script && script->template_;
}

/** Push the children of an entity on the scratch stack.
 *
 * @param world The world
 * @param s The state
 * @param e The entity
 * @param layer The nearest emitter at or above it, 0 for none
 */
static void box_particle_push_children(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t e,
    ecs_entity_t layer)
{
    int32_t i;
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            *ecs_vec_append_t(NULL, &s->stack, box_particle_walk_t) =
                (box_particle_walk_t){ .entity = it.entities[i], .layer = layer };
        }
    }
}

/** Pop the next entity of a walk.
 *
 * @param s The state
 * @return The entity and the nearest emitter at or above it
 */
static box_particle_walk_t box_particle_pop(
    box_particle_effects_t *s)
{
    box_particle_walk_t result = *ecs_vec_last_t(&s->stack, box_particle_walk_t);
    ecs_vec_remove_last(&s->stack);

    return result;
}

/** Start a walk of an entity and its descendants.
 *
 * @param s The state
 * @param e The entity
 */
static void box_particle_walk(
    box_particle_effects_t *s,
    ecs_entity_t e)
{
    ecs_vec_clear(&s->stack);
    *ecs_vec_append_t(NULL, &s->stack, box_particle_walk_t) =
        (box_particle_walk_t){ .entity = e };
}

/** Check whether a prefab or one of its descendants is an emitter.
 *
 * @param world The world
 * @param s The state
 * @param e The prefab
 * @return Whether it holds an emitter
 */
static bool box_particle_has_emitter(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t e)
{
    bool result = false;
    box_particle_walk(s, e);
    while (!result && ecs_vec_count(&s->stack)) {
        box_particle_walk_t next = box_particle_pop(s);
        result = ecs_has(world, next.entity, ParticleEmitter);
        box_particle_push_children(world, s, next.entity, 0);
    }

    return result;
}

/** Get the microseconds into a play at which a burst goes off for the last time; one that
 * repeats forever goes off once.
 *
 * @param burst The burst
 * @return The microseconds
 */
static uint64_t box_particle_burst_last(
    const ParticleBurst *burst)
{
    uint64_t period = box_particle_us(burst->at);

    return burst->repeat > 0 ? period * ((uint64_t)burst->repeat + 1) : period;
}

/** Get the microseconds an EffectFlash fades over.
 *
 * @param flash The EffectFlash
 * @return The microseconds, a fifth of a second for seconds of 0
 */
static uint64_t box_particle_flash_us(
    const EffectFlash *flash)
{
    return box_particle_us(flash->seconds > 0 ? flash->seconds : 0.2f);
}

/** Get the intensity of the light of a flash at a time of its play.
 *
 * @param flash The EffectFlash
 * @param light The EffectLight
 * @param time Microseconds into the play
 * @return The intensity
 */
static float box_particle_flash_at(
    const EffectFlash *flash,
    const EffectLight *light,
    uint64_t time)
{
    uint64_t span = box_particle_flash_us(flash);
    float from = flash->intensity > 0 ? flash->intensity : light->own;

    return time < span ? from * (float)(1.0 - (double)time / (double)span) : 0.0f;
}

/** Write the intensity of the light of an entity when it flashes.
 *
 * @param world The world
 * @param e The entity
 * @param time Microseconds into the play
 */
static void box_particle_flash_write(
    ecs_world_t *world,
    ecs_entity_t e,
    uint64_t time)
{
    const EffectLight *own = ecs_get(world, e, EffectLight);
    const EffectFlash *flash = own ? ecs_get(world, e, EffectFlash) : NULL;
    const PointLight *light = flash ? ecs_get(world, e, PointLight) : NULL;
    float value;
    if (light) {
        value = box_particle_flash_at(flash, own, time);
        if (light->intensity != value) {
            PointLight copy = *light;
            copy.intensity = value;
            ecs_set_ptr(world, e, PointLight, &copy);
        }
    }
}

/** Write the flashes of an instance at a time of its play.
 *
 * @param world The world
 * @param s The state
 * @param root The root of the instance
 * @param time Microseconds into the play
 */
static void box_particle_flashes_write(
    ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t root,
    uint64_t time)
{
    box_particle_walk(s, root);
    while (ecs_vec_count(&s->stack)) {
        box_particle_walk_t next = box_particle_pop(s);
        box_particle_push_children(world, s, next.entity, 0);
        box_particle_flash_write(world, next.entity, time);
    }
}

/** Find a layer that a collect found.
 *
 * @param s The state
 * @param e The emitter
 * @return The layer
 */
static box_particle_found_t* box_particle_found(
    box_particle_effects_t *s,
    ecs_entity_t e)
{
    box_particle_found_t *found = ecs_vec_first_t(&s->found, box_particle_found_t);
    int32_t i = 0;
    while (found[i].entity != e) {
        i ++;
    }

    return &found[i];
}

/** Collect the layers and the flashes of an instance, when its template made them: give every
 * layer an EffectLayer and a playback control, every flash an EffectLight and every entity a
 * Position, so the layers follow the root, and write when the play ends into its EffectPlay.
 *
 * @param world The world
 * @param s The state
 * @param root The root of the instance, with an EffectPlay
 * @return The layers
 */
static int32_t box_particle_collect(
    ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t root)
{
    uint64_t emit = 0, retire = 0, flash = 0;
    EffectPlay *play;
    int32_t i, count;
    ecs_vec_clear(&s->found);
    box_particle_walk(s, root);
    while (ecs_vec_count(&s->stack)) {
        box_particle_walk_t next = box_particle_pop(s);
        ecs_entity_t e = next.entity;
        const ParticleEmitter *emitter = ecs_get(world, e, ParticleEmitter);
        const ParticleBurst *burst = ecs_get(world, e, ParticleBurst);
        const EffectFlash *fl = ecs_get(world, e, EffectFlash);
        const PointLight *light = fl ? ecs_get(world, e, PointLight) : NULL;
        float own = light ? light->intensity : 0.0f;
        if (emitter) {
            next.layer = e;
            *ecs_vec_append_t(NULL, &s->found, box_particle_found_t) = (box_particle_found_t){
                .entity = e,
                .life = box_particle_us(emitter->lifetime.max > emitter->lifetime.min
                    ? emitter->lifetime.max : emitter->lifetime.min)
            };
        }

        if (burst && burst->count > 0 && next.layer) {
            box_particle_found_t *layer = box_particle_found(s, next.layer);
            uint64_t last = box_particle_burst_last(burst);
            layer->emit = last > layer->emit ? last : layer->emit;
        }

        if (light) {
            uint64_t span = box_particle_flash_us(fl);
            flash = span > flash ? span : flash;
        }

        box_particle_push_children(world, s, e, next.layer);
        if (light) {
            ecs_set(world, e, EffectLight, { .own = own });
        }

        if (!ecs_has(world, e, Position)) {
            ecs_set(world, e, Position, {0, 0, 0});
        }
    }

    count = ecs_vec_count(&s->found);
    for (i = 0; i < count; i ++) {
        const box_particle_found_t *layer = ecs_vec_get_t(&s->found, box_particle_found_t, i);
        emit = layer->emit > emit ? layer->emit : emit;
        retire = layer->emit + layer->life > retire ? layer->emit + layer->life : retire;
        ecs_set(world, layer->entity, EffectLayer, { .emit = layer->emit, .life = layer->life });
        if (!ecs_has(world, layer->entity, ParticlePlayback)) {
            ecs_set(world, layer->entity, ParticlePlayback, { .state = ParticlePlaying });
        }
    }

    play = ecs_get_mut(world, root, EffectPlay);
    play->emit = emit;
    play->flash = flash;
    play->retire = flash > retire ? flash : retire;
    play->collected = true;

    return count;
}

/** Write the times of the play of an instance into its ParticleEffect.
 *
 * @param effect The ParticleEffect
 * @param play The EffectPlay
 */
static void box_particle_effect_times(
    ParticleEffect *effect,
    const EffectPlay *play)
{
    effect->time = (float)((double)play->time * 1e-6);
    effect->emit = (float)((double)play->emit * 1e-6);
    effect->retire = (float)((double)play->retire * 1e-6);
}

/** Enable or disable every entity of an instance.
 *
 * @param world The world
 * @param s The state
 * @param root The root of the instance
 * @param enabled Whether to enable
 */
static void box_particle_enable(
    ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t root,
    bool enabled)
{
    box_particle_walk(s, root);
    while (ecs_vec_count(&s->stack)) {
        box_particle_walk_t next = box_particle_pop(s);
        box_particle_push_children(world, s, next.entity, 0);
        ecs_enable(world, next.entity, enabled);
    }
}

/** Get the pool of a template, making it. A new pool of a prefab records whether the prefab
 * holds an emitter.
 *
 * @param world The world
 * @param s The state
 * @param template_ The template
 * @param prefab Whether it is a prefab
 * @return The pool
 */
static box_particle_effect_t* box_particle_effect_get(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t template_,
    bool prefab)
{
    box_particle_effect_t *result = ecs_map_get_deref(
        &s->by_template, box_particle_effect_t, template_);
    if (!result) {
        result = ecs_os_calloc_t(box_particle_effect_t);
        result->template_ = template_;
        result->prefab = prefab;
        result->empty = prefab && !box_particle_has_emitter(world, s, template_);
        *ecs_vec_append_t(NULL, &s->effects, box_particle_effect_t*) = result;
        ecs_map_insert_ptr(&s->by_template, template_, result);
    }

    return result;
}

/** Get the pool of the template of an instance.
 *
 * @param s The state
 * @param effect The ParticleEffect of the instance
 * @return The pool, NULL when the template has none
 */
static box_particle_effect_t* box_particle_pool_of(
    box_particle_effects_t *s,
    const ParticleEffect *effect)
{
    return ecs_map_get_deref(&s->by_template, box_particle_effect_t, effect->effect);
}

/** Free the pool of a template; Flecs deletes its instances with the template.
 *
 * @param s The state
 * @param index Index of the pool
 */
static void box_particle_effect_free(
    box_particle_effects_t *s,
    int32_t index)
{
    box_particle_effect_t *effect = *ecs_vec_get_t(&s->effects, box_particle_effect_t*, index);
    ecs_map_remove(&s->by_template, effect->template_);
    ecs_vec_remove_t(&s->effects, box_particle_effect_t*, index);
    ecs_os_free(effect);
}

/** End the play of an instance that played: disable it and return it to its pool.
 *
 * @param world The world
 * @param s The state
 * @param root The root of the instance
 */
static void box_particle_retire(
    ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t root)
{
    ecs_get_mut(world, root, EffectPlay)->playing = false;
    box_particle_enable(world, s, root, false);
}

/** Check whether a view sees a point within a distance of its camera.
 *
 * @param world The world
 * @param s The state
 * @param view The view entity
 * @param v The view
 * @param position The point
 * @param distance Largest distance from the camera, 0 or less for any
 * @return Whether the point is inside the frustum of the camera and within the distance
 */
static bool box_particle_view_sees(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    ecs_entity_t view,
    const View *v,
    const dvec3 position,
    float distance)
{
    const ViewFreeze *frozen = ecs_get(world, view, ViewFreeze);
    const Camera *c = v->camera && ecs_is_alive(world, v->camera)
        ? ecs_get(world, v->camera, Camera)
        : NULL;
    WorldTransform t_buf;
    const WorldTransform *t = c ? box_transform_world(world, v->camera, &t_buf) : NULL;
    mat4 transform, inverse, proj, view_proj;
    vec4 point = { 0, 0, 0, 1.0f }, clip;
    float width, height;
    bool result = false;
    if (frozen && frozen->captured) {
        c = &frozen->settings;
        t = &frozen->transform;
    }

    if (!c) {
        goto done;
    }

    if (t) {
        box_transform_mat4(t, t->position, transform);
        box_dvec3_rel(position, t->position, point);
    } else {
        glm_mat4_identity(transform);
        box_dvec3_rel(position, (dvec3){0, 0, 0}, point);
    }

    if (distance > 0 && glm_vec3_norm(point) > distance) {
        goto done;
    }

    glm_mat4_inv(transform, inverse);
    box_surface_view_size(ECS_CONST_CAST(ecs_world_t*, world), s->surfaces, view, &width,
        &height);
    box_camera_projection(c, width, height, proj);
    glm_mat4_mul(proj, inverse, view_proj);
    glm_mat4_mulv(view_proj, point, clip);
    if (clip[3] <= 1e-6f) {
        goto done;
    }

    result = fabsf(clip[0]) <= clip[3] && fabsf(clip[1]) <= clip[3] &&
        clip[2] >= 0.0f && clip[2] <= clip[3];
done:
    return result;
}

/** Check whether the lens of any view sees a point.
 *
 * @param world The world
 * @param s The state
 * @param position The point
 * @param distance Largest distance from the camera of a view, 0 or less for any
 * @return Whether a view sees it
 */
static bool box_particle_point_seen(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    const dvec3 position,
    float distance)
{
    bool result = false;
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->views);
    while (!result && ecs_query_next(&it)) {
        const View *views = ecs_field(&it, View, 0);
        for (i = 0; i < it.count && !result; i ++) {
            result = box_particle_view_sees(world, s, it.entities[i], &views[i], position,
                distance);
        }
    }

    if (result) {
        ecs_iter_fini(&it);
    }

    return result;
}

/** Check whether any view sees a burst, for EffectSkip: directly, or through one open warp the
 * burst is in front of. Walls and the opening of the warp do not count.
 *
 * @param world The world
 * @param s The state
 * @param position The point of the burst
 * @param distance Largest distance from a camera, 0 or less for any
 * @return Whether a view sees it
 */
static bool box_particle_seen(
    ecs_world_t *world,
    box_particle_effects_t *s,
    const dvec3 position,
    float distance)
{
    const box_portal_index_t *index = box_portal_index(world);
    bool result = box_particle_point_seen(world, s, position, distance);
    int32_t i, count = index ? ecs_vec_count(&index->portals) : 0;

    for (i = 0; i < count && !result; i ++) {
        const box_portal_portal_t *portal = ecs_vec_get_t(&index->portals,
            box_portal_portal_t, i);
        dvec3 through;
        vec3 offset;

        if (portal->link < 0 || !(portal->open > 0.0f)) {
            continue;
        }

        box_dvec3_rel(position, portal->origin, offset);
        if (glm_vec3_dot(offset, ECS_CONST_CAST(float*, portal->normal)) <= 0.0f) {
            box_portal_warp_point(&portal->warp, position, through);
            result = box_particle_point_seen(world, s, through, distance);
        }
    }

    return result;
}

/** Find the playing instance of a template nearest to a point, for EffectMerge.
 *
 * @param world The world
 * @param s The state
 * @param pool The pool of the template
 * @param position The point
 * @param distance Largest distance
 * @return The root of the instance, 0 when none plays within the distance
 */
static ecs_entity_t box_particle_nearby(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    const box_particle_effect_t *pool,
    const dvec3 position,
    float distance)
{
    ecs_entity_t result = 0;
    float best = distance > 0 ? distance : 0.0f;
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->roots);
    while (ecs_query_next(&it)) {
        const EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        const ParticleEffect *effect = ecs_field(&it, ParticleEffect, 1);
        for (i = 0; i < it.count; i ++) {
            vec3 rel;
            float d;
            if (!play[i].playing || effect[i].effect != pool->template_) {
                continue;
            }

            box_dvec3_rel(position, play[i].position, rel);
            d = glm_vec3_norm(rel);
            if (d <= best) {
                best = d;
                result = it.entities[i];
            }
        }
    }

    return result;
}

/** Find the instance that has played longest, of a template or of any, that did not start in
 * this frame.
 *
 * @param world The world
 * @param s The state
 * @param pool The pool of the template, NULL for every template
 * @return The root of the instance, 0 when every playing instance started in this frame
 */
static ecs_entity_t box_particle_oldest(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    const box_particle_effect_t *pool)
{
    const EffectPlay *best = NULL;
    ecs_entity_t result = 0;
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->roots);
    while (ecs_query_next(&it)) {
        const EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        const ParticleEffect *effect = ecs_field(&it, ParticleEffect, 1);
        for (i = 0; i < it.count; i ++) {
            const EffectPlay *p = &play[i];
            if (!p->playing || p->frame == s->frame ||
                (pool && effect[i].effect != pool->template_))
            {
                continue;
            }

            if (!best || p->frame < best->frame || (p->frame == best->frame &&
                p->time > best->time))
            {
                best = p;
                result = it.entities[i];
            }
        }
    }

    return result;
}

/** Find a free instance of a template: a disabled one that did not start a play in this
 * frame while the world was deferred.
 *
 * @param world The world
 * @param s The state
 * @param pool The pool of the template
 * @return The root of the instance, 0 when every instance plays
 */
static ecs_entity_t box_particle_free_instance(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    const box_particle_effect_t *pool)
{
    ecs_entity_t result = 0;
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->free);
    ecs_iter_set_var(&it, s->free_template, pool->template_);
    while (!result && ecs_query_next(&it)) {
        const EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        for (i = 0; i < it.count && !result; i ++) {
            result = play[i].playing ? 0 : it.entities[i];
        }
    }

    if (result) {
        ecs_iter_fini(&it);
    }

    return result;
}

/** Make an instance of a template, enabled. Its layers are collected at once unless the
 * world is deferred or the template did not make them yet, else by the next effects system.
 *
 * @param world The world
 * @param s The state
 * @param pool The pool of the template
 * @return The root of the instance, 0 when it holds no layer: the pool is then empty
 */
static ecs_entity_t box_particle_instance_new(
    ecs_world_t *world,
    box_particle_effects_t *s,
    box_particle_effect_t *pool)
{
    ecs_entity_t result = ecs_new(world);
    ecs_id_t of = pool->prefab ? ecs_pair(EcsIsA, pool->template_) : pool->template_;
    ecs_add_pair(world, result, EffectOf, pool->template_);
    ecs_add_id(world, result, of);
    ecs_set(world, result, EffectPlay, {0});
    if (!ecs_has_id(world, result, of)) {
        s->pending ++;
    } else if (!box_particle_collect(world, s, result)) {
        pool->empty = true;
        ecs_delete(world, result);
        result = 0;
    }

    return result;
}

/** Place, scale and play an instance from the start.
 *
 * A free instance is enabled and its layers play again from the start; a recycled one resets
 * its layers, which empties their pools in this frame and plays them from the next. Its
 * flashes light up at once.
 *
 * @param world The world
 * @param s The state
 * @param pool The pool of the template
 * @param root The root of the instance
 * @param position World position of the play
 * @param scale Scale of the play, above 0
 */
static void box_particle_play(
    ecs_world_t *world,
    box_particle_effects_t *s,
    box_particle_effect_t *pool,
    ecs_entity_t root,
    const dvec3 position,
    float scale)
{
    const Scale *base = ecs_get(world, pool->template_, Scale);
    EffectPlay made = {0}, *play = ecs_get_mut(world, root, EffectPlay);
    ParticleEffect effect = { .effect = pool->template_, .scale = scale };
    bool recycle, made_now = play == NULL;
    play = made_now ? &made : play;
    recycle = play->playing;
    play->playing = true;
    play->held = recycle;
    play->frame = s->frame;
    play->time = 0;
    box_dvec3_copy(position, play->position);
    box_particle_effect_times(&effect, play);
    if (made_now) {
        ecs_set_ptr(world, root, EffectPlay, &made);
    }

    if (!recycle) {
        pool->playing ++;
        s->playing ++;
    }

    ecs_set(world, root, Position, { position[0], position[1], position[2] });
    ecs_set(world, root, Scale, {
        (base ? base->x : 1.0f) * scale,
        (base ? base->y : 1.0f) * scale,
        (base ? base->z : 1.0f) * scale
    });
    ecs_set_ptr(world, root, ParticleEffect, &effect);
    box_particle_walk(s, root);
    while (ecs_vec_count(&s->stack)) {
        box_particle_walk_t next = box_particle_pop(s);
        EffectLayer *layer = ecs_get_mut(world, next.entity, EffectLayer);
        box_particle_push_children(world, s, next.entity, 0);
        if (layer) {
            layer->stopped = false;
            ecs_set(world, next.entity, ParticlePlayback, {
                .state = ParticlePlaying,
                .reset = recycle
            });
        }

        box_particle_flash_write(world, next.entity, 0);
        if (!recycle) {
            ecs_enable(world, next.entity, true);
        }
    }
}

ecs_entity_t box_particle_burst_at(
    ecs_world_t *world,
    ecs_entity_t effect,
    const dvec3 position,
    float scale)
{
    if (ecs_stage_is_readonly(world)) {
        world = ecs_get_stage(world, 0);
    }

    box_particle_effects_t *s = box_state(world, ParticleEffectState);
    const ParticleSettings *settings = ecs_singleton_get(world, ParticleSettings);
    ParticleSettings budget = settings ? *settings : (ParticleSettings){0};
    box_particle_effect_t *pool;
    ecs_entity_t result = 0, root = 0;
    bool prefab, own, total;
    if (!s || !effect || !ecs_is_alive(world, effect)) {
        goto done;
    }

    prefab = ecs_has_id(world, effect, EcsPrefab);
    if (!prefab && !box_particle_is_template(world, effect)) {
        goto done;
    }

    pool = box_particle_effect_get(world, s, effect, prefab);
    if (pool->empty) {
        goto done;
    }

    scale = scale > 0 ? scale : 1.0f;
    own = budget.effect_max > 0 && pool->playing >= budget.effect_max;
    total = budget.effect_total > 0 && s->playing >= budget.effect_total;
    if (own || total) {
        if (budget.effect_overflow == EffectSkip &&
            !box_particle_seen(world, s, position, budget.effect_distance))
        {
            s->dropped ++;
            goto done;
        }

        if (budget.effect_overflow == EffectMerge) {
            result = box_particle_nearby(world, s, pool, position, budget.effect_merge);
            if (result) {
                s->merged ++;
                goto done;
            }
        }

        root = box_particle_oldest(world, s, own ? pool : NULL);
        if (!root) {
            s->dropped ++;
            goto done;
        }

        if (ecs_get(world, root, ParticleEffect)->effect != pool->template_) {
            box_particle_retire(world, s, root);
            s->playing --;
            box_particle_pool_of(s, ecs_get(world, root, ParticleEffect))->playing --;
            root = 0;
        }

        s->recycled ++;
    }

    root = root ? root : box_particle_free_instance(world, s, pool);
    root = root ? root : box_particle_instance_new(world, s, pool);
    if (root) {
        box_particle_play(world, s, pool, root, position, scale);
        result = root;
    }

done:
    return result;
}

/** Collect the layers of the instances that bursts made while the world was deferred, once their
 * commands merged, and write their flashes as a burst outside a system does.
 *
 * Runs before the transforms, so the layers have their Position in the frame of the burst.
 *
 * @param world The world
 * @param s The state
 */
static void box_particle_collect_pending(
    ecs_world_t *world,
    box_particle_effects_t *s)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->roots);
    ecs_vec_clear(&s->later);
    while (ecs_query_next(&it)) {
        const EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        for (i = 0; i < it.count; i ++) {
            if (play[i].playing && !play[i].collected) {
                *ecs_vec_append_t(NULL, &s->later, ecs_entity_t) = it.entities[i];
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&s->later); i ++) {
        ecs_entity_t root = *ecs_vec_get_t(&s->later, ecs_entity_t, i);
        const EffectPlay *play;
        box_particle_effect_t *pool = box_particle_pool_of(s, ecs_get(world, root, ParticleEffect));
        if (!box_particle_collect(world, s, root) && pool) {
            pool->empty = true;
        }

        play = ecs_get(world, root, EffectPlay);
        box_particle_effect_times(ecs_get_mut(world, root, ParticleEffect), play);
        box_particle_flashes_write(world, s, root, play->time);
    }

    s->pending = 0;
}

/** Collect the layers of the instances that bursts made while the world was deferred.
 *
 * @param it The iterator of the system
 */
static void BoxParticleEffectsCollect(
    ecs_iter_t *it)
{
    box_particle_effects_t *s = it->ctx;
    if (s->pending) {
        box_particle_collect_pending(it->world, s);
    }
}

/** Advance the clock of every instance that plays, unless it was recycled in this frame, and
 * write it into its ParticleEffect.
 *
 * @param world The world
 * @param s The state
 * @param delta Microseconds of the frame
 */
static void box_particle_clocks(
    const ecs_world_t *world,
    box_particle_effects_t *s,
    uint64_t delta)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->roots);
    while (ecs_query_next(&it)) {
        EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        ParticleEffect *effect = ecs_field(&it, ParticleEffect, 1);
        for (i = 0; i < it.count; i ++) {
            EffectPlay *p = &play[i];
            if (p->playing) {
                p->time += p->held ? 0 : delta;
                p->busy = p->time < p->flash;
                box_particle_effect_times(&effect[i], p);
            }
        }
    }
}

/** Stop the emission of every layer after its last burst, and mark the instances whose layers
 * still emit or have particles busy.
 *
 * @param world The world
 * @param s The state
 */
static void box_particle_layers(
    ecs_world_t *world,
    box_particle_effects_t *s)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->layers);
    while (ecs_query_next(&it)) {
        EffectLayer *layer = ecs_field(&it, EffectLayer, 0);
        ParticlePlayback *playback = ecs_field(&it, ParticlePlayback, 1);
        EffectPlay *plays = ecs_field(&it, EffectPlay, 2);
        bool self = ecs_field_is_self(&it, 2);
        for (i = 0; i < it.count; i ++) {
            EffectPlay *play = self ? &plays[i] : plays;
            if (!play->playing) {
                continue;
            }

            if (!layer[i].stopped && !play->held && play->time >= layer[i].emit) {
                playback[i].state = ParticleStopped;
                ecs_modified(world, it.entities[i], ParticlePlayback);
                layer[i].stopped = true;
            }

            if (!layer[i].stopped ||
                box_render_particles_live(world, s->extract, it.entities[i]) > 0)
            {
                play->busy = true;
            }
        }
    }
}

/** Write the light of every flash of an instance that plays at the time of its play.
 *
 * @param world The world
 * @param s The state
 */
static void box_particle_lights(
    ecs_world_t *world,
    box_particle_effects_t *s)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->lights);
    while (ecs_query_next(&it)) {
        const EffectFlash *flash = ecs_field(&it, EffectFlash, 0);
        PointLight *light = ecs_field(&it, PointLight, 1);
        const EffectLight *own = ecs_field(&it, EffectLight, 2);
        const EffectPlay *plays = ecs_field(&it, EffectPlay, 3);
        bool self = ecs_field_is_self(&it, 3);
        for (i = 0; i < it.count; i ++) {
            const EffectPlay *play = self ? &plays[i] : plays;
            float value = box_particle_flash_at(&flash[i], &own[i], play->time);
            if (play->playing && light[i].intensity != value) {
                light[i].intensity = value;
                ecs_modified(world, it.entities[i], PointLight);
            }
        }
    }
}

/** Count the instances that play on, and return those that played out to their pool: their
 * layers stopped, their last particle died and their flashes faded.
 *
 * @param world The world
 * @param s The state
 */
static void box_particle_retire_done(
    ecs_world_t *world,
    box_particle_effects_t *s)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, s->roots);
    ecs_vec_clear(&s->later);
    while (ecs_query_next(&it)) {
        EffectPlay *play = ecs_field(&it, EffectPlay, 0);
        const ParticleEffect *effect = ecs_field(&it, ParticleEffect, 1);
        for (i = 0; i < it.count; i ++) {
            box_particle_effect_t *pool = box_particle_pool_of(s, &effect[i]);
            if (!play[i].playing) {
                continue;
            }

            play[i].held = false;
            if (!play[i].busy) {
                *ecs_vec_append_t(NULL, &s->later, ecs_entity_t) = it.entities[i];
            } else if (pool) {
                pool->playing ++;
                s->playing ++;
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&s->later); i ++) {
        box_particle_retire(world, s, *ecs_vec_get_t(&s->later, ecs_entity_t, i));
    }
}

/** Advance every playing instance, release the pools of deleted templates and write the
 * effect counters of ParticleStats.
 *
 * Runs after the particle extract of the frame, which counted the particles of the layers.
 *
 * @param it The iterator of the system
 */
static void BoxParticleEffects(
    ecs_iter_t *it)
{
    box_particle_effects_t *s = it->ctx;
    ecs_world_t *world = it->world;
    int32_t e;
    if (s->pending) {
        box_particle_collect_pending(world, s);
    }

    for (e = ecs_vec_count(&s->effects) - 1; e >= 0; e --) {
        box_particle_effect_t *pool = *ecs_vec_get_t(&s->effects, box_particle_effect_t*, e);
        pool->playing = 0;
        if (!ecs_is_alive(world, pool->template_)) {
            box_particle_effect_free(s, e);
        }
    }

    s->playing = 0;
    box_particle_clocks(world, s, box_particle_us(box_game_delta(world)));
    box_particle_layers(world, s);
    box_particle_lights(world, s);
    box_particle_retire_done(world, s);

    ParticleStats *stats = ecs_singleton_ensure(world, ParticleStats);
    stats->effects = s->playing;
    stats->recycled = s->recycled;
    stats->merged = s->merged;
    stats->dropped = s->dropped;
    ecs_singleton_modified(world, ParticleStats);
    s->recycled = 0;
    s->merged = 0;
    s->dropped = 0;
    s->frame ++;
}

/** Free the state of the effects; the world deletes the instances.
 *
 * @param ctx The state
 */
static void box_particle_effects_free(
    void *ctx)
{
    box_particle_effects_t *s = ctx;
    while (ecs_vec_count(&s->effects)) {
        box_particle_effect_free(s, ecs_vec_count(&s->effects) - 1);
    }

    ecs_map_fini(&s->by_template);
    ecs_vec_fini_t(NULL, &s->effects, box_particle_effect_t*);
    ecs_vec_fini_t(NULL, &s->stack, box_particle_walk_t);
    ecs_vec_fini_t(NULL, &s->found, box_particle_found_t);
    ecs_vec_fini_t(NULL, &s->later, ecs_entity_t);
    ecs_os_free(s);
}

/** The box.particle.burst_at script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The template, the position and the scale
 * @param result Receives the root of the instance, 0 for none
 */
static void box_particle_burst_at_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t effect = *(ecs_entity_t*)argv[0].ptr;
    const double *position = argv[1].ptr;
    float scale = *(float*)argv[2].ptr;
    (void)argc;
    *(ecs_entity_t*)result->ptr = box_particle_burst_at(ctx->world, effect, position, scale);
}

/** Make the queries of the effects.
 *
 * @param world The world
 * @param s The state
 */
static void box_particle_effects_queries(
    ecs_world_t *world,
    box_particle_effects_t *s)
{
    s->views = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectViews" }),
        .terms = {{ .id = ecs_id(View), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto
    });
    s->surfaces = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectSurfaces" }),
        .terms = {
            { .id = ecs_id(Surface), .inout = EcsIn },
            { .id = ecs_id(SurfaceStatus), .inout = EcsIn, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    s->roots = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectRoots" }),
        .terms = {
            { .id = ecs_id(EffectPlay), .inout = EcsInOut },
            { .id = ecs_id(ParticleEffect), .inout = EcsInOut }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    s->layers = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectLayers" }),
        .terms = {
            { .id = ecs_id(EffectLayer), .inout = EcsInOut },
            { .id = ecs_id(ParticlePlayback), .inout = EcsInOut },
            { .id = ecs_id(EffectPlay), .src.id = EcsSelf | EcsUp, .trav = EcsChildOf,
                .inout = EcsInOut }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    s->lights = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectLights" }),
        .terms = {
            { .id = ecs_id(EffectFlash), .inout = EcsIn },
            { .id = ecs_id(PointLight), .inout = EcsInOut },
            { .id = ecs_id(EffectLight), .inout = EcsIn },
            { .id = ecs_id(EffectPlay), .src.id = EcsSelf | EcsUp, .trav = EcsChildOf,
                .inout = EcsIn }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    s->free = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "EffectFree" }),
        .terms = {
            { .id = ecs_id(EffectPlay), .inout = EcsIn },
            { .first.id = EffectOf, .second.name = "$template" },
            { .id = EcsDisabled }
        }
    });
    s->free_template = ecs_query_find_var(s->free, "template");
}

void box_particle_effects_import(
    ecs_world_t *world)
{
    box_particle_effects_t *s = ecs_os_calloc_t(box_particle_effects_t);
    ecs_map_init(&s->by_template, NULL);
    ecs_vec_init_t(NULL, &s->effects, box_particle_effect_t*, 0);
    ecs_vec_init_t(NULL, &s->stack, box_particle_walk_t, 0);
    ecs_vec_init_t(NULL, &s->found, box_particle_found_t, 0);
    ecs_vec_init_t(NULL, &s->later, ecs_entity_t, 0);
    ECS_COMPONENT_DEFINE(world, EffectPlay);
    ECS_COMPONENT_DEFINE(world, EffectLayer);
    ECS_COMPONENT_DEFINE(world, EffectLight);
    ECS_TAG_DEFINE(world, EffectOf);
    ecs_add_pair(world, EffectOf, EcsOnDeleteTarget, EcsDelete);
    box_particle_effects_queries(world, s);
    s->extract = box_render_particles_get(world);

    ECS_COMPONENT_DEFINE(world, ParticleEffectState);
    box_state_hooks(world, ParticleEffectState, box_particle_effects_free);
    ecs_singleton_set(world, ParticleEffectState, { .state = s });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "EffectsCollect" }),
        .phase = EcsPostUpdate,
        .run = BoxParticleEffectsCollect,
        .ctx = s,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Effects" }),
        .phase = RenderExtract,
        .run = BoxParticleEffects,
        .ctx = s,
        .immediate = true
    });

    ecs_function(world, {
        .name = "burst_at",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_entity_t),
        .params = {
            { .name = "effect", .type = ecs_id(ecs_entity_t) },
            { .name = "position", .type = ecs_id(dvec3) },
            { .name = "scale", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_particle_burst_at_function
    });
}
