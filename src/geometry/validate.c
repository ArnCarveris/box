/**
 * @file geometry/validate.c
 * @brief On-validate hooks that report invalid paths, profiles, surfaces, and meshes.
 *
 * Flecs calls a hook with a NULL value when a prefab child is instantiated and the instance
 * child inherits the component instead of owning it. The hooks skip that call: the value is
 * validated, and reported, on the prefab child that owns it.
 */

#include "paths.h"
#include <math.h>
#include <stdio.h>

/** Check that an entity holds a usable 2D or 3D path.
 *
 * @param world The world
 * @param entity The path entity
 * @param three True to check Path3D, false to check Path2D
 * @param closed 1 if the path must be closed, 0 if it must be open, -1 if either
 * @return NULL if the path is valid, otherwise a reason string
 */
static const char* box_validate_path(
    const ecs_world_t *world,
    ecs_entity_t entity,
    bool three,
    int32_t closed)
{
    ecs_size_t size = three ? ECS_SIZEOF(vec3) : ECS_SIZEOF(vec2);
    ecs_vec_t points;
    ecs_vec_init(NULL, &points, size, 0);
    const char *reason = box_path_check(world, entity, three, closed, 0, &points);
    ecs_vec_fini(NULL, &points, size);

    return reason;
}

/** Check that an entity holds a Profile2D whose outer path and holes are valid.
 *
 * @param world The world
 * @param entity The profile entity
 * @return NULL if the profile is valid, otherwise a reason string
 */
static const char* box_validate_profile(
    const ecs_world_t *world,
    ecs_entity_t entity)
{
    const Profile2D *profile = entity && ecs_is_alive(world, entity) ?
        ecs_get(world, entity, Profile2D) : NULL;
    const char *reason = NULL;
    if (!profile) {
        reason = "missing Profile2D with a closed outer Path2D";
    } else {
        reason = box_validate_path(world, profile->outer, false, true);
        const ecs_entity_t *holes = ecs_vec_first(&profile->holes);
        for (int32_t i = 0; !reason && i < ecs_vec_count(&profile->holes); i ++) {
            reason = box_validate_path(world, holes[i], false, true);
        }
    }

    return reason;
}

/** Log a validation error for an entity if a reason is set.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param status Status word printed before the component name
 * @param component Name of the validated component
 * @param reason The failure reason, or NULL to report nothing
 */
static void box_validate_report_status(
    const ecs_world_t *world,
    ecs_entity_t entity,
    const char *status,
    const char *component,
    const char *reason)
{
    if (reason) {
        char *path = ecs_get_path(world, entity);
        ecs_err("%s %s on %s: %s", status, component, path, reason);
        ecs_os_free(path);
    }
}

/** Log an "invalid" validation error for an entity if a reason is set.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param component Name of the validated component
 * @param reason The failure reason, or NULL to report nothing
 */
static void box_validate_report(
    const ecs_world_t *world,
    ecs_entity_t entity,
    const char *component,
    const char *reason)
{
    box_validate_report_status(world, entity, "invalid", component, reason);
}

