/**
 * @file controllers/near.c
 * @brief Shapes near a body, for the queries that are not a move: ladders and water.
 */

#include "controllers.h"
#include "move_sector.h"
#include "../spatial/spatial.h"

int32_t box_controller_near(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    const vec3 min,
    const vec3 max,
    ecs_vec_t *out)
{
    ecs_vec_t hits;
    box_move_sector_t sector;
    int32_t i, count, before = ecs_vec_count(out), kept = before;
    ecs_vec_init_t(NULL, &hits, ecs_entity_t, 0);
    box_move_sector_find(world, body, &feet->x, &sector);
    count = box_spatial_overlap_box(world, body->scene, min, max, &hits);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&hits, ecs_entity_t, i);
        box_spatial_expand_box(world, e, min, max, out);
    }

    for (i = before; i < ecs_vec_count(out); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(out, ecs_entity_t, i);

        if (!sector.index || box_move_sector_admits(world, &sector, e)) {
            *ecs_vec_get_t(out, ecs_entity_t, kept ++) = e;
        }
    }

    ecs_vec_set_count_t(NULL, out, ecs_entity_t, kept);
    ecs_vec_fini_t(NULL, &hits, ecs_entity_t);

    return ecs_vec_count(out) - before;
}
