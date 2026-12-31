/**
 * @file Sectors.c
 * @brief Rigid bodies in sectors: rooms that overlap do not collide with each other.
 */

#include <box.h>
#include <bake_test.h>
#include "../../../../src/physics/physics.h"
#include "../../../../src/transform/transform.h"
#include <math.h>

/** Progress a world by frames of a 60th of a second.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void sectors_frames(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

/** Create a world from a script.
 *
 * @param script The script, after the modules it uses
 * @return The world
 */
static ecs_world_t* sectors_world(
    const char *script)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *code = flecs_asprintf(
        "using box.transform\nusing box.geometry\nusing box.view\nusing box.portal\n"
        "using box.physics\n%s", script);
    test_int(ecs_script_run(world, "sectors", code, NULL), 0);
    ecs_os_free(code);

    return world;
}

/** Get the height of a named entity.
 *
 * @param world The world
 * @param name Its name
 * @return The world height
 */
static double sectors_height(
    const ecs_world_t *world,
    const char *name)
{
    return ecs_get(world, ecs_lookup(world, name), Position)->y;
}

/** Two rooms at the same place, of which only the first has a floor, and a room beside them */
static const char *sectors_rooms =
    "a { Sector; AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4} }\n"
    "b { Sector; AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4} }\n"
    "c { Sector; AreaVolume: {shape: [{5, -5}, {15, -5}, {15, 5}, {5, 5}], height: 4} }\n"
    "floor { (InSector, a); Position: {0, -0.5, 0}; Box: {10, 1, 10}; RigidBody: {kind: Static} }\n"
    "in_a { (InSector, a); Position: {0, 2, 0}; Box: {1, 1, 1}; RigidBody: {} }\n"
    "in_b { (InSector, b); Position: {0, 2, 0}; Box: {1, 1, 1}; RigidBody: {} }\n"
    "in_c { (InSector, c); Position: {3, 2, 0}; Box: {1, 1, 1}; RigidBody: {} }\n"
    "outside { Position: {-3, 2, 0}; Box: {1, 1, 1}; RigidBody: {} }\n";

void Sectors_overlapping_rooms_apart(void) {
    ecs_world_t *world = sectors_world(sectors_rooms);

    sectors_frames(world, 120);
    test_assert(fabs(sectors_height(world, "in_a") - 0.5) < 0.02);
    test_assert(fabs(sectors_height(world, "in_c") - 0.5) < 0.02);
    test_assert(sectors_height(world, "in_b") < -5);
    test_assert(sectors_height(world, "outside") < -5);

    ecs_fini(world);
}

void Sectors_body_changes_room(void) {
    ecs_world_t *world = sectors_world(sectors_rooms);
    ecs_entity_t crate = ecs_lookup(world, "in_a");

    sectors_frames(world, 120);
    ecs_add_pair(world, crate, InSector, ecs_lookup(world, "b"));
    sectors_frames(world, 60);
    test_assert(sectors_height(world, "in_a") < -2);

    ecs_fini(world);
}

/** A house with one body that is not in a sector: a room with a floor, a wall between it and the
 * outdoors that an opening owns, and a crate on each side of the wall */
static const char *sectors_house =
    "house {\n"
    "  Position: {0, 0, 0}\n"
    "  RigidBody: {kind: Static}\n"
    "  room {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4}\n"
    "    floor { Position: {0, -0.5, 0}; Box: {10, 1, 10} }\n"
    "    table { Position: {0, 0.5, 3}; Cylinder: {segments: 12, radius: 1, length: 1} }\n"
    "  }\n"
    "  opening {\n"
    "    Position: {5, 1.5, 0}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 3}, normal: {1, 0, 0}}\n"
    "    sill { Position: {0, -1, 0}; Box: {0.4, 1, 10} }\n"
    "  }\n"
    "}\n"
    "ground { Position: {10, -0.5, 0}; Box: {10, 1, 10}; RigidBody: {kind: Static} }\n"
    "inside { (InSector, house.room); Position: {3, 0.5, 0}; Box: {1, 1, 1};\n"
    "  DynamicTransform\n"
    "  RigidBody: {velocity: {6, 0, 0}, friction: 0} }\n"
    "outside { Position: {7, 0.5, 0}; Box: {1, 1, 1};\n"
    "  RigidBody: {velocity: {-6, 0, 0}, friction: 0} }\n"
    "cup { (InSector, house.room); Position: {0, 3, 3}; Box: {0.4, 0.4, 0.4}; RigidBody: {} }\n";

