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
    box_sector_scope_t sector;
    int32_t i, count;
    ecs_vec_init_t(NULL, &hits, box_spatial_shape_t, 0);
    box_move_sector_find(world, body, &feet->x, &sector);
    count = box_spatial_overlap_shapes(world, body->scene, min, max, &sector, &hits);
    for (i = 0; i < count; i ++) {
        *ecs_vec_append_t(NULL, out, ecs_entity_t) =
            ecs_vec_get_t(&hits, box_spatial_shape_t, i)->entity;
    }

    ecs_vec_fini_t(NULL, &hits, box_spatial_shape_t);

    return count;
}
