/**
 * @file SectorApi.c
 * @brief Tests of the public sector API (box/scene.h): the sector of an entity, the isolation test
 * a system calls on its candidates, and enter and leave events of an actor.
 *
 * Seen from above, x to the right and z up: rooms a and b share one outline at one position and
 * the gate between them stands in the middle, its normal along +x, a in front of it and b
 * behind. The far room stands on its own. The crate stands inside a and b but nothing owns it.
 *
 *   z 10 +---------+          +---------+
 *        | a and b |          |   far   |
 *        |   gate  |          |  lamp   |
 *   z  0 +---------+          +---------+
 *       x -5   0   5        x 100      110
 */

#include "portal_test.h"

/** The rooms of the tests */
static const char *sector_api_test_sectors =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "twin {\n"
    "  a {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "    desk { Position: {-3, 0.5, 2} }\n"
    "  }\n"
    "  b { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  far { Sector; AreaVolume: {shape: [{100, 0}, {110, 0}, {110, 10}, {100, 10}], height: 3} }\n"
    "  gate {\n"
    "    Position: {0, 1.2, 5}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "    frame { Position: {0, 1.2, 0} }\n"
    "  }\n"
    "  crate { Position: {0, 0.5, 2} }\n"
    "  lamp { Position: {105, 2, 5}; (InSector, far) }\n"
    "}\n";

/** Create a world with the rooms, the gate leading from a to b, and run a frame.
 *
 * @return The world
 */
static ecs_world_t* sector_api_test_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "sector_api", sector_api_test_sectors, NULL), 0);

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    PortalSides *portal = ecs_ensure(world, gate, PortalSides);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, PortalSides);
    ecs_progress(world, 0.1f);

    return world;
}

void SectorApi_sector_of(void) {
    ecs_world_t *world = sector_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t far = ecs_lookup(world, "twin.far");

    test_assert(a != 0);
    test_assert(far != 0);

    // A child of a sector, an entity with its own InSector, and a sector itself
    test_assert(box_view_sector_of(world, ecs_lookup(world, "twin.a.desk")) == a);
    test_assert(box_view_sector_of(world, ecs_lookup(world, "twin.lamp")) == far);
    test_assert(box_view_sector_of(world, a) == a);

    // An opening and what stands in it: the sector in front
    test_assert(box_view_sector_of(world, ecs_lookup(world, "twin.gate")) == a);
    test_assert(box_view_sector_of(world, ecs_lookup(world, "twin.gate.frame")) == a);

    // Nothing owns the crate: outdoors, though it stands inside a and b
    test_assert(box_view_sector_of(world, ecs_lookup(world, "twin.crate")) == 0);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 0.5f, 2}) != 0);
    test_assert(box_view_sector_of(world, 0) == 0);

    ecs_fini(world);
}

void SectorApi_admits_coincident(void) {
    ecs_world_t *world = sector_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t desk = ecs_lookup(world, "twin.a.desk");
    ecs_entity_t frame = ecs_lookup(world, "twin.gate.frame");
    ecs_entity_t crate = ecs_lookup(world, "twin.crate");

    // a and b share a position, yet only a owns the desk
    test_bool(box_view_sector_admits(world, a, desk), true);
    test_bool(box_view_sector_admits(world, b, desk), false);
    test_bool(box_view_sector_admits(world, 0, desk), false);

    // The outdoors owns the crate
    test_bool(box_view_sector_admits(world, 0, crate), true);
    test_bool(box_view_sector_admits(world, a, crate), false);

    // Both sides of the gate own its frame, no other sector does
    test_bool(box_view_sector_admits(world, a, frame), true);
    test_bool(box_view_sector_admits(world, b, frame), true);
    test_bool(box_view_sector_admits(world, far, frame), false);

    ecs_fini(world);
}

