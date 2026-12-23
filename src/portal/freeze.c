/**
 * @file portal/freeze.c
 * @brief The traversals of the views that are frozen, kept as they were when they froze.
 *
 * A traversal that froze in a sector a mover carries stays in the frame of that mover: when the
 * mover moves on, the frozen eye, frustum and planes go with it, as they would stay with a sector
 * that does not move.
 */

#include "portal.h"

/** Get the transform from where the mover of a frozen traversal was when it froze to where
 * it is now.
 *
 * @param index The index
 * @param frozen The traversal
 * @param out Receives the transform
 * @return Whether the mover moved since it froze
 */
static bool box_portal_frozen_delta(
    const box_portal_index_t *index,
    const box_portal_frozen_t *frozen,
    mat4 out)
{
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->sector->movers, box_sector_mover_t);
    int32_t i, count = ecs_vec_count(&index->sector->movers);
    bool result = false;
    mat4 inverse;

    for (i = 0; i < count && frozen->mover && !result; i ++) {
        if (movers[i].entity != frozen->mover) {
            continue;
        }

        glm_mat4_inv(ECS_CONST_CAST(vec4*, frozen->frame), inverse);
        glm_mat4_mul(ECS_CONST_CAST(vec4*, movers[i].placed), inverse, out);
        result = true;
    }

    return result;
}

/** Move a world space plane with a rigid transform.
 *
 * @param delta The transform
 * @param plane The plane, inside where non negative, moved in place
 */
static void box_portal_frozen_plane(
    mat4 delta,
    float *plane)
{
    vec3 normal;

    glm_mat4_mulv3(delta, plane, 0.0f, normal);
    plane[3] -= glm_vec3_dot(normal, delta[3]);
    glm_vec3_copy(normal, plane);
}

/** Move the planes of entries.
 *
 * @param delta The transform
 * @param vec The entries, box_portal_entry_t
 */
static void box_portal_frozen_entries(
    mat4 delta,
    ecs_vec_t *vec)
{
    box_portal_entry_t *entries = ecs_vec_first_t(vec, box_portal_entry_t);
    int32_t i, k, count = ecs_vec_count(vec);

    for (i = 0; i < count; i ++) {
        for (k = 0; k < entries[i].plane_count; k ++) {
            box_portal_frozen_plane(delta, entries[i].planes[k]);
        }
    }
}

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

        if (result->sectors != ecs_vec_count(&index->sector->sectors) ||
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
    const box_sector_t *root;
    const box_sector_mover_t *mover;

    box_portal_thaw(index, view);

    kept->camera = *camera;
    box_portal_vis_init(&kept->vis);
    box_portal_vis_copy(&kept->vis, vis);

    kept->sectors = ecs_vec_count(&index->sector->sectors);
    kept->portals = ecs_vec_count(&index->portals);

    root = ecs_vec_get_t(&index->sector->sectors, box_sector_t, vis->root);
    if (root->mover >= 0) {
        mover = ecs_vec_get_t(&index->sector->movers, box_sector_mover_t, root->mover);
        kept->mover = mover->entity;
        glm_mat4_copy(ECS_CONST_CAST(vec4*, mover->placed), kept->frame);
    }

    ecs_map_insert(map, view, (ecs_map_val_t)(uintptr_t)kept);
}

void box_portal_frozen_placed(
    const box_portal_index_t *index,
    const box_portal_frozen_t *frozen,
    box_portal_camera_t *camera,
    box_portal_vis_t *out)
{
    int32_t k;
    mat4 delta;

    *camera = frozen->camera;
    box_portal_vis_copy(out, &frozen->vis);

    if (!box_portal_frozen_delta(index, frozen, delta)) {
        goto done;
    }

    glm_mat4_mulv3(delta, ECS_CONST_CAST(float*, frozen->camera.eye), 1.0f, camera->eye);
    for (k = 0; k < 6; k ++) {
        box_portal_frozen_plane(delta, camera->planes[k]);
    }

    box_portal_frozen_entries(delta, &out->entries);
    box_portal_frozen_entries(delta, &out->warps);
done:
    return;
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
