/**
 * @file view/sector_mover.c
 * @brief The movers that carry sectors of the sector index, and what other indexes place on them.
 *
 * A mover is an entity with DynamicTransform, such as a ship. What it carries is built at the rest
 * of the mover, where it stands but not turned, and kept in the rest arrays of the index: the
 * outline and heights of a sector have the axes of the world, which a leaning ship does not.
 *
 * Point queries bring the point into the rest instead of moving the outlines. The sectors' box and
 * the boxes the cull pass tests are placed where the mover is.
 */

#include "sector.h"
#include <float.h>
#include <math.h>

/** Difference below which two transforms of a mover are the same */
#define BOX_SECTOR_MOVER_EPSILON (1e-6f)

/** Check whether an entity is a mover: it owns DynamicTransform, or has it through a prefab
 * other than the DynamicTransformSpread its descendants inherit.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it is a mover
 */
static bool box_sector_is_mover(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_owns_id(world, e, DynamicTransform) ||
        (ecs_has_id(world, e, DynamicTransform) &&
            !ecs_has_pair(world, e, EcsIsA, DynamicTransformSpread));
}

ecs_entity_t box_sector_mover_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;

    for (; e && !result; e = ecs_get_parent(world, e)) {
        if (box_sector_is_mover(world, e)) {
            result = e;
        }
    }

    return result;
}

/** Get the world transform of a mover.
 *
 * @param world The world
 * @param e The mover
 * @param out Receives the transform, the identity when it has none or one without an inverse
 * @return Whether what the mover carries can be placed at it: not while the transform is all zero,
 *         as it is until the transforms of movers are computed the first time
 */
static bool box_sector_mover_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out)
{
    WorldTransform buf;
    const WorldTransform *t = box_transform_world(world, e, &buf);

    bool result = true;

    glm_mat4_identity(out);

    if (t) {
        mat4 pose;

        box_transform_mat4(t, NULL, pose);
        result = glm_mat4_det(pose) != 0;

        if (result) {
            glm_mat4_copy(pose, out);
        }
    }

    return result;
}

/** Check whether two transforms are the same.
 *
 * @param a A transform
 * @param b The other transform
 * @return Whether no element differs by more than BOX_SECTOR_MOVER_EPSILON
 */
static bool box_sector_mover_same(
    mat4 a,
    mat4 b)
{
    bool result = true;
    int32_t c, r;

    for (c = 0; c < 4 && result; c ++) {
        for (r = 0; r < 4 && result; r ++) {
            result = fabsf(a[c][r] - b[c][r]) <= BOX_SECTOR_MOVER_EPSILON;
        }
    }

    return result;
}

/** Check whether a transform keeps the axes of the world: every axis it turns into an axis.
 *
 * @param m The transform
 * @return Whether it does
 */
static bool box_sector_mover_keeps_axes(
    mat4 m)
{
    bool result = true;
    int32_t c, r;

    for (c = 0; c < 3 && result; c ++) {
        int32_t along = 0;

        for (r = 0; r < 3; r ++) {
            along += fabsf(m[c][r]) > 1e-4f ? 1 : 0;
        }

        result = along == 1;
    }

    return result;
}

/** Get the rest of a mover: its transform without its rotation.
 *
 * @param pose The transform of the mover
 * @param out Receives the rest, the pose itself when it is not turned
 */
static void box_sector_mover_rest(
    mat4 pose,
    mat4 out)
{
    int32_t k;

    glm_mat4_identity(out);
    glm_vec3_copy(pose[3], out[3]);

    for (k = 0; k < 3; k ++) {
        out[k][k] = glm_vec3_norm(pose[k]);
    }

    if (box_sector_mover_same(pose, out)) {
        glm_mat4_copy(pose, out);
    }
}

/** Put a mover at a transform.
 *
 * @param m The mover, its rest known
 * @param pose Its world transform
 */
static void box_sector_mover_put(
    box_sector_mover_t *m,
    mat4 pose)
{
    mat4 rest_inverse;

    glm_mat4_copy(pose, m->placed);
    glm_mat4_inv(m->rest, rest_inverse);
    glm_mat4_mul(pose, rest_inverse, m->delta);
    glm_mat4_inv(m->delta, m->inverse);
    m->moved = !box_sector_mover_same(pose, m->rest);
    m->level = box_sector_mover_keeps_axes(m->delta);
}

