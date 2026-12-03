/**
 * @file transform/transform_dynamic_parent.c
 * @brief Transform dynamic entities with Parent component.
 *
 * Only the movers are transformed: the entities whose table box_transform_spread rejects. A
 * mover under another mover finds the world transform of its parent through
 * box_transform_world, computed from the movers above it.
 */

#include "transform.h"

void transformDynamicParent(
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
        const Position *p = ecs_field(&it, Position, 1);
        const Rotation *r = ecs_field(&it, Rotation, 2);
        const Scale *s = ecs_field(&it, Scale, 3);
        const EcsParent *parents = ecs_field(&it, EcsParent, 4);
        ecs_entity_t last = 0;
        const WorldTransform *t_parent = NULL;
        bool changed = false;

        for (int i = 0; i < it.count; i ++) {
            ecs_entity_t parent = parents[i].value;
            if (!i || parent != last) {
                t_parent = transformGetParentWorldTransform(world, parent, &buf);
                last = parent;
            }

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
