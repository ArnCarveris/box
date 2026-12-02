/**
 * @file geometry/attachments.c
 * @brief Places entities with a SurfaceAttachment on the surface of their target shape.
 */

#include "mesh_cache.h"
#include <math.h>

static ECS_TAG_DECLARE(SurfaceOwnsManual);
static ECS_DECLARE(SurfaceAttachedTo);
static ECS_TAG_DECLARE(SurfaceFollowsDynamic);

static void box_attachment_place(
    ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *target,
    int32_t depth);

/** Compute the world transform of an attachment from the transform of its target.
 *
 * @param world The world
 * @param e The attached entity
 * @param attachment The attachment of the entity
 * @param target The world transform of the target
 * @param out Receives the world transform of the attached entity
 * @return True when the target has a surface at the attachment and an invertible transform
 */
static bool box_attachment_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    const SurfaceAttachment *attachment,
    const WorldTransform *target,
    WorldTransform *out)
{
    box_surface_sample_t sample;
    mat3 basis, inverse, frame, rotation;
    mat4 euler;
    memcpy(basis, target->basis, sizeof(mat3));
    if (!box_surface_evaluate(world, attachment->target, attachment->region,
        attachment->u, attachment->v, &sample) || fabsf(glm_mat3_det(basis)) < 0.00000001f)
    {
        goto error;
    }

    glm_mat3_inv(basis, inverse);
    glm_mat3_transpose(inverse);
    glm_vec3_muladds(sample.normal, attachment->offset, sample.position);
    box_transform_point(target, sample.position, out->position);
    glm_mat3_mulv(inverse, sample.normal, frame[2]);
    glm_vec3_normalize(frame[2]);
    glm_mat3_mulv(basis, sample.tangent, frame[0]);
    glm_vec3_muladds(frame[2], -glm_vec3_dot(frame[0], frame[2]), frame[0]);
    glm_vec3_normalize(frame[0]);
    glm_vec3_cross(frame[2], frame[0], frame[1]);
    glm_euler_yxz((float*)attachment->rotation, euler);
    glm_mat4_pick3(euler, rotation);
    glm_mat3_mul(frame, rotation, out->basis);

    const Scale *scale = ecs_get(world, e, Scale);
    if (scale) {
        glm_vec3_scale(out->basis[0], scale->x, out->basis[0]);
        glm_vec3_scale(out->basis[1], scale->y, out->basis[1]);
        glm_vec3_scale(out->basis[2], scale->z, out->basis[2]);
    }

    return true;
error:
    return false;
}

/** Place the attachments of a target.
 *
 * @param world The world
 * @param target The target
 * @param transform The world transform of the target, NULL to read it
 * @param depth Number of attachments placed above, which breaks attachment cycles
 */
static void box_attachment_place_all(
    ecs_world_t *world,
    ecs_entity_t target,
    const WorldTransform *transform,
    int32_t depth)
{
    ecs_iter_t it = ecs_each_id(world, ecs_pair(SurfaceAttachedTo, target));
    while (ecs_each_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            box_attachment_place(world, it.entities[i], transform, depth);
        }
    }
}

/** Place an attached entity and, when its world transform changes, its own attachments.
 *
 * @param world The world
 * @param e The attached entity
 * @param target The world transform of the target, NULL to read it
 * @param depth Number of attachments placed above, which breaks attachment cycles
 */
static void box_attachment_place(
    ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *target,
    int32_t depth)
{
    const SurfaceAttachment *attachment = ecs_get(world, e, SurfaceAttachment);
    if (!attachment || !attachment->target || attachment->target == e || depth > 64 ||
        !ecs_is_alive(world, attachment->target))
    {
        goto done;
    }

    WorldTransform buf, result = {0};
    if (!target) {
        target = box_transform_world(world, attachment->target, &buf);
    }

    if (!target) {
        buf = (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
        target = &buf;
    }

    if (!box_attachment_pose(world, e, attachment, target, &result)) {
        goto done;
    }

    const WorldTransform *old = ecs_get(world, e, WorldTransform);
    bool changed = !old;
    for (int i = 0; old && i < 3; i ++) {
        changed |= fabs(old->position[i] - result.position[i]) > 0.000001;
        for (int j = 0; j < 3; j ++) {
            changed |= fabsf(old->basis[i][j] - result.basis[i][j]) > 0.000001f;
        }
    }

    if (changed) {
        ecs_set_ptr(world, e, WorldTransform, &result);
        box_attachment_place_all(world, e, &result, depth + 1);
    }
done:
    return;
}

/** Set whether an attachment follows a dynamic target every frame.
 *
 * @param world The world
 * @param e The attached entity
 * @param dynamic Whether the target is dynamic
 */
static void box_attachment_follow(
    ecs_world_t *world,
    ecs_entity_t e,
    bool dynamic)
{
    if (dynamic != ecs_has_id(world, e, SurfaceFollowsDynamic)) {
        if (dynamic) {
            ecs_add_id(world, e, SurfaceFollowsDynamic);
        } else {
            ecs_remove_id(world, e, SurfaceFollowsDynamic);
        }
    }
}

/** Observer that takes over ManualTransform for entities that get a SurfaceAttachment, links
 * them to their target and places them.
 *
 * @param it The iterator
 */
static void box_attachment_set(
    ecs_iter_t *it)
{
    const SurfaceAttachment *attachments = ecs_field(it, SurfaceAttachment, 0);
    for (int i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i], target = attachments[i].target;
        if (!ecs_has_id(it->world, e, ManualTransform)) {
            ecs_add_id(it->stage, e, SurfaceOwnsManual);
            ecs_add_id(it->stage, e, ManualTransform);
        }

        if (target && target != e && ecs_is_alive(it->world, target)) {
            ecs_add_pair(it->stage, e, SurfaceAttachedTo, target);
            box_attachment_follow(it->stage, e,
                box_transform_dynamic(it->world, ecs_get_table(it->world, target)));
        } else {
            ecs_remove_pair(it->stage, e, SurfaceAttachedTo, EcsWildcard);
            box_attachment_follow(it->stage, e, false);
        }

        box_attachment_place(it->stage, e, NULL, 0);
    }
}

