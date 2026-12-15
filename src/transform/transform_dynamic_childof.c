/**
 * @file transform/transform_dynamic_childof.c
 * @brief Transform dynamic entities with ChildOf relationship.
 *
 * Only the movers are transformed, as with Parent. The world transform of a parent whose own is
 * not kept comes from box_transform_world.
 */

#include "transform.h"

void transformDynamicChildOf(
    ecs_world_t *world,
    ecs_query_t *query,
    uint64_t depth,
    box_transform_movers_t *movers)
{
    WorldTransform buf;
    ecs_iter_t it = ecs_query_iter(world, query);
    ecs_iter_set_group(&it, depth);
    while (ecs_query_next(&it)) {
        if (box_transform_spread(world, it.table)) {
            ecs_iter_skip(&it);
            continue;
        }

        WorldTransform *t = ecs_field(&it, WorldTransform, 0);
        const WorldTransform *t_parent = ecs_field(&it, WorldTransform, 4);
        const Position *p = ecs_field(&it, Position, 1);
        const Rotation *r = ecs_field(&it, Rotation, 2);
        const Scale *s = ecs_field(&it, Scale, 3);
        ecs_entity_t src = t_parent ? ecs_field_src(&it, 4) : 0;
        if (src && box_transform_spread(world, ecs_get_table(world, src))) {
            t_parent = box_transform_world(world, src, &buf);
        }

        bool changed = false;
        for (int i = 0; i < it.count; i ++) {
            WorldTransform result;
            transformSingle(t_parent, &result, &p[i], r ? &r[i] : NULL, s ? &s[i] : NULL);
            if (!box_transform_equal(&result, &t[i])) {
                t[i] = result;
                changed = true;
                transformMoversWritten(movers, it.entities[i], &t[i]);
            }
        }

        if (!changed) {
            ecs_iter_skip(&it);
        }
    }
}
