/**
 * @file PortalWarp.c
 * @brief Tests of warps: two portals linked as one doorway (PortalLink), the transform of the
 * pair, actors and bodies that pass it, a far end that is not loaded and an end that moves.
 *
 * Seen from above, x to the right and z up. The gate stands in the north wall of near, its
 * normal +z (out of near); the exit stands in the east wall of far, its normal +x (out of far).
 * Walking north through the gate comes out of the exit walking west. A path at y 0 stands in
 * for a ship that carries the exit in the moving test.
 *
 *   z 10 +--gate---+          +---------+
 *        |  near   |          |   far  exit
 *   z  0 +---------+          +---------+
 *       x 0        10       x 1000    1010
 */

#include "portal_test.h"
#include "light.h"

/** The rooms of the tests; far streams its content and is only loaded when asked */
static const char *warp_test_rooms =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "using box.streaming\n"
    "warping {\n"
    "  prefab FarContent { bench { Position: {1005, 0.5, 5} } }\n"
    "  near { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "  far {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{1000, 0}, {1010, 0}, {1010, 10}, {1000, 10}], height: 3}\n"
    "    StreamingSource: {prefab: FarContent, request: Load}\n"
    "  }\n"
    "  ship {\n"
    "    Position: {1010, 0, 5}\n"
    "    DynamicTransform\n"
    "    exit {\n"
    "      Position: {0, 1.2, 0}\n"
    "      Portal\n"
    "      AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "      PortalSides: {front: far}\n"
    "    }\n"
    "  }\n"
    "  gate {\n"
    "    Position: {5, 1.2, 10}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: near}\n"
    "    PortalLink: {portal: ship.exit}\n"
    "  }\n"
    "}\n";

/** Create a world with the rooms and run frames until far loaded.
 *
 * @return The world
 */
static ecs_world_t* warp_test_world(void)
{
    ecs_world_t *world = ecs_init();
    int32_t i;

    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "warp", warp_test_rooms, NULL), 0);

    for (i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(ecs_get(world, ecs_lookup(world, "warping.far"), StreamingStatus)->state,
        StreamingStateLoaded);
    test_flt(ecs_get(world, ecs_lookup(world, "warping.gate"), StreamingStatus)->progress, 1);

    return world;
}

/** Get the portal of the index of an entity.
 *
 * @param world The world
 * @param path Path of the entity with the Portal
 * @return The portal
 */
static const box_portal_portal_t* warp_test_portal(
    ecs_world_t *world,
    const char *path)
{
    const box_portal_index_t *index = box_portal_index(world);
    int32_t at = box_portal_index_portal(index, ecs_lookup(world, path));

    test_assert(at >= 0);
    return ecs_vec_get_t(&index->portals, box_portal_portal_t, at);
}

/** Get the state of the StreamingStatus of an entity.
 *
 * @param world The world
 * @param path Path of the entity
 * @return The state
 */
static StreamingState warp_test_state(
    ecs_world_t *world,
    const char *path)
{
    return ecs_get(world, ecs_lookup(world, path), StreamingStatus)->state;
}

/** Create an actor that walks north at 2 units per second, its eye at x 5.5, y 1.5, and z.
 *
 * @param world The world
 * @param z Z of the eye
 * @return The actor
 */
static ecs_entity_t warp_test_actor(
    ecs_world_t *world,
    float z)
{
    ecs_entity_t actor = ecs_new(world);

    ecs_add(world, actor, PortalActor);
    ecs_set(world, actor, Position, {5.5, 1.5, z});
    ecs_set(world, actor, Rotation, {0, PORTAL_TEST_NORTH, 0});
    ecs_set(world, actor, Velocity, {0, 0, 2});
    ecs_progress(world, 0.1f);

    return actor;
}

/** Check the sector an actor carries.
 *
 * @param world The world
 * @param actor The actor
 * @param expect Path of the sector
 */
static void warp_test_in(
    ecs_world_t *world,
    ecs_entity_t actor,
    const char *expect)
{
    char *path = ecs_get_path(world, ecs_get_target(world, actor, InSector, 0));

    test_str(path, expect);
    ecs_os_free(path);
}

void PortalWarp_round_trip(void) {
    box_portal_portal_t a = {0}, b = {0};
    box_portal_warp_t there, back;
    double p[3] = { 1e7 + 3.25, 2.5, -1e7 + 0.5 }, q[3], r[3];

    // Ends far out, one facing +z, the other tilted: x 1e7 and z -1e7
    glm_vec3_copy((vec3){1, 0, 0}, a.right);
    glm_vec3_copy((vec3){0, 1, 0}, a.up);
    glm_vec3_copy((vec3){0, 0, 1}, a.normal);
    a.origin[0] = 1e7;
    a.origin[1] = 1.2;
    a.origin[2] = -1e7;
    glm_vec3_copy((vec3){0, 0, -1}, b.right);
    glm_vec3_copy((vec3){0.6f, 0.8f, 0}, b.up);
    glm_vec3_copy((vec3){0.8f, -0.6f, 0}, b.normal);
    b.origin[0] = -3e6;
    b.origin[1] = 40;
    b.origin[2] = 2e7;

    box_portal_warp_make(&a, &b, &there);
    box_portal_warp_make(&b, &a, &back);
    box_portal_warp_point(&there, p, q);
    box_portal_warp_point(&back, q, r);

    test_assert(fabs(r[0] - p[0]) < 1e-6);
    test_assert(fabs(r[1] - p[1]) < 1e-6);
    test_assert(fabs(r[2] - p[2]) < 1e-6);

    // The center of a goes to the center of b, and into a comes out of b
    vec3 in = { 0, 0, 1 }, out;
    box_portal_warp_point(&there, a.origin, q);
    test_assert(fabs(q[0] - b.origin[0]) < 1e-9);
    test_assert(fabs(q[2] - b.origin[2]) < 1e-9);
    box_portal_warp_vector(&there, in, out);
    test_flt(out[0], -0.8f);
    test_flt(out[1], 0.6f);
}

