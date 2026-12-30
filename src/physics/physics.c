/**
 * @file physics/physics.c
 * @brief Keeps a Box3D body per RigidBody and steps them after the transforms of the frame.
 */

#define BOX_PHYSICS_IMPL
#include "room.h"
#include "trigger.h"
#include "../geometry/mesh_cache.h"
#include <math.h>
#include <string.h>

ECS_COMPONENT_DECLARE(PhysicsState);
ECS_COMPONENT_DECLARE(PhysicsRotor);
ECS_COMPONENT_DECLARE(PhysicsPilot);
ECS_COMPONENT_DECLARE(PhysicsBody);

/** Steps per second at least: a longer frame is split into steps of equal length */
#define BOX_PHYSICS_RATE (60.0f)

/** Longest time a frame simulates in seconds, slower frames slow the simulation down */
#define BOX_PHYSICS_DELTA_MAX (4.0f / BOX_PHYSICS_RATE)

/** Solver iterations per step, the count Box3D recommends */
#define BOX_PHYSICS_SUBSTEPS (4)

/** Extents a wheel may move in a step before it is swept for hits. Rolling counts as motion, so
 * the sweep would stop a fast wheel at the ground it rolls on; the body above is still swept. */
#define BOX_PHYSICS_WHEEL_SAFETY (100.0f)

void box_physics_body_clear(
    PhysicsBody *body)
{
    if (b3Body_IsValid(body->id)) {
        b3DestroyBody(body->id);
    }

    if (b3Body_IsValid(body->twin)) {
        b3DestroyBody(body->twin);
    }

    for (int32_t i = 0; i < ecs_vec_count(&body->meshes); i ++) {
        b3DestroyMesh(ecs_vec_get_t(&body->meshes, b3MeshData*, i)[0]);
    }

    if (body->field) {
        b3DestroyHeightField(body->field);
    }

    ecs_vec_fini_t(NULL, &body->meshes, b3MeshData*);
    *body = (PhysicsBody){
        .stale = true, .anchored = body->anchored, .anchor = body->anchor
    };
}

/** Construct bodies that are not built yet.
 *
 * @param ptr The bodies
 * @param count Number of bodies
 * @param ti The type info
 */
static void box_physics_body_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    PhysicsBody *bodies = ptr;
    for (int32_t i = 0; i < count; i ++) {
        bodies[i] = (PhysicsBody){ .stale = true };
    }
}

/** Destruct bodies.
 *
 * @param ptr The bodies
 * @param count Number of bodies
 * @param ti The type info
 */
static void box_physics_body_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    PhysicsBody *bodies = ptr;
    for (int32_t i = 0; i < count; i ++) {
        box_physics_body_clear(&bodies[i]);
    }
}

/** Copy bodies: the copy, such as that of an instance of a prefab, builds its own.
 *
 * @param dst_ptr The destination
 * @param src_ptr The source
 * @param count Number of bodies
 * @param ti The type info
 */
static void box_physics_body_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_physics_body_dtor(dst_ptr, count, ti);
    box_physics_body_ctor(dst_ptr, count, ti);
}

/** Move bodies.
 *
 * @param dst_ptr The destination
 * @param src_ptr The source
 * @param count Number of bodies
 * @param ti The type info
 */
static void box_physics_body_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PhysicsBody *dst = dst_ptr, *src = src_ptr;
    for (int32_t i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            box_physics_body_clear(&dst[i]);
            dst[i] = src[i];
            box_physics_body_ctor(&src[i], 1, ti);
        }
    }
}

/** Construct states.
 *
 * @param ptr The states
 * @param count Number of states
 * @param ti The type info
 */
static void box_physics_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    PhysicsState *states = ptr;
    for (int32_t i = 0; i < count; i ++) {
        states[i] = (PhysicsState){0};
        box_physics_spaces_init(&states[i]);
    }
}

/** Destroy the Box3D worlds.
 *
 * @param ptr The states
 * @param count Number of states
 * @param ti The type info
 */
static void box_physics_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    PhysicsState *states = ptr;
    for (int32_t i = 0; i < count; i ++) {
        box_physics_spaces_fini(&states[i]);
    }
}