void SectorApi_volume_alone_is_no_sector(void) {
    ecs_world_t *world = sector_api_test_world();
    int32_t builds = box_sector_index(world)->builds;

    // Its floor is a sector's to take an outline from, not that of any other volume
    test_int(ecs_script_run(world, "zone",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "zone {\n"
        "  AreaVolume: {shape: [{200, 0}, {210, 0}, {210, 10}, {200, 10}], height: 3}\n"
        "}\n"
        "bare {\n"
        "  AreaVolume: {height: 3}\n"
        "  floor { Rotation: {-1.5708, 0, 0}; Quad: {4, 4} }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    ecs_entity_t zone = ecs_lookup(world, "zone");
    const AreaVolume *bare = ecs_get(world, ecs_lookup(world, "bare"), AreaVolume);
    test_int(ecs_vec_count(&bare->shape), 0);
    test_int(box_sector_index(world)->builds, builds);
    test_assert(box_view_sector_at(world, 0, (vec3){205, 1, 5}) == 0);

    ecs_add_id(world, zone, Sector);
    test_assert(box_view_sector_at(world, 0, (vec3){205, 1, 5}) == zone);

    ecs_remove_id(world, zone, Sector);
    test_assert(box_view_sector_at(world, 0, (vec3){205, 1, 5}) == 0);

    ecs_fini(world);
}

void SectorApi_admits_after_sector_build(void) {
    ecs_world_t *world = sector_api_test_world();
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t frame = ecs_lookup(world, "twin.gate.frame");
    ecs_entity_t annex = ecs_new(world);
    vec2 corners[4] = {{200, 0}, {210, 0}, {210, 10}, {200, 10}};
    ecs_add_id(world, annex, Sector);
    AreaVolume *volume = ecs_get_mut(world, annex, AreaVolume);

    // A new sector builds the sector index again before the portal index is asked for
    ecs_vec_init_t(NULL, &volume->shape, vec2, 4);
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &volume->shape, vec2, 4), corners, vec2, 4);
    volume->height = 3;
    ecs_modified(world, annex, AreaVolume);

    // The frame keeps the code of its opening meanwhile
    test_bool(box_view_sector_admits(world, far, frame), false);
    test_bool(box_view_sector_admits(world, b, frame), true);
    test_assert(box_view_sector_at(world, 0, (vec3){205, 1, 5}) == annex);

    ecs_progress(world, 0.1f);
    test_bool(box_view_sector_admits(world, far, frame), false);
    test_bool(box_view_sector_admits(world, annex, frame), false);

    ecs_fini(world);
}

void SectorApi_filter_query(void) {
    ecs_world_t *world = sector_api_test_world();
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t found = 0;
    int32_t count = 0;

    // Things in far: whatever has a Position, kept by box_view_sector_admits
    ecs_iter_t it = ecs_each(world, Position);

    while (ecs_each_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            if (box_view_sector_admits(world, far, it.entities[i])) {
                found = it.entities[i];
                count ++;
            }
        }
    }

    test_int(count, 1);
    test_assert(found == ecs_lookup(world, "twin.lamp"));

    ecs_fini(world);
}

/** What the enter and leave observer saw */
typedef struct sector_api_test_events_t {
    ecs_entity_t entered[8]; /**< Sectors entered, in order */
    ecs_entity_t left[8];    /**< Sectors left, in order */
    int32_t enters;          /**< Number of sectors entered */
    int32_t leaves;          /**< Number of sectors left */
} sector_api_test_events_t;

/** Record an actor entering or leaving a sector.
 *
 * @param it The observer iterator
 */
static void sector_api_test_crossed(
    ecs_iter_t *it)
{
    sector_api_test_events_t *events = it->ctx;
    ecs_entity_t sector = ecs_pair_second(it->world, ecs_field_id(it, 0));

    if (it->event == EcsOnAdd && events->enters < 8) {
        events->entered[events->enters ++] = sector;
    } else if (it->event == EcsOnRemove && events->leaves < 8) {
        events->left[events->leaves ++] = sector;
    }
}

/** Move an actor and run two frames, so its world transform followed whatever the order of the
 * systems.
 *
 * @param world The world
 * @param actor The actor
 * @param x Position x
 * @param z Position z
 */
static void sector_api_test_walk(
    ecs_world_t *world,
    ecs_entity_t actor,
    float x,
    float z)
{
    ecs_set(world, actor, Position, {x, 1.5f, z});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
}

void SectorApi_enter_leave_events(void) {
    ecs_world_t *world = sector_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    sector_api_test_events_t events = {0};

    ecs_observer(world, {
        .query.terms = {
            { .id = ecs_pair(InSector, EcsWildcard) },
            { .id = PortalActor, .inout = EcsInOutFilter }
        },
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = sector_api_test_crossed,
        .ctx = &events
    });

    ecs_entity_t actor = ecs_new(world);
    ecs_add(world, actor, PortalActor);

    // Appears in a, then passes the gate into b, which holds the same position
    sector_api_test_walk(world, actor, -2, 5);
    test_int(events.enters, 1);
    test_int(events.leaves, 0);
    test_assert(events.entered[0] == a);

    sector_api_test_walk(world, actor, 2, 5);
    test_int(events.enters, 2);
    test_int(events.leaves, 1);
    test_assert(events.left[0] == a);
    test_assert(events.entered[1] == b);
    test_assert(box_view_sector_of(world, actor) == b);

    // Out to the outdoors: only a leave
    sector_api_test_walk(world, actor, 50, 5);
    test_int(events.enters, 2);
    test_int(events.leaves, 2);
    test_assert(events.left[1] == b);
    test_assert(box_view_sector_of(world, actor) == 0);

    // Into far
    sector_api_test_walk(world, actor, 105, 5);
    test_int(events.enters, 3);
    test_int(events.leaves, 2);
    test_assert(events.entered[2] == far);

    ecs_fini(world);
}

