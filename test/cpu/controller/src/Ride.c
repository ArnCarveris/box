/**
 * @file Ride.c
 * @brief First person controllers standing on the shapes of a mover go and turn with it.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Make a mover at the origin with a deck 10 by 10 whose top is at height 1.
 *
 * @param world The world
 * @return The mover
 */
static ecs_entity_t ride_ship(
    ecs_world_t *world)
{
    ecs_entity_t ship = ecs_entity(world, { .name = "ship" });
    ecs_set(world, ship, Position, { 0, 0, 0 });
    ecs_set(world, ship, Rotation, { 0, 0, 0 });
    ecs_add(world, ship, DynamicTransform);

    ecs_entity_t deck = ecs_new_w_pair(world, EcsChildOf, ship);
    ecs_set(world, deck, Position, { 0, 0.5f, 0 });
    ecs_set(world, deck, Box, { 10, 1, 10 });

    return ship;
}

/** Make a first person controller whose eye starts at a point and let it settle.
 *
 * @param world The world
 * @param x X of the eye
 * @param y Y of the eye
 * @param z Z of the eye
 * @return The controller
 */
static ecs_entity_t ride_walker(
    ecs_world_t *world,
    float x,
    float y,
    float z)
{
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { x, y, z });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    return fp;
}

void Ride_deck_carries(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t fp = ride_walker(world, 2, 4, 1);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_assert(c->carrier == ship);

    for (int32_t i = 1; i <= 10; i ++) {
        ecs_set(world, ship, Position, { 0.5f * (float)i, 0, 0 });
        ecs_progress(world, 0.1f);
    }

    ecs_progress(world, 0.1f);
    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabsf(p->x - 7) < 0.01f);
    test_assert(fabsf(p->y - 2.7f) < 0.01f);
    test_assert(fabsf(p->z - 1) < 0.01f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Ride_deck_turns(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t fp = ride_walker(world, 2, 4, 1);
    float yaw = ecs_get(world, fp, Rotation)->y;
    WorldTransform buf;
    vec3 expect;

    for (int32_t i = 1; i <= 10; i ++) {
        ecs_set(world, ship, Rotation, { 0, 0.1f * (float)i, 0 });
        ecs_progress(world, 0.1f);
    }

    ecs_progress(world, 0.1f);
    const WorldTransform *m = box_transform_world(world, ship, &buf);
    mat4 m_m;
    box_transform_mat4(m, NULL, m_m);
    glm_mat4_mulv3(m_m, (vec3){ 2, 2.7f, 1 }, 1.0f, expect);
    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabsf(p->x - expect[0]) < 0.01f);
    test_assert(fabsf(p->y - expect[1]) < 0.01f);
    test_assert(fabsf(p->z - expect[2]) < 0.01f);
    test_assert(fabsf(ecs_get(world, fp, Rotation)->y - yaw - 1.0f) < 0.01f);

    ecs_fini(world);
}

void Ride_ground_stays(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t fp = ride_walker(world, 20, 3, 0);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == 0);

    for (int32_t i = 1; i <= 10; i ++) {
        ecs_set(world, ship, Position, { 0, 0, 0.5f * (float)i });
        ecs_set(world, ship, Rotation, { 0, 0.1f * (float)i, 0 });
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabsf(p->x - 20) < 0.001f);
    test_assert(fabsf(p->z) < 0.001f);

    ecs_fini(world);
}

void Ride_off_deck_drops_carrier(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t fp = ride_walker(world, 4, 4, 0);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == ship);

    box_input_key(world, KeyD, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    box_input_key(world, KeyD, false);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_assert(c->carrier == 0);
    float x = ecs_get(world, fp, Position)->x;
    test_assert(x > 5);

    ecs_set(world, ship, Position, { 0, 0, 3 });
    ecs_progress(world, 0.1f);
    test_assert(fabsf(ecs_get(world, fp, Position)->x - x) < 0.001f);
    test_assert(fabsf(ecs_get(world, fp, Position)->z) < 0.001f);

    ecs_fini(world);
}

void Ride_bulwark_keeps_floor(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/controller/ride_bulwark.flecs");
    test_assert(path != NULL);

    ecs_entity_t s = ecs_script(world, {
        .filename = path
    });
    test_assert(s != 0);
    ecs_os_free(path);

    ecs_entity_t ship = ecs_lookup(world, "ship");
    test_assert(ship != 0);

    ecs_entity_t fp = ride_walker(world, 1, 2.7f, 1);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_assert(c->carrier == ship);
    test_assert(fabsf(ecs_get(world, fp, Position)->y - 2.7f) < 0.01f);

    for (int32_t i = 1; i <= 10; i ++) {
        ecs_set(world, ship, Position, { 0.2f * (float)i, 0, 0 });
        ecs_set(world, ship, Rotation, { 0, 0.03f * (float)i, 0 });
        ecs_progress(world, 0.1f);
    }

    ecs_progress(world, 0.1f);
    const Position *p = ecs_get(world, fp, Position);
    float dx = p->x - 2;
    float dz = p->z;
    test_assert(fabsf(p->y - 2.7f) < 0.01f);
    test_assert(fabsf(sqrtf(dx * dx + dz * dz) - sqrtf(2)) < 0.01f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Ride_deck_heaves(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t fp = ride_walker(world, 2, 4, 1);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == ship);

    /* The colliders of the deck move a frame after the ship: the walker stays on the deck where
     * the ship is now, every frame, rising and sinking */
    for (int32_t i = 1; i <= 20; i ++) {
        float y = 0.05f * (float)(i <= 10 ? i : 20 - i);
        ecs_set(world, ship, Position, { 0, y, 0 });
        ecs_progress(world, 0.1f);
        test_assert(fabsf(ecs_get(world, fp, Position)->y - y - 2.7f) < 0.001f);
        test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    }

    ecs_fini(world);
}

void Ride_wall_keeps_place(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, ship);
    ecs_set(world, wall, Position, { 4.75f, 2, 0 });
    ecs_set(world, wall, Box, { 0.5f, 2, 10 });

    /* The body stands 5 cm from the wall, which the ship carries 15 cm a frame towards it */
    ecs_entity_t fp = ride_walker(world, 4.15f, 2.7f, 0);
    test_assert(fabsf(ecs_get(world, fp, Position)->x - 4.15f) < 0.001f);
    for (int32_t i = 1; i <= 10; i ++) {
        float x = 0.15f * (float)i;
        ecs_set(world, ship, Position, { x, 0, 0 });
        ecs_progress(world, 0.1f);
        test_assert(fabsf(ecs_get(world, fp, Position)->x - x - 4.15f) < 0.001f);
    }

    ecs_fini(world);
}