/** Set the defaults of RigidBody.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_rigid_body_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    RigidBody *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (RigidBody){ .density = 1000, .friction = 0.6f };
    }
}

/** Set the defaults of Wheel.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_wheel_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    Wheel *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (Wheel){
            .spin = 40, .brake = 1500, .handbrake = 1500, .suspension = 10, .damping = 2,
            .travel = 0.15f
        };
    }
}

/** Set the defaults of Gearbox.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_gearbox_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    Gearbox *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (Gearbox){
            .reverse = 3, .idle = 900, .redline = 6500, .shift = 0.25f, .drag = 0.15f
        };
    }
}

/** Set the defaults of PhysicsWorld.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_physics_world_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    PhysicsWorld *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (PhysicsWorld){ .gravity = { 0, -9.81f, 0 } };
    }
}

/** Log a message of Box3D.
 *
 * @param message The message
 */
static void box_physics_log(
    const char *message)
{
    ecs_trace("box3d: %s", message);
}

/** Get the seconds the simulation advances this frame.
 *
 * @param world The world
 * @return The seconds, 0 while the game is paused
 */
static float box_physics_delta(
    const ecs_world_t *world)
{
    return fminf(box_game_delta(world), BOX_PHYSICS_DELTA_MAX);
}

float box_physics_push_delta(
    const ecs_world_t *world)
{
    return ecs_singleton_get(world, PhysicsState)->missing ? 0 : box_physics_delta(world);
}

float box_physics_gravity(
    const ecs_world_t *world)
{
    return -ecs_singleton_get(world, PhysicsWorld)->gravity[1];
}

/** Create the body of an entity in a space, with its shapes. Its user data is the entity without
 * the generation, which a pointer of the browser has no room for.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody
 * @param body The body, which keeps the triangles
 * @param space The space
 * @return The Box3D body, null without a pose or shapes
 */
static b3BodyId box_physics_body_create(
    ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    PhysicsBody *body,
    int32_t space)
{
    b3BodyDef def = b3DefaultBodyDef();
    b3BodyId result = b3_nullBodyId;
    b3WorldTransform pose;
    if (box_physics_pose_in(world, e, space, &pose)) {
        def.type = rb->kind == RigidBodyStatic ? b3_staticBody :
            rb->kind == RigidBodyKinematic ? b3_kinematicBody : b3_dynamicBody;
        bool ground = box_physics_terrain_is(world, e, rb);
        def.position = ground ? box_physics_terrain_corner(world, e) : pose.p;
        def.rotation = ground ? b3Quat_identity : pose.q;
        if (ecs_has(world, e, Wheel)) {
            def.allowFastRotation = true;
            def.safetyFactor = BOX_PHYSICS_WHEEL_SAFETY;
        }

        def.userData = (void*)(uintptr_t)(uint32_t)e;
        result = b3CreateBody(box_physics_space_world(world, space), &def);
        box_physics_shapes_add(world, e, rb, space, result, body);
        b3Body_EnableHitEvents(result, ecs_has(world, e, BodyImpacts));
        if (!b3Body_GetShapeCount(result)) {
            b3DestroyBody(result);
            result = b3_nullBodyId;
        }
    }

    return result;
}

/** Get the spaces an entity has a body in. What a static one has in a sector is a part of the
 * sector (room.h), so it only has a body outdoors. The ground of a Terrain is always a body.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody
 * @param out Receives the spaces, -1 for none
 * @return Whether the entity is in world space, not in a sector that a mover carries
 */
static bool box_physics_body_spaces(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    int32_t out[2])
{
    b3WorldTransform frame;
    box_physics_spaces_of(world, e, out);
    bool result = !box_physics_space_frame(world, out[0], false, &frame);
    if (rb->kind == RigidBodyStatic && !box_physics_terrain_is(world, e, rb)) {
        bool outdoors = out[0] == BOX_PHYSICS_OUTDOORS || out[1] == BOX_PHYSICS_OUTDOORS;
        out[0] = outdoors ? BOX_PHYSICS_OUTDOORS : -1;
        out[1] = -1;
    }

    return result;
}

/** Build the body of an entity again from its RigidBody, pose and shapes.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody
 * @param body The body
 * @param spaces The spaces of the entity. A dynamic body is only in the first.
 */
