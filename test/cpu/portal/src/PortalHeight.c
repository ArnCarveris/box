/**
 * @file PortalHeight.c
 * @brief Tests of the height a sector without one gets from its walls, with the sectors of
 * test/assets/portal/walls.flecs.
 */

#include "portal_test.h"

/** Create a world with the sectors of test/assets/portal/walls.flecs and run a frame.
 *
 * @return The world
 */
static ecs_world_t* height_test_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/portal/walls.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_progress(world, 0.1f);

    return world;
}

/** Get the height of a sector.
 *
 * @param world The world
 * @param name Path of the sector
 * @return Its height
 */
static float height_test_of(
    ecs_world_t *world,
    const char *name)
{
    ecs_entity_t e = ecs_lookup(world, name);
    test_assert(e != 0);

    const AreaVolume *volume = ecs_get(world, e, AreaVolume);
    test_assert(volume != NULL);

    return volume->height;
}

void PortalHeight_top_of_walls(void) {
    // The highest wall sets the height; the lower wall and the ceiling do not
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.room"), 3.5f);

    ecs_fini(world);
}

void PortalHeight_grouped_walls(void) {
    // Walls in a group of their own, placed by the group, count
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.grouped"), 3);

    ecs_fini(world);
}

void PortalHeight_in_own_sector(void) {
    // The height is in the sector's own frame, above its origin
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.raised"), 2.5f);

    ecs_fini(world);
}

void PortalHeight_turned_wall(void) {
    // A wall turned about y stands upright
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.turned"), 4);

    ecs_fini(world);
}

void PortalHeight_given_height_kept(void) {
    // A sector with a height of its own keeps it
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.given"), 2);

    ecs_fini(world);
}

void PortalHeight_inner_sector_left_out(void) {
    // The walls of a sector among the descendants are its own, not the outer sector's
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.outer"), 3);
    test_flt(height_test_of(world, "walls.outer.inner"), 6);

    ecs_fini(world);
}

void PortalHeight_no_walls(void) {
    // A sector without walls gets no height and is not in the index
    ecs_world_t *world = height_test_world();

    test_flt(height_test_of(world, "walls.bare"), 0);
    test_assert(box_view_sector_at(world, 0, (vec3){120, 1, 0}) == 0);

    ecs_fini(world);
}

void PortalHeight_index_uses_height(void) {
    // The index holds the derived height: a point under the top of the walls is in the sector,
    // one above it is not
    ecs_world_t *world = height_test_world();
    ecs_entity_t room = ecs_lookup(world, "walls.room");
    ecs_entity_t raised = ecs_lookup(world, "walls.raised");

    test_assert(box_view_sector_at(world, 0, (vec3){0, 3.4f, 0}) == room);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 3.6f, 0}) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){40, 12.4f, 0}) == raised);
    test_assert(box_view_sector_at(world, 0, (vec3){40, 12.6f, 0}) == 0);

    ecs_fini(world);
}

void PortalHeight_follows_script_update(void) {
    // A script that raises the walls of a sector gives the sector the new height
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "wall_script" }),
        .code =
            "using box.transform\n"
            "using box.geometry\n"
            "using box.view\n"
            "using box.portal\n"
            "room {\n"
            "  Sector\n"
            "  AreaVolume: {}\n"
            "  floor { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {4, 2} }\n"
            "  wall { Position: {0, 1.5, -1}; Quad: {4, 3} }\n"
            "}\n"
    });

    test_assert(script != 0);
    ecs_progress(world, 0.1f);
    test_flt(height_test_of(world, "room"), 3);

    test_int(ecs_script_update(world, script, 0,
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "using box.portal\n"
        "room {\n"
        "  Sector\n"
        "  AreaVolume: {}\n"
        "  floor { Position: {0, 0.05, 0}; Rotation: {-1.5708, 0, 0}; Quad: {4, 2} }\n"
        "  wall { Position: {0, 2, -1}; Quad: {4, 4} }\n"
        "}\n"), 0);
    ecs_progress(world, 0.1f);
    test_flt(height_test_of(world, "room"), 4);

    ecs_fini(world);
}