void Sectors_house_makes_rooms_solid(void) {
    ecs_world_t *world = sectors_world(sectors_house);

    sectors_frames(world, 120);
    test_assert(fabs(sectors_height(world, "inside") - 0.5) < 0.02);
    test_assert(fabs(sectors_height(world, "cup") - 1.2) < 0.02);
    test_assert(ecs_get(world, ecs_lookup(world, "inside"), Position)->x < 4.32);
    test_assert(ecs_get(world, ecs_lookup(world, "outside"), Position)->x > 5.68);

    ecs_fini(world);
}

void Sectors_room_changes(void) {
    ecs_world_t *world = sectors_world(sectors_house);

    sectors_frames(world, 120);
    ecs_delete(world, ecs_lookup(world, "house.room.table"));
    b3Body_SetAwake(ecs_get(world, ecs_lookup(world, "cup"), PhysicsBody)->id, true);
    sectors_frames(world, 90);
    test_assert(fabs(sectors_height(world, "cup") - 0.2) < 0.02);

    ecs_remove(world, ecs_lookup(world, "house"), RigidBody);
    b3Body_SetAwake(ecs_get(world, ecs_lookup(world, "cup"), PhysicsBody)->id, true);
    sectors_frames(world, 60);
    test_assert(sectors_height(world, "cup") < -2);

    ecs_fini(world);
}

/** A ship that a script moves, with a cabin that holds a crate and a walker */
static const char *sectors_ship =
    "ship {\n"
    "  Position: {40, 0, 0}\n"
    "  Rotation: {0, 0, 0}\n"
    "  DynamicTransform\n"
    "  RigidBody: {kind: Kinematic}\n"
    "  cabin {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4}\n"
    "    floor { Position: {0, -0.5, 0}; Box: {10, 1, 10} }\n"
    "    wall { Position: {0, 2, -3}; Box: {10, 4, 1} }\n"
    "    crate { Position: {3, 0.5, 0}; Rotation: {0, 0, 0}; Box: {1, 1, 1}; RigidBody: {} }\n"
    "  }\n"
    "  deck { Position: {0, 5, 0}; Box: {10, 1, 10} }\n"
    "}\n"
    "walker { (InSector, ship.cabin); Position: {40, 1.7, 0}; PortalActor\n"
    "  box.controllers.FirstPersonController: {physics: true, ground: -100} }\n";

/** Sail the ship along X while it turns and rises.
 *
 * @param world The world
 */
static void sectors_sail(
    ecs_world_t *world)
{
    ecs_entity_t ship = ecs_lookup(world, "ship");
    for (int32_t i = 0; i < 240; i ++) {
        ecs_set(world, ship, Position, { 40 + 0.1 * i, 0.002 * i, 0 });
        ecs_set(world, ship, Rotation, { 0, 0.002f * (float)i, 0 });
        sectors_frames(world, 1);
    }
}

void Sectors_room_moves_with_its_mover(void) {
    ecs_world_t *world = sectors_world(sectors_ship);

    sectors_frames(world, 30);
    sectors_sail(world);
    const Position *p = ecs_get(world, ecs_lookup(world, "ship.cabin.crate"), Position);
    test_assert(fabs(p->x - 3) < 0.02 && fabs(p->y - 0.5) < 0.02 && fabs(p->z) < 0.02);

    ecs_fini(world);
}

void Sectors_sleeper_goes_with_its_room(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t e = ecs_insert(world, ecs_value(Position, { 38, 0.5, 2 }),
        ecs_value(Box, { 1, 1, 1 }), ecs_value(RigidBody, { .density = 1000 }));
    ecs_add_pair(world, e, InSector, ecs_lookup(world, "ship.cabin"));
    sectors_frames(world, 90);
    test_bool(b3Body_IsAwake(ecs_get(world, e, PhysicsBody)->id), false);

    /* It has no parent that would carry it */
    ecs_set(world, ecs_lookup(world, "ship"), Position, { 50, 0, 0 });
    sectors_frames(world, 2);
    test_assert(fabs(ecs_get(world, e, Position)->x - 48) < 0.02);
    test_bool(b3Body_IsAwake(ecs_get(world, e, PhysicsBody)->id), false);

    ecs_fini(world);
}

