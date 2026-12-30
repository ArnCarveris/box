/**
 * @file Sectors.c
 * @brief Rigid bodies in sectors: rooms that overlap do not collide with each other.
 */

#include <box.h>
#include <bake_test.h>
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
        "using box.transform\nusing box.geometry\nusing box.view\nusing box.physics\n%s", script);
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
