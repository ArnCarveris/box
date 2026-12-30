/**
 * @file PortalTopology.c
 * @brief Tests of the explicit topology of the index: portal sides by name, the sector an actor
 * carries, the tree that finds the sector of a point and owner codes that stay.
 *
 * Seen from above, x to the right and z up: rooms a and b share one outline at one position and
 * the gate between them stands in the middle, its normal along +x, a in front of it and b
 * behind. The far room stands on its own.
 *
 *   z 10 +---------+          +---------+
 *        | a and b |          |   far   |
 *        |   gate  |          |         |
 *   z  0 +---------+          +---------+
 *       x -5   0   5        x 100      110
 */

#include "portal_test.h"

/** The rooms of the tests */
static const char *topology_test_rooms =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "twin {\n"
    "  a { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  b { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  far { Sector; AreaVolume: {shape: [{100, 0}, {110, 0}, {110, 10}, {100, 10}], height: 3} }\n"
    "  gate {\n"
    "    Position: {0, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "  }\n"
    "}\n";

/** Create a world with the rooms, the gate leading from a to b, and run a frame.
 *
 * @return The world
 */
static ecs_world_t* topology_test_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "topology", topology_test_rooms, NULL), 0);

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    PortalSides *portal = ecs_ensure(world, gate, PortalSides);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, PortalSides);
    ecs_progress(world, 0.1f);

    return world;
}

/** Move an actor and run two frames, so its world transform followed whatever the order of the
 * systems.
 *
 * @param world The world
 * @param actor The actor
 * @param x Position x
 * @param z Position z
 * @return Path of the sector the actor carries, "" for the outdoors; freed by the caller
 */
static char* topology_test_walk(
    ecs_world_t *world,
    ecs_entity_t actor,
    float x,
    float z)
{
    ecs_set(world, actor, Position, {x, 1.5f, z});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);

    ecs_entity_t sector = ecs_get_target(world, actor, InSector, 0);

    return sector ? ecs_get_path(world, sector) : ecs_os_strdup("");
}

/** Check the sector an actor carries after it moved.
 *
 * @param world The world
 * @param actor The actor
 * @param x Position x
 * @param z Position z
 * @param expect Path of the sector
 */
static void topology_test_step(
    ecs_world_t *world,
    ecs_entity_t actor,
    float x,
    float z,
    const char *expect)
{
    char *path = topology_test_walk(world, actor, x, z);

    test_str(path, expect);
    ecs_os_free(path);
}

void PortalTopology_coincident_sides(void) {
    ecs_world_t *world = topology_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    int32_t a = portal_test_sector(world, "twin.a");
    int32_t b = portal_test_sector(world, "twin.b");
    int32_t gate = box_portal_index_portal(index, ecs_lookup(world, "twin.gate"));

    test_assert(a > 0);
    test_assert(b > 0);
    test_assert(a != b);
    test_assert(gate >= 0);

    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, gate);
    test_int(p->front, a);
    test_int(p->back, b);

    ecs_fini(world);
}

void PortalTopology_walker_stays_until_crossing(void) {
    ecs_world_t *world = topology_test_world();
    ecs_entity_t actor = ecs_new(world);

    ecs_add(world, actor, PortalActor);

    // Appears where both rooms hold it: the lowest slot, a
    topology_test_step(world, actor, -2, 5, "twin.a");
    topology_test_step(world, actor, -1, 5, "twin.a");

    // Passes the gate from the front: into b, which holds the same position
    topology_test_step(world, actor, 2, 5, "twin.b");
    topology_test_step(world, actor, 3, 5, "twin.b");

    // Passes the plane of the gate beside the opening: stays in b
    topology_test_step(world, actor, 2, 9, "twin.b");
    topology_test_step(world, actor, -2, 9, "twin.b");

    // Passes the gate from its back side while in b, the wrong way for b: stays in b
    topology_test_step(world, actor, -2, 5, "twin.b");
    topology_test_step(world, actor, 2, 5, "twin.b");

    // Back through the gate the right way: into a
    topology_test_step(world, actor, -2, 5, "twin.a");

    // A teleport out of a: looked up
    topology_test_step(world, actor, 105, 5, "twin.far");
    topology_test_step(world, actor, 50, 5, "");

    ecs_fini(world);
}

