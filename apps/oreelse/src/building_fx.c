/**
 * @file building_fx.c
 * @brief The buildings' animation and lights, the OreSpinners, OrePistons, OreShakes, OreVents,
 * OreWorkEmitters and OreWorkLights of the original's buildings.c.
 *
 * A part moves at the work rate of its building, the OreWorkRate of the nearest ancestor that
 * has one, and stops where it is at 0. Only placed buildings have an OreWorkRate, so the parts
 * of a ghost or of a model that is not placed stand still.
 *
 * The systems run only while playing; outside play the work emitters are paused. Emitters and
 * lights are only written when their values change.
 */

#include "game.h"
#include <math.h>

/** Compute the work of the placed buildings. A table is only marked changed when the work of a
 * building in it changes, so the status lamps see what changed.
 *
 * @param it Iterator over the buildings with their drill, crafter, category and consumer, with
 * OrePowerState, OrePowerAlloc and OrePowerConfig, while playing
 */
static void OreWorkRates(
    ecs_iter_t *it)
{
    OreWorkRate *rate = ecs_field(it, OreWorkRate, 0);
    const OreDrill *drill = ecs_field(it, OreDrill, 1);
    const OreCrafter *crafter = ecs_field(it, OreCrafter, 2);
    const OrePowerState *power = ecs_field(it, OrePowerState, 5);
    const OrePowerAlloc *alloc = ecs_field(it, OrePowerAlloc, 6);
    bool consumer = ecs_field_is_set(it, 4), changed = false;
    float step = ecs_field(it, OrePowerConfig, 8)->power_step;
    OreWorkRate next;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        next.level = ore_power_kind_level(alloc, ore_power_field_category(it, 3, i));
        next.starved = power->blackout && consumer;
        next.value = next.starved || (drill && !drill[i].running) ||
            (crafter && !(crafter[i].item && crafter[i].total > 0)) ? 0.0f :
            (next.level < 0 ? 1.0f : (float)next.level * step);
        if (rate[i].value != next.value || rate[i].level != next.level ||
            rate[i].starved != next.starved)
        {
            rate[i] = next;
            changed = true;
        }
    }

    if (!changed) {
        ecs_iter_skip(it);
    }
}

/** Get the point of a part relative to the ground under the map: the positions of the part and
 * its ancestors up to its building summed, as the buildings stand unturned.
 *
 * @param world The world
 * @param part The part
 * @param owner The building
 * @param out Receives the point
 */
static void ore_part_point(
    const ecs_world_t *world,
    ecs_entity_t part,
    ecs_entity_t owner,
    vec3 out)
{
    const Position *p;
    ecs_entity_t e = part;
    glm_vec3_zero(out);
    while (e) {
        p = ecs_get(world, e, Position);
        if (p) {
            out[0] += p->x;
            out[1] += p->y;
            out[2] += p->z;
        }

        e = e == owner ? 0 : ecs_get_parent(world, e);
    }
}

/** Get the stroke of a piston at its phase.
 *
 * @param phase The phase in radians
 * @return 0 at rest to 1 at the bottom of the stroke
 */
static float ore_stroke(
    float phase)
{
    return 0.5f - 0.5f * cosf(phase);
}

/** Spin the spinners about their y by speed times the work rate of their building a second.
 *
 * @param it Iterator over the spinners, with the work rate of their building, while playing
 */
static void OreSpinners(
    ecs_iter_t *it)
{
    const OreSpinner *spinner = ecs_field(it, OreSpinner, 0);
    Rotation *r = ecs_field(it, Rotation, 1);
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 2);
    float mul = rate->value;
    int32_t i;
    if (mul <= 0) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        r[i].y += spinner[i].speed * it->delta_time * mul;
    }

done:
    return;
}

/** Stroke the pistons: the phase advances speed times the work rate of the building a second
 * and the part sits at its rest minus the travel times the stroke.
 *
 * At the bottom of every stroke the piston's burst and spark play impact above it (the
 * factory's PressPuff and PressSparks where the ram lands).
 *
 * @param it Iterator over the pistons, with the work rate of their building, while playing
 */
static void OrePistons(
    ecs_iter_t *it)
{
    OrePiston *piston = ecs_field(it, OrePiston, 0);
    Position *p = ecs_field(it, Position, 1);
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 2);
    ecs_entity_t owner = ecs_field_src(it, 2);
    float span = 2.0f * GLM_PIf, mul = rate->value, was, at;
    int32_t i;
    vec3 point;
    if (mul <= 0) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        was = piston[i].phase;
        piston[i].phase += piston[i].speed * it->delta_time * mul;
        at = piston[i].rest - piston[i].travel * ore_stroke(piston[i].phase);
        if (piston[i].slide) {
            p[i].z = at;
        } else {
            p[i].y = at;
        }

        if ((piston[i].burst || piston[i].spark) &&
            floorf((was - GLM_PIf) / span) != floorf((piston[i].phase - GLM_PIf) / span))
        {
            ore_part_point(it->world, it->entities[i], owner, point);
            point[1] += piston[i].impact;
            ore_burst(it->stage, piston[i].burst, point, 1.0f);
            ore_burst(it->stage, piston[i].spark, point, 1.0f);
        }
    }

