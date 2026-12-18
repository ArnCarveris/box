/**
 * @file SpaceApi.c
 * @brief Tests of the public space API (box/space.h): the space of an entity, the isolation test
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
static const char *space_api_test_rooms =
    "using box.transform\n"
    "using box.space\n"
    "using box.portal\n"
    "twin {\n"
    "  a {\n"
    "    VisSpace: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3}\n"
    "    desk { Position: {-3, 0.5, 2} }\n"
    "  }\n"
    "  b { VisSpace: {shape: [{-5, 0}, {5, 0}, {5, 10}, {-5, 10}], height: 3} }\n"
    "  far { VisSpace: {shape: [{100, 0}, {110, 0}, {110, 10}, {100, 10}], height: 3} }\n"
    "  gate {\n"
    "    Position: {0, 1.2, 5}\n"
    "    VisPortal: {kind: Door, size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "    frame { Position: {0, 1.2, 0} }\n"
    "  }\n"
    "  crate { Position: {0, 0.5, 2} }\n"
    "  lamp { Position: {105, 2, 5}; (InSpace, far) }\n"
    "}\n";

/** Create a world with the rooms, the gate leading from a to b, and run a frame.
 *
 * @return The world
 */
static ecs_world_t* space_api_test_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "space_api", space_api_test_rooms, NULL), 0);

    ecs_entity_t gate = ecs_lookup(world, "twin.gate");
    VisPortal *portal = ecs_ensure(world, gate, VisPortal);
    portal->front = ecs_lookup(world, "twin.a");
    portal->back = ecs_lookup(world, "twin.b");
    ecs_modified(world, gate, VisPortal);
    ecs_progress(world, 0.1f);

    return world;
}

void SpaceApi_space_of(void) {
    ecs_world_t *world = space_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t far = ecs_lookup(world, "twin.far");

    test_assert(a != 0);
    test_assert(far != 0);

    // A child of a space, an entity with its own InSpace, and a space itself
    test_assert(box_space_of(world, ecs_lookup(world, "twin.a.desk")) == a);
    test_assert(box_space_of(world, ecs_lookup(world, "twin.lamp")) == far);
    test_assert(box_space_of(world, a) == a);

    // An opening and what stands in it: the space in front
    test_assert(box_space_of(world, ecs_lookup(world, "twin.gate")) == a);
    test_assert(box_space_of(world, ecs_lookup(world, "twin.gate.frame")) == a);

    // Nothing owns the crate: outdoors, though it stands inside a and b
    test_assert(box_space_of(world, ecs_lookup(world, "twin.crate")) == 0);
    test_assert(box_space_at(world, 0, (vec3){0, 0.5f, 2}) != 0);
    test_assert(box_space_of(world, 0) == 0);

    ecs_fini(world);
}

void SpaceApi_admits_coincident(void) {
    ecs_world_t *world = space_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t desk = ecs_lookup(world, "twin.a.desk");
    ecs_entity_t frame = ecs_lookup(world, "twin.gate.frame");
    ecs_entity_t crate = ecs_lookup(world, "twin.crate");

    // a and b share a position, yet only a owns the desk
    test_bool(box_space_admits(world, a, desk), true);
    test_bool(box_space_admits(world, b, desk), false);
    test_bool(box_space_admits(world, 0, desk), false);

    // The outdoors owns the crate
    test_bool(box_space_admits(world, 0, crate), true);
    test_bool(box_space_admits(world, a, crate), false);

    // Both sides of the gate own its frame, no other space does
    test_bool(box_space_admits(world, a, frame), true);
    test_bool(box_space_admits(world, b, frame), true);
    test_bool(box_space_admits(world, far, frame), false);

    ecs_fini(world);
}