void PortalWarp_link_inferred(void) {
    ecs_world_t *world = warp_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    const box_portal_portal_t *gate = warp_test_portal(world, "warping.gate");
    const box_portal_portal_t *exit = warp_test_portal(world, "warping.ship.exit");
    int32_t near = portal_test_sector(world, "warping.near");
    int32_t far = portal_test_sector(world, "warping.far");

    // Only the gate names its link: the exit links back
    test_int(ecs_get(world, ecs_lookup(world, "warping.ship.exit"), PortalLink)->portal, 0);
    test_int(gate->link, box_portal_index_portal(index, exit->entity));
    test_int(exit->link, box_portal_index_portal(index, gate->entity));

    // Each leads to the front of the other, and no sector lists them
    test_int(gate->front, near);
    test_int(gate->back, far);
    test_int(exit->front, far);
    test_int(exit->back, near);
    test_int(box_portal_sector_links(index, near).count, 0);
    test_int(box_portal_sector_links(index, far).count, 0);

    // A walk along a segment through a warp stays in its sector
    test_int(box_portal_index_sector_walk(index, 0, (vec3){5, 1.5f, 9}, (vec3){5, 1.5f, 11},
        near), near);

    ecs_fini(world);
}

void PortalWarp_actor_crosses(void) {
    ecs_world_t *world = warp_test_world();
    ecs_entity_t actor = warp_test_actor(world, 9.7f);
    const Position *p;
    const Velocity *v;
    int32_t i;

    ecs_set(world, actor, RigidBody, { .kind = RigidBodyNone, .velocity = {0, 1, 2} });
    warp_test_in(world, actor, "warping.near");

    // One frame takes it past the gate: out of the exit, at the turned offset, walking west
    ecs_progress(world, 0.1f);
    p = ecs_get(world, actor, Position);
    v = ecs_get(world, actor, Velocity);
    warp_test_in(world, actor, "warping.far");
    test_assert(p->x > 1009.5 && p->x < 1010);
    test_assert(fabs(p->y - 1.5) < 1e-4);
    test_assert(fabs(p->z - 5.5) < 1e-4);
    test_flt(v->x, -2);
    test_flt(v->z, 0);
    test_flt(ecs_get(world, actor, Rotation)->y, PORTAL_TEST_WEST);
    test_flt(ecs_get(world, actor, RigidBody)->velocity[0], -2);
    test_flt(ecs_get(world, actor, RigidBody)->velocity[1], 1);

    // It walks on into far and is not taken back
    for (i = 0; i < 5; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, actor, Position);
    warp_test_in(world, actor, "warping.far");
    test_assert(p->x > 1008 && p->x < 1009);
    test_assert(fabs(p->z - 5.5) < 1e-4);

    // Turned around, it walks back through the exit and out of the gate, walking south
    ecs_set(world, actor, Velocity, {2, 0, 0});
    for (i = 0; i < 7; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, actor, Position);
    warp_test_in(world, actor, "warping.near");
    test_assert(p->z < 10 && p->z > 9);
    test_assert(fabs(p->x - 5.5) < 1e-4);
    test_flt(ecs_get(world, actor, Velocity)->z, -2);

    ecs_fini(world);
}

void PortalWarp_beside_opening(void) {
    ecs_world_t *world = warp_test_world();
    ecs_entity_t actor = warp_test_actor(world, 9.7f);

    // Past the plane of the gate beside its opening: no warp
    ecs_set(world, actor, Position, {8.5, 1.5, 9.8});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    test_assert(ecs_get(world, actor, Position)->z > 10);
    test_assert(ecs_get(world, actor, Position)->x < 10);

    ecs_fini(world);
}