done:
    return;
}

/** Shake the shakes: while the building works the part bobs about its rest along y, its phase
 * advancing frequency * 2 PI times the work rate a second; otherwise it sits at its rest.
 *
 * @param it Iterator over the shakes, with the work rate of their building, while playing
 */
static void OreShakes(
    ecs_iter_t *it)
{
    OreShake *shake = ecs_field(it, OreShake, 0);
    Position *p = ecs_field(it, Position, 1);
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 2);
    float mul = rate->value, wobble;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (!shake[i].ready) {
            shake[i].rest = p[i].y;
            shake[i].ready = true;
        }

        if (mul <= 0) {
            p[i].y = shake[i].rest;
        } else {
            shake[i].phase += shake[i].frequency * 2.0f * GLM_PIf * it->delta_time * mul;
            wobble = 0.7f + 0.3f * sinf(shake[i].phase * 0.37f);
            p[i].y = shake[i].rest + shake[i].amplitude * wobble * sinf(shake[i].phase);
        }
    }
}

/** Puff the vents: the timer counts down by the work rate of the building and at 0 the vent's
 * burst plays at it and the timer starts again from its interval.
 *
 * @param it Iterator over the vents, with the work rate of their building, while playing
 */
static void OreVents(
    ecs_iter_t *it)
{
    OreVent *vent = ecs_field(it, OreVent, 0);
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 1);
    ecs_entity_t owner = ecs_field_src(it, 1);
    float mul = rate->value;
    int32_t i;
    vec3 point;
    if (mul <= 0) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        vent[i].timer -= it->delta_time * mul;
        if (vent[i].timer <= 0) {
            vent[i].timer = vent[i].interval > 0 ? vent[i].interval : 0.5f;
            ore_part_point(it->world, it->entities[i], owner, point);
            ore_burst(it->stage, vent[i].burst, point, 1.0f);
        }
    }

done:
    return;
}

/** Play the work emitters while their building works and stop them otherwise; the playback is
 * only written when it changes.
 *
 * @param it Iterator over the work emitters, with the work rate of their building, while playing
 */
static void OreWorkEmitters(
    ecs_iter_t *it)
{
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 2);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ore_playback_set(it->world, it->stage, it->entities[i],
            rate->value > 0 ? ParticlePlaying : ParticleStopped, false);
    }
}

/** Pause the work emitters that play outside of play, so they stand still with the game;
 * OreWorkEmitters plays or stops them again when the game resumes.
 *
 * @param it Iterator over the work emitters, while not playing
 */
static void OreWorkEmittersHold(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ore_playback_set(it->world, it->stage, it->entities[i], ParticlePaused, true);
    }
}

/** Find the first piston among the descendants of an entity, breadth first per level as the
 * original's orePistonIn.
 *
 * @param world The world
 * @param e The entity, a building
 * @return The part with OrePiston, 0 for none
 */
static ecs_entity_t ore_piston_in(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_iter_t it = ecs_children(world, e);
    int32_t i;
    while (!result && ecs_children_next(&it)) {
        for (i = 0; i < it.count && !result; i ++) {
            if (ecs_has(world, it.entities[i], OrePiston)) {
                result = it.entities[i];
            }
        }
    }

    if (result) {
        ecs_iter_fini(&it);
        goto done;
    }

    it = ecs_children(world, e);
    while (!result && ecs_children_next(&it)) {
        for (i = 0; i < it.count && !result; i ++) {
            result = ore_piston_in(world, it.entities[i]);
        }
    }

    if (result) {
        ecs_iter_fini(&it);
    }

done:
    return result;
}

/** Get the intensity of the point light of a work light at its level: light * level, the share
 * pulse of it following the stroke of the building's piston.
 *
 * @param world The world
 * @param light The work light
 * @param owner The building
 * @return The intensity
 */
static float ore_work_glow(
    const ecs_world_t *world,
    OreWorkLight *light,
    ecs_entity_t owner)
{
    const OrePiston *piston;
    float result = light->light * light->level;
    if (result > 0 && light->pulse > 0) {
        if (!light->piston) {
            light->piston = ore_piston_in(world, owner);
        }

        piston = light->piston ? ecs_get(world, light->piston, OrePiston) : NULL;
        if (piston) {
            result *= 1.0f - light->pulse + light->pulse * ore_stroke(piston->phase);
        }
    }

    return result;
}

/** Light the work lights with the work of their building.
 *
 * A light is lit while its building works (or has power, with power) and hold seconds after,
 * never in a blackout of a consumer. A blinking light blinks blink times the work rate a second
 * of play and snaps to its level; a steady one eases toward it at OreLampConfig.work_light_rate.
 *
 * Its emission and point light are only written when they change.
 *
 * @param it Iterator over the work lights, with OreClock, the work rate of their building and
 * OreLampConfig, while playing
 */
