/**
 * @file Body.c
 * @brief Rigid bodies of box.physics: contacts, shapes, hierarchies and changes at runtime.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Create a world.
 *
 * @return The world
 */
static ecs_world_t* body_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    return world;
}

/** Progress a world by frames of a 60th of a second.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void body_frames(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

/** Create a cube of one unit with a body.
 *
 * @param world The world
 * @param parent The parent, 0 for none
 * @param kind The kind of the body
 * @param p The position
 * @return The cube
 */
static ecs_entity_t body_cube(
    ecs_world_t *world,
    ecs_entity_t parent,
    RigidBodyKind kind,
    Position p)
{
    ecs_entity_t e = parent ? ecs_new_w_pair(world, EcsChildOf, parent) : ecs_new(world);
    ecs_set_ptr(world, e, Position, &p);
    ecs_set(world, e, Box, { 1, 1, 1 });
    ecs_add(world, e, RigidBody);
    ecs_get_mut(world, e, RigidBody)->kind = kind;
    ecs_modified(world, e, RigidBody);

    return e;
}

/** Create a static floor of 20 by 1 by 20 units.
 *
 * @param world The world
 * @param x X of its center
 * @param y Y of its top
 * @return The floor
 */
static ecs_entity_t body_floor(
    ecs_world_t *world,
    double x,
    double y)
{
    ecs_entity_t e = body_cube(world, 0, RigidBodyStatic, (Position){ x, y - 0.5, 0 });
    ecs_set(world, e, Box, { 20, 1, 20 });

    return e;
}

/** Test whether two numbers are within 2 cm.
 *
 * @param a A number
 * @param b A number
 * @return Whether they are
 */
static bool body_near(
    double a,
    double b)
{
    return fabs(a - b) < 0.02;
}

void Body_rests_on_floor(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 3, 0 });

    body_frames(world, 10);
    test_assert(ecs_get(world, e, RigidBody)->velocity[1] < -1);
    test_assert(ecs_has_id(world, e, DynamicTransform));
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));
    test_assert(body_near(ecs_get(world, e, Position)->x, 0));
    test_assert(body_near(ecs_get(world, e, WorldTransform)->position[1], 0.5));

    ecs_fini(world);
}

void Body_far_from_origin(void) {
    ecs_world_t *world = body_world();
    double far = 10000000.25;
    body_floor(world, far, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ far, 2, 0 });

    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));
    test_assert(body_near(ecs_get(world, e, Position)->x, far));

    ecs_fini(world);
}

void Body_shapes_rest_at_their_size(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, { -4, 2, 0 });
    ecs_set(world, ball, Sphere, { .segments = 24, .radius = 0.4f });
    ecs_add(world, ball, RigidBody);
    ecs_entity_t capsule = ecs_new(world);
    ecs_set(world, capsule, Position, { 0, 2, 0 });
    ecs_set(world, capsule, Rotation, { 0, 0, GLM_PI_2f });
    ecs_set(world, capsule, Capsule, { .segments = 24, .length = 1, .radius = 0.3f });
    ecs_add(world, capsule, RigidBody);
    ecs_entity_t cylinder = ecs_new(world);
    ecs_set(world, cylinder, Position, { 4, 2, 0 });
    ecs_set(world, cylinder, Scale, { 1, 2, 1 });
    ecs_set(world, cylinder, Cylinder, { .segments = 24, .length = 0.5f, .radius = 1 });
    ecs_add(world, cylinder, RigidBody);
    ecs_entity_t torus = ecs_new(world);
    ecs_set(world, torus, Position, { 0, 2, 5 });
    ecs_set(world, torus, Torus, { .segments = 24, .rings = 12, .radius = 1, .tube = 0.25f });
    ecs_add(world, torus, RigidBody);

    body_frames(world, 240);
    test_assert(body_near(ecs_get(world, ball, Position)->y, 0.4));
    test_assert(body_near(ecs_get(world, capsule, Position)->y, 0.3));
    test_assert(body_near(ecs_get(world, cylinder, Position)->y, 0.5));
    test_assert(body_near(ecs_get(world, torus, Position)->y, 0.25));

    ecs_fini(world);
}