void PortalTopology_sector_at_tree(void) {
    ecs_world_t *world = topology_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    int32_t a = portal_test_sector(world, "twin.a");
    int32_t b = portal_test_sector(world, "twin.b");
    int32_t far = portal_test_sector(world, "twin.far");
    box_portal_camera_t camera;
    box_portal_vis_t vis;

    test_int(index->sector->tree.leaves, ecs_vec_count(&index->sector->boxes));
    test_int(ecs_vec_count(&index->sector->carried), 0);
    test_int(box_sector_index_at(index->sector, 0, (vec3){105, 1, 5}), far);
    test_int(box_sector_index_at(index->sector, 0, (vec3){0, 1, 5}), a < b ? a : b);
    test_int(box_sector_index_at(index->sector, 0, (vec3){50, 1, 5}), 0);
    test_int(box_sector_index_at(index->sector, 0, (vec3){0, 4, 5}), 0);
    test_int(box_sector_index_kept(index->sector, 0, (vec3){0, 1, 5}, b), b);
    test_int(box_sector_index_kept(index->sector, 0, (vec3){105, 1, 5}, b), far);

    // A camera that carries b starts its traversal in b
    box_portal_vis_init(&vis);
    portal_test_camera(&camera, -2, 1.5f, 5, 0);
    camera.sector = b;
    box_portal_traverse(index, 0, &camera, &vis);
    test_int(vis.root, b);
    box_portal_vis_fini(&vis);

    ecs_fini(world);
}

void PortalTopology_codes_stay(void) {
    ecs_world_t *world = topology_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    uint32_t code_a = box_sector_owner_code(index->sector, a);
    uint32_t code_b = box_sector_owner_code(index->sector, b);
    uint32_t code_far = box_sector_owner_code(index->sector, far);

    test_assert(code_a > BOX_SECTOR_OWNER_OUTDOORS);
    test_assert(code_b > BOX_SECTOR_OWNER_OUTDOORS);
    test_assert(code_far > BOX_SECTOR_OWNER_OUTDOORS);

    ecs_delete(world, ecs_lookup(world, "twin.gate"));
    ecs_delete(world, a);
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);

    test_int(box_sector_owner_code(index->sector, b), code_b);
    test_int(box_sector_owner_code(index->sector, far), code_far);
    test_int(box_sector_index_at(index->sector, 0, (vec3){0, 1, 5}), (int32_t)code_b - 1);
    test_bool(box_sector_index_has(index->sector, 0), true);

    // A new sector takes the slot a left
    test_int(ecs_script_run(world, "topology_c",
        "using box.view\n"
        "using box.portal\n"
        "twin {\n"
        "  c {\n"
        "    Sector\n"
        "    AreaVolume: {shape: [{200, 0}, {210, 0}, {210, 10}, {200, 10}], height: 3}\n"
        "  }\n"
        "}\n",
        NULL), 0);
    ecs_entity_t c = ecs_lookup(world, "twin.c");
    test_assert(c != 0);
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);

    test_int(box_sector_owner_code(index->sector, c), code_a);
    test_int(box_sector_owner_code(index->sector, b), code_b);
    test_int(box_sector_owner_code(index->sector, far), code_far);

    ecs_fini(world);
}

