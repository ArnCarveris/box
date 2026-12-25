/**
 * @file SectorWalk.c
 * @brief A walker collides only with what its sector owns: in a Sector it passes through the
 * shapes the outdoors owns, outdoors through the shapes a sector owns, and on either side of a
 * portal it stands on what the portal owns.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Two rooms side by side, west x -4..0 and east 0..4, joined by a door at x 0 */
#define AW_ROOMS \
    "using box.transform\n" \
    "using box.geometry\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.material\n" \
    "west { Sector; AreaVolume: {shape: [{-4, -4}, {0, -4}, {0, 4}, {-4, 4}], height: 3} }\n" \
    "east { Sector; AreaVolume: {shape: [{0, -4}, {4, -4}, {4, 4}, {0, 4}], height: 3} }\n" \
    "door { Position: {0, 1.2, 0}; Portal; AreaRect: {size: {1.8, 2.4}, normal: {1, 0, 0}} }\n"

/** Run a script and frames of 0.1 s.
 *
 * @param world The world
 * @param script The script
 */
static void aw_load(
    ecs_world_t *world,
    const char *script)
{
    test_int(ecs_script_run(world, NULL, script, NULL), 0);
    ecs_progress(world, 0.1f);
}

/** Create a first person controller with its eye at a point.
 *
 * @param world The world
 * @param x X
 * @param y Height of the eye
 * @param z Z
 * @return The controlled entity
 */
static ecs_entity_t aw_walker(
    ecs_world_t *world,
    float x,
    float y,
    float z)
{
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { x, y, z });
    ecs_add(world, fp, FirstPersonController);

    return fp;
}

/** Run frames of 0.1 s and get the height of the eye of a walker.
 *
 * @param world The world
 * @param fp The walker
 * @param frames Number of frames
 * @return The height of its eye
 */
static float aw_settle(
    ecs_world_t *world,
    ecs_entity_t fp,
    int32_t frames)
{
    int32_t i;

    for (i = 0; i < frames; i ++) {
        ecs_progress(world, 0.1f);
    }

    return ecs_get(world, fp, Position)->y;
}

void SectorWalk_outdoor_box_ignored_inside(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_ROOMS
        "crate { Position: {-2, 0.5, 0}; Box: {2, 1, 2} }\n");
    ecs_entity_t fp = aw_walker(world, -2, 4, 0);

    /* The crate is outdoors, the walker in the west room falls through it to the ground */
    test_assert(fabsf(aw_settle(world, fp, 30) - 1.7f) < 0.05f);

    ecs_fini(world);
}

void SectorWalk_sector_box_ignored_outside(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_ROOMS
        "crate { Position: {-10, 0.5, 0}; Box: {2, 1, 2}; (InSector, west) }\n");
    ecs_entity_t fp = aw_walker(world, -10, 4, 0);

    /* The west room owns the crate, the walker outdoors falls through it to the ground */
    test_assert(fabsf(aw_settle(world, fp, 30) - 1.7f) < 0.05f);

    ecs_fini(world);
}

void SectorWalk_sector_box_blocks_inside(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_ROOMS
        "crate { Position: {-2, 0.5, 0}; Box: {2, 1, 2}; (InSector, west) }\n");
    ecs_entity_t fp = aw_walker(world, -2, 4, 0);

    /* The walker in the west room lands on the crate of its room */
    test_assert(fabsf(aw_settle(world, fp, 30) - 2.7f) < 0.05f);

    ecs_fini(world);
}

void SectorWalk_portal_box_blocks_both_sides(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_ROOMS
        "west_step { Position: {-2, 0.5, 0}; Box: {2, 1, 2}; (InSector, door) }\n"
        "east_step { Position: {2, 0.5, 0}; Box: {2, 1, 2}; (InSector, door) }\n");
    ecs_entity_t west = aw_walker(world, -2, 4, 0);
    ecs_entity_t east = aw_walker(world, 2, 4, 0);

    /* The door owns both steps, which belong to both rooms */
    aw_settle(world, west, 30);
    test_assert(fabsf(ecs_get(world, west, Position)->y - 2.7f) < 0.05f);
    test_assert(fabsf(ecs_get(world, east, Position)->y - 2.7f) < 0.05f);

    ecs_fini(world);
}

void SectorWalk_changes_room(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_ROOMS
        "west_crate { Position: {-2, 0.5, 0}; Box: {2, 1, 2}; (InSector, west) }\n"
        "east_crate { Position: {2, 0.5, 0}; Box: {2, 1, 2}; (InSector, east) }\n");
    ecs_entity_t fp = aw_walker(world, -2, 4, 0);
    test_assert(fabsf(aw_settle(world, fp, 30) - 2.7f) < 0.05f);

    /* Moved into the east room it stands on the crate of that room */
    ecs_set(world, fp, Position, { 2, 4, 0 });
    test_assert(fabsf(aw_settle(world, fp, 30) - 2.7f) < 0.05f);

    ecs_fini(world);
}

/** Water up to y 2 in the west room, whose ceiling is over it, owned by the outdoors */
#define AW_WATER \
    AW_ROOMS \
    "ceiling { Position: {-2, 2.95, 0}; Box: {4, 0.1, 8}; (InSector, west) }\n" \
    "water { Position: {-2, 2, 0}; Rotation: {-1.5708, 0, 0}; Quad: {4, 8}; Water: {} }\n"

void SectorWalk_swims_under_a_ceiling(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_WATER "water { (InSector, west) }\n");
    ecs_entity_t fp = aw_walker(world, -2, 1.7f, 0);

    /* The room owns the water, so its ceiling does not keep the walker dry */
    float eye = aw_settle(world, fp, 30);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->swimming, true);
    test_assert(fabsf(eye - (2 - c->swim_depth + c->eye)) < 0.05f);

    ecs_fini(world);
}

void SectorWalk_sea_over_a_room_dry(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    aw_load(world, AW_WATER);
    ecs_entity_t fp = aw_walker(world, -2, 1.7f, 0);

    /* The outdoors owns the water: the walker in the room stays on its floor */
    test_assert(fabsf(aw_settle(world, fp, 30) - 1.7f) < 0.05f);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, false);

    ecs_fini(world);
}