int32_t box_sector_mover_slot(
    const ecs_world_t *world,
    box_sector_index_t *index,
    ecs_entity_t e)
{
    ecs_entity_t mover = box_sector_mover_of(world, e);
    box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    int32_t i, count = ecs_vec_count(&index->movers), result = -1;

    for (i = 0; i < count && mover && result < 0; i ++) {
        if (movers[i].entity == mover) {
            result = i;
        }
    }

    if (mover && result < 0) {
        box_sector_mover_t *m = ecs_vec_append_t(NULL, &index->movers, box_sector_mover_t);
        mat4 pose;

        ecs_os_memset_t(m, 0, box_sector_mover_t);
        m->entity = mover;
        m->unplaced = !box_sector_mover_pose(world, mover, pose);
        box_sector_mover_rest(pose, m->rest);
        box_sector_mover_put(m, pose);
        result = count;
    }

    return result;
}

void box_sector_mover_frame(
    const box_sector_index_t *index,
    int32_t slot,
    mat4 frame)
{
    if (slot >= 0) {
        const box_sector_mover_t *m = ecs_vec_get_t(&index->movers, box_sector_mover_t, slot);
        glm_mat4_mul(ECS_CONST_CAST(vec4*, m->inverse), frame, frame);
    }
}

/** Copy one array of the index into its rest array.
 *
 * @param from The array
 * @param to The rest array
 * @param size Size of an element
 */
static void box_sector_movers_keep(
    const ecs_vec_t *from,
    ecs_vec_t *to,
    ecs_size_t size)
{
    int32_t count = ecs_vec_count(from);

    ecs_vec_set_count(NULL, to, size, count);
    if (count) {
        ecs_os_memcpy(ecs_vec_first(to), ecs_vec_first(from), size * count);
    }
}

/** Transform an axis aligned box and take the axis aligned box around it.
 *
 * @param m The transform
 * @param min Smallest corner
 * @param max Largest corner
 * @param out_min Receives the smallest corner of the result
 * @param out_max Receives the largest corner of the result
 */
static void box_sector_mover_box(
    mat4 m,
    const float *min,
    const float *max,
    vec3 out_min,
    vec3 out_max)
{
    int32_t k;

    glm_vec3_fill(out_min, FLT_MAX);
    glm_vec3_fill(out_max, -FLT_MAX);

    for (k = 0; k < 8; k ++) {
        vec3 corner = {
            (k & 1) ? max[0] : min[0],
            (k & 2) ? max[1] : min[1],
            (k & 4) ? max[2] : min[2] };
        vec3 at;

        glm_mat4_mulv3(m, corner, 1.0f, at);
        glm_vec3_minv(out_min, at, out_min);
        glm_vec3_maxv(out_max, at, out_max);
    }
}

/** Place the sectors and boxes of the movers that moved.
 *
 * @param index The index
 * @param changed Per mover slot, whether it moved since it was last placed
 */
static void box_sector_movers_place_sectors(
    box_sector_index_t *index,
    const bool *changed)
{
    box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    box_sector_t *sectors = ecs_vec_first_t(&index->sectors, box_sector_t);
    const box_sector_t *rest = ecs_vec_first_t(&index->rest_sectors, box_sector_t);
    box_sector_box_t *boxes = ecs_vec_first_t(&index->boxes, box_sector_box_t);
    const box_sector_box_t *rest_boxes = ecs_vec_first_t(&index->rest_boxes, box_sector_box_t);
    int32_t i, count = ecs_vec_count(&index->sectors);

    for (i = 1; i < count; i ++) {
        box_sector_t *a = &sectors[i];
        const box_sector_t *r = &rest[i];
        vec3 lo = { r->min[0], r->y, r->min[1] }, hi = { r->max[0], r->top, r->max[1] };
        vec3 min, max;

        if (a->mover < 0 || !changed[a->mover]) {
            continue;
        }

        box_sector_mover_box(movers[a->mover].delta, lo, hi, min, max);
        a->min[0] = min[0];
        a->min[1] = min[2];
        a->max[0] = max[0];
        a->max[1] = max[2];
        a->y = min[1];
        a->top = max[1];
    }

    count = ecs_vec_count(&index->boxes);
    for (i = 0; i < count; i ++) {
        int32_t mover = sectors[boxes[i].sector].mover;
        const box_sector_box_t *r = &rest_boxes[i];

        if (mover < 0 || !changed[mover]) {
            continue;
        }

        box_sector_mover_box(movers[mover].delta, r->min, r->max, boxes[i].min, boxes[i].max);
        boxes[i].exact = r->exact && movers[mover].level;
    }
}