/** Validate hook for Path2D.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_path2_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const Path2D *path = ptr;
    if (!path) {
        goto done;
    }

    box_validate_report(world, entity, "Path2D",
        box_validate_path(world, entity, false, path->closed));
done:
    return true;
}

/** Validate hook for Path3D.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_path3_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const Path3D *path = ptr;
    if (!path) {
        goto done;
    }

    box_validate_report(world, entity, "Path3D",
        box_validate_path(world, entity, true, path->closed));
done:
    return true;
}

/** Validate hook for Profile2D.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_profile_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    if (ptr) {
        box_validate_report(world, entity, "Profile2D", box_validate_profile(world, entity));
    }

    return true;
}

/** Validate hook for Sweep, Loft, Lathe and ProfileExtrusion that reports why the value does
 * not resolve to a surface.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param component The component of the value
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_asset_shape(
    ecs_world_t *world,
    ecs_entity_t entity,
    ecs_entity_t component,
    const void *ptr)
{
    if (ptr) {
        box_validate_report(world, entity, ecs_get_name(world, component),
            box_asset_shape_error(world, component, ptr));
    }

    return true;
}

/** Validate hook for Sweep.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_sweep_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    Sweep value = ptr ? *(Sweep*)ptr : (Sweep){0};
    for (ecs_entity_t e = entity; !value.path && e; e = ecs_get_parent(world, e)) {
        if (ecs_has(world, e, Path3D)) {
            value.path = e;
        }
    }

    return box_validate_asset_shape(world, entity, ecs_id(Sweep), ptr ? &value : NULL);
}

/** Validate hook for Loft.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_loft_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    return box_validate_asset_shape(world, entity, ecs_id(Loft), ptr);
}

/** Validate hook for Lathe.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_lathe_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    return box_validate_asset_shape(world, entity, ecs_id(Lathe), ptr);
}

/** Validate hook for ProfileExtrusion.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_extrusion_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    return box_validate_asset_shape(world, entity, ecs_id(ProfileExtrusion), ptr);
}

/** Validate hook for BeveledPrism.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_prism_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const BeveledPrism *prism = ptr;
    if (!prism) {
        goto done;
    }

    const char *reason = box_prism_footprint_error(prism);

    if (!reason && (!isfinite(prism->depth) || !isfinite(prism->inset) ||
        !isfinite(prism->bevel) || !isfinite(prism->offset[0]) ||
        !isfinite(prism->offset[1])))
    {
        reason = "depth, inset, bevel, and offset must be finite";
    }

    box_validate_report(world, entity, "BeveledPrism", reason);
done:
    return true;
}

/** Validate hook for Roof.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_roof_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const Roof *roof = ptr;
    if (!roof) {
        goto done;
    }

    const char *reason = box_roof_footprint_error(roof);
    if (!reason && (!isfinite(roof->pitch) || !isfinite(roof->overhang) ||
        !isfinite(roof->thickness) || !isfinite(roof->sag) || !isfinite(roof->half_hip)))
    {
        reason = "pitch, overhang, thickness, sag, and half_hip must be finite";
    }

    box_validate_report(world, entity, "Roof", reason);
done:
    return true;
}

/** Validate hook for Bevel that reports radii that are negative or not finite.
 *
 * A Bevel without a shape it rounds is not reported: a script can set the Bevel before the
 * shape.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_bevel_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const Bevel *bevel = ptr;
    if (!bevel) {
        goto done;
    }

    const float radii[] = {
        bevel->radius,
        bevel->top_front, bevel->top_back, bevel->top_left, bevel->top_right,
        bevel->bottom_front, bevel->bottom_back, bevel->bottom_left, bevel->bottom_right,
        bevel->front_left, bevel->front_right, bevel->back_left, bevel->back_right,
        bevel->top, bevel->bottom
    };
    const char *reason = NULL;
    for (size_t i = 0; !reason && i < sizeof(radii) / sizeof(radii[0]); i ++) {
        if (!isfinite(radii[i])) {
            reason = "radii must be finite";
        } else if (radii[i] < 0.0f) {
            reason = "radii must not be negative";
        }
    }

    box_validate_report(world, entity, "Bevel", reason);
done:
    return true;
}

/** Validate hook for ShapeMesh that reports empty or invalid meshes.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_mesh_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const ShapeMesh *shape = ptr;
    if (!shape) {
        goto done;
    }

    const box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const box_mesh_t *mesh = shape->mesh ? box_mesh_cache_get(cache, shape->mesh) : NULL;
    if (!mesh) {
        goto done;
    }

    if (!mesh->vertex_count || mesh->index_count < 3) {
        box_validate_report_status(world, entity, "empty", "ShapeMesh",
            "mesh has no triangles");
        goto done;
    }

    for (int32_t j = 0; j < 3; j ++) {
        if (!isfinite(shape->scale[j])) {
            box_validate_report(world, entity, "ShapeMesh", "scale must be finite");
            goto done;
        }
    }

    uint32_t check = box_mesh_cache_check(cache, shape->mesh);
    if (check & BoxMeshIndexOutOfRange) {
        box_validate_report(world, entity, "ShapeMesh", "mesh index is out of range");
        goto done;
    }

    if (check & BoxMeshNotFinite) {
        box_validate_report(world, entity, "ShapeMesh", "mesh vertices must be finite");
        goto done;
    }

    const float *scale = shape->scale;
    bool visible = ((check & BoxMeshNormalX) && scale[1] * scale[2] != 0) ||
        ((check & BoxMeshNormalY) && scale[0] * scale[2] != 0) ||
        ((check & BoxMeshNormalZ) && scale[0] * scale[1] != 0);
    if (!visible) {
        box_validate_report_status(world, entity, "empty", "ShapeMesh",
            "all triangles collapse after shape scale; check dimensions and paths");
    }
done:
    return true;
}

/** Check that a per vertex member of a Mesh3 is empty or has one value per vertex.
 *
 * @param member The member
 * @param vertices Number of vertices
 * @param name Name of the member
 * @param reason Buffer the reason is written to
 * @param size Bytes of the buffer
 * @return The reason, NULL when the member is valid
 */