void Body_static_shape_is_hollow(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t ring = ecs_new(world);
    ecs_set(world, ring, Position, { 0, 0.5, 0 });
    ecs_set(world, ring, Torus, { .radius = 3, .tube = 0.5f });
    ecs_set(world, ring, RigidBody, { .kind = RigidBodyStatic });
    ecs_entity_t inside = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 3, 0 });
    ecs_entity_t above = body_cube(world, 0, RigidBodyDynamic, (Position){ 3, 3, 0 });

    body_frames(world, 30);
    test_assert(ecs_get(world, above, Position)->y > 1.4);
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, inside, Position)->y, 0.5));

    ecs_fini(world);
}

void Body_collides_with_child_shapes(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t table = ecs_new(world);
    ecs_set(world, table, Position, { 0, 2, 0 });
    ecs_add(world, table, RigidBody);
    ecs_entity_t top = ecs_new_w_pair(world, EcsChildOf, table);
    ecs_set(world, top, Position, { 0, 1, 0 });
    ecs_set(world, top, Box, { 2, 0.2f, 2 });
    for (int32_t i = 0; i < 4; i ++) {
        ecs_entity_t leg = ecs_new_w_pair(world, EcsChildOf, table);
        ecs_set(world, leg, Position, { i & 1 ? 0.8 : -0.8, 0.5, i & 2 ? 0.8 : -0.8 });
        ecs_set(world, leg, Box, { 0.2f, 1, 0.2f });
    }

    body_frames(world, 240);
    test_assert(body_near(ecs_get(world, table, Position)->y, 0));

    ecs_fini(world);
}

void Body_child_of_transformed_parent(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 5, 0);
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, { 5, 10, 0 });
    ecs_set(world, parent, Rotation, { 0, 0, GLM_PI_2f });
    ecs_set(world, parent, Scale, { 2, 2, -2 });
    ecs_entity_t e = body_cube(world, parent, RigidBodyDynamic, (Position){ -3, 0, 1 });

    body_frames(world, 240);
    const WorldTransform *t = ecs_get(world, e, WorldTransform);
    test_assert(body_near(t->position[0], 5));
    test_assert(body_near(t->position[1], 1));
    test_assert(body_near(t->position[2], -2));
    test_assert(body_near(ecs_get(world, e, Position)->x, -4.5));
    test_assert(body_near(ecs_get(world, e, Rotation)->x, 0));
    test_assert(body_near(ecs_get(world, e, Rotation)->y, 0));
    test_assert(body_near(ecs_get(world, e, Rotation)->z, 0));

    ecs_fini(world);
}

void Body_turns_below_mirrored_parent(void) {
    ecs_world_t *world = body_world();
    ecs_singleton_set(world, PhysicsWorld, { .gravity = { 0, 0, 0 } });
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Rotation, { 0.3f, 0.5f, 0 });
    ecs_set(world, parent, Scale, { 1, 1, -1 });
    ecs_entity_t e = body_cube(world, parent, RigidBodyDynamic, (Position){ 1, 2, 3 });
    ecs_set(world, e, Rotation, { 0.2f, 0.4f, 0.6f });
    body_frames(world, 1);
    mat3 before, after, turn, expect;
    glm_mat3_copy(ECS_CONST_CAST(vec3*, ecs_get(world, e, WorldTransform)->basis), before);
    ecs_get_mut(world, e, RigidBody)->angular_velocity[1] = 1;
    body_frames(world, 61);

    mat4 turn4;
    glm_rotate_make(turn4, 1, (vec3){ 0, 1, 0 });
    glm_mat4_pick3(turn4, turn);
    glm_mat3_mul(turn, before, expect);
    glm_mat3_copy(ECS_CONST_CAST(vec3*, ecs_get(world, e, WorldTransform)->basis), after);
    for (int32_t i = 0; i < 9; i ++) {
        test_assert(body_near((double)after[i / 3][i % 3], (double)expect[i / 3][i % 3]));
    }

    ecs_fini(world);
}

