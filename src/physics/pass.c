/**
 * @file physics/pass.c
 * @brief Lets the bodies of actors through open warps.
 *
 * Until its origin passes, the front of a body sticks out behind the opening, where a wall may be:
 * a body in the opening is not stopped by what stands still in the room. One that touches the
 * floor below the opening does not fit in it, and is.
 *
 * shortcut: the front does not touch what is beyond the warp either; give the body a twin there
 * when a crate has to be stopped by what stands right behind a gate.
 */

#include "space.h"
#include "../portal/portal.h"

/** Shapes of a body that go through a warp at the most */
#define BOX_PHYSICS_PASS_SHAPES (32)

/** Get how far a box reaches along a direction from a point.
 *
 * @param corners The 8 corners of the box
 * @param from The point
 * @param way The unit direction
 * @param out Receives the least and the greatest distance
 */
static void box_physics_pass_reach(
    vec3 *corners,
    const float *from,
    const float *way,
    vec2 out)
{
    out[0] = FLT_MAX;
    out[1] = -FLT_MAX;
    for (int32_t i = 0; i < 8; i ++) {
        vec3 offset;
        glm_vec3_sub(corners[i], ECS_CONST_CAST(float*, from), offset);
        float at = glm_vec3_dot(offset, ECS_CONST_CAST(float*, way));
        out[0] = fminf(out[0], at);
        out[1] = fmaxf(out[1], at);
    }
}

/** Get the corners of a body where what carries its sector was last placed, as the portals are.
 *
 * @param index The index
 * @param sector The sector the body is in
 * @param id The body
 * @param corners Receives the 8 corners
 * @param velocity Receives its velocity, in world directions
 */
static void box_physics_pass_corners(
    const box_portal_index_t *index,
    int32_t sector,
    b3BodyId id,
    vec3 *corners,
    vec3 velocity)
{
    b3AABB box = b3Body_ComputeAABB(id);
    b3Vec3 v = b3Body_GetLinearVelocity(id);
    int32_t slot = ecs_vec_get_t(&index->sector->sectors, box_sector_t, sector)->mover;
    mat4 placed = GLM_MAT4_IDENTITY_INIT;
    if (slot >= 0) {
        glm_mat4_copy(ecs_vec_get_t(&index->sector->movers, box_sector_mover_t, slot)->placed,
            placed);
    }

    for (int32_t i = 0; i < 8; i ++) {
        vec3 corner = {
            i & 1 ? box.upperBound.x : box.lowerBound.x,
            i & 2 ? box.upperBound.y : box.lowerBound.y,
            i & 4 ? box.upperBound.z : box.lowerBound.z
        };
        glm_mat4_mulv3(placed, corner, 1, corners[i]);
    }

    glm_mat4_mulv3(placed, (vec3){ v.x, v.y, v.z }, 0, velocity);
}

/** Test whether a body is in the opening of an open warp, or will be after the next step.
 *
 * @param world The world
 * @param index The index
 * @param e The entity of the body
 * @param id The body
 * @param dt Seconds the next step takes
 * @return Whether it is, and fits in the opening
 */
static bool box_physics_passes(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    b3BodyId id,
    float dt)
{
    int32_t sector = box_sector_index_of(index->sector, ecs_get_target(world, e, InSector, 0));
    vec3 corners[8], velocity;
    bool placed = false, result = false;
    for (int32_t i = 0; i < ecs_vec_count(&index->warps) && !result; i ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t,
            *ecs_vec_get_t(&index->warps, int32_t, i));
        if (p->front == sector && p->open > BOX_PORTAL_SHUT) {
            vec2 deep, side, high;
            if (!placed) {
                box_physics_pass_corners(index, sector, id, corners, velocity);
                placed = true;
            }

            box_physics_pass_reach(corners, p->center, p->normal, deep);
            box_physics_pass_reach(corners, p->center, p->right, side);
            box_physics_pass_reach(corners, p->center, p->up, high);
            deep[1] += fmaxf(glm_vec3_dot(ECS_CONST_CAST(float*, p->normal), velocity) * dt, 0);
            result = deep[0] < 0 && deep[1] > 0 &&
                fmaxf(-side[0], side[1]) < p->width * 0.5f &&
                fmaxf(-high[0], high[1]) < p->height * 0.5f;
        }
    }

    return result;
}

/** Let what stands still in a room stop a body, or not.
 *
 * @param id The body
 * @param stops Whether it does
 */
static void box_physics_pass_set(
    b3BodyId id,
    bool stops)
{
    b3ShapeId shapes[BOX_PHYSICS_PASS_SHAPES];
    int32_t count = b3Body_GetShapes(id, shapes, BOX_PHYSICS_PASS_SHAPES);
    for (int32_t i = 0; i < count; i ++) {
        b3Filter filter = b3Shape_GetFilter(shapes[i]);
        uint64_t mask = stops ? filter.maskBits | BOX_PHYSICS_ROOM_BIT :
            filter.maskBits & ~BOX_PHYSICS_ROOM_BIT;
        if (mask != filter.maskBits) {
            filter.maskBits = mask;
            b3Shape_SetFilter(shapes[i], filter, true);
        }
    }
}

/** Let the bodies of actors through the open warps they are in the opening of.
 *
 * @param it Iterator over the bodies
 */
static void BoxPhysicsPass(
    ecs_iter_t *it)
{
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 0);
    const box_portal_index_t *index = box_portal_index(it->world);
    bool actors = index && ecs_id(PortalActor) &&
        ecs_table_has_id(it->world, it->table, ecs_id(PortalActor));
    float dt = it->delta_time;
    for (int32_t i = 0; i < it->count && actors; i ++) {
        b3BodyId id = body[i].id;
        if (b3Body_IsValid(id) && b3Body_GetType(id) == b3_dynamicBody && b3Body_IsAwake(id)) {
            bool passes = box_physics_passes(it->world, index, it->entities[i], id, dt);
            box_physics_pass_set(id, !passes);
        }
    }
}

void box_physics_pass_import(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsPass" }),
        .phase = EcsPreStore,
        .query.terms = {{ .id = ecs_id(PhysicsBody), .inout = EcsIn }},
        .callback = BoxPhysicsPass
    });
}
