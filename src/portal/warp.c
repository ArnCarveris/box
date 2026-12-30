/**
 * @file portal/warp.c
 * @brief Warps: two portals linked as one doorway (PortalLink). What passes the front of one
 * end comes out of the front of the other, through the transform of the pair (box_portal_warp_t).
 */

#include "portal.h"
#include "../physics/physics.h"
#include <float.h>

/** Write the axes of a portal as the columns of a matrix: right, up and normal.
 *
 * @param p The portal
 * @param out Receives the axes
 */
static void box_portal_warp_axes(
    const box_portal_portal_t *p,
    mat3 out)
{
    glm_vec3_copy(ECS_CONST_CAST(float*, p->right), out[0]);
    glm_vec3_copy(ECS_CONST_CAST(float*, p->up), out[1]);
    glm_vec3_copy(ECS_CONST_CAST(float*, p->normal), out[2]);
}

void box_portal_warp_make(
    const box_portal_portal_t *a,
    const box_portal_portal_t *b,
    box_portal_warp_t *out)
{
    mat3 axes_a, axes_b, inverse_a;
    int32_t i;

    box_portal_warp_axes(a, axes_a);
    box_portal_warp_axes(b, axes_b);
    glm_mat3_transpose_to(axes_a, inverse_a);

    glm_vec3_negate(axes_b[0]);
    glm_vec3_negate(axes_b[2]);
    glm_mat3_mul(axes_b, inverse_a, out->rotation);

    for (i = 0; i < 3; i ++) {
        out->from[i] = a->origin[i];
        out->to[i] = b->origin[i];
    }
}

void box_portal_warp_point(
    const box_portal_warp_t *warp,
    const double *p,
    double *out)
{
    double local[3];
    int32_t i;

    for (i = 0; i < 3; i ++) {
        local[i] = p[i] - warp->from[i];
    }

    for (i = 0; i < 3; i ++) {
        out[i] = warp->to[i] +
            warp->rotation[0][i] * local[0] +
            warp->rotation[1][i] * local[1] +
            warp->rotation[2][i] * local[2];
    }
}

void box_portal_warp_vector(
    const box_portal_warp_t *warp,
    const float *v,
    float *out)
{
    vec3 turned;

    glm_mat3_mulv(ECS_CONST_CAST(vec3*, warp->rotation), ECS_CONST_CAST(float*, v), turned);
    glm_vec3_copy(turned, out);
}

float box_portal_warp_yaw(
    const box_portal_warp_t *warp)
{
    return atan2f(warp->rotation[2][0], warp->rotation[0][0]);
}

bool box_portal_warp_clip(
    const box_portal_portal_t *far,
    const dvec3 eye,
    double out[4])
{
    double side = 0;
    int32_t i;

    out[3] = 0;

    for (i = 0; i < 3; i ++) {
        out[i] = -(double)far->normal[i];
        out[3] += (double)far->normal[i] * far->origin[i];
    }

    for (i = 0; i < 3; i ++) {
        side += out[i] * eye[i];
    }

    side += out[3];

    return side < 0;
}

/** Get the f64 world position of the entity whose transform places a portal: itself or its
 * nearest ancestor with one, as box_portal_frame finds it.
 *
 * @param world The world
 * @param e The portal entity
 * @param out Receives the position, 0 when nothing places it
 */
static void box_portal_warp_origin(
    const ecs_world_t *world,
    ecs_entity_t e,
    dvec3 out)
{
    out[0] = out[1] = out[2] = 0;

    while (e) {
        WorldTransform buf;
        const WorldTransform *transform = box_transform_world(world, e, &buf);

        if (transform) {
            out[0] = transform->position[0];
            out[1] = transform->position[1];
            out[2] = transform->position[2];
            break;
        }

        e = ecs_get_parent(world, e);
    }
}

void box_portal_index_warps(
    const ecs_world_t *world,
    box_portal_index_t *index)
{
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        if (portals[i].link >= 0) {
            box_portal_warp_origin(world, portals[i].entity, portals[i].origin);
        }
    }

    for (i = 0; i < count; i ++) {
        box_portal_portal_t *p = &portals[i];

        if (p->link >= 0) {
            box_portal_warp_make(p, &portals[p->link], &p->warp);
        }
    }
}

