/**
 * @file RouteFollower.c
 * @brief A ship of the physics cruises its route and docks, a quay holds it up, a driver steers it at
 * the helm, and a walker rides it, on the ships of test/assets/controller.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "../../../../src/controllers/controllers.h"
#include "../../../../src/geometry/mesh_cache.h"

/** Seconds of one frame */
#define FOLLOWER_DT (1.0f / 30)

/** Load a scene with a ship into a new world.
 *
 * @param name The scene, in test/assets/controller
 * @return The world
 */
static ecs_world_t* follower_world(
    const char *name)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *file = flecs_asprintf("test/assets/controller/%s.flecs", name);
    char *path = box_app_locate(file);
    test_assert(path != NULL);
    test_assert(ecs_script(world, { .filename = path }) != 0);
    ecs_os_free(path);
    ecs_os_free(file);

    return world;
}

/** Get the state of the ship.
 *
 * @param world The world
 * @return The state
 */
static const RouteStatus* follower_status(
    ecs_world_t *world)
{
    const RouteStatus *s = ecs_get(world, ecs_lookup(world, "ship"), RouteStatus);
    test_assert(s != NULL);

    return s;
}

/** Run frames for a number of seconds.
 *
 * @param world The world
 * @param seconds The seconds
 */
static void follower_run(
    ecs_world_t *world,
    float seconds)
{
    int32_t frames = (int32_t)(seconds / FOLLOWER_DT + 0.5f);
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, FOLLOWER_DT);
    }
}

/** Get how far the ship is from its route.
 *
 * @param world The world
 * @return The distance
 */
static float follower_off(
    ecs_world_t *world)
{
    const RouteStatus *s = follower_status(world);
    box_route_t route;
    vec3 at, place = { s->x, 0, s->z };
    float heading;
    test_assert(box_route_init(ecs_get(world, ecs_lookup(world, "route"), Path3D), &route));
    box_route_at(&route, box_route_nearest(&route, place, 0, route.total), at, &heading);
    box_route_fini(&route);

    return glm_vec3_distance(at, place);
}

/** Run frames until the ship is in a mode.
 *
 * @param world The world
 * @param mode The mode
 * @param seconds The most seconds to run
 * @param dt Seconds of a frame
 * @return How far it was from its route at most
 */
static float follower_until(
    ecs_world_t *world,
    RouteMode mode,
    float seconds,
    float dt)
{
    float most = 0;
    for (float t = 0; t < seconds && follower_status(world)->mode != mode; t += dt) {
        ecs_progress(world, dt);
        most = fmaxf(most, follower_off(world));
    }

    test_int(follower_status(world)->mode, mode);

    return most;
}

/** Test that the ship lies at its stop.
 *
 * @param world The world
 */
static void follower_docked(
    ecs_world_t *world)
{
    const RouteStatus *s = follower_status(world);
    const Position *p = ecs_get(world, ecs_lookup(world, "ship"), Position);
    test_int(s->mode, RouteStopped);
    test_assert(fabsf(s->x) < 0.2f && fabsf(s->z) < 0.2f);
    test_assert(fabsf(s->heading) < 0.02f);
    test_assert(fabs(p->y) < 0.05);
}

/** Send the ship once round its route.
 *
 * @param dt Seconds of a frame
 */
static void follower_round(
    float dt)
{
    ecs_world_t *world = follower_world("route");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_progress(world, dt);
    follower_docked(world);
    follower_until(world, RouteCruising, 3, dt);
    ecs_ensure(world, ship, RouteStop)->wait = 30;

    float off = follower_until(world, RouteStopped, 300, dt);
    test_assert(off < 8);
    for (int32_t i = 0; i < (int32_t)(20 / dt); i ++) {
        ecs_progress(world, dt);
    }

    follower_docked(world);

    ecs_fini(world);
}

void RouteFollower_cruises_and_docks(void) {
    follower_round(FOLLOWER_DT);
}