void PortalWarp_unloaded_shut(void) {
    ecs_world_t *world = warp_test_world();
    ecs_entity_t far = ecs_lookup(world, "warping.far");
    box_portal_vis_t vis;
    int32_t i;

    // Unloaded far: the gate is shut and an actor walks past its plane without a warp
    ecs_ensure(world, far, StreamingSource)->request = StreamingRequestUnload;
    ecs_modified(world, far, StreamingSource);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_int(warp_test_state(world, "warping.far"), StreamingStateUnloaded);
    test_assert(warp_test_portal(world, "warping.gate")->open < BOX_PORTAL_SHUT);
    test_int(warp_test_state(world, "warping.gate"), StreamingStateUnloaded);

    ecs_entity_t actor = warp_test_actor(world, 9.7f);
    ecs_progress(world, 0.1f);
    test_assert(ecs_get(world, actor, Position)->z > 9.9);
    test_assert(ecs_get(world, actor, Position)->x < 10);
    test_assert(ecs_get_target(world, actor, InSector, 0) != far);
    ecs_delete(world, actor);

    // Seen from near facing the gate, far is wanted; seeing it loads it
    ecs_ensure(world, far, StreamingSource)->request = StreamingRequestAuto;
    ecs_modified(world, far, StreamingSource);
    box_portal_vis_init(&vis);
    portal_test_traverse(world, &vis, 5, 1.5f, 5, PORTAL_TEST_NORTH);
    test_int(ecs_vec_count(&vis.wanted), 1);
    test_int(*ecs_vec_first_t(&vis.wanted, int32_t), portal_test_sector(world, "warping.far"));
    portal_test_traverse(world, &vis, 5, 1.5f, 5, PORTAL_TEST_SOUTH);
    test_int(ecs_vec_count(&vis.wanted), 0);

    portal_test_traverse(world, &vis, 5, 1.5f, 5, PORTAL_TEST_NORTH);
    box_portal_index_seen(box_portal_index(world), &vis);
    ecs_progress(world, 0.1f);
    test_assert(warp_test_state(world, "warping.far") != StreamingStateUnloaded);
    for (i = 0; i < 10; i ++) {
        box_portal_index_seen(box_portal_index(world), &vis);
        ecs_progress(world, 0.1f);
    }

    test_int(warp_test_state(world, "warping.far"), StreamingStateLoaded);
    test_assert(warp_test_portal(world, "warping.gate")->open > BOX_PORTAL_SHUT);
    box_portal_vis_fini(&vis);

    ecs_fini(world);
}

void PortalWarp_sensor_loads(void) {
    ecs_world_t *world = warp_test_world();
    ecs_entity_t far = ecs_lookup(world, "warping.far");
    int32_t i;

    ecs_ensure(world, far, StreamingSource)->request = StreamingRequestUnload;
    ecs_modified(world, far, StreamingSource);
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    test_int(warp_test_state(world, "warping.far"), StreamingStateUnloaded);

    // A sensor on the gate notices an actor in near: far loads
    ecs_ensure(world, far, StreamingSource)->request = StreamingRequestAuto;
    ecs_modified(world, far, StreamingSource);
    ecs_set(world, ecs_lookup(world, "warping.gate"), PortalSensor, {.radius = 3});
    ecs_entity_t actor = ecs_new(world);
    ecs_add(world, actor, PortalActor);
    ecs_set(world, actor, Position, {5, 1.5, 8});

    for (i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(ecs_get(world, ecs_lookup(world, "warping.gate"), PortalSensor)->near);
    test_int(warp_test_state(world, "warping.far"), StreamingStateLoaded);

    // Through the warp, beside the exit: the gate's sensor still notices it, so its door stays
    // open for the way back; away from both ends it does not. The sensor reads the world
    // transform of the frame before
    ecs_set(world, actor, Position, {1008.5, 1.5, 5});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    test_assert(ecs_get(world, ecs_lookup(world, "warping.gate"), PortalSensor)->near);
    ecs_set(world, actor, Position, {1002, 1.5, 1});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    test_assert(!ecs_get(world, ecs_lookup(world, "warping.gate"), PortalSensor)->near);

    ecs_fini(world);
}

void PortalWarp_moving_end(void) {
    ecs_world_t *world = warp_test_world();
    ecs_entity_t ship = ecs_lookup(world, "warping.ship");
    const box_portal_portal_t *gate;

    gate = warp_test_portal(world, "warping.gate");
    test_assert(fabs(gate->warp.to[2] - 5) < 1e-6);

    // The ship carries the exit 2 north: the warp follows it
    ecs_set(world, ship, Position, {1010, 0, 7});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
    gate = warp_test_portal(world, "warping.gate");
    test_assert(fabs(gate->warp.to[0] - 1010) < 1e-6);
    test_assert(fabs(gate->warp.to[2] - 7) < 1e-6);

    ecs_entity_t actor = warp_test_actor(world, 9.7f);
    ecs_progress(world, 0.1f);
    test_assert(fabs(ecs_get(world, actor, Position)->z - 7.5) < 1e-4);

    ecs_fini(world);
}

/** A cabin on a raft, its end of the warp in its south wall, and the room that leads to it */
static const char *warp_test_raft =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "near { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "raft {\n"
    "  Position: {100, 0, 0}\n"
    "  DynamicTransform\n"
    "  cabin { Sector; AreaVolume: {shape: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], height: 3} }\n"
    "  exit {\n"
    "    Position: {0, 1.2, -5}; Portal; AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
    "    PortalSides: {front: cabin}\n"
    "  }\n"
    "}\n"
    "gate {\n"
    "  Position: {5, 1.2, 10}; Portal; AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "  PortalSides: {front: near}\n"
    "  PortalLink: {portal: raft.exit}\n"
    "}\n";

void PortalWarp_carried_from_arrival(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "raft", warp_test_raft, NULL), 0);
    ecs_entity_t raft = ecs_lookup(world, "raft"), walker = ecs_new(world);
    int32_t i, frames = 0;

    ecs_add(world, walker, PortalActor);
    ecs_set(world, walker, Position, {5, 1.5f, 9.9f});
    ecs_set(world, walker, FirstPersonController, {.flying = true, .eye = 1.6f});

    /* The raft goes 0.4 a frame, more than the way of the walker past the opening */
    for (i = 1; i <= 8; i ++) {
        ecs_set(world, raft, Position, {100 + 0.4f * (float)i, 0, 0.4f * (float)i});
        if (i == 4) {
            ecs_set(world, walker, Position, {5, 1.5f, 10.1f});
        }

        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, walker, Position);
        if (ecs_has_pair(world, walker, InSector, ecs_lookup(world, "raft.cabin"))) {
            test_assert(fabsf(p->x - (100 + 0.4f * (float)i)) < 0.001f);
            test_assert(fabsf(p->z - (0.4f * (float)i - 4.9f)) < 0.001f);
            frames ++;
        }
    }

    test_int(frames, 5);
    ecs_fini(world);
}