static void box_physics_body_build(
    ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    PhysicsBody *body,
    const int32_t spaces[2])
{
    b3WorldTransform pose;
    box_physics_body_clear(body);
    ecs_os_memcpy_n(body->spaces, spaces, int32_t, 2);
    ecs_singleton_get_mut(world, PhysicsState)->used = true;
    if (rb->kind != RigidBodyNone) {
        body->stale = !box_physics_pose(world, e, &pose);
        if (spaces[0] >= 0) {
            body->id = box_physics_body_create(world, e, rb, body, spaces[0]);
        }

        if (spaces[1] >= 0 && rb->kind != RigidBodyDynamic) {
            body->twin = box_physics_body_create(world, e, rb, body, spaces[1]);
        }
    } else {
        body->stale = false;
    }
}

/** Give a dynamic body the pose and velocities that were set since the last step.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody
 * @param body The body
 * @param p The local position
 * @param r The local rotation
 */
static void box_physics_dynamic_push(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    PhysicsBody *body,
    const Position *p,
    const Rotation *r)
{
    b3WorldTransform pose;
    const float *v = rb->velocity, *w = rb->angular_velocity;
    body->moved = memcmp(p, &body->position, sizeof(Position)) ||
        memcmp(r, &body->rotation, sizeof(Rotation));
    if (body->moved && box_physics_pose(world, e, &pose)) {
        b3Body_SetTransform(body->id, pose.p, pose.q);
        b3Body_SetAwake(body->id, true);
        body->position = *p;
        body->rotation = *r;
    }

    box_physics_motion_t motion = {
        .linear = { v[0], v[1], v[2] }, .angular = { w[0], w[1], w[2] }
    };
    bool pushed = memcmp(v, body->velocity, sizeof(vec3));
    bool turned = memcmp(w, body->angular_velocity, sizeof(vec3));
    if (pushed || turned) {
        motion = box_physics_space_motion(world, body->id, body->spaces[0], true, motion);
    }

    if (pushed) {
        b3Body_SetLinearVelocity(body->id, motion.linear);
        ecs_os_memcpy(body->velocity, v, sizeof(vec3));
    }

    if (turned) {
        b3Body_SetAngularVelocity(body->id, motion.angular);
        ecs_os_memcpy(body->angular_velocity, w, sizeof(vec3));
    }
}

/** Get whether a body has to be built. The ground of a Terrain is kept until all of the new one is
 * known, and the simulation waits for the first.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody
 * @param body The body, its version is written
 * @param t World transform of a static body, NULL for others
 * @param spaces The spaces of the entity
 * @return Whether to build it
 */
static bool box_physics_body_due(
    ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    PhysicsBody *body,
    const WorldTransform *t,
    const int32_t spaces[2])
{
    bool due = body->stale || (t && !box_transform_equal(t, &body->world)) ||
        memcmp(spaces, body->spaces, sizeof(body->spaces));
    if (box_physics_terrain_is(world, e, rb)) {
        uint64_t version = box_physics_terrain_version(world, e);
        due = version && (due || version != body->version);
        body->version = due ? version : body->version;
        if (!due && !b3Body_IsValid(body->id)) {
            ecs_singleton_get_mut(world, PhysicsState)->missing = true;
        }
    }

    return due;
}

/** Build the bodies that changed and move the others to where their entities are.
 *
 * @param it Iterator over the bodies
 */