void RouteFollower_cruises_at_few_frames(void) {
    follower_round(1.0f / 15);
}

void RouteFollower_quay_ahead_stops(void) {
    ecs_world_t *world = follower_world("route");
    ecs_entity_t quay = ecs_insert(world, ecs_value(Position, { 0, 0, 50 }),
        ecs_value(Box, { 40, 6, 10 }));
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_set(world, quay, RigidBody, { .kind = RigidBodyStatic });

    double most = 0;
    bool backs = false;
    for (int32_t i = 0; i < 1500; i ++) {
        ecs_progress(world, FOLLOWER_DT);
        most = fmax(most, ecs_get(world, ship, Position)->z);
        backs |= follower_status(world)->backoff > 0;
    }

    test_assert(most > 34 && most < 35.2);
    test_bool(backs, true);

    ecs_fini(world);
}

/** Put a first person controller of the physics in the world.
 *
 * @param world The world
 * @param x X of the eye
 * @param y Y of the eye
 * @param z Z of the eye
 * @return The controller
 */
static ecs_entity_t follower_walker(
    ecs_world_t *world,
    double x,
    double y,
    double z)
{
    ecs_entity_t fp = ecs_insert(world, ecs_value(Position, { x, y, z }));
    FirstPersonController *c = ecs_ensure(world, fp, FirstPersonController);
    c->ground = -20;
    c->physics = true;

    return fp;
}

/** Get the eye of a first person controller in the frame of the ship.
 *
 * @param world The world
 * @param fp The controller
 * @param out Receives the eye
 */
static void follower_local(
    ecs_world_t *world,
    ecs_entity_t fp,
    vec3 out)
{
    WorldTransform buf;
    mat4 m, inverse;
    const Position *p = ecs_get(world, fp, Position);
    box_transform_mat4(box_transform_world(world, ecs_lookup(world, "ship"), &buf), NULL, m);
    glm_mat4_inv(m, inverse);
    glm_mat4_mulv3(inverse, (vec3){ (float)p->x, (float)p->y, (float)p->z }, 1, out);
}

void RouteFollower_driver_steers_and_lets_go(void) {
    ecs_world_t *world = follower_world("route");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_entity_t fp = ecs_insert(world, ecs_value(Position, { 0.5, 3.8, -6 }));
    FirstPersonController *c = ecs_ensure(world, fp, FirstPersonController);
    c->ground = -20;
    c->physics = true;
    follower_run(world, 1);
    box_input_key_press(world, KeyE, 1);
    follower_run(world, 0.2f);
    test_uint(ecs_get(world, fp, FirstPersonController)->seat, ship);
    test_int(follower_status(world)->mode, RouteDriven);

    box_input_key(world, KeyW, true);
    follower_run(world, 2.2f);
    box_input_key(world, KeyW, false);
    follower_run(world, 10);
    test_flt(ecs_get(world, ship, DriveControls)->move, 1);
    test_assert(ecs_get(world, ship, DriveStatus)->speed > 3);

    box_input_key(world, KeyA, true);
    follower_run(world, 12);
    box_input_key(world, KeyA, false);
    test_assert(follower_status(world)->heading > 0.5f);
    test_assert(follower_off(world) > 10);

    box_input_key_press(world, KeyE, 1);
    follower_run(world, 1);
    vec3 at;
    follower_local(world, fp, at);
    test_uint(ecs_get(world, fp, FirstPersonController)->seat, 0);
    test_uint(ecs_get(world, fp, FirstPersonController)->carrier, ship);
    test_assert(fabsf(at[0] - 1.5f) < 0.2f && fabsf(at[2] + 6) < 0.2f);
    test_int(follower_status(world)->mode, RouteCruising);
    follower_run(world, 60);
    test_assert(follower_off(world) < 6);

    ecs_fini(world);
}