/** Sectors a mirror or a probe may show together: twins, a closet in a hall, and two apart rooms */
static const char *topology_places =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "a { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "b { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "past_b { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "beside { Sector; AreaVolume: {shape: [{10, 0}, {20, 0}, {20, 10}, {10, 10}], height: 3} }\n"
    "hall { Sector; AreaVolume: {shape: [{30, 0}, {50, 0}, {50, 20}, {30, 20}], height: 3} }\n"
    "closet { Sector; AreaVolume: {shape: [{30, 0}, {33, 0}, {33, 3}, {30, 3}], height: 3} }\n"
    "ship { Sector; SectorApart\n"
    "  AreaVolume: {shape: [{60, 0}, {70, 0}, {70, 10}, {60, 10}], height: 3} }\n"
    "hold { Sector; SectorApart\n"
    "  AreaVolume: {shape: [{70, 0}, {80, 0}, {80, 10}, {70, 10}], height: 3} }\n"
    "twins { Position: {5, 1, 5}; Portal; AreaRect: {size: {2, 2}, normal: {1, 0, 0}} }\n"
    "door { Position: {33, 1, 1.5}; Portal; AreaRect: {size: {2, 2}, normal: {1, 0, 0}} }\n"
    "bulkhead { Position: {70, 1, 5}; Portal; AreaRect: {size: {2, 2}, normal: {1, 0, 0}} }\n";

/** Give a portal of the places its sides.
 *
 * @param world The world
 * @param portal Name of the portal
 * @param front Name of the sector in front of it
 * @param back Name of the sector behind it
 */
static void topology_places_join(
    ecs_world_t *world,
    const char *portal,
    const char *front,
    const char *back)
{
    ecs_set(world, ecs_lookup(world, portal), PortalSides, {
        .front = ecs_lookup(world, front), .back = ecs_lookup(world, back)});
}

/** Check which sectors the place of a sector holds.
 *
 * @param world The world
 * @param sector Name of the sector, NULL for the outdoors
 * @param held Names of the sectors it holds, NULL terminated
 */
static void topology_places_hold(
    ecs_world_t *world,
    const char *sector,
    const char **held)
{
    const box_portal_index_t *index = box_portal_index(world);
    int32_t i, holds = 0, count = ecs_vec_count(&index->sector->sectors);
    bool *flags = ecs_os_calloc_n(bool, count);
    uint32_t key = box_portal_place(index, 0, sector ? portal_test_sector(world, sector) : 0,
        flags);

    for (i = 0; held[i]; i ++) {
        test_assert(flags[portal_test_sector(world, held[i])]);
    }

    for (count --; count > 0; count --) {
        holds += flags[count] ? 1 : 0;
    }

    test_int(holds, i);
    test_assert(key != 0);
    ecs_os_free(flags);
}

void PortalTopology_place_holds_one_of_twins(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "places", topology_places, NULL), 0);
    topology_places_join(world, "twins", "a", "b");
    topology_places_join(world, "door", "hall", "closet");
    topology_places_join(world, "bulkhead", "ship", "hold");
    ecs_progress(world, 0.1f);

    // Of the three at one position each holds itself; the outdoors holds the first
    const char *of_a[] = { "a", "beside", "hall", "closet", NULL };
    const char *of_b[] = { "b", "beside", "hall", "closet", NULL };
    const char *of_past[] = { "past_b", "beside", "hall", "closet", NULL };
    topology_places_hold(world, NULL, of_a);
    topology_places_hold(world, "a", of_a);
    topology_places_hold(world, "b", of_b);
    topology_places_hold(world, "past_b", of_past);

    // The closet lies in the hall behind a door: both show from either
    topology_places_hold(world, "hall", of_a);
    topology_places_hold(world, "closet", of_a);

    // Apart sectors hold what their portals lead to
    const char *of_ship[] = { "ship", "hold", NULL };
    topology_places_hold(world, "ship", of_ship);
    topology_places_hold(world, "hold", of_ship);

    ecs_fini(world);
}

/** Three rooms in a row and one alone, with the doors ab at x = 10 and bc at x = 20 between them */
static const char *topology_row =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "a { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "b { Sector; AreaVolume: {shape: [{10, 0}, {20, 0}, {20, 10}, {10, 10}], height: 3} }\n"
    "c { Sector; AreaVolume: {shape: [{20, 0}, {30, 0}, {30, 10}, {20, 10}], height: 3} }\n"
    "alone { Sector; AreaVolume: {shape: [{0, 20}, {10, 20}, {10, 30}, {0, 30}], height: 3} }\n"
    "ab {\n"
    "  Position: {10, 1, 5}; Portal; AreaRect: {size: {2, 2}, normal: {1, 0, 0}}\n"
    "  PortalCover: {open: 0.5, sound: 0.2}\n"
    "}\n"
    "bc { Position: {20, 1, 5}; Portal; AreaRect: {size: {2, 2}, normal: {1, 0, 0}} }\n";