void PortalWarp_leaves_a_mover(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "raft", warp_test_raft, NULL), 0);
    ecs_entity_t raft = ecs_lookup(world, "raft"), walker = ecs_new(world);
    ecs_entity_t near = ecs_lookup(world, "near");
    int32_t i, frames = 0;

    ecs_add(world, walker, PortalActor);
    ecs_set(world, walker, Position, {100, 1.5f, -4.9f});
    ecs_set(world, walker, FirstPersonController, {.flying = true, .eye = 1.6f});

    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0.1f);
    }

    /* It steps through 0.1 past the opening, from where the raft was: the raft carries it on */
    for (i = 1; i <= 8; i ++) {
        ecs_set(world, raft, Position, {100 + 0.4f * (float)i, 0, 0.4f * (float)i});
        if (i == 4) {
            test_assert(ecs_has_pair(world, walker, InSector, ecs_lookup(world, "raft.cabin")));
            ecs_set(world, walker, Position, {101.2f, 1.5f, 1.2f - 5.1f});
        }

        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, walker, Position);
        if (ecs_has_pair(world, walker, InSector, near)) {
            test_assert(fabsf(p->x - 5) < 0.001f);
            test_assert(fabsf(p->z - 9.9f) < 0.001f);
            frames ++;
        }
    }

    test_int(frames, 5);
    ecs_fini(world);
}

void PortalWarp_dormant_end(void) {
    ecs_world_t *world = warp_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    ecs_entity_t gate = ecs_lookup(world, "warping.gate");
    ecs_entity_t exit = ecs_lookup(world, "warping.ship.exit");
    ecs_entity_t spare;

    // An end in far that names far as its back too: dormant, skipped, no warning
    test_int(ecs_script_run(world, "spare",
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "warping {\n"
        "  spare {\n"
        "    Position: {1000, 1.2, 5}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {-1, 0, 0}}\n"
        "    PortalSides: {front: warping.far, back: warping.far}\n"
        "  }\n"
        "}\n", NULL), 0);
    spare = ecs_lookup(world, "warping.spare");
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    test_assert(box_portal_index_portal(index, spare) < 0);

    // Dialed: the gate links to it, it links back and the exit is no warp
    ecs_ensure(world, gate, PortalLink)->portal = spare;
    ecs_modified(world, gate, PortalLink);
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    test_int(warp_test_portal(world, "warping.spare")->link,
        box_portal_index_portal(index, gate));
    test_int(warp_test_portal(world, "warping.gate")->back,
        portal_test_sector(world, "warping.far"));
    test_assert(box_portal_index_portal(index, exit) < 0 ||
        warp_test_portal(world, "warping.ship.exit")->link < 0);

    // Dialed back to the exit: the spare end is dormant again
    ecs_ensure(world, gate, PortalLink)->portal = exit;
    ecs_modified(world, gate, PortalLink);
    ecs_progress(world, 0.1f);
    index = box_portal_index(world);
    test_assert(box_portal_index_portal(index, spare) < 0);
    test_int(warp_test_portal(world, "warping.gate")->link,
        box_portal_index_portal(index, exit));

    ecs_fini(world);
}

/** Rooms in a row toward +z: near, then far behind an opening at z 10, then deep behind a door
 * at z 20. The opening is added by walk_test_world */
static const char *walk_test_rooms =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "row {\n"
    "  near { Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3} }\n"
    "  far { Sector; AreaVolume: {shape: [{0, 10}, {10, 10}, {10, 20}, {0, 20}], height: 3} }\n"
    "  deep { Sector; AreaVolume: {shape: [{0, 20}, {10, 20}, {10, 30}, {0, 30}], height: 3} }\n"
    "  door {\n"
    "    Position: {5, 1.2, 20}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: far, back: deep}\n"
    "  }\n"
    "}\n";