void Body_kinematic_pushes(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 0.5, 0 });
    ecs_entity_t pusher = body_cube(world, 0, RigidBodyKinematic, (Position){ -3, 0.6, 0 });
    ecs_set(world, pusher, Velocity, { 2, 0, 0 });

    body_frames(world, 120);
    test_assert(body_near(ecs_get(world, pusher, Position)->x, 1));
    test_assert(ecs_get(world, e, Position)->x > 1.95);
    test_assert(body_near(ecs_get(world, pusher, Position)->y, 0.6));

    ecs_fini(world);
}

void Body_paused_clock(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 3, 0 });
    body_frames(world, 10);
    double y = ecs_get(world, e, Position)->y;
    test_assert(y < 3);

    ecs_singleton_ensure(world, GameClock)->paused = true;
    body_frames(world, 10);
    double paused = ecs_get(world, e, Position)->y;
    body_frames(world, 10);
    test_assert(ecs_get(world, e, Position)->y == paused);

    ecs_singleton_ensure(world, GameClock)->paused = false;
    body_frames(world, 10);
    test_assert(ecs_get(world, e, Position)->y < paused);

    ecs_fini(world);
}

void Body_teleport_and_throw(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 0.5, 0 });
    body_frames(world, 120);
    ecs_set(world, e, Position, { 5, 4, 0 });
    body_frames(world, 1);
    test_assert(body_near(ecs_get(world, e, Position)->x, 5));
    test_assert(ecs_get(world, e, Position)->y > 3.9);
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));

    ecs_get_mut(world, e, RigidBody)->velocity[1] = 5;
    body_frames(world, 20);
    test_assert(ecs_get(world, e, Position)->y > 1);

    ecs_fini(world);
}

void Body_resize_rebuilds(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 0.5, 0 });
    ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, e);
    body_frames(world, 120);

    ecs_set(world, e, Box, { 1, 3, 1 });
    ecs_set(world, e, Position, { 0, 3, 0 });
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 1.5));

    ecs_set(world, child, Position, { 0, -2, 0 });
    ecs_set(world, child, Box, { 1, 1, 1 });
    ecs_set(world, e, Position, { 0, 4, 0 });
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 2.5));

    ecs_delete(world, child);
    body_frames(world, 200);
    test_assert(body_near(ecs_get(world, e, Position)->y, 1.5));

    ecs_fini(world);
}

void Body_floor_goes_away(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t ground = body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 0.5, 0 });
    body_frames(world, 120);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));

    ecs_enable(world, ground, false);
    body_frames(world, 30);
    test_assert(ecs_get(world, e, Position)->y < 0);

    ecs_enable(world, ground, true);
    ecs_set(world, e, Position, { 0, 1, 0 });
    ecs_get_mut(world, e, RigidBody)->velocity[1] = 0;
    body_frames(world, 120);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));

    ecs_set(world, ground, Position, { 0, -2.5, 0 });
    body_frames(world, 120);
    test_assert(body_near(ecs_get(world, e, Position)->y, -1.5));

    ecs_delete(world, ground);
    body_frames(world, 30);
    test_assert(ecs_get(world, e, Position)->y < -2);

    ecs_fini(world);
}

void Body_component_removed(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 5, 0 });
    body_frames(world, 10);
    ecs_remove(world, e, RigidBody);
    double y = ecs_get(world, e, Position)->y;
    body_frames(world, 10);
    test_assert(ecs_get(world, e, Position)->y == y);

    ecs_add(world, e, RigidBody);
    body_frames(world, 10);
    test_assert(ecs_get(world, e, Position)->y < y);

    ecs_fini(world);
}