void PortalTopology_paths_through_portals(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "row", topology_row, NULL), 0);
    ecs_progress(world, 0.1f);

    const box_portal_index_t *index = box_portal_index(world);
    const box_sector_index_t *sectors = index->sector;
    int32_t a = box_sector_index_of(sectors, ecs_lookup(world, "a"));
    int32_t b = box_sector_index_of(sectors, ecs_lookup(world, "b"));
    int32_t c = box_sector_index_of(sectors, ecs_lookup(world, "c"));
    int32_t alone = box_sector_index_of(sectors, ecs_lookup(world, "alone"));
    box_portal_paths_t paths;
    box_portal_heard_t path;
    ecs_vec_init_t(NULL, &paths.steps, box_portal_step_t, 0);
    box_portal_paths_find(index, 0, a, (vec3){ 2, 1, 5 }, &paths);

    /* In its own room it comes from where it is */
    test_bool(box_portal_paths_to(index, &paths, a, (vec3){ 2, 1, 8 }, &path), true);
    test_flt(path.distance, 3);
    test_flt(path.at[2], 8);
    test_flt(path.open, 1);

    /* Two rooms on, from the first door, as long as the way and as open as the most shut door */
    test_bool(box_portal_paths_to(index, &paths, c, (vec3){ 20, 1, 9 }, &path), true);
    test_flt(path.distance, 8 + 10 + 4);
    test_flt(path.at[0], 10);
    test_flt(path.at[2], 5);
    test_flt(path.open, 0.5f);
    test_flt(path.pass, 0.6f);

    /* No door leads to the room alone */
    test_bool(box_portal_paths_to(index, &paths, alone, (vec3){ 5, 1, 25 }, &path), false);

    /* In the opening it comes from where it is, half way there from half way */
    box_portal_paths_find(index, 0, a, (vec3){ 10, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, b, (vec3){ 14, 1, 8 }, &path), true);
    test_flt(path.distance, 5);
    test_flt(path.at[0], 14);
    test_flt(path.at[2], 8);
    box_portal_paths_find(index, 0, a, (vec3){ 9, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, b, (vec3){ 14, 1, 5 }, &path), true);
    test_flt(path.distance, 5);
    test_assert(path.at[0] > 11.5f && path.at[0] < 12.5f);

    ecs_vec_fini_t(NULL, &paths.steps, box_portal_step_t);
    ecs_fini(world);
}

/** Get the way from the room a to the room b of topology_row.
 *
 * @param world The world
 * @return The way
 */
static box_portal_heard_t topology_heard(
    ecs_world_t *world)
{
    const box_portal_index_t *index = box_portal_index(world);
    box_portal_paths_t paths;
    box_portal_heard_t result;
    ecs_vec_init_t(NULL, &paths.steps, box_portal_step_t, 0);
    box_portal_paths_find(index, 0, box_sector_index_of(index->sector, ecs_lookup(world, "a")),
        (vec3){ 2, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths,
        box_sector_index_of(index->sector, ecs_lookup(world, "b")), (vec3){ 14, 1, 5 }, &result),
        true);
    ecs_vec_fini_t(NULL, &paths.steps, box_portal_step_t);

    return result;
}

