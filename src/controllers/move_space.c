/**
 * @file controllers/move_space.c
 * @brief The space a body moves in and the shapes it collides with there (move_space.h).
 */

#include "move_space.h"

void box_move_space_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_space_t *out)
{
    const box_portal_index_t *index = box_portal_index(world);
    vec3 center = { (float)feet[0], (float)(feet[1] + body->radius), (float)feet[2] };
    int32_t space = -1;

    ecs_os_zeromem(out);

    if (!index || !box_portal_index_has(index, body->scene)) {
        goto done;
    }

    out->index = index;

    if (body->entity && ecs_has(world, body->entity, PortalActor)) {
        space = box_portal_index_space(index, ecs_get_target(world, body->entity, InSpace, 0));
    }

    if (space < 0) {
        space = box_portal_index_space_at(index, body->scene, center);
    }

    out->code = (uint32_t)space + 1u;

done:
    return;
}

bool box_move_space_admits(
    const ecs_world_t *world,
    const box_move_space_t *space,
    ecs_entity_t e)
{
    uint32_t code = 0;
    bool result = true;

    if (!space->index) {
        goto done;
    }

    code = box_portal_owner_code(space->index, box_portal_owner(world, e));

    if (code != 0) {
        result = code % BOX_PORTAL_OWNER_SECOND == space->code ||
            code / BOX_PORTAL_OWNER_SECOND == space->code;
    }

done:
    return result;
}