void Ride_plate_keeps_place(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t plate = ecs_entity(world, { .name = "plate", .parent = ship });
    ecs_set(world, plate, Position, { 2, 1.01f, -1 });
    ecs_set(world, plate, Rotation, { 0, 0, 0 });
    ecs_set(world, plate, Box, { 2, 0.04f, 1 });
    ecs_add(world, plate, DynamicTransform);

    /* A plate 3 cm proud of the deck is a mover of its own on the ship, as a hatch: the walker
     * crosses it onto the deck again while the ship sails along x and heaves, and keeps its place
     * on the ship every frame, also on the frames it steps onto the plate and off it */
    ecs_entity_t fp = ride_walker(world, 2, 2.7f, 1);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == ship);
    bool rode = false;
    box_input_key(world, KeyW, true);
    for (int32_t i = 1; i <= 12; i ++) {
        float x = 0.15f * (float)i;
        float y = 0.03f * (float)(i <= 6 ? i : 12 - i);
        ecs_set(world, ship, Position, { x, y, 0 });
        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, fp, Position);
        rode = rode || ecs_get(world, fp, FirstPersonController)->carrier == plate;
        test_assert(fabsf(p->x - x - 2) < 0.001f);
        test_assert(fabsf(p->z - 1 + 0.4f * (float)i) < 0.001f);
        test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    }

    test_bool(rode, true);

    ecs_fini(world);
}

void Ride_plate_in_group_keeps_place(void) {
    // controllers/ride
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t room = ecs_entity(world, { .name = "room", .parent = ship });
    ecs_entity_t plate = ecs_entity(world, { .name = "plate", .parent = room });
    ecs_set(world, plate, Position, { 2, 1.01f, -1 });
    ecs_set(world, plate, Rotation, { 0, 0, 0 });
    ecs_set(world, plate, Box, { 2, 0.04f, 1 });
    ecs_add(world, plate, DynamicTransform);

    /* The plate is a mover of its own, as a hatch, in a room of the ship that is a group without
     * a Position: the walker keeps its place on the ship while it rides the plate, as the plate
     * goes with the ship through the room */
    ecs_entity_t fp = ride_walker(world, 2, 2.7f, 1);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == ship);
    bool rode = false;
    box_input_key(world, KeyW, true);
    for (int32_t i = 1; i <= 12; i ++) {
        float x = 0.15f * (float)i;
        float y = 0.03f * (float)(i <= 6 ? i : 12 - i);
        ecs_set(world, ship, Position, { x, y, 0 });
        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, fp, Position);
        rode = rode || ecs_get(world, fp, FirstPersonController)->carrier == plate;
        test_assert(fabsf(p->x - x - 2) < 0.001f);
        test_assert(fabsf(p->z - 1 + 0.4f * (float)i) < 0.001f);
        test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    }

    test_bool(rode, true);

    ecs_fini(world);
}

void Ride_deck_turns_walk(void) {
    // controllers/ride
    ecs_world_t *still = ecs_init();
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(still, Box);
    ECS_IMPORT(world, Box);

    ride_ship(still);
    ecs_entity_t ship = ride_ship(world);
    ecs_entity_t still_fp = ride_walker(still, 0, 2.7f, 3);
    ecs_entity_t fp = ride_walker(world, 0, 2.7f, 3);
    ecs_ensure(still, still_fp, FirstPersonController)->acceleration = 3;
    ecs_ensure(world, fp, FirstPersonController)->acceleration = 3;

    /* Walking with acceleration on a deck that turns 1.5 rad/s: the velocity turns with the deck,
     * so the walker goes the way it faces on the deck, as on a deck that stays still */
    box_input_key(still, KeyW, true);
    box_input_key(world, KeyW, true);
    for (int32_t i = 1; i <= 60; i ++) {
        float yaw = 1.5f * (float)i / 60.0f;
        ecs_set(world, ship, Rotation, { 0, yaw, 0 });
        ecs_progress(still, 1.0f / 60.0f);
        ecs_progress(world, 1.0f / 60.0f);
        const Position *a = ecs_get(still, still_fp, Position);
        const Position *b = ecs_get(world, fp, Position);
        float x = b->x * cosf(yaw) - b->z * sinf(yaw);
        float z = b->x * sinf(yaw) + b->z * cosf(yaw);
        test_assert(fabsf(x - a->x) < 0.01f);
        test_assert(fabsf(z - a->z) < 0.01f);
    }

    test_assert(ecs_get(still, still_fp, Position)->z < 1.5f);

    ecs_fini(still);
    ecs_fini(world);
}