void PortalTopology_paths_through_a_warp(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "row", topology_row, NULL), 0);
    test_int(ecs_script_run(world, "warp",
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "end { Position: {5, 1, 20}; Portal; AreaRect: {size: {2, 2}, normal: {0, 0, -1}} }\n"
        "start {\n"
        "  Position: {0, 1, 5}; Portal; AreaRect: {size: {2, 2}, normal: {-1, 0, 0}}\n"
        "  PortalLink: {portal: end}\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    const box_portal_index_t *index = box_portal_index(world);
    int32_t a = box_sector_index_of(index->sector, ecs_lookup(world, "a"));
    int32_t alone = box_sector_index_of(index->sector, ecs_lookup(world, "alone"));
    int32_t c = box_sector_index_of(index->sector, ecs_lookup(world, "c"));
    box_portal_paths_t paths;
    box_portal_heard_t path;
    ecs_vec_init_t(NULL, &paths.steps, box_portal_step_t, 0);

    /* From the near end, as far as the way is long, and in the opening from right behind it */
    box_portal_paths_find(index, 0, a, (vec3){ 3, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, alone, (vec3){ 5, 1, 27 }, &path), true);
    test_flt(path.distance, 3 + 7);
    test_flt(path.at[0], 0);
    test_flt(path.at[2], 5);
    test_flt(path.open, 1);
    box_portal_paths_find(index, 0, a, (vec3){ 0, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, alone, (vec3){ 5, 1, 27 }, &path), true);
    test_flt(path.distance, 7);
    test_assert(fabsf(path.at[0] + 7) < 1e-4f);
    test_assert(fabsf(path.at[2] - 5) < 1e-4f);

    /* Back through it and two doors on */
    box_portal_paths_find(index, 0, alone, (vec3){ 5, 1, 24 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, c, (vec3){ 23, 1, 5 }, &path), true);
    test_flt(path.distance, 4 + 23);
    test_flt(path.at[2], 20);

    /* A cover on either end shuts it */
    ecs_set(world, ecs_lookup(world, "end"), PortalCover, { .open = 0 });
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    box_portal_paths_find(index, 0, a, (vec3){ 3, 1, 5 }, &paths);
    test_bool(box_portal_paths_to(index, &paths, alone, (vec3){ 5, 1, 27 }, &path), true);
    test_flt(path.pass, 0);

    ecs_vec_fini_t(NULL, &paths.steps, box_portal_step_t);
    ecs_fini(world);
}

void PortalTopology_paths_round_a_shut_door(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "row", topology_row, NULL), 0);
    test_int(ecs_script_run(world, "round",
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "side { Position: {10, 1, 9}; Portal; AreaRect: {size: {1, 2}, normal: {1, 0, 0}} }\n",
        NULL), 0);
    ecs_entity_t ab = ecs_lookup(world, "ab"), side = ecs_lookup(world, "side");
    float round = sqrtf(8 * 8 + 4 * 4) + sqrtf(4 * 4 + 4 * 4);

    /* Straight through the open door, round it once it is shut */
    ecs_set(world, ab, PortalCover, { .open = 1 });
    ecs_progress(world, 0.1f);
    test_flt(topology_heard(world).distance, 12);
    ecs_set(world, ab, PortalCover, { .open = 0 });
    ecs_progress(world, 0.1f);
    test_flt(topology_heard(world).distance, round);
    test_flt(topology_heard(world).pass, 1);

    /* A pane in the other door shuts that too, and the shorter way is as good again */
    ecs_add(world, side, PortalGlass);
    ecs_progress(world, 0.1f);
    test_flt(topology_heard(world).distance, 12);
    test_flt(topology_heard(world).pass, 0);

    ecs_fini(world);
}

void PortalTopology_outdoors_until_crossing(void) {
    ecs_world_t *world = topology_test_world();
    ecs_entity_t actor = ecs_new(world);
    vec3 beside = { 100.5f, 1.5f, 8 };

    ecs_add(world, actor, PortalActor);
    test_int(ecs_script_run(world, "door",
        "using box.transform\nusing box.view\nusing box.portal\n"
        "door { Position: {100, 1.2, 5}; Portal; "
        "AreaRect: {size: {2, 2.4}, normal: {-1, 0, 0}} }", NULL), 0);

    // Into the volume of the far room past its wall, on in it, out of it and into it again
    topology_test_step(world, actor, 99.5f, 8, "");
    topology_test_step(world, actor, 100.5f, 8, "");
    topology_test_step(world, actor, 101.5f, 8, "");
    test_int(box_portal_sector_standing(world, box_portal_index(world), 0, actor, beside), 0);
    topology_test_step(world, actor, 99.5f, 8, "");
    topology_test_step(world, actor, 100.5f, 8, "");

    // Through its door
    topology_test_step(world, actor, 99.5f, 6.5f, "");
    topology_test_step(world, actor, 99.5f, 5, "");
    topology_test_step(world, actor, 100.5f, 5, "twin.far");

    // Put into it from afar, or in a room that appears round it
    topology_test_step(world, actor, 50, 5, "");
    topology_test_step(world, actor, 105, 5, "twin.far");
    topology_test_step(world, actor, 200.5f, 5, "");
    test_int(ecs_script_run(world, "late",
        "using box.transform\nusing box.view\nusing box.portal\n"
        "late { Sector; AreaVolume: {shape: [{200, 0}, {210, 0}, {210, 10}, {200, 10}], height: 3}\n"
        "  door { Position: {200, 1.2, 5}; Portal; "
        "AreaRect: {size: {2, 2.4}, normal: {-1, 0, 0}} } }", NULL), 0);
    topology_test_step(world, actor, 200.6f, 5, "late");

    ecs_fini(world);
}
