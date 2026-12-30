/**
 * @file controllers/dry_volume.c
 * @brief What points a DryVolume holds.
 */

#include "controllers.h"
#include "../transform/transform.h"
#include <float.h>

/** Most corners of an outline that count */
#define BOX_DRY_VOLUME_CORNERS (64)

/** Read the corners of the outline of a volume.
 *
 * @param world The world
 * @param outline The entity with the Path2D
 * @param corners Receives the corners, x and local z
 * @return Number of corners
 */
static int32_t box_dry_volume_corners(
    const ecs_world_t *world,
    ecs_entity_t outline,
    vec2 *corners)
{
    const Path2D *path = outline && ecs_is_alive(world, outline)
        ? ecs_get(world, outline, Path2D)
        : NULL;
    int32_t count = 0;
    if (path) {
        glm_vec2_copy(ECS_CONST_CAST(float*, path->start), corners[count ++]);
    }

    const PathSegment2D *segments = path ? ecs_vec_first(&path->segments) : NULL;
    int32_t n = path ? ecs_vec_count(&path->segments) : 0;
    for (int32_t i = 0; i < n && count < BOX_DRY_VOLUME_CORNERS; i ++) {
        glm_vec2_copy(ECS_CONST_CAST(float*, segments[i].end), corners[count ++]);
    }

    return count;
}

bool box_dry_volume_holds(
    const ecs_world_t *world,
    ecs_entity_t e,
    const DryVolume *volume,
    const vec3 point)
{
    vec2 corners[BOX_DRY_VOLUME_CORNERS];
    int32_t count = box_dry_volume_corners(world, volume->outline, corners);
    WorldTransform buf;
    const WorldTransform *w = count > 2 ? box_transform_world(world, e, &buf) : NULL;
    vec3 local = { 0, -FLT_MAX, 0 };
    if (w) {
        mat4 m, inverse;
        box_transform_mat4(w, NULL, m);
        glm_mat4_inv(m, inverse);
        glm_mat4_mulv3(inverse, ECS_CONST_CAST(float*, point), 1.0f, local);
    }

    bool inside = false;
    for (int32_t i = 0, j = count - 1; w && i < count; j = i ++) {
        const float *a = corners[i];
        const float *b = corners[j];
        bool crosses = (a[1] > local[2]) != (b[1] > local[2]);
        if (crosses && local[0] < a[0] + (local[2] - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) {
            inside = !inside;
        }
    }

    return inside && local[1] >= volume->bottom && local[1] <= volume->top;
}