static void BoxPhysicsPush(
    ecs_iter_t *it)
{
    const RigidBody *rb = ecs_field(it, RigidBody, 0);
    PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    const Position *p = ecs_field(it, Position, 2);
    const Rotation *r = ecs_field(it, Rotation, 3);
    float dt = box_physics_delta(it->world);

    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        WorldTransform buf;
        b3WorldTransform pose;
        bool replaced = false;
        int32_t spaces[2];
        bool still = box_physics_body_spaces(it->world, e, &rb[i], spaces);
        const WorldTransform *t = rb[i].kind == RigidBodyStatic && still ?
            box_transform_world(it->world, e, &buf) : NULL;
        if (t && !body[i].stale && !box_transform_equal(t, &body[i].world)) {
            box_physics_rooms_mark_tree(it->world, e);
        }

        if (box_physics_body_due(it->world, e, &rb[i], &body[i], t, spaces)) {
            uint64_t version = body[i].version;
            replaced = memcmp(&p[i], &body[i].position, sizeof(Position)) ||
                memcmp(&r[i], &body[i].rotation, sizeof(Rotation));
            box_physics_body_build(it->world, e, &rb[i], &body[i], spaces);
            body[i].position = p[i];
            body[i].rotation = r[i];
            body[i].world = t ? *t : (WorldTransform){0};
            body[i].version = b3Body_IsValid(body[i].id) ? version : 0;
        }

        if (b3Body_IsValid(body[i].id)) {
            b3BodyType type = b3Body_GetType(body[i].id);
            if (type == b3_dynamicBody) {
                if (!ecs_owns_id(it->world, e, DynamicTransform)) {
                    ecs_add_id(it->stage, e, DynamicTransform);
                }

                box_physics_dynamic_push(it->world, e, &rb[i], &body[i], &p[i], &r[i]);
                body[i].moved |= replaced;
            } else if (type == b3_kinematicBody && box_physics_pose(it->world, e, &pose)) {
                b3Body_SetTargetTransform(body[i].id, pose, dt, true);
            }

            if (type == b3_kinematicBody && b3Body_IsValid(body[i].twin) &&
                box_physics_pose_in(it->world, e, spaces[1], &pose))
            {
                b3Body_SetTargetTransform(body[i].twin, pose, dt, true);
            }
        }
    }
}

/** Join the wheels to the bodies above them and drive them, once all bodies are built.
 *
 * @param it Iterator over the wheels
 */
static void BoxPhysicsWheels(
    ecs_iter_t *it)
{
    const Wheel *wheel = ecs_field(it, Wheel, 0);
    PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        box_physics_wheel_update(it->world, it->entities[i], &wheel[i], &body[i]);
    }
}

/** Push the bodies with a Booster forward.
 *
 * @param it Iterator over the bodies with a Booster
 */
static void BoxPhysicsBoost(
    ecs_iter_t *it)
{
    const Booster *booster = ecs_field(it, Booster, 0);
    const DriveControls *controls = ecs_field(it, DriveControls, 1);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 2);
    float dt = box_physics_push_delta(it->world);
    for (int32_t i = 0; i < it->count; i ++) {
        float push = glm_clamp(controls[i].boost, 0, 1) * booster[i].force * dt;
        if (push != 0 && b3Body_IsValid(body[i].id)) {
            b3Vec3 forward = b3RotateVector(b3Body_GetTransform(body[i].id).q, b3Vec3_axisZ);
            b3Body_ApplyLinearImpulseToCenter(body[i].id, b3MulSV(push, forward), true);
        }
    }
}

/** Keep the poses the dynamic bodies have before the step.
 *
 * @param it Iterator over the bodies
 */
static void BoxPhysicsKeep(
    ecs_iter_t *it)
{
    PhysicsBody *body = ecs_field(it, PhysicsBody, 0);
    for (int32_t i = 0; i < it->count; i ++) {
        if (b3Body_IsValid(body[i].id)) {
            body[i].before = b3Body_GetTransform(body[i].id);
        }
    }
}

/** Step the simulation by the time of the frame, once every Terrain with a body has its ground.
 * Toggling sleep wakes every body, so that resting ones notice other gravity.
 *
 * shortcut: the length of a step follows the frame rate, so runs only repeat with a fixed frame
 * delta; use an accumulator and interpolate poses when they must repeat without one.
 *
 * @param it The iterator
 */
static void BoxPhysicsStep(
    ecs_iter_t *it)
{
    PhysicsState *state = ecs_singleton_get_mut(it->world, PhysicsState);
    const PhysicsWorld *settings = ecs_singleton_get(it->world, PhysicsWorld);
    float dt = box_physics_delta(it->world);
    state->waiting = state->missing;
    state->missing = false;
    if (dt > 0 && !state->waiting && (state->used || state->senses)) {
        const float *g = settings->gravity;
        const box_physics_space_t *spaces = ecs_vec_first_t(&state->spaces, box_physics_space_t);
        int32_t count = ecs_vec_count(&state->spaces);
        int32_t steps = (int32_t)fmaxf(ceilf(dt * BOX_PHYSICS_RATE - 0.01f), 1);
        if (memcmp(g, state->gravity, sizeof(vec3))) {
            for (int32_t i = 0; i < count; i ++) {
                if (b3World_IsValid(spaces[i].world)) {
                    b3World_SetGravity(spaces[i].world, (b3Vec3){ g[0], g[1], g[2] });
                    b3World_EnableSleeping(spaces[i].world, false);
                    b3World_EnableSleeping(spaces[i].world, true);
                }
            }

            ecs_os_memcpy(state->gravity, g, sizeof(vec3));
        }

        for (int32_t i = 0; i < steps; i ++) {
            float step = dt / (float)steps;
            box_physics_pilots_steer(it->world, state->pilots, step);
            box_physics_bodies_float(it->world, state->floats, step);
            box_physics_wings_push(it->world, state->wings, step);
            box_physics_rotors_push(it->world, state->rotors, step);
            for (int32_t k = 0; k < count; k ++) {
                if (b3World_IsValid(spaces[k].world)) {
                    b3World_Step(spaces[k].world, step, BOX_PHYSICS_SUBSTEPS);
                    box_physics_hits_read(it->world, spaces[k].world);
                }
            }
        }
    }
}