void RouteFollower_helm_on_the_grab_key(void) {
    ecs_world_t *world = follower_world("route");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_entity_t fp = follower_walker(world, 0.5, 3.8, -6);
    ecs_entity_t use = ecs_lookup(world, "box.controllers.first_person.Use");
    ecs_insert(world, ecs_value(Binding, { .action = use, .key = KeyF }));
    follower_run(world, 1);
    for (int32_t i = 0; i < 2; i ++) {
        box_input_key_press(world, KeyF, 1);
        follower_run(world, 1);
        const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
        test_uint(c->seat, i == 0 ? ship : 0);
        test_bool(c->flying, false);
        test_uint(i == 0 ? ship : c->carrier, ship);
    }

    ecs_fini(world);
}

void RouteFollower_walker_rides(void) {
    ecs_world_t *world = follower_world("route");
    ecs_entity_t fp = follower_walker(world, 1, 3.8, 4);
    vec3 start, end;
    follower_run(world, 1);
    follower_local(world, fp, start);
    follower_run(world, 60);
    follower_local(world, fp, end);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_uint(c->carrier, ecs_lookup(world, "ship"));
    test_assert(follower_status(world)->distance > 200);
    test_assert(glm_vec3_distance(start, end) < 0.1f);

    ecs_fini(world);
}

void RouteFollower_hold_stays_dry(void) {
    ecs_world_t *world = follower_world("hold");
    follower_run(world, 0.3f);
    ecs_entity_t fp = follower_walker(world, 1, -0.3, 4);
    ecs_entity_t swimmer = follower_walker(world, 20, 0, 0);
    follower_run(world, 0.5f);

    /* The floor of the hold is deeper than the sea would float the feet, under an open sky */
    for (int32_t i = 0; i < 450; i ++) {
        ecs_progress(world, FOLLOWER_DT);
        const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
        test_bool(c->swimming, false);
        test_bool(c->grounded, true);
    }

    test_int(follower_status(world)->mode, RouteCruising);
    test_assert(follower_status(world)->distance > 20);
    test_bool(ecs_get(world, swimmer, FirstPersonController)->swimming, true);

    ecs_fini(world);
}

void RouteFollower_volume_alone_stays_dry(void) {
    ecs_world_t *world = follower_world("hold");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_remove(world, ship, RouteFollower);
    follower_run(world, 0.3f);

    ecs_entity_t fp = follower_walker(world, 1, -0.3, 4);
    follower_run(world, 1);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, false);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_remove(world, ship, DryVolume);
    follower_run(world, 1);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, true);

    // What a Cutout takes out of the sea is only not drawn: it holds who is under it all the same
    ecs_entity_t sea = ecs_lookup(world, "sea");
    ecs_entity_t cut = ecs_new(world);
    ecs_set(world, cut, Position, { 1, -20, 4 });
    ecs_set(world, cut, Box, { 6, 0.1f, 6 });
    ecs_set(world, cut, Cutout, { .target = sea, .mode = CutProjected, .axis = CutY });
    follower_run(world, 1);
    test_assert(ecs_get(world, sea, ShapeMesh)->cuts != 0);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, true);

    ecs_fini(world);
}

void RouteFollower_invalid_route_stays(void) {
    ecs_world_t *world = follower_world("route");
    ecs_entity_t e = ecs_insert(world, ecs_value(Position, { 60, 0, 0 }),
        ecs_value(RouteFollower, { .cruise = 5 }), ecs_value(RouteStop, { .wait = 1 }));
    follower_run(world, 1);
    test_bool(ecs_get(world, e, RouteStatus)->placed, false);
    test_assert(fabs(ecs_get(world, e, Position)->x - 60) < 1e-6);

    ecs_get_mut(world, e, RouteFollower)->path = ecs_lookup(world, "route");
    ecs_progress(world, FOLLOWER_DT);
    test_int(ecs_get(world, e, RouteStatus)->mode, RouteStopped);
    test_assert(fabs(ecs_get(world, e, Position)->x) < 1e-4);

    ecs_fini(world);
}
