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
