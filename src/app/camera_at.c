/**
 * @file app/camera_at.c
 * @brief Applies the --camera-at command line option: places a camera so it looks at an entity.
 */

#include "app.h"
#include "../geometry/mesh_cache.h"
#include <float.h>
#include <math.h>

/** Degrees the camera is above the entity it looks at */
#define BOX_CAMERA_AT_ELEVATION (20.0f)

/** Part of the frustum the entity fills when no distance is given */
#define BOX_CAMERA_AT_FILL (0.9f)

/** Smallest radius of the entity, for an entity without a mesh */
#define BOX_CAMERA_AT_MIN_RADIUS (0.5f)

/** Part of the distance the far plane is raised past the entity */
#define BOX_CAMERA_AT_FAR_MARGIN (0.05f)

/** Get the world transform of an entity from the poses of it and its ancestors, which the
 * WorldTransform does not have before the first frame.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @param out Receives the transform
 * @return Whether the entity or an ancestor has a place in the world
 */
static bool box_camera_at_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *out)
{
    const Position *p = NULL;
    const WorldTransform *manual = NULL;
    WorldTransform local, above;
    bool result = false, parent = false;
    if (!e) {
        goto done;
    }

    p = ecs_get(world, e, Position);
    manual = ecs_has_id(world, e, ManualTransform) ? ecs_get(world, e, WorldTransform) : NULL;
    if (manual) {
        *out = *manual;
        result = true;
        goto done;
    }

    parent = box_camera_at_world(world, ecs_get_parent(world, e), &above);
    result = p || parent;
    if (p) {
        box_transform_local(p, ecs_get(world, e, Rotation), ecs_get(world, e, Scale), &local);
    }

    if (p && parent) {
        box_transform_mul(&above, &local, out);
    } else if (result) {
        *out = p ? local : above;
    }

done:
    return result;
}

/** Grow a box by the meshes of an entity and its descendants.
 *
 * @param world The world
 * @param e The entity
 * @param origin Position the box is relative to
 * @param min The minimum corner
 * @param max The maximum corner
 * @return Whether a mesh was found
 */
static bool box_camera_at_bounds(
    ecs_world_t *world,
    ecs_entity_t e,
    const dvec3 origin,
    vec3 min,
    vec3 max)
{
    const box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    const box_mesh_t *mesh = shape && cache ? box_mesh_cache_get(cache, shape->mesh) : NULL;
    WorldTransform t;
    bool result = mesh && box_camera_at_world(world, e, &t);
    int32_t i;
    if (ecs_has_id(world, e, EcsPrefab) || ecs_has_id(world, e, EcsDisabled)) {
        result = false;
        goto done;
    }

    if (result) {
        mat4 m;
        box_transform_mat4(&t, origin, m);
        for (i = 0; i < 8; i ++) {
            vec3 corner = {
                ((i & 1) ? mesh->max[0] : mesh->min[0]) * shape->scale[0],
                ((i & 2) ? mesh->max[1] : mesh->min[1]) * shape->scale[1],
                ((i & 4) ? mesh->max[2] : mesh->min[2]) * shape->scale[2]
            };
            glm_mat4_mulv3(m, corner, 1.0f, corner);
            glm_vec3_minv(min, corner, min);
            glm_vec3_maxv(max, corner, max);
        }
    }

    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            result |= box_camera_at_bounds(world, it.entities[i], origin, min, max);
        }
    }

done:
    return result;
}

/** Write the Position and Rotation of a camera from its world transform, or its WorldTransform
 * when the application places it.
 *
 * @param world The world
 * @param camera The camera
 * @param position World position
 * @param basis Unit axes of the camera
 */
static void box_camera_at_place(
    ecs_world_t *world,
    ecs_entity_t camera,
    const dvec3 position,
    mat3 basis)
{
    ecs_entity_t parent = ecs_get_parent(world, camera);
    WorldTransform pt;
    mat3 local;
    dvec3 at;
    int32_t i;
    glm_mat3_copy(basis, local);
    box_dvec3_copy(position, at);
    if (ecs_has_id(world, camera, ManualTransform)) {
        WorldTransform t = {0};
        box_dvec3_copy(position, t.position);
        glm_mat3_copy(basis, t.basis);
        ecs_set_ptr(world, camera, WorldTransform, &t);
        goto done;
    }

    if (box_camera_at_world(world, parent, &pt)) {
        mat3 inverse;
        vec3 offset;
        glm_mat3_inv(pt.basis, inverse);
        box_dvec3_rel(position, pt.position, offset);
        glm_mat3_mulv(inverse, offset, offset);
        glm_mat3_mul(inverse, basis, local);
        for (i = 0; i < 3; i ++) {
            glm_vec3_normalize(local[i]);
            at[i] = (double)offset[i];
        }
    }

    ecs_set(world, camera, Position, { at[0], at[1], at[2] });
    ecs_set(world, camera, Rotation, {
        asinf(glm_clamp(-local[2][1], -1.0f, 1.0f)),
        atan2f(local[2][0], local[2][2]),
        atan2f(local[0][1], local[1][1])
    });
done:
    return;
}