/** Write the poses and velocities of the dynamic bodies to their entities. A body that sleeps
 * only moves in the frame of its parent.
 *
 * @param it Iterator over the bodies
 */
static void BoxPhysicsPull(
    ecs_iter_t *it)
{
    RigidBody *rb = ecs_field(it, RigidBody, 0);
    PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    Position *p = ecs_field(it, Position, 2);
    Rotation *r = ecs_field(it, Rotation, 3);
    bool stepped = box_physics_delta(it->world) > 0;

    for (int32_t i = 0; stepped && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        bool dynamic = b3Body_IsValid(body[i].id) &&
            b3Body_GetType(body[i].id) == b3_dynamicBody;
        bool awake = dynamic && b3Body_IsAwake(body[i].id);
        if (dynamic && (awake || body[i].awake || ecs_get_parent(it->world, e))) {
            b3WorldTransform pose = b3Body_GetTransform(body[i].id);
            box_physics_motion_t motion = box_physics_space_motion(it->world, body[i].id,
                body[i].spaces[0], false, (box_physics_motion_t){
                    .linear = b3Body_GetLinearVelocity(body[i].id),
                    .angular = b3Body_GetAngularVelocity(body[i].id)
                });
            b3Vec3 v = motion.linear, w = motion.angular;
            Position from = p[i];
            Rotation turned = r[i];
            box_physics_local(it->world, e, &pose, &p[i], &r[i]);
            if (memcmp(&from, &p[i], sizeof(Position)) ||
                memcmp(&turned, &r[i], sizeof(Rotation)))
            {
                box_cut_moved(it->world, e);
            }

            glm_vec3_copy((vec3){ v.x, v.y, v.z }, rb[i].velocity);
            glm_vec3_copy((vec3){ w.x, w.y, w.z }, rb[i].angular_velocity);
            body[i].position = p[i];
            body[i].rotation = r[i];
            glm_vec3_copy(rb[i].velocity, body[i].velocity);
            glm_vec3_copy(rb[i].angular_velocity, body[i].angular_velocity);
        }

        body[i].awake = awake;
    }
}

/** Measure the wheels after the step, for the DriveStatus of the bodies above them.
 *
 * @param it Iterator over the wheels
 */
static void BoxPhysicsMeasure(
    ecs_iter_t *it)
{
    const Wheel *wheel = ecs_field(it, Wheel, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t root = box_physics_body_above(it->world, it->entities[i]);
        PhysicsBody *above = root ? ecs_get_mut(it->world, root, PhysicsBody) : NULL;
        if (above) {
            box_physics_wheel_measure(&wheel[i], &body[i], above);
        }
    }
}

/** Shift the gears and write what the bodies with DriveControls do.
 *
 * @param it Iterator over the bodies with DriveControls
 */
static void BoxPhysicsDrive(
    ecs_iter_t *it)
{
    DriveControls *controls = ecs_field(it, DriveControls, 0);
    DriveStatus *status = ecs_field(it, DriveStatus, 1);
    PhysicsBody *body = ecs_field(it, PhysicsBody, 2);
    float dt = box_physics_delta(it->world);
    for (int32_t i = 0; dt > 0 && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        DriveStatus last = status[i];
        int32_t gear = controls[i].gear;
        box_physics_drive_update(ecs_get(it->world, e, Gearbox), &controls[i], &body[i], dt,
            &status[i]);
        if (memcmp(&last, &status[i], sizeof(DriveStatus))) {
            ecs_modified(it->stage, e, DriveStatus);
        }

        if (controls[i].gear != gear) {
            ecs_modified(it->stage, e, DriveControls);
        }
    }
}