/** Get where the feet of the walker are in the frame of an entity.
 *
 * @param world The world
 * @param name The name of the entity
 * @param out Receives the point
 */
static void sectors_feet_in(
    ecs_world_t *world,
    const char *name,
    dvec3 out)
{
    WorldTransform buf, inverse;
    ecs_entity_t walker = ecs_lookup(world, "walker");
    const Position *p = ecs_get(world, walker, Position);
    float height = ecs_get(world, walker, FirstPersonController)->height;
    box_transform_inverse(box_transform_world(world, ecs_lookup(world, name), &buf), &inverse);
    box_transform_point(&inverse, (vec3){ (float)p->x, (float)p->y - height, (float)p->z }, out);
}

/** Get where the feet of the walker are in the frame of the ship.
 *
 * @param world The world
 * @param out Receives the point
 */
static void sectors_aboard(
    ecs_world_t *world,
    dvec3 out)
{
    sectors_feet_in(world, "ship", out);
}

/** Sail the ship and test that the walker keeps its place aboard.
 *
 * @param world The world
 */
static void sectors_ride(
    ecs_world_t *world)
{
    ecs_entity_t walker = ecs_lookup(world, "walker");
    dvec3 before, after;

    sectors_frames(world, 30);
    test_bool(ecs_get(world, walker, FirstPersonController)->grounded, true);
    sectors_aboard(world, before);
    sectors_sail(world);
    sectors_aboard(world, after);
    test_assert(fabs(after[0] - before[0]) < 0.05);
    test_assert(fabs(after[1] - before[1]) < 0.05);
    test_assert(fabs(after[2] - before[2]) < 0.05);
    test_bool(ecs_get(world, walker, FirstPersonController)->grounded, true);
}

void Sectors_walker_rides_in_a_room(void) {
    ecs_world_t *world = sectors_world(sectors_ship);

    sectors_ride(world);
    test_assert(sectors_height(world, "walker") < 3);

    ecs_fini(world);
}

void Sectors_flyer_rides_in_a_room(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t walker = ecs_lookup(world, "walker");
    dvec3 before, after;
    sectors_frames(world, 30);
    ecs_get_mut(world, walker, FirstPersonController)->flying = true;
    sectors_frames(world, 1);
    sectors_aboard(world, before);
    sectors_sail(world);
    sectors_aboard(world, after);
    test_assert(glm_vec3_distance((vec3){ (float)before[0], (float)before[1], (float)before[2] },
        (vec3){ (float)after[0], (float)after[1], (float)after[2] }) < 0.05f);

    /* Outdoors the ship sails on without it */
    ecs_remove_pair(world, walker, InSector, EcsWildcard);
    ecs_set(world, walker, Position, { 60, 30, 0 });
    sectors_sail(world);
    test_assert(fabs(ecs_get(world, walker, Position)->x - 60) < 0.05);

    ecs_fini(world);
}

void Sectors_walker_rides_on_a_deck(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t walker = ecs_lookup(world, "walker");

    ecs_remove_pair(world, walker, InSector, EcsWildcard);
    ecs_set(world, walker, Position, { 42, 7.3, 1 });
    sectors_ride(world);
    test_assert(sectors_height(world, "walker") > 7);

    ecs_fini(world);
}

void Sectors_walker_keeps_footing_on_a_lean(void) {
    const int32_t keys[] = { KeyW, KeyD, KeyS, KeyA };
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t walker = ecs_lookup(world, "walker");
    int32_t off = 0;
    ecs_set(world, ecs_lookup(world, "ship"), Rotation, { 0.02f, 0, 0.02f });
    sectors_frames(world, 60);
    for (int32_t k = 0; k < 4; k ++) {
        box_input_key_press(world, keys[k], 20);
        for (int32_t i = 0; i < 20; i ++) {
            sectors_frames(world, 1);
            off += !ecs_get(world, walker, FirstPersonController)->grounded;
        }
    }

    test_int(off, 0);
    ecs_fini(world);
}

