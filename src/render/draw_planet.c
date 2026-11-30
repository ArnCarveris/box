/**
 * @file render/draw_planet.c
 * @brief The planet light slots of the draws: the planet that lights a shape and the slot its
 * shading names it by.
 */

#include "draw.h"

uint32_t box_draws_planet_find(
    const box_render_draws_t *d,
    ecs_entity_t planet)
{
    uint32_t result = 0;
    int32_t i;
    for (i = 0; planet && i < ecs_vec_count(&d->planets); i ++) {
        if (*ecs_vec_get_t(&d->planets, ecs_entity_t, i) == planet) {
            result = (uint32_t)i + 1u;
            break;
        }
    }

    return result;
}

uint32_t box_draws_planet_slot(
    box_render_draws_t *d,
    ecs_entity_t planet)
{
    uint32_t result = box_draws_planet_find(d, planet);
    int32_t i;
    if (result || !planet) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&d->planets); i ++) {
        ecs_entity_t *slot = ecs_vec_get_t(&d->planets, ecs_entity_t, i);
        if (!*slot) {
            *slot = planet;
            result = (uint32_t)i + 1u;
            goto done;
        }
    }

    if (ecs_vec_count(&d->planets) < BOX_RENDER_PLANET_LIGHT_MAX - 1) {
        *ecs_vec_append_t(NULL, &d->planets, ecs_entity_t) = planet;
        result = (uint32_t)ecs_vec_count(&d->planets);
    }

done:
    return result;
}

ecs_entity_t box_draws_planet_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_entity_t cur = e;
    if (!ecs_id(PlanetAtmosphere) || !ecs_id_in_use(world, ecs_id(PlanetAtmosphere))) {
        goto done;
    }

    while (cur) {
        if (ecs_has_id(world, cur, ecs_id(PlanetAtmosphere))) {
            result = cur;
            break;
        }

        cur = ecs_get_parent(world, cur);
    }

done:
    return result;
}