/** Mark the body an entity is part of, its own or that of its nearest ancestor, to be built again,
 * and the sector that owns it to be baked again (room.h), whichever has its shape.
 * The ground of a Terrain does not depend on what is below it.
 *
 * @param world The world
 * @param e The entity, 0 for none
 */
static void box_physics_mark(
    ecs_world_t *world,
    ecs_entity_t e)
{
    PhysicsBody *body = NULL;
    ecs_entity_t first = e, above = e;
    while (e && !body) {
        above = e;
        body = ecs_get_mut(world, e, PhysicsBody);
        e = ecs_get_parent(world, e);
    }

    ecs_entity_t owner = body ? box_sector_owner(world, first) : 0;
    const RigidBody *rb = body ? ecs_get(world, above, RigidBody) : NULL;
    bool own = above == first || owner == box_sector_owner(world, above);
    bool room = owner && (!own || !rb || rb->kind == RigidBodyStatic);
    if (body && (above == first || !body->field) &&
        (own || !owner || !ecs_has_id(world, owner, Sector)))
    {
        body->stale = true;
    }

    if (room) {
        box_physics_rooms_mark(ecs_singleton_get_mut(world, PhysicsState), owner);
    }
}

/** Notice a changed RigidBody, or a changed shape of a body. The pose of the entity of a body is
 * compared every frame instead, only that of the shapes below it changes the body.
 *
 * An entity that gets or loses a RigidBody takes its shapes from the body above it, or returns
 * them, and the sectors below it get what is solid by it.
 *
 * @param it The observer iterator
 */
static void BoxPhysicsChanged(
    ecs_iter_t *it)
{
    ecs_id_t id = it->event_id;
    bool placed = id == ecs_id(Position) || id == ecs_id(Rotation);
    bool gone = (id == ecs_id(RigidBody) && it->event == EcsOnRemove) ||
        (id == EcsDisabled && it->event == EcsOnAdd);
    PhysicsState *state = ecs_singleton_get_mut(it->world, PhysicsState);
    bool used = state && (state->used || id == ecs_id(RigidBody));
    if (used) {
        state->used = true;
    }

    for (int32_t i = 0; used && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        PhysicsBody *body = ecs_get_mut(it->world, e, PhysicsBody);
        bool built = body && b3Body_IsValid(body->id);
        if (body && gone) {
            box_physics_body_clear(body);
        }

        if (!body || !placed) {
            box_physics_mark(it->world, e);
        }

        if (id == ecs_id(RigidBody) && (gone || !built)) {
            box_physics_mark(it->world, ecs_get_parent(it->world, e));
            box_physics_rooms_mark_tree(it->world, e);
        } else if (body && placed) {
            box_physics_rooms_mark_static(it->world, e);
        }
    }
}

/** Notice that a sector got or lost what an entity has. An actor carries its shapes in a body of
 * its own, which notices the sector it is in by itself.
 *
 * @param it The observer iterator
 */
static void BoxPhysicsOwned(
    ecs_iter_t *it)
{
    PhysicsState *state = ecs_singleton_get_mut(it->world, PhysicsState);
    ecs_entity_t owner = ecs_pair_second(it->world, it->event_id);
    for (int32_t i = 0; state && state->used && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (!ecs_has_id(it->world, e, PortalActor)) {
            box_physics_rooms_mark(state, owner);
            box_physics_mark(it->world, e);
            box_physics_mark(it->world, ecs_get_parent(it->world, e));
        }
    }
}

/** Wake a body whose Buoyancy changed, as one that rests does not notice other water.
 *
 * @param it The observer iterator
 */
static void BoxPhysicsWatered(
    ecs_iter_t *it)
{
    for (int32_t i = 0; i < it->count; i ++) {
        const PhysicsBody *body = ecs_get(it->world, it->entities[i], PhysicsBody);
        if (body && b3Body_IsValid(body->id)) {
            b3Body_SetAwake(body->id, true);
        }
    }
}

/** Construct BodyImpacts with its defaults.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_body_impacts_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    BodyImpacts *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (BodyImpacts){ .threshold = 1 };
    }
}

/** Create the queries for the shapes, what the air and water push and what steers it.
 *
 * @param world The world
 */