void SpaceApi_admits_after_space_build(void) {
    ecs_world_t *world = space_api_test_world();
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t frame = ecs_lookup(world, "twin.gate.frame");
    ecs_entity_t annex = ecs_new(world);
    vec2 corners[4] = {{200, 0}, {210, 0}, {210, 10}, {200, 10}};
    VisSpace *space = ecs_ensure(world, annex, VisSpace);

    // A new space builds the space index again before the portal index is asked for
    ecs_vec_init_t(NULL, &space->shape, vec2, 4);
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &space->shape, vec2, 4), corners, vec2, 4);
    space->height = 3;
    ecs_modified(world, annex, VisSpace);

    // The frame keeps the code of its opening meanwhile
    test_bool(box_space_admits(world, far, frame), false);
    test_bool(box_space_admits(world, b, frame), true);
    test_assert(box_space_at(world, 0, (vec3){205, 1, 5}) == annex);

    ecs_progress(world, 0.1f);
    test_bool(box_space_admits(world, far, frame), false);
    test_bool(box_space_admits(world, annex, frame), false);

    ecs_fini(world);
}

void SpaceApi_filter_query(void) {
    ecs_world_t *world = space_api_test_world();
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    ecs_entity_t found = 0;
    int32_t count = 0;

    // Things in far: whatever has a Position, kept by box_space_admits
    ecs_iter_t it = ecs_each(world, Position);

    while (ecs_each_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            if (box_space_admits(world, far, it.entities[i])) {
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
typedef struct space_api_test_events_t {
    ecs_entity_t entered[8]; /**< Spaces entered, in order */
    ecs_entity_t left[8];    /**< Spaces left, in order */
    int32_t enters;          /**< Number of spaces entered */
    int32_t leaves;          /**< Number of spaces left */
} space_api_test_events_t;

/** Record an actor entering or leaving a space.
 *
 * @param it The observer iterator
 */
static void space_api_test_crossed(
    ecs_iter_t *it)
{
    space_api_test_events_t *events = it->ctx;
    ecs_entity_t space = ecs_pair_second(it->world, ecs_field_id(it, 0));

    if (it->event == EcsOnAdd && events->enters < 8) {
        events->entered[events->enters ++] = space;
    } else if (it->event == EcsOnRemove && events->leaves < 8) {
        events->left[events->leaves ++] = space;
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
static void space_api_test_walk(
    ecs_world_t *world,
    ecs_entity_t actor,
    float x,
    float z)
{
    ecs_set(world, actor, Position, {x, 1.5f, z});
    ecs_progress(world, 0.1f);
    ecs_progress(world, 0.1f);
}

void SpaceApi_enter_leave_events(void) {
    ecs_world_t *world = space_api_test_world();
    ecs_entity_t a = ecs_lookup(world, "twin.a");
    ecs_entity_t b = ecs_lookup(world, "twin.b");
    ecs_entity_t far = ecs_lookup(world, "twin.far");
    space_api_test_events_t events = {0};

    ecs_observer(world, {
        .query.terms = {
            { .id = ecs_pair(InSpace, EcsWildcard) },
            { .id = PortalActor, .inout = EcsInOutFilter }
        },
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = space_api_test_crossed,
        .ctx = &events
    });

    ecs_entity_t actor = ecs_new(world);
    ecs_add(world, actor, PortalActor);

    // Appears in a, then passes the gate into b, which holds the same position
    space_api_test_walk(world, actor, -2, 5);
    test_int(events.enters, 1);
    test_int(events.leaves, 0);
    test_assert(events.entered[0] == a);

    space_api_test_walk(world, actor, 2, 5);
    test_int(events.enters, 2);
    test_int(events.leaves, 1);
    test_assert(events.left[0] == a);
    test_assert(events.entered[1] == b);
    test_assert(box_space_of(world, actor) == b);

    // Out to the outdoors: only a leave
    space_api_test_walk(world, actor, 50, 5);
    test_int(events.enters, 2);
    test_int(events.leaves, 2);
    test_assert(events.left[1] == b);
    test_assert(box_space_of(world, actor) == 0);

    // Into far
    space_api_test_walk(world, actor, 105, 5);
    test_int(events.enters, 3);
    test_int(events.leaves, 2);
    test_assert(events.entered[2] == far);

    ecs_fini(world);
}