int32_t box_portal_index_warp_crossed(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    const float *from,
    const float *to)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals), result = -1;
    float nearest = 2.0f;

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        float d0 = glm_vec3_dot(ECS_CONST_CAST(float*, p->normal), ECS_CONST_CAST(float*, from));
        float d1 = glm_vec3_dot(ECS_CONST_CAST(float*, p->normal), ECS_CONST_CAST(float*, to));
        vec3 hit, offset;
        float t;

        d0 += p->d;
        d1 += p->d;

        if (p->link < 0 || p->scene != scene || p->front != sector ||
            p->open <= BOX_PORTAL_SHUT || d0 >= 0 || d1 < 0)
        {
            continue;
        }

        t = d0 / (d0 - d1);
        glm_vec3_lerp(ECS_CONST_CAST(float*, from), ECS_CONST_CAST(float*, to), t, hit);
        glm_vec3_sub(hit, ECS_CONST_CAST(float*, p->center), offset);

        if (fabsf(glm_vec3_dot(offset, ECS_CONST_CAST(float*, p->right))) <= p->width * 0.5f &&
            fabsf(glm_vec3_dot(offset, ECS_CONST_CAST(float*, p->up))) <= p->height * 0.5f &&
            t < nearest)
        {
            result = i;
            nearest = t;
        }
    }

    return result;
}

const box_portal_portal_t* box_portal_index_warp_between(
    const box_portal_index_t *index,
    int32_t from,
    int32_t to,
    const vec3 at)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_portal_t *result = NULL;
    int32_t i, count = ecs_vec_count(&index->portals);
    float nearest = FLT_MAX;

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        float distance = glm_vec3_distance2(ECS_CONST_CAST(float*, at),
            ECS_CONST_CAST(float*, p->center));

        if (p->link >= 0 && p->front == from && p->back == to && p->open > BOX_PORTAL_SHUT &&
            distance < nearest)
        {
            result = p;
            nearest = distance;
        }
    }

    return result;
}

/** Turn the velocities an entity has through a warp: its Velocity and those of its RigidBody and of
 * its first person or camera controller.
 *
 * @param world The world
 * @param warp The transform
 * @param e The entity
 */
static void box_portal_warp_velocities(
    ecs_world_t *world,
    const box_portal_warp_t *warp,
    ecs_entity_t e)
{
    Velocity *v = ecs_id(Velocity) ? ecs_get_mut(world, e, Velocity) : NULL;
    FirstPersonController *fp = ecs_id(FirstPersonController)
        ? ecs_get_mut(world, e, FirstPersonController)
        : NULL;
    CameraController *cc = ecs_id(CameraController)
        ? ecs_get_mut(world, e, CameraController)
        : NULL;

    RigidBody *rb = ecs_id(RigidBody) ? ecs_get_mut(world, e, RigidBody) : NULL;

    if (rb) {
        box_portal_warp_vector(warp, rb->velocity, rb->velocity);
        box_portal_warp_vector(warp, rb->angular_velocity, rb->angular_velocity);
    }

    if (v) {
        vec3 turned = { v->x, v->y, v->z };
        box_portal_warp_vector(warp, turned, turned);
        v->x = turned[0];
        v->y = turned[1];
        v->z = turned[2];
        ecs_modified(world, e, Velocity);
    }

    if (fp) {
        box_portal_warp_vector(warp, fp->velocity, fp->velocity);
        fp->carrier = 0;
        ecs_modified(world, e, FirstPersonController);
    }

    if (cc) {
        box_portal_warp_vector(warp, cc->velocity, cc->velocity);
        ecs_modified(world, e, CameraController);
    }
}

void box_portal_warp_body(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    int32_t portal,
    float *at)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, portal);
    const box_portal_portal_t *far = ecs_vec_get_t(&index->portals, box_portal_portal_t,
        p->link);
    ecs_entity_t sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, far->front)->entity;
    WorldTransform buf;
    WorldTransform placed;
    const WorldTransform *transform = box_transform_world(world, e, &buf);
    Position *position = ecs_get_mut(world, e, Position);
    Rotation *rotation = ecs_get_mut(world, e, Rotation);
    dvec3 was, now;
    int32_t i;

    if (!transform || !position) {
        goto done;
    }

    was[0] = position->x;
    was[1] = position->y;
    was[2] = position->z;
    if (ecs_get_parent(world, e) &&
        box_transform_world(world, ecs_get_parent(world, e), &placed))
    {
        for (i = 0; i < 3; i ++) {
            was[i] = transform->position[i];
        }
    }

    box_portal_warp_point(&p->warp, was, now);
    position->x += now[0] - was[0];
    position->y += now[1] - was[1];
    position->z += now[2] - was[2];
    ecs_modified(world, e, Position);

    if (rotation) {
        rotation->y += box_portal_warp_yaw(&p->warp);
        rotation->y = atan2f(sinf(rotation->y), cosf(rotation->y));
        ecs_modified(world, e, Rotation);
    }

    box_portal_warp_velocities(world, &p->warp, e);

    if (sector) {
        ecs_add_pair(world, e, InSector, sector);
    } else {
        ecs_remove_pair(world, e, InSector, EcsWildcard);
    }

    for (i = 0; i < 3; i ++) {
        at[i] = (float)now[i];
    }
done:
    return;
}
