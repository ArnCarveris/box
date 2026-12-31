/**
 * @file Drone.c
 * @brief The drone of test/assets/vehicles/drone.flecs in two rooms with two doors between them: it
 * flies from one to the other through the nearest door that opens for it, takes the other door
 * while that one is locked, stays where it is while both are, finds its way after it was carried
 * off, and shows on the facility screen.
 *
 * Seen from above, x to the right and z up. The drone d starts in the hall and rests at the o:
 *
 *   z 10 +----------b----------+
 *        |          |          |
 *   z  5 |    d     a     o    |
 *        |   hall   |  vault   |
 *   z  0 +----------+----------+
 *       x 0        10         20
 */

#include "portal_test.h"
#include "screen_test.h"

/** The rooms, the doors a (z 5) and b (z 9), the wall beside a, the drone and its screen */
#define DRONE_SCENE \
    "using box.transform\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "prefab DroneModel {\n" \
    "  hull { Position: {0, 0, 0}; box.geometry.Box: {0.36, 0.16, 0.72} }\n" \
    "  for i in 0..4 {\n" \
    "    \"motor_{i}\" {\n" \
    "      Position: {i % 2 == 0 ? -0.42 : 0.42, 0.04, i < 2 ? -0.42 : 0.42}\n" \
    "      box.geometry.Cylinder: {segments: 10, length: 0.14, radius: 0.065}\n" \
    "    }\n" \
    "  }\n" \
    "  arm_0 { Position: {0, 0.03, 0}; Rotation: {0, 0.7854, 0}\n" \
    "    box.geometry.Box: {1.18, 0.04, 0.06} }\n" \
    "  arm_1 { Position: {0, 0.03, 0}; Rotation: {0, 0.7854, 0}\n" \
    "    box.geometry.Box: {0.06, 0.04, 1.18} }\n" \
    "}\n" \
    "site {}\n" \
    "hall {\n" \
    "  PowerBreaker: {demand: 20}\n" \
    "  MapRoom: {hall, \"HALL\", 0, 0, 0, 10, 10}\n" \
    "  (PartOf, site)\n" \
    "  Sector\n" \
    "  AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3}\n" \
    "}\n" \
    "vault {\n" \
    "  PowerBreaker: {demand: 30}\n" \
    "  MapRoom: {vault, \"VAULT\", 0, 12, 0, 8, 10}\n" \
    "  (PartOf, site)\n" \
    "  Sector\n" \
    "  AreaVolume: {shape: [{10, 0}, {20, 0}, {20, 10}, {10, 10}], height: 3}\n" \
    "}\n" \
    "a {\n" \
    "  Position: {10, 1.2, 5}\n" \
    "  Portal\n" \
    "  AreaRect: {size: {1.8, 2.4}, normal: {1, 0, 0}}\n" \
    "  PortalDoor: {auto_open: true}\n" \
    "  SiteLabel: {\"A\", 0}\n" \
    "  (PartOf, site)\n" \
    "}\n" \
    "b {\n" \
    "  Position: {10, 1.2, 9}\n" \
    "  Portal\n" \
    "  AreaRect: {size: {1.8, 2.4}, normal: {1, 0, 0}}\n" \
    "  PortalDoor: {auto_open: true}\n" \
    "  SiteLabel: {\"B\", 1}\n" \
    "  (PartOf, site)\n" \
    "}\n" \
    "wall {\n" \
    "  Position: {10, 1.5, 2}\n" \
    "  box.geometry.Box: {0.2, 3, 4}\n" \
    "  box.physics.RigidBody: {kind: Static}\n" \
    "  (InSector, vault)\n" \
    "}\n" \
    "Drone drone(model: DroneModel) {\n" \
    "  Position: {5, 1.8, 5}\n" \
    "  (InSector, hall)\n" \
    "  at_vault { DronePlace: {\"VAULT\", 1, vault, {15, 1.8, 5}}; (PartOf, drone) }\n" \
    "  at_hall { DronePlace: {\"HALL\", 0, hall, {5, 1.8, 5}}; (PartOf, drone) }\n" \
    "  by_a { DroneWay: {at_hall, at_vault, a}; (PartOf, drone) }\n" \
    "  by_b { DroneWay: {at_hall, at_vault, b}; (PartOf, drone) }\n" \
    "}\n" \
    "ground { MapLevel: {\"GROUND\", 0, 20, 10, 20, 10}; (PartOf, site) }\n" \
    "console {\n" \
    "  FacilityScreen facility(\n" \
    "    site: site, drone: drone)\n" \
    "}\n"

/** Create the world of DRONE_SCENE.
 *
 * @return The world
 */
static ecs_world_t* drone_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/portal/door.flecs", NULL);
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/power.flecs", NULL);
    screen_load(world, "test/assets/equipment/ship_chart.flecs", NULL);
    screen_load(world, "test/assets/vehicles/drone.flecs", NULL);
    screen_load(world, "test/assets/equipment/facility_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = DRONE_SCENE }) != 0);

    return world;
}

/** Run frames of 0.05 s until the drone is in a sector.
 *
 * @param world The world
 * @param sector The sector
 * @param crossed Receives where it is in the first frame there
 * @return Whether it got there within 20 s
 */
static bool drone_reaches(
    ecs_world_t *world,
    const char *sector,
    vec3 crossed)
{
    ecs_entity_t drone = screen_e(world, "drone"), to = screen_e(world, sector);
    int32_t i;

    for (i = 0; i < 400 && !ecs_has_pair(world, drone, InSector, to); i ++) {
        ecs_progress(world, 0.05f);
    }

    const Position *p = ecs_get(world, drone, Position);
    crossed[0] = (float)p->x;
    crossed[1] = (float)p->y;
    crossed[2] = (float)p->z;

    return ecs_has_pair(world, drone, InSector, to);
}

/** Get how far a door is open.
 *
 * @param world The world
 * @param door Path of the door
 * @return 0 for shut to 1 for open
 */
static float drone_door(
    ecs_world_t *world,
    const char *door)
{
    return ecs_get(world, screen_e(world, door), PortalCover)->open;
}

void Drone_flies_through_door(void) {
    ecs_world_t *world = drone_world();
    vec3 at;

    /* Through a, the nearest, which it waited for, about 1.5 m over the sill */
    test_bool(drone_reaches(world, "vault", at), true);
    test_assert(drone_door(world, "a") > 0.89f);
    test_flt(drone_door(world, "b"), 0);
    test_assert(at[0] > 9.8f && at[0] < 10.6f);
    test_assert(at[1] > 1.2f && at[1] < 1.8f);
    test_assert(fabsf(at[2] - 5) < 0.4f);

    /* It flies by its rotors with its front ahead, and goes back after a rest */
    ecs_entity_t drone = screen_e(world, "drone");
    test_bool(ecs_get(world, drone, RotorPilot)->running, true);
    test_assert(ecs_get(world, drone, WorldTransform)->basis[2][0] > 0.8f);
    test_assert(ecs_get(world, drone, RigidBody)->velocity[0] > 0.3f);
    test_assert(ecs_get(world, screen_e(world, "drone.rotor_0"), AngularVelocity)->y > 0);
    test_assert(ecs_get(world, screen_e(world, "drone.rotor_1"), AngularVelocity)->y < 0);
    test_bool(drone_reaches(world, "hall", at), true);

    ecs_fini(world);
}

void Drone_finds_another_way(void) {
    ecs_world_t *world = drone_world();
    vec3 at;

    /* The door ahead of it is locked while it is on its way */
    screen_run(world, 60);
    test_assert(ecs_get(world, screen_e(world, "drone"), Position)->x > 5.5);
    test_assert(ecs_get(world, screen_e(world, "drone"), Position)->x < 9.5);
    portal_test_door_set(world, screen_e(world, "a"), "locked", 1);
    test_bool(drone_reaches(world, "vault", at), true);
    test_assert(fabsf(at[2] - 9) < 0.4f);
    test_flt(drone_door(world, "a"), 0);

    ecs_fini(world);
}

void Drone_stays_behind_locked_doors(void) {
    ecs_world_t *world = drone_world();
    vec3 at;

    portal_test_door_set(world, screen_e(world, "a"), "locked", 1);
    portal_test_door_set(world, screen_e(world, "b"), "locked", 1);
    test_bool(drone_reaches(world, "vault", at), false);
    test_assert(fabsf(at[0] - 5) < 0.8f);

    portal_test_door_set(world, screen_e(world, "b"), "locked", 0);
    test_bool(drone_reaches(world, "vault", at), true);
    test_assert(fabsf(at[2] - 9) < 0.4f);

    ecs_fini(world);
}

void Drone_flies_on_when_carried_off(void) {
    ecs_world_t *world = drone_world();
    ecs_entity_t drone = screen_e(world, "drone");
    vec3 at;

    /* Taken through the door and put down with both locked, with a wall ahead of it */
    portal_test_door_set(world, screen_e(world, "a"), "locked", 1);
    portal_test_door_set(world, screen_e(world, "b"), "locked", 1);
    ecs_set(world, drone, Position, { 9.5, 1.2, 5 });
    screen_run(world, 1);
    ecs_set(world, drone, Position, { 10.5, 1.2, 5 });
    screen_run(world, 1);
    ecs_set(world, drone, Position, { 12, 1.8, 1 });
    screen_run(world, 300);
    test_assert(fabs(ecs_get(world, drone, Position)->x - 15) < 1);
    test_str(ecs_get_name(world, ecs_get_target(world, drone, InSector, 0)), "vault");
    portal_test_door_set(world, screen_e(world, "b"), "locked", 0);
    test_bool(drone_reaches(world, "hall", at), true);

    ecs_fini(world);
}

void Drone_flies_on_when_knocked_aside(void) {
    ecs_world_t *world = drone_world();
    ecs_entity_t drone = screen_e(world, "drone");
    vec3 at;

    /* Beside where it waits for the shut door, too far from that to open it */
    screen_run(world, 50);
    test_flt(drone_door(world, "a"), 0);
    ecs_set(world, drone, Position, { 9.2, 1.8, 1 });
    test_bool(drone_reaches(world, "vault", at), true);

    /* Held up by a wall on its way: put down behind that while it flies home */
    ecs_set(world, drone, Position, { 12, 1.8, 1 });
    test_bool(drone_reaches(world, "hall", at), true);

    ecs_fini(world);
}

void Drone_shown_on_facility_screen(void) {
    ecs_world_t *world = drone_world();
    vec3 at;

    screen_run(world, 3);
    test_str(screen_text(world, "console.facility.body.side.machine.amount"), "HALL");
    test_assert(ecs_lookup(world, "console.facility.body.level_0.map.drone_room_0") != 0);
    test_assert(ecs_lookup(world, "console.facility.body.level_0.map.drone_room_1") == 0);

    test_bool(drone_reaches(world, "vault", at), true);
    screen_run(world, 40);
    test_str(screen_text(world, "console.facility.body.side.machine.amount"), "VAULT");
    test_assert(ecs_lookup(world, "console.facility.body.level_0.map.drone_room_0") == 0);
    test_assert(ecs_lookup(world, "console.facility.body.level_0.map.drone_room_1") != 0);

    /* Its dot is on the map where it is, 6 pixels to the metre and +x to the left */
    const Position *dot = ecs_get(world,
        screen_e(world, "console.facility.body.level_0.map.machine.machine"), Position);
    double x = ecs_get(world, screen_e(world, "drone"), Position)->x;
    test_assert(fabs(dot->x - (10 - x) * 6) < 3);

    ecs_fini(world);
}