/** A room and, where it stands, a world apart that streams its content */
static const char *sector_api_test_apart =
    "using box.transform\n"
    "using box.view\n"
    "using box.portal\n"
    "using box.streaming\n"
    "prefab ApartContent { tree { Position: {0, 0, 20} } }\n"
    "apart_test {\n"
    "  room { Sector; AreaVolume: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  world {\n"
    "    Sector\n"
    "    AreaVolume: {shape: [{-50, -50}, {50, -50}, {50, 50}, {-50, 50}], height: 20}\n"
    "    SectorApart\n"
    "    StreamingSource: {prefab: ApartContent}\n"
    "    end {\n"
    "      Position: {0, 1.2, 30}\n"
    "      Portal\n"
    "      AreaRect: {size: {2, 2}, normal: {0, 0, 1}}\n"
    "      PortalSides: {front: world, back: world}\n"
    "      screen { Position: {0, 0, 0.2} }\n"
    "    }\n"
    "  }\n"
    "  hatch {\n"
    "    Position: {0, 1.2, 40}\n"
    "    Portal\n"
    "    AreaRect: {size: {2, 2}, normal: {0, 1, 0}}\n"
    "    cover { Position: {0, 0, 0} }\n"
    "  }\n"
    "  sizeless {\n"
    "    Position: {0, 1.2, 40}\n"
    "    Portal\n"
    "    AreaRect: {size: {0, 0}, normal: {0, 1, 0}}\n"
    "    cover { Position: {0, 0, 0} }\n"
    "  }\n"
    "}\n";

/** Get the state of a sector.
 *
 * @param world The world
 * @param sector The sector
 * @return Its StreamingState
 */
static StreamingState sector_api_test_state(
    ecs_world_t *world,
    ecs_entity_t sector)
{
    const StreamingStatus *status = ecs_get(world, sector, StreamingStatus);
    test_assert(status != NULL);

    return status->state;
}

void SectorApi_apart(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "sector_api_apart", sector_api_test_apart, NULL), 0);
    ecs_progress(world, 0.1f);

    ecs_entity_t room = ecs_lookup(world, "apart_test.room");
    ecs_entity_t apart = ecs_lookup(world, "apart_test.world");
    test_assert(room != 0);
    test_assert(apart != 0);

    // What stands in its dormant warp end is its own, not the outdoors' nor every sector's
    ecs_entity_t screen = ecs_lookup(world, "apart_test.world.end.screen");
    test_assert(box_view_sector_of(world, screen) == apart);
    test_assert(!box_view_sector_admits(world, 0, screen));
    test_assert(!box_view_sector_admits(world, room, screen));

    // What stands in a portal that is no opening is the outdoors' it is in, not every sector's
    const char *covers[2] = { "apart_test.hatch.cover", "apart_test.sizeless.cover" };
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t cover = ecs_lookup(world, covers[i]);
        test_assert(box_view_sector_of(world, cover) == 0);
        test_assert(box_view_sector_admits(world, 0, cover));
        test_assert(!box_view_sector_admits(world, apart, cover));
        test_assert(!box_view_sector_admits(world, room, cover));
    }

    // The lookup never finds the world apart: the room where both stand, else the outdoors
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 5}) == room);
    test_assert(box_view_sector_at(world, 0, (vec3){0, 1.5f, 20}) == 0);

    // An actor outdoors in its outline is not in it, and does not make it load
    ecs_entity_t walker = ecs_new(world);
    ecs_add(world, walker, PortalActor);
    sector_api_test_walk(world, walker, 0, 20);
    test_assert(box_view_sector_of(world, walker) == 0);
    sector_api_test_walk(world, walker, 0, 20);
    test_int(sector_api_test_state(world, apart), StreamingStateUnloaded);

    // An actor in it makes it load, and stays in it in the room's outline and past its own
    ecs_entity_t actor = ecs_new(world);
    ecs_add(world, actor, PortalActor);
    ecs_add_pair(world, actor, InSector, apart);
    sector_api_test_walk(world, actor, 0, 20);
    sector_api_test_walk(world, actor, 0, 20);
    sector_api_test_walk(world, actor, 0, 20);
    test_int(sector_api_test_state(world, apart), StreamingStateLoaded);
    test_assert(box_view_sector_of(world, actor) == apart);

    sector_api_test_walk(world, actor, 0, 5);
    test_assert(box_view_sector_of(world, actor) == apart);
    sector_api_test_walk(world, actor, 80, 5);
    test_assert(box_view_sector_of(world, actor) == apart);

    // The walker outdoors still is
    test_assert(box_view_sector_of(world, walker) == 0);

    ecs_fini(world);
}