static void OreWorkLights(
    ecs_iter_t *it)
{
    OreWorkLight *light = ecs_field(it, OreWorkLight, 0);
    const Emissive *em = ecs_field(it, Emissive, 1);
    const PointLight *pl = ecs_field(it, PointLight, 2);
    const OreClock *clock = ecs_field(it, OreClock, 3);
    const OreWorkRate *rate = ecs_field(it, OreWorkRate, 4);
    ecs_entity_t owner = ecs_field_src(it, 4), e;
    bool em_self = em && ecs_field_is_self(it, 1);
    float alpha = glm_min(it->delta_time * ecs_field(it, OreLampConfig, 6)->work_light_rate, 1.0f);
    float mul = rate->value, phase, want, strength, glow;
    bool starved = rate->starved, running = mul > 0, lit;
    const Emissive *cur;
    PointLight next;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        e = it->entities[i];
        lit = !starved && (light[i].power || running);
        if (lit) {
            light[i].hot = light[i].hold;
        } else if (light[i].hot > 0) {
            light[i].hot -= it->delta_time;
            lit = !starved && light[i].hot > 0;
        }

        if (lit && running && light[i].blink > 0) {
            phase = clock->elapsed * light[i].blink * mul;
            lit = phase - floorf(phase) < 0.5f;
        }

        want = lit ? 1.0f : 0.0f;
        if (light[i].blink > 0) {
            light[i].level = want;
        } else {
            light[i].level += (want - light[i].level) * alpha;
            if (fabsf(want - light[i].level) < 1e-3f) {
                light[i].level = want;
            }
        }

        strength = light[i].off + (light[i].on - light[i].off) * light[i].level;
        cur = em ? (em_self ? &em[i] : em) : NULL;
        if (cur && cur->strength != strength) {
            ecs_set(it->stage, e, Emissive, { .strength = strength, .color = cur->color });
        }

        if (pl) {
            glow = ore_work_glow(it->world, &light[i], owner);
            if (pl[i].intensity != glow) {
                next = pl[i];
                next.intensity = glow;
                ecs_set_ptr(it->stage, e, PointLight, &next);
            }
        }
    }
}

void ore_building_fx_import(
    ecs_world_t *world)
{
    ecs_entity_t state = ecs_id(OreGameState);
    ecs_id_t playing = ore_state_pair(world, OreGameStatePlaying);

    ecs_add_pair(world, ecs_id(OreSpinner), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(OreSpinner), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(OrePiston), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(OrePiston), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(OreShake), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(OreShake), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(OreBuilding), EcsWith, ecs_id(OreWorkRate));

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreWorkRates" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreWorkRate), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(OreDrill), .src.id = EcsSelf, .inout = EcsIn, .oper = EcsOptional },
            { .id = ecs_id(OreCrafter), .src.id = EcsSelf, .inout = EcsIn,
              .oper = EcsOptional },
            { .id = ecs_id(OrePowerCategory), .src.id = EcsSelf | EcsUp, .trav = EcsIsA,
              .inout = EcsIn, .oper = EcsOptional },
            { .id = ecs_id(OrePowerConsumer), .src.id = EcsSelf | EcsUp, .trav = EcsIsA,
              .inout = EcsInOutNone, .oper = EcsOptional },
            { .id = ecs_id(OrePowerState), .src.id = ecs_id(OrePowerState), .inout = EcsIn },
            { .id = ecs_id(OrePowerAlloc), .src.id = ecs_id(OrePowerAlloc), .inout = EcsIn },
            { .id = playing, .src.id = state },
            { .id = ecs_id(OrePowerConfig), .src.id = ecs_id(OrePowerConfig), .inout = EcsIn }
        },
        .query.cache_kind = EcsQueryCacheAuto,
        .callback = OreWorkRates
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreSpinners" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreSpinner), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(Rotation), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .callback = OreSpinners
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OrePistons" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OrePiston), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(Position), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .callback = OrePistons
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreShakes" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreShake), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(Position), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .callback = OreShakes
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreVents" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreVent), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .callback = OreVents
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreWorkEmitters" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = OreWorkEmitter, .src.id = EcsSelf },
            { .id = ecs_id(ParticleEmitter), .src.id = EcsSelf, .inout = EcsInOutNone },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state }
        },
        .callback = OreWorkEmitters
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreWorkEmittersHold" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = OreWorkEmitter, .src.id = EcsSelf },
            { .id = ecs_id(ParticleEmitter), .src.id = EcsSelf, .inout = EcsInOutNone },
            { .id = playing, .src.id = state, .oper = EcsNot }
        },
        .callback = OreWorkEmittersHold
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OreWorkLights" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(OreWorkLight), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(Emissive), .src.id = EcsSelf | EcsUp, .trav = EcsIsA,
              .inout = EcsIn, .oper = EcsOptional },
            { .id = ecs_id(PointLight), .src.id = EcsSelf, .inout = EcsIn,
              .oper = EcsOptional },
            { .id = ecs_id(OreClock), .src.id = ecs_id(OreClock), .inout = EcsIn },
            { .id = ecs_id(OreWorkRate), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = playing, .src.id = state },
            { .id = ecs_id(OreLampConfig), .src.id = ecs_id(OreLampConfig), .inout = EcsIn }
        },
        .callback = OreWorkLights
    });
}