void box_sector_movers_rest(
    box_sector_index_t *index)
{
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    int32_t i, count = ecs_vec_count(&index->movers);
    bool *changed = count ? ecs_os_calloc_n(bool, count) : NULL;

    box_sector_movers_keep(&index->sectors, &index->rest_sectors, ECS_SIZEOF(box_sector_t));
    box_sector_movers_keep(&index->boxes, &index->rest_boxes, ECS_SIZEOF(box_sector_box_t));

    for (i = 0; i < count; i ++) {
        changed[i] = movers[i].moved;
    }

    if (count) {
        box_sector_movers_place_sectors(index, changed);
    }

    ecs_os_free(changed);
}

void box_sector_movers_place(
    const ecs_world_t *world,
    box_sector_index_t *index)
{
    box_sector_mover_t *movers = ecs_vec_first_t(&index->movers, box_sector_mover_t);
    int32_t i, count = ecs_vec_count(&index->movers);
    bool *changed = count ? ecs_os_calloc_n(bool, count) : NULL;
    bool any = false;

    for (i = 0; i < count; i ++) {
        box_sector_mover_t *m = &movers[i];
        mat4 pose;

        if (!ecs_is_alive(world, m->entity)) {
            continue;
        }

        if (!box_sector_mover_pose(world, m->entity, pose) ||
            (!m->unplaced && box_sector_mover_same(pose, m->placed)))
        {
            continue;
        }

        index->dirty |= m->unplaced;
        box_sector_mover_put(m, pose);
        changed[i] = true;
        any = true;
    }

    if (any) {
        box_sector_movers_place_sectors(index, changed);
        index->placements ++;
    }

    ecs_os_free(changed);
}

bool box_sector_mover_to_rest(
    const box_sector_index_t *index,
    int32_t sector,
    const float *p,
    vec3 out)
{
    const box_sector_t *a = ecs_vec_get_t(&index->sectors, box_sector_t, sector);
    const box_sector_mover_t *m = a->mover >= 0
        ? ecs_vec_get_t(&index->movers, box_sector_mover_t, a->mover)
        : NULL;

    bool result = m && m->moved;

    if (result) {
        glm_mat4_mulv3(ECS_CONST_CAST(vec4*, m->inverse), ECS_CONST_CAST(float*, p), 1.0f, out);
    } else {
        glm_vec3_copy(ECS_CONST_CAST(float*, p), out);
    }

    return result;
}

void box_sector_mover_rows(
    const box_sector_index_t *index,
    int32_t slot,
    vec4 *out)
{
    const box_sector_mover_t *m = ecs_vec_get_t(&index->movers, box_sector_mover_t, slot);
    int32_t row;

    for (row = 0; row < 3; row ++) {
        out[row][0] = m->inverse[0][row];
        out[row][1] = m->inverse[1][row];
        out[row][2] = m->inverse[2][row];
        out[row][3] = m->inverse[3][row];
    }
}

void box_sector_rows_box(
    const vec4 *rows,
    const float *center,
    const float *extent,
    vec3 out_center,
    vec3 out_extent)
{
    int32_t row;

    for (row = 0; row < 3; row ++) {
        const float *r = rows[row];

        out_center[row] = r[0] * center[0] + r[1] * center[1] + r[2] * center[2] + r[3];
        out_extent[row] = fabsf(r[0]) * extent[0] + fabsf(r[1]) * extent[1] +
            fabsf(r[2]) * extent[2];
    }
}
