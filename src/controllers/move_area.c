/**
 * @file controllers/move_area.c
 * @brief The area a body moves in and the shapes it collides with there (move_area.h).
 */

#include "move_area.h"

void box_move_area_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_area_t *out)
{
    const box_portal_index_t *index = box_portal_index(world);
    vec3 center = { (float)feet[0], (float)(feet[1] + body->radius), (float)feet[2] };

    ecs_os_zeromem(out);

    if (!index || !box_portal_index_has(index, body->scene)) {
        goto done;
    }

    out->index = index;
    out->code = (uint32_t)box_portal_index_area_at(index, body->scene, center) + 1u;

done:
    return;
}

bool box_move_area_admits(
    const ecs_world_t *world,
    const box_move_area_t *area,
    ecs_entity_t e)
{
    uint32_t code = 0;
    bool result = true;

    if (!area->index) {
        goto done;
    }

    code = box_portal_owner_code(area->index, box_portal_owner(world, e));

    if (code != 0) {
        result = code % BOX_PORTAL_OWNER_SECOND == area->code ||
            code / BOX_PORTAL_OWNER_SECOND == area->code;
    }

done:
    return result;
}