void Body_part_breaks_off(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t wall = body_cube(world, 0, RigidBodyStatic, (Position){ 0, 5, 0 });
    ecs_entity_t part = ecs_new_w_pair(world, EcsChildOf, wall);
    ecs_set(world, part, Position, { 2, 0, 0 });
    ecs_set(world, part, Box, { 1, 1, 1 });
    body_frames(world, 10);
    ecs_add(world, part, RigidBody);
    body_frames(world, 30);

    const Position *p = ecs_get(world, part, Position);
    test_assert(p->y < -1);
    test_assert(body_near(p->x, 2));

    ecs_fini(world);
}

void Body_gravity_wakes(void) {
    ecs_world_t *world = body_world();
    ecs_singleton_set(world, PhysicsWorld, { .gravity = { 0, 0, 0 } });
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 5, 0 });
    body_frames(world, 120);
    test_assert(ecs_get(world, e, Position)->y == 5);

    ecs_singleton_set(world, PhysicsWorld, { .gravity = { 3, 0, 0 } });
    body_frames(world, 60);
    test_assert(ecs_get(world, e, Position)->x > 1);
    test_assert(body_near(ecs_get(world, e, Position)->y, 5));

    ecs_fini(world);
}

void Body_from_script(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t s = ecs_script(world, {
        .code =
            "using box.transform\n"
            "using box.geometry\n"
            "using box.physics\n"
            "$ { PhysicsWorld: {gravity: {0, -5, 0}} }\n"
            "ground {\n"
            "  Position: {0, -0.5, 0}\n"
            "  Box: {20, 1, 20}\n"
            "  RigidBody: {kind: Static}\n"
            "}\n"
            "prefab Crate {\n"
            "  Box: {1, 1, 1}\n"
            "  RigidBody: {density: 300}\n"
            "}\n"
            "a : Crate { Position: {0, 2, 0} }\n"
            "b : Crate { Position: {0, 3.5, 0} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t a = ecs_lookup(world, "a"), b = ecs_lookup(world, "b");
    test_flt(ecs_get(world, a, RigidBody)->friction, 0.6f);
    test_flt(ecs_get(world, a, RigidBody)->density, 300);
    body_frames(world, 300);
    test_assert(body_near(ecs_get(world, a, Position)->y, 0.5));
    test_assert(body_near(ecs_get(world, b, Position)->y, 1.5));

    ecs_fini(world);
}

void Body_flat_shape_logs(void) {
    ecs_world_t *world = body_world();
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { 0, 5, 0 });
    ecs_set(world, e, Quad, { 1, 1 });
    ecs_add(world, e, RigidBody);
    ecs_log_set_level(-4);

    body_frames(world, 10);
    test_assert(ecs_get(world, e, Position)->y == 5);

    ecs_fini(world);
}

void Body_part_without_body_passes(void) {
    ecs_world_t *world = body_world();
    body_floor(world, 0, 0);
    ecs_entity_t e = body_cube(world, 0, RigidBodyDynamic, (Position){ 0, 0.5, 0 });
    ecs_entity_t part = body_cube(world, e, RigidBodyNone, (Position){ 0, -1, 0 });
    ecs_entity_t below = ecs_new_w_pair(world, EcsChildOf, part);
    ecs_set(world, below, Position, { 0, -1, 0 });
    ecs_set(world, below, Box, { 1, 1, 1 });

    body_frames(world, 30);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));
    ecs_set(world, part, Rotation, { 0, 1, 0 });
    ecs_set(world, below, Rotation, { 0, 1, 0 });
    body_frames(world, 30);
    test_assert(body_near(ecs_get(world, e, Position)->y, 0.5));
    test_assert(body_near(ecs_get(world, part, Position)->y, -1));

    ecs_fini(world);
}