/** The opening of the rooms as a warp whose ends stand at one place, face to face */
static const char *walk_test_warp =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "row {\n"
    "  exit {\n"
    "    Position: {5, 1.2, 10}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, -1}}\n"
    "    PortalSides: {front: row.far}\n"
    "  }\n"
    "  gate {\n"
    "    Position: {5, 1.2, 10}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: row.near}\n"
    "    PortalLink: {portal: row.exit}\n"
    "  }\n"
    "}\n";

/** The opening of the rooms as a plain portal */
static const char *walk_test_plain =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "row {\n"
    "  gate {\n"
    "    Position: {5, 1.2, 10}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
    "    PortalSides: {front: row.near, back: row.far}\n"
    "  }\n"
    "}\n";

/** Create a world with the rooms in a row.
 *
 * @param opening The script of the opening between near and far
 * @return The world
 */
static ecs_world_t* walk_test_world(
    const char *opening)
{
    ecs_world_t *world = ecs_init();

    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "row", walk_test_rooms, NULL), 0);
    test_int(ecs_script_run(world, "opening", opening, NULL), 0);
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);

    return world;
}

/** Get an entry of a traversal.
 *
 * @param entries The entries or the warps of the traversal
 * @param at Index of the entry
 * @return The entry
 */
static const box_portal_entry_t* walk_test_entry(
    const ecs_vec_t *entries,
    int32_t at)
{
    test_assert(at < ecs_vec_count(entries));
    return ecs_vec_get_t(entries, box_portal_entry_t, at);
}

/** Check that two entries have the same planes.
 *
 * @param a The one entry
 * @param b The other
 */
static void walk_test_same_planes(
    const box_portal_entry_t *a,
    const box_portal_entry_t *b)
{
    int32_t i, k;

    test_int(a->plane_count, b->plane_count);
    test_int(a->hull_count, b->hull_count);
    for (i = 0; i < a->plane_count; i ++) {
        for (k = 0; k < 4; k ++) {
            test_assert(fabsf(a->planes[i][k] - b->planes[i][k]) < 1e-3f);
        }
    }
}

/** Check whether a point is inside every plane of an entry.
 *
 * @param e The entry
 * @param point The point
 * @return Whether the entry sees the point
 */
static bool walk_test_sees(
    const box_portal_entry_t *e,
    const float *point)
{
    return box_portal_box_inside(point, point, e->planes, e->plane_count);
}

void PortalWarp_walk_noted_when_asked(void) {
    ecs_world_t *world = warp_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    int32_t near = portal_test_sector(world, "warping.near");
    box_portal_camera_t camera;
    box_portal_vis_t vis;

    box_portal_vis_init(&vis);
    portal_test_camera(&camera, 5.5f, 1.5f, 6, PORTAL_TEST_NORTH);
    box_portal_traverse(index, 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 0);
    test_int(vis.tested, 0);

    // The warp is noted, what is behind it is no entry of this walk
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 1);
    test_int(ecs_vec_count(&vis.entries), 1);
    test_int(walk_test_entry(&vis.entries, 0)->sector, near);
    test_int(walk_test_entry(&vis.warps, 0)->sector, portal_test_sector(world, "warping.far"));
    test_int(walk_test_entry(&vis.warps, 0)->parent, 0);
    test_assert(!vis.sky);

    // Seen from behind or out of view it is not
    portal_test_camera(&camera, 5.5f, 1.5f, 6, PORTAL_TEST_SOUTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 0);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

void PortalWarp_walk_turned(void) {
    ecs_world_t *world = warp_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    const box_portal_portal_t *gate = warp_test_portal(world, "warping.gate");
    int32_t far_sector = portal_test_sector(world, "warping.far"), seen = 0, hidden = 0, x, z;
    double eye[3] = { 5.5, 1.5, 6 };
    box_portal_camera_t camera, far;
    box_portal_vis_t vis, beyond;

    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    portal_test_camera(&camera, 5.5f, 1.5f, 6, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);

    const box_portal_entry_t *warp = walk_test_entry(&vis.warps, 0);
    test_assert(box_portal_traverse_warp(index, 0, &camera, warp, &far, &beyond));

    box_portal_warp_point(&gate->warp, eye, eye);
    test_flt(far.eye[0], (float)eye[0]);
    test_flt(far.eye[1], (float)eye[1]);
    test_flt(far.eye[2], (float)eye[2]);
    test_int(far.warps, BOX_PORTAL_WARPS_MAX - 1);
    test_int(beyond.root, far_sector);
    test_int(ecs_vec_count(&beyond.entries), 1);
    test_int(ecs_vec_count(&beyond.warps), 0);

    // What the opening shows of the space behind the gate, it shows at the other end
    for (z = 0; z < 8; z ++) {
        for (x = -4; x < 16; x ++) {
            double p[3] = { x + 0.25, 1.3, 10.5 + z }, q[3];
            vec3 here = { (float)p[0], (float)p[1], (float)p[2] };
            box_portal_warp_point(&gate->warp, p, q);
            vec3 there = { (float)q[0], (float)q[1], (float)q[2] };
            bool sees = walk_test_sees(warp, here);
            test_assert(walk_test_sees(walk_test_entry(&beyond.entries, 0), there) == sees);
            seen += sees;
            hidden += !sees;
        }
    }

    test_assert(seen > 10);
    test_assert(hidden > 10);

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    ecs_fini(world);
}