void Sectors_walker_keeps_feet_as_deck_leans(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    dvec3 before, after;
    sectors_frames(world, 30);
    sectors_aboard(world, before);
    for (int32_t i = 1; i <= 60; i ++) {
        ecs_set(world, ecs_lookup(world, "ship"), Rotation, { 0.001f * (float)i, 0, 0 });
        sectors_frames(world, 1);
    }

    /* The body stands upright, so only the eye above the feet sways aboard */
    sectors_aboard(world, after);
    test_assert(glm_vec3_distance((vec3){ (float)before[0], (float)before[1], (float)before[2] },
        (vec3){ (float)after[0], (float)after[1], (float)after[2] }) < 0.005f);

    ecs_fini(world);
}

/** Lean the ship over a second and get how far something loose in its cabin went aboard.
 *
 * @param world The world
 * @param lean The lean in radians
 * @param name The name of the loose thing
 * @param frames Frames to wait after that
 * @return The distance along the deck
 */
static double sectors_slid(
    ecs_world_t *world,
    float lean,
    const char *name,
    int32_t frames)
{
    ecs_entity_t ship = ecs_lookup(world, "ship"), loose = ecs_lookup(world, name);
    float from = ecs_get(world, ship, Rotation)->z;
    Position before = *ecs_get(world, loose, Position);
    for (int32_t i = 1; i <= 60 + frames; i ++) {
        float share = fminf((float)i / 60, 1);
        ecs_set(world, ship, Rotation, { 0, 0, from + (lean - from) * share });
        sectors_frames(world, 1);
    }

    const Position *after = ecs_get(world, loose, Position);

    return hypot(after->x - before.x, after->z - before.z);
}

void Sectors_loose_things_slide_as_a_ship_leans(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t cabin = ecs_lookup(world, "ship.cabin");
    ecs_entity_t ball = ecs_insert(world, ecs_value(Position, { 0, 0.3, 2 }),
        ecs_value(Sphere, { .radius = 0.3f }), ecs_value(RigidBody, { .density = 1000 }));
    ecs_add_pair(world, ball, EcsChildOf, cabin);
    ecs_set_name(world, ball, "ball");
    sectors_frames(world, 90);

    /* A calm sway moves nothing, a lean rolls the ball, and only a steep one slides the crate */
    for (int32_t i = 0; i < 4; i ++) {
        test_assert(sectors_slid(world, i % 2 ? -0.01f : 0.01f, "ship.cabin.ball", 0) < 0.01);
    }

    test_assert(sectors_slid(world, 0.1f, "ship.cabin.ball", 30) > 0.3);
    test_assert(sectors_slid(world, 0.2f, "ship.cabin.crate", 60) < 0.02);
    test_assert(sectors_slid(world, 0.8f, "ship.cabin.crate", 30) > 0.3);

    ecs_fini(world);
}

/** A sled with a room that slides into a rock, and a crate and a ball in the room */
static const char *sectors_sled =
    "ground { Position: {0, -0.5, 0}; Box: {200, 1, 200}; RigidBody: {kind: Static, friction: 0} }\n"
    "rock { Position: {15, 2, 0}; Box: {2, 4, 20}; RigidBody: {kind: Static} }\n"
    "sled {\n"
    "  Position: {0, 0, 0}\n"
    "  DynamicTransform\n"
    "  RigidBody: {velocity: {5, 0, 0}}\n"
    "  keel { Position: {0, 0.25, 0}; Box: {12, 0.5, 8} }\n"
    "  room {\n"
    "    Sector\n"
    "    Position: {0, 0.5, 0}\n"
    "    AreaVolume: {shape: [{-6, -4}, {6, -4}, {6, 4}, {-6, 4}], height: 4}\n"
    "    floor { Position: {0, -0.1, 0}; Box: {12, 0.2, 8} }\n"
    "    wall { Position: {5.9, 2, 0}; Box: {0.2, 4, 8} }\n"
    "    crate { Position: {-3, 0.5, 0}; Rotation: {0, 0, 0}; Box: {1, 1, 1}; RigidBody }\n"
    "    ball { Position: {-3, 0.3, 2.5}; Sphere: {radius: 0.3}; RigidBody }\n"
    "  }\n"
    "}\n";

