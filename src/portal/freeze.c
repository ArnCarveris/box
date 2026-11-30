/**
 * @file portal/freeze.c
 * @brief The traversals of the views that are frozen, kept as they were when they froze.
 */

#include "portal.h"

/** Free a frozen traversal.
 *
 * @param frozen The traversal
 */
static void box_portal_frozen_free(
    box_portal_frozen_t *frozen)
{
    box_portal_vis_fini(&frozen->vis);
    ecs_os_free(frozen);
}

const box_portal_frozen_t* box_portal_frozen(
    const box_portal_index_t *index,
    ecs_entity_t view)
{
    const box_portal_frozen_t *result = NULL;
    ecs_map_val_t *slot = ecs_map_get(&index->frozen, view);

    if (slot) {
        result = (const box_portal_frozen_t*)(uintptr_t)slot[0];

        if (result->areas != ecs_vec_count(&index->areas) ||
            result->portals != ecs_vec_count(&index->portals))
        {
            result = NULL;
        }
    }

    return result;
}

void box_portal_freeze(
    const box_portal_index_t *index,
    ecs_entity_t view,
    const box_portal_camera_t *camera,
    const box_portal_vis_t *vis)
{
    ecs_map_t *map = ECS_CONST_CAST(ecs_map_t*, &index->frozen);
    box_portal_frozen_t *kept = ecs_os_calloc_t(box_portal_frozen_t);

    box_portal_thaw(index, view);

    kept->camera = *camera;
    box_portal_vis_init(&kept->vis);
    box_portal_vis_copy(&kept->vis, vis);

    kept->areas = ecs_vec_count(&index->areas);
    kept->portals = ecs_vec_count(&index->portals);

    ecs_map_insert(map, view, (ecs_map_val_t)(uintptr_t)kept);
}

void box_portal_thaw(
    const box_portal_index_t *index,
    ecs_entity_t view)
{
    ecs_map_t *map = ECS_CONST_CAST(ecs_map_t*, &index->frozen);
    ecs_map_val_t *slot = ecs_map_get(map, view);

    if (slot) {
        box_portal_frozen_free((box_portal_frozen_t*)(uintptr_t)slot[0]);
        ecs_map_remove(map, view);
    }
}

void box_portal_freeze_fini(
    box_portal_index_t *index)
{
    ecs_map_iter_t it = ecs_map_iter(&index->frozen);

    while (ecs_map_next(&it)) {
        box_portal_frozen_free((box_portal_frozen_t*)(uintptr_t)ecs_map_value(&it));
    }

    ecs_map_fini(&index->frozen);
}