static const char* box_validate_mesh3_member(
    const ecs_vec_t *member,
    int32_t vertices,
    const char *name,
    char *reason,
    size_t size)
{
    const char *result = NULL;
    int32_t count = ecs_vec_count(member);
    if (count && count != vertices) {
        snprintf(reason, size, "%s has %d values for %d vertices; give one per vertex or none, "
            "it is ignored", name, count, vertices);
        result = reason;
    }

    return result;
}

/** Validate hook for Mesh3: the colors and data0 to data3 are empty or have one value per vertex.
 *
 * @param world The world
 * @param entity The entity being validated
 * @param ptr Pointer to the component value
 * @return Always true; problems are only logged
 */
static bool box_validate_mesh3_hook(
    ecs_world_t *world,
    ecs_entity_t entity,
    void *ptr)
{
    const Mesh3 *mesh = ptr;
    char buf[160];
    if (!mesh) {
        goto done;
    }

    int32_t vertices = ecs_vec_count(&mesh->vertices);
    const char *reason = box_validate_mesh3_member(&mesh->colors, vertices, "colors",
        buf, sizeof(buf));
    if (!reason) {
        reason = box_validate_mesh3_member(&mesh->data0, vertices, "data0", buf, sizeof(buf));
    }

    if (!reason) {
        reason = box_validate_mesh3_member(&mesh->data1, vertices, "data1", buf, sizeof(buf));
    }

    if (!reason) {
        reason = box_validate_mesh3_member(&mesh->data2, vertices, "data2", buf, sizeof(buf));
    }

    if (!reason) {
        reason = box_validate_mesh3_member(&mesh->data3, vertices, "data3", buf, sizeof(buf));
    }

    box_validate_report(world, entity, "Mesh3", reason);
done:
    return true;
}

void box_geometry_validation_init(
    ecs_world_t *world)
{
    ecs_set_hooks(world, Path2D, {.on_validate = box_validate_path2_hook});
    ecs_set_hooks(world, Path3D, {.on_validate = box_validate_path3_hook});
    ecs_set_hooks(world, Profile2D, {.on_validate = box_validate_profile_hook});
    ecs_set_hooks(world, Sweep, {.on_validate = box_validate_sweep_hook});
    ecs_set_hooks(world, Loft, {.on_validate = box_validate_loft_hook});
    ecs_set_hooks(world, Lathe, {.on_validate = box_validate_lathe_hook});
    ecs_set_hooks(world, ProfileExtrusion, {.on_validate = box_validate_extrusion_hook});
    ecs_set_hooks(world, BeveledPrism, {.on_validate = box_validate_prism_hook});
    ecs_set_hooks(world, Roof, {.on_validate = box_validate_roof_hook});
    ecs_set_hooks(world, Bevel, {.on_validate = box_validate_bevel_hook});
    ecs_set_hooks(world, ShapeMesh, {.on_validate = box_validate_mesh_hook});
    ecs_set_hooks(world, Mesh3, {.on_validate = box_validate_mesh3_hook});
}