void Sectors_loose_things_rest_as_a_ship_gains_speed(void) {
    ecs_world_t *world = sectors_world(sectors_sled);
    ecs_entity_t sled = ecs_lookup(world, "sled"), ball = ecs_lookup(world, "sled.room.ball");
    ecs_delete(world, ecs_lookup(world, "rock"));
    sectors_frames(world, 60);
    test_bool(b3Body_IsAwake(ecs_get(world, ball, PhysicsBody)->id), false);

    /* A thrust of 0.5 m/s2 is no hit */
    double x = ecs_get(world, ball, Position)->x;
    for (int32_t i = 0; i < 120; i ++) {
        b3BodyId body = ecs_get(world, sled, PhysicsBody)->id;
        b3Vec3 v = b3Body_GetLinearVelocity(body);
        b3Body_SetLinearVelocity(body, (b3Vec3){ v.x + 0.5f / 60, v.y, v.z });
        sectors_frames(world, 1);
    }

    test_assert(ecs_get(world, sled, RigidBody)->velocity[0] > 5.9f);
    test_assert(fabs(ecs_get(world, ball, Position)->x - x) < 0.01);

    ecs_fini(world);
}

void Sectors_loose_things_feel_a_hit(void) {
    ecs_world_t *world = sectors_world(sectors_sled);
    ecs_entity_t sled = ecs_lookup(world, "sled"), crate = ecs_lookup(world, "sled.room.crate");
    float fastest = 0;
    sectors_frames(world, 60);
    test_assert(fabs(ecs_get(world, crate, Position)->x + 3) < 0.02);
    test_assert(ecs_get(world, sled, Position)->x > 4);
    for (int32_t i = 0; i < 120; i ++) {
        double x = ecs_get(world, crate, Position)->x;
        sectors_frames(world, 1);
        fastest = fmaxf(fastest, (float)(ecs_get(world, crate, Position)->x - x) * 60);
    }

    /* The sled stopped at the rock and the crate slid on, no faster than the sled was */
    test_assert(fabsf(ecs_get(world, sled, RigidBody)->velocity[0]) < 0.5f);
    test_assert(fastest > 1 && fastest < 5);
    test_assert(ecs_get(world, crate, Position)->x > -2);
    test_assert(ecs_get(world, crate, Position)->x < 5.5);

    ecs_fini(world);
}

/** A body that floats free, with a shaft that may be a room, a car that a script moves in it, and a
 * walker close to all its walls */
static const char *sectors_raft =
    "raft {\n"
    "  Position: {0, 0, 0}\n"
    "  DynamicTransform\n"
    "  RigidBody\n"
    "  keel { Position: {0, -2, 0}; Box: {8, 1, 8} }\n"
    "  shaft { car {\n"
    "    Position: {0, 0, 0}\n"
    "    DynamicTransform\n"
    "    RigidBody: {kind: Kinematic}\n"
    "    deck { Position: {0, -0.5, 0}; Box: {2, 1, 2} }\n"
    "    front { Position: {0, 1.5, -0.42}; Box: {2, 3, 0.2} }\n"
    "    back { Position: {0, 1.5, 0.42}; Box: {2, 3, 0.2} }\n"
    "    port { Position: {-0.42, 1.5, 0}; Box: {0.2, 3, 2} }\n"
    "    starboard { Position: {0.42, 1.5, 0}; Box: {0.2, 3, 2} }\n"
    "  } }\n"
    "}\n"
    "walker { Position: {0, 1.7, 0}; PortalActor\n"
    "  box.controllers.FirstPersonController: {physics: true, ground: -100} }\n";

/** Throw the raft, whose car stands and then rises, and test that the walker keeps its place in it.
 *
 * @param room The script of the room that the shaft is, empty for none
 */
static void sectors_lift(
    const char *room)
{
    ecs_world_t *world = sectors_world(sectors_raft);
    ecs_entity_t car = ecs_lookup(world, "raft.shaft.car");
    test_int(ecs_script_run(world, "room", room, NULL), 0);
    dvec3 before, after;
    ecs_singleton_ensure(world, PhysicsWorld)->gravity[1] = 0;
    ecs_singleton_modified(world, PhysicsWorld);
    sectors_frames(world, 10);
    sectors_feet_in(world, "raft.shaft.car", before);
    ecs_set(world, ecs_lookup(world, "raft"), RigidBody, {
        .density = 1000,
        .velocity = { 6, 0, 0 }, .angular_velocity = { 0, 0.5f, 0 }
    });

    for (int32_t i = 0; i < 120; i ++) {
        ecs_set(world, car, Position, { 0, i < 60 ? 0 : 0.02 * (i - 60), 0 });
        sectors_frames(world, 1);
        sectors_feet_in(world, "raft.shaft.car", after);
        test_assert(fabs(after[0] - before[0]) < 0.005 && fabs(after[2] - before[2]) < 0.005);
    }

    test_assert(ecs_get(world, ecs_lookup(world, "walker"), FirstPersonController)->carrier == car);
    test_assert(ecs_get(world, ecs_lookup(world, "raft"), Position)->x > 10);
    ecs_fini(world);
}

