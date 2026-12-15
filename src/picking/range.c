/**
 * @file picking/range.c
 * @brief The PickRange that limits how far away a hit on an entity counts.
 */

#include "picking.h"

bool box_pick_in_range(
    const ecs_world_t *world,
    ecs_entity_t e,
    float t)
{
    ecs_entity_t holder = ecs_get_target_for(world, e, EcsChildOf, PickRange);
    const PickRange *range = NULL;
    if (holder) {
        range = ecs_get(world, holder, PickRange);
    }

    return !range || range->distance <= 0 || t <= range->distance;
}