void PortalWarp_walk_as_plain_portal(void) {
    ecs_world_t *warps = walk_test_world(walk_test_warp);
    ecs_world_t *plain = walk_test_world(walk_test_plain);
    box_portal_camera_t camera, far;
    box_portal_vis_t vis, beyond, expect;

    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    box_portal_vis_init(&expect);
    portal_test_camera(&camera, 4.5f, 1.5f, 6, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(box_portal_index(plain), 0, &camera, &expect);
    test_int(ecs_vec_count(&expect.entries), 3);
    test_int(ecs_vec_count(&expect.warps), 0);

    // The far room and the one behind its door, with the frustums plain portals leave
    box_portal_traverse(box_portal_index(warps), 0, &camera, &vis);
    test_assert(box_portal_traverse_warp(box_portal_index(warps), 0, &camera,
        walk_test_entry(&vis.warps, 0), &far, &beyond));
    test_int(ecs_vec_count(&beyond.entries), 2);
    test_int(walk_test_entry(&beyond.entries, 0)->sector, portal_test_sector(warps, "row.far"));
    test_int(walk_test_entry(&beyond.entries, 1)->sector, portal_test_sector(warps, "row.deep"));
    walk_test_same_planes(walk_test_entry(&beyond.entries, 0),
        walk_test_entry(&expect.entries, 1));
    walk_test_same_planes(walk_test_entry(&beyond.entries, 1),
        walk_test_entry(&expect.entries, 2));

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    box_portal_vis_fini(&expect);
    ecs_fini(warps);
    ecs_fini(plain);
}

void PortalWarp_walk_occluders_by_side(void) {
    ecs_world_t *world = walk_test_world(walk_test_warp);
    ecs_entity_t wall = ecs_new(world);
    box_portal_camera_t camera, far;
    box_portal_vis_t vis, beyond;

    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    portal_test_camera(&camera, 5, 1.5f, 6, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;

    // Where the door of far stands, but of near: it hides nothing beyond the warp
    ecs_set(world, wall, Position, {5, 1.5f, 17});
    ecs_add_id(world, wall, Occluder);
    ecs_set(world, wall, AreaRect, { .size = {8, 6}, .normal = {0, 0, 1} });
    ecs_add_pair(world, wall, InSector, ecs_lookup(world, "row.near"));
    ecs_progress(world, 0.1f);
    box_portal_traverse(box_portal_index(world), 0, &camera, &vis);
    test_assert(box_portal_traverse_warp(box_portal_index(world), 0, &camera,
        walk_test_entry(&vis.warps, 0), &far, &beyond));
    test_int(ecs_vec_count(&beyond.entries), 2);

    // Of far it hides the door
    ecs_add_pair(world, wall, InSector, ecs_lookup(world, "row.far"));
    ecs_modified(world, wall, AreaRect);
    ecs_progress(world, 0.1f);
    box_portal_traverse(box_portal_index(world), 0, &camera, &vis);
    test_assert(box_portal_traverse_warp(box_portal_index(world), 0, &camera,
        walk_test_entry(&vis.warps, 0), &far, &beyond));
    test_int(ecs_vec_count(&beyond.entries), 1);
    test_int(beyond.occluded, 1);

    // Of near and before the gate, it hides the gate
    ecs_set(world, wall, Position, {5, 1.5f, 8});
    ecs_add_pair(world, wall, InSector, ecs_lookup(world, "row.near"));
    ecs_progress(world, 0.1f);
    box_portal_traverse(box_portal_index(world), 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 0);

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    ecs_fini(world);
}

void PortalWarp_walk_limit(void) {
    ecs_world_t *world = walk_test_world(walk_test_warp);
    box_portal_camera_t camera, far, farther;
    box_portal_vis_t vis, beyond, last;

    // The far wall of far leads back into near, so the rooms repeat without end
    test_int(ecs_script_run(world, "loop",
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "row {\n"
        "  start {\n"
        "    Position: {2, 1.2, 0}\n"
        "    Portal\n"
        "    AreaRect: {size: {3, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: row.near}\n"
        "  }\n"
        "  end {\n"
        "    Position: {2, 1.2, 20}\n"
        "    Portal\n"
        "    AreaRect: {size: {3, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: row.far}\n"
        "    PortalLink: {portal: row.start}\n"
        "  }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);

    const box_portal_index_t *index = box_portal_index(world);
    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    box_portal_vis_init(&last);
    portal_test_camera(&camera, 5, 1.5f, 8, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 1);
    test_assert(box_portal_traverse_warp(index, 0, &camera, walk_test_entry(&vis.warps, 0),
        &far, &beyond));
    test_int(ecs_vec_count(&beyond.warps), 1);
    test_assert(box_portal_traverse_warp(index, 0, &far, walk_test_entry(&beyond.warps, 0),
        &farther, &last));
    test_int(last.root, portal_test_sector(world, "row.near"));
    test_int(ecs_vec_count(&last.warps), 0);

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    box_portal_vis_fini(&last);
    ecs_fini(world);
}

void PortalWarp_walk_seen_twice(void) {
    // Near looks into far through two openings, and the warp on the far wall shows in both
    ecs_world_t *world = walk_test_world(
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "row {\n"
        "  left {\n"
        "    Position: {4, 1.2, 10}\n"
        "    Portal\n"
        "    AreaRect: {size: {1, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: row.near, back: row.far}\n"
        "  }\n"
        "  right {\n"
        "    Position: {6, 1.2, 10}\n"
        "    Portal\n"
        "    AreaRect: {size: {1, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: row.near, back: row.far}\n"
        "  }\n"
        "  exit {\n"
        "    Position: {5, 1.2, 20}\n"
        "    Portal\n"
        "    AreaRect: {size: {8, 2.4}, normal: {0, 0, -1}}\n"
        "    PortalSides: {front: row.deep}\n"
        "  }\n"
        "  gate {\n"
        "    Position: {5, 1.2, 20}\n"
        "    Portal\n"
        "    AreaRect: {size: {8, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalSides: {front: row.far}\n"
        "    PortalLink: {portal: row.exit}\n"
        "  }\n"
        "}\n");
    const box_portal_index_t *index = box_portal_index(world);
    box_portal_camera_t camera, far;
    box_portal_vis_t vis, beyond;

    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    portal_test_camera(&camera, 5, 1.5f, 2, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);

    // One warp, through which the eye sees what either opening shows
    test_int(ecs_vec_count(&vis.warps), 1);
    test_assert(box_portal_traverse_warp(index, 0, &camera, walk_test_entry(&vis.warps, 0),
        &far, &beyond));
    test_assert(walk_test_sees(walk_test_entry(&beyond.entries, 0), (vec3){2.5f, 1.4f, 22}));
    test_assert(walk_test_sees(walk_test_entry(&beyond.entries, 0), (vec3){7.5f, 1.4f, 22}));

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    ecs_fini(world);
}

void PortalWarp_walk_eye_in_opening(void) {
    ecs_world_t *world = walk_test_world(walk_test_warp);
    const box_portal_index_t *index = box_portal_index(world);
    box_portal_camera_t camera, far;
    box_portal_vis_t vis, beyond;
    int32_t i, k;

    box_portal_vis_init(&vis);
    box_portal_vis_init(&beyond);
    portal_test_camera(&camera, 5, 1.5f, 9.9f, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(index, 0, &camera, &vis);

    // The whole frustum goes through, not the part the opening leaves of it
    const box_portal_entry_t *warp = walk_test_entry(&vis.warps, 0);
    test_assert(warp->standing);
    test_assert(warp->whole);
    test_assert(box_portal_traverse_warp(index, 0, &camera, warp, &far, &beyond));

    const box_portal_entry_t *root = walk_test_entry(&beyond.entries, 0);
    test_assert(root->whole);
    test_int(root->plane_count, 6);
    for (i = 0; i < 6; i ++) {
        for (k = 0; k < 4; k ++) {
            test_assert(fabsf(root->planes[i][k] - camera.planes[i][k]) < 1e-3f);
        }
    }

    // It does not look back through the end it came out of
    test_int(ecs_vec_count(&beyond.warps), 0);

    box_portal_vis_fini(&vis);
    box_portal_vis_fini(&beyond);
    ecs_fini(world);
}

void PortalWarp_walk_shut(void) {
    ecs_world_t *world = walk_test_world(walk_test_warp);
    box_portal_camera_t camera;
    box_portal_vis_t vis;

    box_portal_vis_init(&vis);
    portal_test_camera(&camera, 5, 1.5f, 6, PORTAL_TEST_NORTH);
    camera.warps = BOX_PORTAL_WARPS_MAX;
    box_portal_traverse(box_portal_index(world), 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 1);

    portal_test_open(world, ecs_lookup(world, "row.gate"), 0);
    ecs_progress(world, 0.1f);
    box_portal_traverse(box_portal_index(world), 0, &camera, &vis);
    test_int(ecs_vec_count(&vis.warps), 0);
    test_int(vis.closed, 1);

    box_portal_vis_fini(&vis);
    ecs_fini(world);
}

/** Find the lights that shine into a sector of the row, from a lamp in each room and those lamps
 * taken through the warps.
 *
 * @param world The world
 * @param sector Name of the sector
 * @param out Receives the lights, their index that of the lamp
 * @return Lights
 */
static int32_t walk_test_through(
    ecs_world_t *world,
    const char *sector,
    box_portal_through_t *out)
{
    static const char *rooms[3] = { "row.near", "row.far", "row.deep" };
    const box_portal_index_t *index = box_portal_index(world);
    box_portal_light_t lights[3 + 3 * BOX_PORTAL_LIGHT_WARPS];
    int32_t lamps[3 + 3 * BOX_PORTAL_LIGHT_WARPS];
    int32_t i, k, result, count = 3;
    ecs_vec_t apertures;

    ecs_vec_init_t(NULL, &apertures, box_portal_aperture_t, 0);
    box_portal_apertures(world, index, &apertures);
    for (i = 0; i < 3; i ++) {
        lamps[i] = i;
        lights[i] = (box_portal_light_t){
            .position = { 4.5f + (float)i, 2, 6 + 9 * (float)i },
            .range = 30, .intensity = 10 + (float)i,
            .sector = portal_test_sector(world, rooms[i])
        };
    }

    for (i = 0; i < 3; i ++) {
        int32_t warped = box_portal_light_warped(index, &apertures, &lights[i], &lights[count],
            BOX_PORTAL_LIGHT_WARPS);
        for (k = 0; k < warped; k ++) {
            lamps[count ++] = i;
        }
    }

    result = box_portal_through(index, &apertures, portal_test_sector(world, sector), lights,
        count, NULL, (vec3){5, 1.7f, 12}, out, BOX_PORTAL_THROUGH_MAX);
    for (i = 0; i < result; i ++) {
        out[i].light = lamps[out[i].light];
    }

    ecs_vec_fini_t(NULL, &apertures, box_portal_aperture_t);

    return result;
}

void PortalWarp_light_as_plain_portal(void) {
    static const char *rooms[3] = { "row.near", "row.far", "row.deep" };
    ecs_world_t *warp = walk_test_world(walk_test_warp);
    ecs_world_t *plain = walk_test_world(walk_test_plain);
    int32_t i, k, at;

    // Through the opening, through it and then a door, and through a door and then it
    for (i = 0; i < 3; i ++) {
        box_portal_through_t a[BOX_PORTAL_THROUGH_MAX], b[BOX_PORTAL_THROUGH_MAX];
        int32_t count = walk_test_through(warp, rooms[i], a);

        test_int(count, 2);
        test_int(walk_test_through(plain, rooms[i], b), count);
        for (at = 0; at < count; at ++) {
            test_int(a[at].light, b[at].light);
            test_int(a[at].count, b[at].count);
            test_assert(fabsf(a[at].weight - b[at].weight) < 1e-3f);
            for (k = 0; k < a[at].count; k ++) {
                const box_portal_aperture_t *x = &a[at].apertures[k], *y = &b[at].apertures[k];
                test_assert(glm_vec3_distance(ECS_CONST_CAST(float*, x->center),
                    ECS_CONST_CAST(float*, y->center)) < 1e-3f);
                test_assert(fabsf(glm_vec3_dot(ECS_CONST_CAST(float*, x->normal),
                    ECS_CONST_CAST(float*, y->normal))) > 0.999f);
            }
        }
    }

    ecs_fini(warp);
    ecs_fini(plain);
}

void PortalWarp_light_shut(void) {
    ecs_world_t *world = walk_test_world(walk_test_warp);
    box_portal_through_t through[BOX_PORTAL_THROUGH_MAX];

    test_int(walk_test_through(world, "row.near", through), 2);
    portal_test_open(world, ecs_lookup(world, "row.exit"), 0);
    ecs_progress(world, 0.1f);
    test_int(walk_test_through(world, "row.near", through), 0);

    ecs_fini(world);
}

void PortalWarp_light_taken(void) {
    // A lamp in front of the gate of the test rooms comes out behind the exit, turned with it
    ecs_world_t *world = warp_test_world();
    const box_portal_index_t *index = box_portal_index(world);
    const box_portal_portal_t *gate = warp_test_portal(world, "warping.gate");
    box_portal_light_t light = { .range = 20, .intensity = 1, .sector = gate->front }, out[2];
    ecs_vec_t apertures;
    dvec3 at;
    int32_t k;

    ecs_vec_init_t(NULL, &apertures, box_portal_aperture_t, 0);
    box_portal_apertures(world, index, &apertures);
    glm_vec3_copy(ECS_CONST_CAST(float*, gate->center), light.position);
    glm_vec3_muladds(ECS_CONST_CAST(float*, gate->normal), -2, light.position);
    test_int(box_portal_light_warped(index, &apertures, &light, out, 2), 1);
    test_int(out[0].via, gate->link + 1);
    test_int(out[0].sector, gate->front);

    for (k = 0; k < 3; k ++) {
        at[k] = light.position[k];
    }

    box_portal_warp_point(&gate->warp, at, at);
    for (k = 0; k < 3; k ++) {
        test_assert(fabs(at[k] - (double)out[0].position[k]) < 1e-3);
    }

    // Out of range of the opening, or behind it, the lamp does not reach the warp
    light.range = 1.5f;
    test_int(box_portal_light_warped(index, &apertures, &light, out, 2), 0);
    light.range = 20;
    glm_vec3_muladds(ECS_CONST_CAST(float*, gate->normal), 4, light.position);
    test_int(box_portal_light_warped(index, &apertures, &light, out, 2), 0);

    ecs_vec_fini_t(NULL, &apertures, box_portal_aperture_t);
    ecs_fini(world);
}