void Sectors_walker_keeps_place_in_a_lift(void) {
    sectors_lift("");
}

void Sectors_walker_keeps_place_in_a_lift_room(void) {
    sectors_lift("using box.transform\nusing box.view\n"
        "raft { shaft { Sector; Position: {0, 0, 0}\n"
        "  AreaVolume: {shape: [{-3, -3}, {3, -3}, {3, 3}, {-3, 3}], height: 9} } }\n"
        "walker { (InSector, raft.shaft) }\n");
}

/** A room with an opening that has a sensor, another room at the same place, and an actor */
static const char *sectors_sensor =
    "house {\n"
    "  Position: {0, 0, 0}\n"
    "  room {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4}\n"
    "    Position: {0, 0, 0}\n"
    "  }\n"
    "  opening {\n"
    "    Position: {5, 1.5, 0}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 3}, normal: {1, 0, 0}}\n"
    "    PortalSensor: {radius: 2}\n"
    "  }\n"
    "}\n"
    "other {\n"
    "  Sector\n"
    "  SectorApart\n"
    "  Position: {0, 0, 0}\n"
    "  AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4}\n"
    "}\n"
    "actor { Position: {4, 1.5, 0}; PortalActor }\n";

/** Put the actor somewhere and test whether the sensor notices it.
 *
 * @param world The world
 * @param x Its X
 * @param room Name of the sector it is in, NULL for the outdoors
 * @param near Whether the sensor should notice it
 */
static void sectors_sensed(
    ecs_world_t *world,
    double x,
    const char *room,
    bool near)
{
    ecs_entity_t actor = ecs_lookup(world, "actor");
    ecs_remove_pair(world, actor, InSector, EcsWildcard);
    ecs_set(world, actor, Position, { x, 1.5, 0 });
    if (room) {
        ecs_add_pair(world, actor, InSector, ecs_lookup(world, room));
    }

    sectors_frames(world, 3);
    test_bool(ecs_get(world, ecs_lookup(world, "house.opening"), PortalSensor)->near, near);
}

void Sectors_sensor_notices_its_sides(void) {
    ecs_world_t *world = sectors_world(sectors_sensor);

    sectors_sensed(world, 0, "house.room", false);
    sectors_sensed(world, 4, "house.room", true);
    sectors_sensed(world, 4, "other", false);
    sectors_sensed(world, 6, NULL, true);
    sectors_sensed(world, 8, NULL, false);
    sectors_sensed(world, 4, "house.room", true);

    /* A thing passes portals as an actor does, but holds no door open */
    ecs_set(world, ecs_lookup(world, "actor"), RigidBody, { .kind = RigidBodyNone });
    sectors_frames(world, 3);
    test_bool(ecs_get(world, ecs_lookup(world, "house.opening"), PortalSensor)->near, false);
    ecs_remove(world, ecs_lookup(world, "actor"), RigidBody);
    sectors_frames(world, 3);
    test_bool(ecs_get(world, ecs_lookup(world, "house.opening"), PortalSensor)->near, true);

    ecs_enable(world, ecs_lookup(world, "actor"), false);
    sectors_frames(world, 3);
    test_bool(ecs_get(world, ecs_lookup(world, "house.opening"), PortalSensor)->near, false);

    ecs_fini(world);
}

void Sectors_sensor_is_not_solid(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t walker = ecs_lookup(world, "walker");
    ecs_entity_t e = ecs_insert(world, ecs_value(Position, { 40, 1, -1 }));

    ecs_add_pair(world, e, InSector, ecs_lookup(world, "ship.cabin"));
    ecs_set(world, e, PortalSensor, { .radius = 0.5f });
    sectors_frames(world, 30);
    box_input_key(world, KeyW, true);
    sectors_frames(world, 60);
    test_bool(ecs_get(world, e, PortalSensor)->near, false);
    test_assert(ecs_get(world, walker, Position)->z < -1.9);

    ecs_fini(world);
}