/** Stop the controllers of a camera from moving it from where it was placed.
 *
 * @param world The world
 * @param camera The camera
 */
static void box_camera_at_settle(
    ecs_world_t *world,
    ecs_entity_t camera)
{
    CameraController *cc = ecs_get_mut(world, camera, CameraController);
    FirstPersonController *fp = ecs_get_mut(world, camera, FirstPersonController);
    if (cc) {
        glm_vec3_zero(cc->velocity);
        glm_vec2_zero(cc->angular_velocity);
        ecs_modified(world, camera, CameraController);
    }

    if (fp) {
        glm_vec3_zero(fp->velocity);
        glm_vec2_zero(fp->angular_velocity);
        fp->flying = true;
        ecs_modified(world, camera, FirstPersonController);
    }
}

int box_app_camera_at(
    ecs_world_t *world,
    ecs_entity_t surface,
    ecs_entity_t camera)
{
    const App *app = ecs_singleton_get(world, App);
    ecs_entity_t e = ecs_lookup(world, app->camera_at);
    vec3 min = { FLT_MAX, FLT_MAX, FLT_MAX }, max = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
    vec3 center = {0}, extent = {0};
    float width = 0, height = 0, radius, distance = app->camera_at_distance;
    float yaw = glm_rad(app->camera_at_angle), pitch = glm_rad(-BOX_CAMERA_AT_ELEVATION);
    WorldTransform t;
    bool placed = e && box_camera_at_world(world, e, &t);
    dvec3 origin = {0}, position;
    mat4 rotation;
    mat3 basis;
    int32_t i, result = -1;
    if (!e) {
        ecs_err("--camera-at: '%s' does not name an existing entity", app->camera_at);
        goto done;
    }

    if (!camera) {
        ecs_err("--camera-at: the scene has no view with a camera");
        goto done;
    }

    if (placed) {
        box_dvec3_copy(t.position, origin);
    }

    if (box_camera_at_bounds(world, e, origin, min, max)) {
        glm_vec3_center(min, max, center);
        glm_vec3_sub(max, min, extent);
    } else if (!placed) {
        ecs_err("--camera-at: '%s' has no place in the world", app->camera_at);
        goto done;
    }

    box_app_surface_size(world, surface, &width, &height);
    const Camera *cam = ecs_get(world, camera, Camera);
    float aspect = cam->aspect_ratio > 0 ? cam->aspect_ratio : width / height;
    float fov = cam->fov > 0 ? cam->fov : BOX_CAMERA_FOV;
    radius = glm_max(glm_vec3_norm(extent) * 0.5f, BOX_CAMERA_AT_MIN_RADIUS);
    if (!(distance > 0)) {
        float half = glm_rad(fov) * 0.5f;
        half = glm_min(half, atanf(tanf(half) * aspect));
        distance = radius / (sinf(half) * BOX_CAMERA_AT_FILL);
        distance = cam->ortho ? radius + cam->near_ : distance;
    }

    glm_euler_yxz((vec3){ pitch, yaw, 0 }, rotation);
    glm_mat4_pick3(rotation, basis);
    for (i = 0; i < 3; i ++) {
        position[i] = origin[i] + (double)(center[i] + basis[2][i] * distance);
    }

    float depth = (distance + radius) * (1.0f + BOX_CAMERA_AT_FAR_MARGIN);
    if (cam->far_ > 0 && cam->far_ < distance + radius) {
        ecs_get_mut(world, camera, Camera)->far_ = depth;
        ecs_modified(world, camera, Camera);
    }

    box_camera_at_place(world, camera, position, basis);
    box_camera_at_settle(world, camera);
    result = 0;
done:
    return result;
}