/** Observer that releases ManualTransform and the target link when a SurfaceAttachment is
 * removed.
 *
 * @param it The iterator
 */
static void box_attachment_remove(
    ecs_iter_t *it)
{
    for (int i = 0; it->other_table && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (ecs_has_id(it->world, e, SurfaceOwnsManual)) {
            ecs_remove_id(it->stage, e, SurfaceOwnsManual);
            ecs_remove_id(it->stage, e, ManualTransform);
        }

        ecs_remove_pair(it->stage, e, SurfaceAttachedTo, EcsWildcard);
        ecs_remove_id(it->stage, e, SurfaceFollowsDynamic);
    }
}

/** Observer that places attached entities whose Scale is set.
 *
 * @param it The iterator
 */
static void box_attachment_scale(
    ecs_iter_t *it)
{
    for (int i = 0; i < it->count; i ++) {
        box_attachment_place(it->stage, it->entities[i], NULL, 0);
    }
}

/** Observer that places the attachments of targets whose ShapeMesh is set.
 *
 * @param it The iterator
 */
static void box_attachment_target_shape(
    ecs_iter_t *it)
{
    int32_t count = ecs_id_in_use(it->world, ecs_pair(SurfaceAttachedTo, EcsWildcard)) ?
        it->count : 0;
    for (int32_t i = 0; i < count; i ++) {
        box_attachment_place_all(it->stage, it->entities[i], NULL, 0);
    }
}

/** Place the attachments of targets whose static transform changed.
 *
 * @param world The world
 * @param entities The moved entities
 * @param count Number of entities
 * @param ctx Unused
 */
static void box_attachment_targets_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    (void)ctx;
    ecs_world_t *stage = ecs_get_stage(world, 0);
    if (!ecs_id_in_use(world, ecs_pair(SurfaceAttachedTo, EcsWildcard))) {
        count = 0;
    }

    for (int32_t i = 0; i < count; i ++) {
        box_attachment_place_all(stage, entities[i], NULL, 0);
    }
}

/** Mark the attachments of targets that gain or lose DynamicTransform.
 *
 * @param it The iterator of the box.transform dynamic observer
 */
static void box_attachment_targets_dynamic(
    ecs_iter_t *it)
{
    int32_t count = ecs_id_in_use(it->world, ecs_pair(SurfaceAttachedTo, EcsWildcard)) ?
        it->count : 0;
    bool dynamic = it->event == EcsOnAdd ||
        box_transform_dynamic(it->world, it->other_table);
    for (int32_t i = 0; i < count; i ++) {
        ecs_iter_t each = ecs_each_id(it->world, ecs_pair(SurfaceAttachedTo, it->entities[i]));
        while (ecs_each_next(&each)) {
            for (int32_t j = 0; j < each.count; j ++) {
                box_attachment_follow(it->stage, each.entities[j], dynamic);
            }
        }
    }
}

/** System that places the attachments of dynamic targets.
 *
 * @param it The iterator
 */
static void box_attachments_follow(
    ecs_iter_t *it)
{
    for (int i = 0; i < it->count; i ++) {
        box_attachment_place(it->stage, it->entities[i], NULL, 0);
    }
}

void box_geometry_attachments_init(
    ecs_world_t *world)
{
    ECS_IMPORT(world, BoxTransform);
    ECS_TAG_DEFINE(world, SurfaceOwnsManual);
    ECS_TAG_DEFINE(world, SurfaceAttachedTo);
    ecs_add_id(world, SurfaceAttachedTo, EcsRelationship);
    ecs_add_id(world, SurfaceAttachedTo, EcsExclusive);
    ECS_TAG_DEFINE(world, SurfaceFollowsDynamic);
    ecs_observer(world, {.query.terms = {{.id = ecs_id(SurfaceAttachment)}},
        .events = {EcsOnSet}, .callback = box_attachment_set});
    ecs_observer(world, {.query.terms = {{.id = ecs_id(SurfaceAttachment)}},
        .events = {EcsOnRemove}, .callback = box_attachment_remove});
    ecs_observer(world, {.query.terms = {{.id = ecs_id(Scale), .src.id = EcsSelf},
        {.id = ecs_id(SurfaceAttachment), .inout = EcsInOutFilter}},
        .events = {EcsOnSet}, .callback = box_attachment_scale});
    ecs_observer(world, {.query.terms = {{.id = ecs_id(ShapeMesh), .src.id = EcsSelf}},
        .events = {EcsOnSet}, .callback = box_attachment_target_shape});
    box_transform_on_moved(world, box_attachment_targets_moved, NULL, NULL);
    box_transform_on_dynamic(world, box_attachment_targets_dynamic, NULL, NULL);
    ecs_system(world, {.entity = ecs_entity(world, {.name = "SurfacePlacement"}),
        .phase = EcsPreStore, .query.terms = {
            {.id = ecs_id(SurfaceAttachment), .inout = EcsIn},
            {.id = SurfaceFollowsDynamic}},
        .callback = box_attachments_follow});
}