/** A body with a hollow deck of triangles on a convex keel, and a platform that moves in it */
static const char *sectors_barge =
    "using box.controllers\n"
    "side { Path2D: {start: {-4, -4}, closed: true, segments: [{kind: Line, end: {4, -4}},\n"
    "  {kind: Line, end: {4, 4}}, {kind: Line, end: {-4, 4}}]}; Profile2D: {outer: side} }\n"
    "ground { Position: {0, -0.5, 0}; Box: {200, 1, 200}; RigidBody: {kind: Static} }\n"
    "barge {\n"
    "  Position: {0, 0, 0}\n"
    "  RigidBody: {velocity: {3, 0, 0}, friction: 0}\n"
    "  keel { Position: {0, 0.5, 0}; Box: {8, 1, 8} }\n"
    "  deck { Position: {0, 2, 0}; TriangleCollider\n"
    "    ProfileExtrusion: {profile: side, depth: 2, cap_end: true} }\n"
    "  platform { Position: {0, 0.9, 0}; Box: {2, 0.4, 2}; RigidBody: {kind: Kinematic} }\n"
    "}\n"
    "crate { Position: {0, 1.7, 0}; Box: {1, 1, 1}; RigidBody: {velocity: {3, 0, 0}} }\n"
    "cup { Position: {3, 3.3, 3}; Box: {0.5, 0.5, 0.5}; RigidBody: {velocity: {3, 0, 0}} }\n";

void Sectors_hollow_body_carries(void) {
    ecs_world_t *world = sectors_world(sectors_barge);
    sectors_frames(world, 180);

    /* The platform in the keel neither holds the barge nor throws it, and lifts the crate under
     * the deck; the cup stands on the deck */
    double x = ecs_get(world, ecs_lookup(world, "barge"), Position)->x;
    test_assert(x > 7 && x < 10);
    test_assert(fabs(sectors_height(world, "barge")) < 0.05);
    test_assert(fabs(sectors_height(world, "crate") - 1.6) < 0.05);
    test_assert(fabs(ecs_get(world, ecs_lookup(world, "crate"), Position)->x - x) < 1.2);
    test_assert(fabs(ecs_get(world, ecs_lookup(world, "cup"), Position)->x - x - 3) < 0.2);
    test_assert(fabs(sectors_height(world, "cup") - 3.25) < 0.05);

    ecs_fini(world);
}

/** A body with a keel and two decks of triangles, one of them mirrored, each under a ball */
static const char *sectors_decks =
    "using box.controllers\n"
    "side { Path2D: {start: {-1, -2}, closed: true, segments: [{kind: Line, end: {2, -2}},\n"
    "  {kind: Line, end: {2, 2}}, {kind: Line, end: {-1, 2}}]}; Profile2D: {outer: side} }\n"
    "ground { Position: {0, -0.5, 0}; Box: {200, 1, 200}; RigidBody: {kind: Static} }\n"
    "barge {\n"
    "  Position: {0, 0, 0}\n"
    "  RigidBody\n"
    "  keel { Position: {0, 0.5, 0}; Box: {8, 1, 4} }\n"
    "  port { Position: {-5, 2, 0}; TriangleCollider\n"
    "    ProfileExtrusion: {profile: side, depth: 2, cap_end: true} }\n"
    "  starboard { Position: {5, 2, 0}; Scale: {-1, 1, 1}; TriangleCollider\n"
    "    ProfileExtrusion: {profile: side, depth: 2, cap_end: true} }\n"
    "}\n"
    "left { Position: {-4, 4, 0}; Sphere: {radius: 0.25}; RigidBody }\n"
    "right { Position: {4, 4, 0}; Sphere: {radius: 0.25}; RigidBody }\n";

void Sectors_triangles_of_a_body_are_one_shape(void) {
    ecs_world_t *world = sectors_world(sectors_decks);
    sectors_frames(world, 120);

    /* What each shape of a moving body costs in a step does not grow with its triangles */
    const PhysicsBody *body = ecs_get(world, ecs_lookup(world, "barge"), PhysicsBody);
    test_int(b3Body_GetShapeCount(body->id), 2);
    test_assert(fabs(sectors_height(world, "left") - 3.25) < 0.05);
    test_assert(fabs(sectors_height(world, "right") - 3.25) < 0.05);

    ecs_fini(world);
}