static void box_physics_air_init(
    ecs_world_t *world)
{
    PhysicsState *state = ecs_singleton_get_mut(world, PhysicsState);
    state->shapes = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "PhysicsShapes" }),
        .terms = {{ .id = ecs_id(ShapeMesh), .inout = EcsIn }}
    });
    state->wings = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "PhysicsWings" }),
        .terms = {{ .id = ecs_id(Wing), .inout = EcsIn }}
    });
    state->rotors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "PhysicsRotors" }),
        .terms = {
            { .id = ecs_id(Rotor), .inout = EcsIn },
            { .id = ecs_id(PhysicsRotor), .inout = EcsInOut }
        }
    });
    state->pilots = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "PhysicsPilots" }),
        .terms = {
            { .id = ecs_id(RotorPilot), .inout = EcsInOut },
            { .id = ecs_id(PhysicsPilot), .inout = EcsInOut },
            { .id = ecs_id(PhysicsBody), .inout = EcsIn },
            { .id = ecs_id(DriveControls), .inout = EcsIn }
        }
    });
    state->floats = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "PhysicsFloats" }),
        .terms = {
            { .id = ecs_id(Buoyancy), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsIn }
        }
    });
}

/** Create the observers that notice what changes the bodies.
 *
 * @param world The world
 */
static void box_physics_observers_init(
    ecs_world_t *world)
{
    ecs_id_t changes[] = {
        ecs_id(RigidBody), ecs_id(ShapeMesh), ecs_id(Position), ecs_id(Rotation), ecs_id(Scale),
        ecs_id(Wheel), ecs_id(Hinge), ecs_id(BallJoint)
    };
    for (int32_t i = 0; i < 8; i ++) {
        ecs_observer(world, {
            .query.terms = {{ .id = changes[i] }},
            .events = { EcsOnSet, EcsOnRemove },
            .callback = BoxPhysicsChanged
        });
    }

    ecs_observer(world, {
        .query.terms = {{ .id = EcsDisabled }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxPhysicsChanged
    });

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(BodyImpacts) }},
        .events = { EcsOnAdd },
        .callback = BoxPhysicsChanged
    });

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_pair(InSector, EcsWildcard) }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxPhysicsOwned
    });

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Buoyancy) }},
        .events = { EcsOnSet },
        .callback = BoxPhysicsWatered
    });
}

void BoxPhysicsImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxPhysics);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxAnimation);

    ecs_set_name_prefix(world, "RigidBody");
    ECS_META_COMPONENT(world, RigidBodyKind);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, RigidBody);
    ecs_set_hooks(world, RigidBody, { .ctor = box_rigid_body_ctor });
    ECS_META_COMPONENT(world, Hinge);
    ECS_META_COMPONENT(world, BallJoint);
    ECS_META_COMPONENT(world, Ragdoll);
    ECS_META_COMPONENT(world, SurfaceFriction);
    ECS_META_COMPONENT(world, DriveControls);
    ECS_META_COMPONENT(world, DriveStatus);
    ECS_META_COMPONENT(world, Booster);
    ECS_META_COMPONENT(world, Buoyancy);
    ECS_META_COMPONENT(world, BodyImpacts);
    ecs_set_hooks(world, BodyImpacts, { .ctor = box_body_impacts_ctor });
    ECS_META_COMPONENT(world, Rotor);
    ECS_META_COMPONENT(world, Propeller);
    ECS_META_COMPONENT(world, RotorPilot);
    ECS_META_COMPONENT(world, Wing);
    ECS_META_COMPONENT(world, Balance);
    ECS_META_COMPONENT(world, Gearbox);
    ecs_set_hooks(world, Gearbox, { .ctor = box_gearbox_ctor });
    ECS_META_COMPONENT(world, Wheel);
    ecs_set_hooks(world, Wheel, { .ctor = box_wheel_ctor });
    ECS_META_COMPONENT(world, PhysicsWorld);
    ecs_set_hooks(world, PhysicsWorld, { .ctor = box_physics_world_ctor });
    ecs_singleton_add(world, PhysicsWorld);

    ECS_COMPONENT_DEFINE(world, PhysicsState);
    ecs_set_hooks(world, PhysicsState, {
        .ctor = box_physics_state_ctor,
        .dtor = box_physics_state_dtor,
        .flags = ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_MOVE_ILLEGAL
    });
    ecs_singleton_add(world, PhysicsState);
    ECS_COMPONENT_DEFINE(world, PhysicsRotor);
    ecs_set_hooks(world, PhysicsRotor, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, PhysicsPilot);
    ecs_set_hooks(world, PhysicsPilot, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, PhysicsBody);
    ecs_set_hooks(world, PhysicsBody, {
        .ctor = box_physics_body_ctor,
        .dtor = box_physics_body_dtor,
        .copy = box_physics_body_copy,
        .move = box_physics_body_move
    });

    ecs_add_pair(world, ecs_id(RigidBody), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(RigidBody), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(RigidBody), EcsWith, ecs_id(PhysicsBody));
    ecs_add_pair(world, ecs_id(Wheel), EcsWith, ecs_id(RigidBody));
    ecs_add_pair(world, ecs_id(Hinge), EcsWith, ecs_id(RigidBody));
    ecs_add_pair(world, ecs_id(BallJoint), EcsWith, ecs_id(RigidBody));
    ecs_add_pair(world, ecs_id(DriveControls), EcsWith, ecs_id(DriveStatus));
    ecs_add_pair(world, ecs_id(Booster), EcsWith, ecs_id(DriveControls));
    ecs_add_pair(world, ecs_id(Gearbox), EcsWith, ecs_id(DriveControls));
    ecs_add_pair(world, ecs_id(Rotor), EcsWith, ecs_id(PhysicsRotor));
    ecs_add_pair(world, ecs_id(RotorPilot), EcsWith, ecs_id(PhysicsPilot));
    ecs_add_pair(world, ecs_id(RotorPilot), EcsWith, ecs_id(DriveControls));
    b3SetLogFcn(box_physics_log);
    box_physics_air_init(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsSpaces" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(WorldTransform), .src.id = EcsIsEntity, .inout = EcsIn },
            { .id = ecs_id(ShapeMesh), .src.id = EcsIsEntity, .inout = EcsIn }
        },
        .callback = BoxPhysicsSpaces
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsPush" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(RigidBody), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut },
            { .id = ecs_id(Position), .inout = EcsIn },
            { .id = ecs_id(Rotation), .inout = EcsIn }
        },
        .callback = BoxPhysicsPush
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsWheels" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(Wheel), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut }
        },
        .callback = BoxPhysicsWheels
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsJoints" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut },
            { .id = ecs_id(Hinge), .inout = EcsIn, .oper = EcsOr },
            { .id = ecs_id(BallJoint), .inout = EcsIn }
        },
        .callback = BoxPhysicsJoints
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsBoost" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(Booster), .inout = EcsIn },
            { .id = ecs_id(DriveControls), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsIn }
        },
        .callback = BoxPhysicsBoost
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsBalance" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(Balance), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsIn }
        },
        .callback = BoxPhysicsBalance
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsKeep" }),
        .phase = EcsPreStore,
        .query.terms = {{ .id = ecs_id(PhysicsBody), .inout = EcsInOut }},
        .callback = BoxPhysicsKeep
    });

    box_physics_triggers_import(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsStep" }),
        .phase = EcsPreStore,
        .callback = BoxPhysicsStep
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsPull" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(RigidBody), .inout = EcsInOut },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut },
            { .id = ecs_id(Position), .inout = EcsInOut },
            { .id = ecs_id(Rotation), .inout = EcsInOut }
        },
        .callback = BoxPhysicsPull
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsImpacts" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(BodyImpacts), .inout = EcsInOut },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut },
            { .id = ecs_id(Buoyancy), .inout = EcsIn, .oper = EcsOptional }
        },
        .callback = BoxPhysicsImpacts
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsMeasure" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(Wheel), .inout = EcsIn },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut }
        },
        .callback = BoxPhysicsMeasure
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsDrive" }),
        .phase = EcsPreStore,
        .query.terms = {
            { .id = ecs_id(DriveControls), .inout = EcsInOut },
            { .id = ecs_id(DriveStatus), .inout = EcsInOut },
            { .id = ecs_id(PhysicsBody), .inout = EcsInOut }
        },
        .callback = BoxPhysicsDrive
    });

    box_physics_observers_init(world);
    box_ragdoll_import(world);
}