/** A round of a door that a script moves: a square with a square hole in it */
static const char *sectors_ring =
    "outer { Path2D: {start: {-4, -4}, closed: true, segments: [{kind: Line, end: {4, -4}},\n"
    "  {kind: Line, end: {4, 4}}, {kind: Line, end: {-4, 4}}]} }\n"
    "bore { Path2D: {start: {-1, -1}, closed: true, segments: [{kind: Line, end: {1, -1}},\n"
    "  {kind: Line, end: {1, 1}}, {kind: Line, end: {-1, 1}}]} }\n"
    "side { Profile2D: {outer: outer, holes: [bore]} }\n"
    "ground { Position: {0, -0.5, 0}; Box: {200, 1, 200}; RigidBody: {kind: Static} }\n"
    "ring { Position: {0, 2, 0}; RigidBody: {kind: Kinematic}\n"
    "  ProfileExtrusion: {profile: side, depth: 0.2, cap_start: true, cap_end: true} }\n"
    "through { Position: {0, 4, 0}; Sphere: {radius: 0.5}; RigidBody }\n"
    "caught { Position: {2.5, 4, 0}; Box: {0.5, 0.5, 0.5}; RigidBody }\n";

void Sectors_kinematic_keeps_hole(void) {
    ecs_world_t *world = sectors_world(sectors_ring);
    sectors_frames(world, 180);
    test_assert(fabs(sectors_height(world, "through") - 0.5) < 0.05);
    test_assert(fabs(sectors_height(world, "caught") - 2.35) < 0.15);

    ecs_fini(world);
}

void Sectors_thrown_out_of_a_ship(void) {
    ecs_world_t *world = sectors_world(sectors_ship);
    ecs_entity_t ship = ecs_lookup(world, "ship"), cabin = ecs_lookup(world, "ship.cabin");
    ecs_set(world, ship, Rotation, { 0, GLM_PI_2f, 0 });
    sectors_frames(world, 5);
    ecs_entity_t e = ecs_insert(world, ecs_value(Position, { 40, 2, 0 }),
        ecs_value(Sphere, { .radius = 0.2f }), ecs_value(RigidBody, { .velocity = { 6, 3, 0 } }));
    ecs_add(world, e, PortalActor);
    ecs_add_pair(world, e, InSector, cabin);

    /* The velocity is that in the world in the room of a ship that is turned, and stays as it
     * leaves the room */
    sectors_frames(world, 6);
    const Position *p = ecs_get(world, e, Position);
    test_assert(fabs(p->x - 40.6) < 0.05 && fabs(p->z) < 0.02);
    ecs_remove_pair(world, e, InSector, EcsWildcard);
    sectors_frames(world, 6);
    p = ecs_get(world, e, Position);
    test_assert(fabs(p->x - 41.2) < 0.05 && fabs(p->z) < 0.02);
    test_assert(fabsf(ecs_get(world, e, RigidBody)->velocity[0] - 6) < 0.05f);

    ecs_fini(world);
}

/** The sea over a room below it, a lid that floats and one in the room */
static const char *sectors_sea =
    "using box.material\n"
    "cellar { Sector; Position: {0, -12, 0}; RigidBody: {kind: Static}\n"
    "  AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 4}\n"
    "  floor { Position: {0, -0.5, 0}; Box: {10, 1, 10} } }\n"
    "sea { Position: {0, 0, 0}; Rotation: {-1.5708, 0, 0}; Quad: {100, 100}; Water: {} }\n"
    "afloat { Position: {0, 3, 0}; Box: {1, 0.5, 1}; RigidBody: {density: 500}\n"
    "  Buoyancy: {size: {1, 0.5, 1}, drag: {1, 1, 1}, find: true} }\n"
    "stowed { (InSector, cellar); Position: {0, -10, 0}; Box: {1, 0.5, 1}\n"
    "  RigidBody: {density: 500}\n"
    "  Buoyancy: {size: {1, 0.5, 1}, drag: {1, 1, 1}, find: true} }\n";

void Sectors_floats_in_water_found(void) {
    ecs_world_t *world = sectors_world(sectors_sea);

    /* Half as dense as water it lies half in it; the sea does not reach into the room */
    sectors_frames(world, 600);
    test_assert(fabs(sectors_height(world, "afloat")) < 0.05);
    test_assert(fabs(sectors_height(world, "stowed") + 11.75) < 0.02);

    ecs_fini(world);
}
