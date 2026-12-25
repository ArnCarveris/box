/**
 * @file Vessel.c
 * @brief A vessel cruises its route and docks, a pilot steers it at the helm, the hull stops at
 * quays, and the autopilot rejoins the route, on the vessel of test/assets/controller/vessel.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Seconds of one frame */
#define VESSEL_DT (0.1f)

/** Load a scene with a vessel into a new world.
 *
 * @param file The scene, from the root of the repository
 * @return The world
 */
static ecs_world_t* vessel_load(
    const char *file)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate(file);
    test_assert(path != NULL);

    ecs_entity_t s = ecs_script(world, {
        .filename = path
    });
    test_assert(s != 0);
    ecs_os_free(path);

    return world;
}

/** Load the vessel scene into a new world.
 *
 * @return The world
 */
static ecs_world_t* vessel_world(void)
{
    return vessel_load("test/assets/controller/vessel.flecs");
}

/** Find the vessel of the scene.
 *
 * @param world The world
 * @return The vessel
 */
static ecs_entity_t vessel_ship(
    ecs_world_t *world)
{
    ecs_entity_t ship = ecs_lookup(world, "ship");
    test_assert(ship != 0);

    return ship;
}

/** Get the state of the vessel.
 *
 * @param world The world
 * @return The state
 */
static const VesselStatus* vessel_status(
    ecs_world_t *world)
{
    const VesselStatus *s = ecs_get(world, vessel_ship(world), VesselStatus);
    test_assert(s != NULL);

    return s;
}

/** Get the controls of the vessel.
 *
 * @param world The world
 * @return The controls
 */
static const VesselControls* vessel_controls(
    ecs_world_t *world)
{
    const VesselControls *c = ecs_get(world, vessel_ship(world), VesselControls);
    test_assert(c != NULL);

    return c;
}

/** Run frames for a number of seconds.
 *
 * @param world The world
 * @param seconds The seconds
 */
static void vessel_run(
    ecs_world_t *world,
    float seconds)
{
    int32_t frames = (int32_t)(seconds / VESSEL_DT + 0.5f);
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, VESSEL_DT);
    }
}

/** Run frames until the vessel is in a mode, at most for a number of seconds.
 *
 * @param world The world
 * @param mode The mode
 * @param seconds The most seconds
 * @return Whether the vessel came into the mode
 */
static bool vessel_until(
    ecs_world_t *world,
    VesselMode mode,
    float seconds)
{
    int32_t frames = (int32_t)(seconds / VESSEL_DT + 0.5f);
    int32_t i = 0;
    while (i < frames && vessel_status(world)->mode != mode) {
        ecs_progress(world, VESSEL_DT);
        i ++;
    }

    return vessel_status(world)->mode == mode;
}

/** Hold a key down for a number of seconds.
 *
 * @param world The world
 * @param key The key
 * @param seconds The seconds
 */
static void vessel_hold(
    ecs_world_t *world,
    Key key,
    float seconds)
{
    box_input_key(world, key, true);
    vessel_run(world, seconds);
    box_input_key(world, key, false);
    ecs_progress(world, VESSEL_DT);
}

/** Put a walker on the stand of the helm and make it take the helm with F.
 *
 * @param world The world
 * @return The walker
 */
static ecs_entity_t vessel_take(
    ecs_world_t *world)
{
    ecs_entity_t fp = ecs_entity(world, { .name = "walker" });
    ecs_set(world, fp, Position, { 0, 3.7f, -6 });
    ecs_add(world, fp, FirstPersonController);
    vessel_run(world, 1);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);

    const VesselStatus *s = vessel_status(world);
    test_assert(s->pilot == fp);
    test_int(s->mode, VesselSteered);
    test_bool(ecs_get(world, fp, FirstPersonController)->flying, false);

    return fp;
}

/** Add a box shape as a quay or a pier at a place, turned about the vertical.
 *
 * @param world The world
 * @param x X of its middle
 * @param z Z of its middle
 * @param yaw Its turn about the vertical
 * @param size Its size
 * @return The box
 */
static ecs_entity_t vessel_quay(
    ecs_world_t *world,
    float x,
    float z,
    float yaw,
    Box size)
{
    ecs_entity_t quay = ecs_new(world);
    ecs_set(world, quay, Position, { x, 0, z });
    ecs_set(world, quay, Rotation, { 0, yaw, 0 });
    ecs_set_ptr(world, quay, Box, &size);

    return quay;
}

void Vessel_cruises_and_docks(void) {
    // controllers/vessel, controllers/route
    ecs_world_t *world = vessel_world();
    ecs_progress(world, VESSEL_DT);

    const VesselStatus *s = vessel_status(world);
    test_int(s->mode, VesselStopped);
    test_assert(fabsf(s->x) < 1e-4f);
    test_assert(fabsf(s->z) < 1e-4f);
    test_assert(fabsf(s->heading) < 1e-3f);

    test_bool(vessel_until(world, VesselCruising, 3), true);
    vessel_run(world, 15);

    s = vessel_status(world);
    test_assert(s->speed > 5.9f && s->speed <= 6.0001f);
    test_assert(s->distance > 30);
    test_assert(s->to_stop > 0);

    float most = 0;
    int32_t frames = 0;
    while (frames < 3000 && vessel_status(world)->mode != VesselStopped) {
        ecs_progress(world, VESSEL_DT);
        most = fmaxf(most, vessel_status(world)->speed);
        frames ++;
    }

    s = vessel_status(world);
    test_int(s->mode, VesselStopped);
    test_assert(most <= 6.0001f);
    test_assert(fabsf(s->x) < 1e-3f);
    test_assert(fabsf(s->z) < 1e-3f);
    test_flt(s->speed, 0);

    const Position *p = ecs_get(world, vessel_ship(world), Position);
    test_assert(fabsf(p->x) < 0.05f);
    test_assert(fabsf(p->z) < 0.05f);

    ecs_fini(world);
}

void Vessel_heading_follows_route(void) {
    // controllers/vessel: the heading follows the direction of travel through the spring
    ecs_world_t *world = vessel_world();
    test_bool(vessel_until(world, VesselCruising, 3), true);
    vessel_run(world, 10);

    float worst = 0;
    float x = vessel_status(world)->x;
    float z = vessel_status(world)->z;
    for (int32_t i = 0; i < 300; i ++) {
        ecs_progress(world, VESSEL_DT);
        const VesselStatus *s = vessel_status(world);
        const Rotation *r = ecs_get(world, vessel_ship(world), Rotation);
        test_assert(fabsf(r->y - s->heading) < 1e-5f);

        float travel = atan2f(s->x - x, s->z - z);
        float error = fabsf(atan2f(sinf(travel - s->heading), cosf(travel - s->heading)));
        worst = fmaxf(worst, error);
        x = s->x;
        z = s->z;
    }

    test_assert(worst < 0.25f);

    ecs_fini(world);
}

void Vessel_linkages_follow(void) {
    // controllers/seat
    ecs_world_t *world = vessel_world();
    test_bool(vessel_until(world, VesselCruising, 3), true);
    vessel_run(world, 20);

    const Rotation *wheel = ecs_get(world, ecs_lookup(world, "ship.wheel"), Rotation);
    const Rotation *lever = ecs_get(world, ecs_lookup(world, "ship.lever"), Rotation);
    const VesselControls *controls = vessel_controls(world);
    test_assert(controls->move[2] > 0.5f);
    test_assert(fabsf(wheel->z + controls->turn[1] * 2.6f) < 1e-4f);
    test_assert(fabsf(lever->x - controls->move[2] * 0.6f) < 1e-4f);

    ecs_fini(world);
}

void Vessel_pilot_moves_and_turns(void) {
    // controllers/seat, controllers/vessel
    ecs_world_t *world = vessel_world();
    ecs_entity_t fp = vessel_take(world);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_assert(c->actions == ecs_lookup(world, "box.controllers.vessel"));

    vessel_hold(world, KeyW, 4);
    const VesselStatus *s = vessel_status(world);
    test_flt(vessel_controls(world)->move[2], 1);
    test_assert(s->speed > 1);

    vessel_run(world, 6);
    float before = vessel_status(world)->heading;
    vessel_hold(world, KeyD, 3);
    s = vessel_status(world);
    test_assert(vessel_controls(world)->turn[1] < -0.9f);
    test_assert(s->spin[1] < -0.01f);
    test_assert(s->heading < before - 0.02f);

    vessel_run(world, 3);
    test_assert(vessel_controls(world)->turn[1] > -0.01f);

    box_input_key_press(world, KeyX, 1);
    vessel_run(world, 0.3f);
    test_flt(vessel_controls(world)->move[2], 0);

    const Position *p = ecs_get(world, fp, Position);
    WorldTransform buf;
    const WorldTransform *w = box_transform_world(world, vessel_ship(world), &buf);
    vec3 eye;
    mat4 w_m;
    box_transform_mat4(w, NULL, w_m);
    glm_mat4_mulv3(w_m, (vec3){ 0, 3.7f, -6 }, 1.0f, eye);
    test_assert(fabsf(p->x - eye[0]) < 0.05f);
    test_assert(fabsf(p->y - eye[1]) < 0.05f);
    test_assert(fabsf(p->z - eye[2]) < 0.05f);

    ecs_fini(world);
}

void Vessel_steerage_reverses_backward(void) {
    // controllers/vessel
    ecs_world_t *world = vessel_world();
    vessel_take(world);

    vessel_hold(world, KeyS, 2);
    test_flt(vessel_controls(world)->move[2], -0.5f);
    vessel_run(world, 6);
    test_assert(vessel_status(world)->speed < -1);

    vessel_hold(world, KeyD, 3);
    const VesselStatus *s = vessel_status(world);
    test_assert(vessel_controls(world)->turn[1] < -0.9f);
    test_assert(s->spin[1] > 0.005f);

    ecs_fini(world);
}

void Vessel_quay_ahead_stops(void) {
    // controllers/hull, controllers/vessel
    ecs_world_t *world = vessel_world();
    vessel_quay(world, 0, 25, 0, (Box){ 40, 3, 6 });
    vessel_take(world);

    vessel_hold(world, KeyW, 3);
    float front = 0;
    for (int32_t i = 0; i < 300; i ++) {
        ecs_progress(world, VESSEL_DT);
        front = fmaxf(front, vessel_status(world)->z + 10);
    }

    const VesselStatus *s = vessel_status(world);
    test_assert(s->bumps > 0);
    test_assert(front < 22.0f + 0.5f);
    test_assert(front > 20.0f);
    test_assert(s->speed < 0.5f);

    ecs_fini(world);
}

void Vessel_turn_into_quay_goes_straight(void) {
    // controllers/hull, controllers/vessel: a turn to port would swing the bow into the quay
    ecs_world_t *world = vessel_world();
    vessel_quay(world, 6.5f, 10, 0, (Box){ 6, 3, 80 });
    vessel_take(world);

    vessel_hold(world, KeyW, 3);
    vessel_run(world, 3);
    float before = vessel_status(world)->heading;
    float z = vessel_status(world)->z;
    vessel_hold(world, KeyA, 4);

    const VesselStatus *s = vessel_status(world);
    test_assert(vessel_controls(world)->turn[1] > 0.9f);
    test_assert(fabsf(s->heading - before) < 0.08f);
    test_assert(s->z > z + 3);

    ecs_fini(world);
}

void Vessel_steers_off_quay(void) {
    // controllers/hull, controllers/vessel: pressed into the quay along its side by a turn to
    // port, the bow swings off it with the rudder to starboard and the vessel leaves
    ecs_world_t *world = vessel_world();
    vessel_quay(world, 4.5f, 30, 0, (Box){ 2, 3, 80 });
    vessel_take(world);

    box_input_key(world, KeyW, true);
    vessel_hold(world, KeyA, 6);
    int32_t bumps = vessel_status(world)->bumps;
    float pinned = vessel_status(world)->heading;
    float z = vessel_status(world)->z;
    test_assert(bumps > 0);

    vessel_hold(world, KeyD, 10);
    box_input_key(world, KeyW, false);

    const VesselStatus *s = vessel_status(world);
    test_assert(s->heading < pinned - 0.05f);
    test_assert(s->z > z + 10);

    ecs_fini(world);
}

void Vessel_open_water_turns(void) {
    // controllers/hull: the same turn with no quay beside the hull
    ecs_world_t *world = vessel_world();
    vessel_take(world);

    vessel_hold(world, KeyW, 3);
    vessel_run(world, 3);
    float before = vessel_status(world)->heading;
    vessel_hold(world, KeyD, 4);

    test_assert(vessel_status(world)->heading < before - 0.2f);

    ecs_fini(world);
}

void Vessel_autopilot_rejoins(void) {
    // controllers/vessel, controllers/seat
    ecs_world_t *world = vessel_world();
    ecs_entity_t fp = vessel_take(world);

    vessel_hold(world, KeyW, 3);
    vessel_run(world, 4);
    vessel_hold(world, KeyA, 4);
    vessel_run(world, 4);

    const VesselStatus *s = vessel_status(world);
    test_assert(fabsf(s->x) > 2);

    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);
    s = vessel_status(world);
    test_int(s->mode, VesselRejoining);
    test_assert(s->pilot == 0);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_assert(c->actions == ecs_lookup(world, "box.controllers.first_person"));

    test_bool(vessel_until(world, VesselCruising, 200), true);
    test_bool(vessel_until(world, VesselStopped, 200), true);

    s = vessel_status(world);
    test_assert(fabsf(s->x) < 1e-3f);
    test_assert(fabsf(s->z) < 1e-3f);

    ecs_fini(world);
}

void Vessel_walker_rides(void) {
    // controllers/vessel, controllers/ride
    ecs_world_t *world = vessel_world();
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 1, 3.7f, 4 });
    ecs_add(world, fp, FirstPersonController);
    vessel_run(world, 1);

    test_bool(vessel_until(world, VesselCruising, 3), true);
    vessel_run(world, 30);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_assert(c->carrier == vessel_ship(world));

    WorldTransform buf;
    const WorldTransform *w = box_transform_world(world, vessel_ship(world), &buf);
    mat4 inverse;
    mat4 w_m;
    box_transform_mat4(w, NULL, w_m);
    glm_mat4_inv(w_m, inverse);

    const Position *p = ecs_get(world, fp, Position);
    vec3 local;
    glm_mat4_mulv3(inverse, (vec3){ p->x, p->y, p->z }, 1.0f, local);
    test_assert(fabsf(local[0] - 1) < 0.05f);
    test_assert(fabsf(local[1] - 3.7f) < 0.05f);
    test_assert(fabsf(local[2] - 4) < 0.05f);

    ecs_fini(world);
}

/** Get how high the feet of a walker are in the frame of the vessel.
 *
 * @param world The world
 * @param fp The walker
 * @return The height of its feet in the frame of the vessel
 */
static float vessel_feet(
    ecs_world_t *world,
    ecs_entity_t fp)
{
    WorldTransform buf;
    const WorldTransform *w = box_transform_world(world, vessel_ship(world), &buf);
    test_assert(w != NULL);

    mat4 inverse;
    mat4 w_m;
    box_transform_mat4(w, NULL, w_m);
    glm_mat4_inv(w_m, inverse);

    const Position *p = ecs_get(world, fp, Position);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    vec3 local;
    glm_mat4_mulv3(inverse, (vec3){ p->x, p->y - c->height, p->z }, 1.0f, local);

    return local[1];
}

void Vessel_pilot_view_turns_with_vessel(void) {
    // controllers/seat, controllers/ride
    ecs_world_t *world = vessel_world();
    ecs_entity_t ship = vessel_ship(world);
    ecs_entity_t fp = vessel_take(world);
    vessel_hold(world, KeyW, 4);
    vessel_run(world, 2);

    /* At the helm the view turns with the vessel, as a walker's on its deck does: steering to
     * starboard, it keeps looking the same way along the vessel */
    float before = ecs_get(world, fp, Rotation)->y - ecs_get(world, ship, Rotation)->y;
    float heading = vessel_status(world)->heading;
    vessel_hold(world, KeyD, 3);
    vessel_run(world, 2);
    test_assert(vessel_status(world)->heading < heading - 0.1f);
    test_assert(vessel_status(world)->pilot == fp);

    float after = ecs_get(world, fp, Rotation)->y - ecs_get(world, ship, Rotation)->y;
    test_assert(fabsf(after - before) < 0.01f);

    /* And keeps turning with it once it lets go */
    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);
    test_assert(vessel_status(world)->pilot == 0);
    before = ecs_get(world, fp, Rotation)->y - ecs_get(world, ship, Rotation)->y;
    test_assert(fabsf(before - after) < 0.01f);

    ecs_fini(world);
}

void Vessel_pilot_lets_go_holding_use(void) {
    // controllers/seat, controllers/first_person
    ecs_world_t *world = vessel_world();
    ecs_entity_t ship = vessel_ship(world);
    ecs_entity_t fp = vessel_take(world);
    vessel_hold(world, KeyW, 4);
    vessel_run(world, 2);
    test_assert(vessel_status(world)->speed > 3);

    /* F held over several frames, as a key is pressed by hand: the walker lets go of the helm,
     * and Fly, on the same key, does not take it off the deck the vessel carries on */
    box_input_key(world, KeyF, true);
    int32_t flown = 0, off = 0, away = 0;
    float worst = 0;
    for (int32_t i = 0; i < 25; i ++) {
        if (i == 5) {
            box_input_key(world, KeyF, false);
        }

        ecs_progress(world, VESSEL_DT);
        const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
        flown += c->flying;
        off += !c->grounded;
        away += c->carrier != ship;
        worst = fmaxf(worst, fabsf(vessel_feet(world, fp) - 2));
    }

    const VesselStatus *s = vessel_status(world);
    test_assert(s->pilot == 0);
    test_assert(s->mode != VesselSteered);
    test_int(flown, 0);
    test_int(off, 0);
    test_int(away, 0);
    test_assert(worst < 0.02f);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_assert(c->actions == ecs_lookup(world, "box.controllers.first_person"));

    /* It walks off from the stand, still on the deck */
    vessel_hold(world, KeyS, 0.5f);
    vessel_run(world, 1);
    c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->flying, false);
    test_bool(c->grounded, true);
    test_assert(c->carrier == ship);
    test_assert(fabsf(vessel_feet(world, fp) - 2) < 0.02f);

    ecs_fini(world);
}

/** Put a first person controller in the world with its eye at a point, its ground plane far
 * below the floors of the scene.
 *
 * @param world The world
 * @param x X of the eye
 * @param y Y of the eye
 * @param z Z of the eye
 * @return The controller
 */
static ecs_entity_t vessel_walker(
    ecs_world_t *world,
    float x,
    float y,
    float z)
{
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { x, y, z });
    ecs_ensure(world, fp, FirstPersonController)->ground = -20;
    ecs_modified(world, fp, FirstPersonController);

    return fp;
}

/** Get the eye of a first person controller in the frame of the vessel.
 *
 * @param world The world
 * @param fp The controller
 * @param out Receives the eye
 */
static void vessel_local(
    ecs_world_t *world,
    ecs_entity_t fp,
    vec3 out)
{
    WorldTransform buf;
    const WorldTransform *w = box_transform_world(world, vessel_ship(world), &buf);
    mat4 inverse;
    mat4 w_m;
    box_transform_mat4(w, NULL, w_m);
    glm_mat4_inv(w_m, inverse);

    const Position *p = ecs_get(world, fp, Position);
    glm_mat4_mulv3(inverse, (vec3){ p->x, p->y, p->z }, 1.0f, out);
}

void Vessel_hold_stays_dry(void) {
    // controllers/water, controllers/hull
    ecs_world_t *world = vessel_load("test/assets/controller/hold.flecs");
    ecs_entity_t ship = vessel_ship(world);
    vessel_run(world, 0.3f);

    ecs_entity_t fp = vessel_walker(world, 1, -0.3f, 4);
    ecs_entity_t swimmer = vessel_walker(world, 20, 0, 0);
    vessel_run(world, 0.5f);

    vec3 start;
    vessel_local(world, fp, start);
    test_assert(fabsf(start[1] + 0.3f) < 0.01f);

    /* The floor of the hold is 0.7 m below where the sea would float the feet, under an open sky:
     * the sea outside the hull does not reach the walker, which stands where it stood on the ship,
     * every frame, as the ship heaves and sails; the swimmer beside the ship swims */
    for (int32_t i = 0; i < 150; i ++) {
        ecs_progress(world, VESSEL_DT);
        const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
        test_bool(c->swimming, false);
        test_bool(c->grounded, true);
        test_assert(c->carrier == ship);

        vec3 local;
        vessel_local(world, fp, local);
        test_assert(glm_vec3_distance(local, start) < 0.01f);
    }

    test_int(vessel_status(world)->mode, VesselCruising);
    test_assert(vessel_status(world)->distance > 20);
    test_bool(ecs_get(world, swimmer, FirstPersonController)->swimming, true);

    ecs_fini(world);
}

void Vessel_quay_of_other_sector_passes(void) {
    // controllers/hull, controllers/vessel
    /* Where a quay of a sector at the place of the vessel does not stop it, one that is outdoors
     * as the vessel is does */
    ecs_world_t *world = vessel_world();
    int32_t i;

    test_int(ecs_script_run(world, "sector",
        "using box.view\n"
        "using box.portal\n"
        "other {\n"
        "  Sector\n"
        "  SectorApart\n"
        "  AreaVolume: {shape: [{-90, -90}, {90, -90}, {90, 90}, {-90, 90}], height: 20}\n"
        "}\n", NULL), 0);
    ecs_entity_t quay = vessel_quay(world, 0, 25, 0, (Box){ 40, 3, 6 });
    ecs_add_pair(world, quay, InSector, ecs_lookup(world, "other"));
    vessel_quay(world, 0, 60, 0, (Box){ 40, 3, 6 });
    vessel_take(world);

    vessel_hold(world, KeyW, 3);
    float front = 0;
    for (i = 0; i < 600; i ++) {
        ecs_progress(world, VESSEL_DT);
        front = fmaxf(front, vessel_status(world)->z + 10);
    }

    test_assert(vessel_status(world)->bumps > 0);
    test_assert(front > 55.0f);
    test_assert(front < 57.0f + 0.5f);

    ecs_fini(world);
}

/** Add a vessel of another kind to the vessel scene, away from the ship of the scene.
 *
 * @param world The world
 * @param parts Its components and children, as script
 * @return The vessel
 */
static ecs_entity_t vessel_other(
    ecs_world_t *world,
    const char *parts)
{
    char *script = flecs_asprintf(
        "using box.transform\n"
        "using box.geometry\n"
        "using box.controllers\n"
        "slope {\n"
        "  Path3D: {start: {300, 10, 0}, segments: [\n"
        "    {kind: Line, end: {300, 30, 100}}, {kind: Line, end: {400, 30, 100}},\n"
        "    {kind: Line, end: {400, 10, 0}}], closed: true}\n"
        "}\n"
        "other {\n"
        "  Position: {60, 10, 30}\n"
        "  Vessel\n"
        "  %s\n"
        "}\n", parts);
    test_int(ecs_script_run(world, "other", script, NULL), 0);
    ecs_os_free(script);

    return ecs_lookup(world, "other");
}

/** Set the controls of a vessel, as a script or a game does, and run frames.
 *
 * @param world The world
 * @param e The vessel
 * @param controls The controls
 * @param seconds The seconds
 * @return Its state after them
 */
static const VesselStatus* vessel_steer(
    ecs_world_t *world,
    ecs_entity_t e,
    VesselControls controls,
    float seconds)
{
    ecs_set_ptr(world, e, VesselControls, &controls);
    vessel_run(world, seconds);

    return ecs_get(world, e, VesselStatus);
}

void Vessel_parts_have_defaults(void) {
    // controllers/vessel, controllers/autopilot, controllers/seat: the constructors
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Vessel);
    test_assert(ecs_has(world, e, VesselStatus));
    test_assert(ecs_has(world, e, VesselControls));
    test_assert(ecs_has(world, e, DynamicTransform));
    test_assert(!ecs_has(world, e, VesselRoute));
    test_assert(!ecs_has(world, e, VesselSway));
    test_assert(!ecs_has(world, e, VesselHull));
    test_assert(!ecs_has(world, e, VesselSeat));
    ecs_add(world, e, VesselRoute);
    ecs_add(world, e, VesselSeat);

    const VesselDrive *drive = ecs_get(world, e, VesselDrive);
    test_flt(drive->max_speed[2], 0);
    test_flt(drive->max_turn[1], 0);
    test_flt(drive->reverse, 1);
    test_flt(drive->accel, 1);
    test_flt(drive->turn_response, 1);
    test_flt(drive->steerage, 0);

    const VesselRoute *route = ecs_get(world, e, VesselRoute);
    test_flt(route->yaw_response, 2.5f);
    test_flt(route->lookahead, 10);

    const VesselSeat *seat = ecs_get(world, e, VesselSeat);
    test_flt(seat->reach, 1.4f);
    test_flt(seat->move_rate[2], 1);
    test_flt(seat->move_return[2], 1);
    test_flt(seat->turn_rate[1], 1);
    test_flt(seat->turn_return[1], 1);
    test_assert(seat->actions == ecs_lookup(world, "box.controllers.vessel"));

    ecs_fini(world);
}

void Vessel_without_route_stays_in_place(void) {
    // controllers/vessel: it starts where it is put, tilt included, and a sway rocks it there
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "Rotation: {0.1, 0.5, 0.2}\n VesselDrive: {pivot: {1, 0.5, 2}}");
    vessel_run(world, 10);

    const Position *p = ecs_get(world, e, Position);
    const Rotation *r = ecs_get(world, e, Rotation);
    test_int(ecs_get(world, e, VesselStatus)->mode, VesselSteered);
    test_assert(fabs(p->x - 60) < 1e-3 && fabs(p->y - 10) < 1e-3 && fabs(p->z - 30) < 1e-3);
    test_assert(fabsf(r->x - 0.1f) < 1e-4f);
    test_assert(fabsf(r->y - 0.5f) < 1e-4f);
    test_assert(fabsf(r->z - 0.2f) < 1e-4f);

    ecs_set(world, e, VesselSway, { .pitch = 0.02f, .roll = 0.03f, .heave = 0.25f });
    float heave = 0;
    for (int32_t i = 0; i < 300; i ++) {
        ecs_progress(world, VESSEL_DT);
        heave = fmaxf(heave, fabsf((float)ecs_get(world, e, Position)->y - 10));
    }

    test_assert(heave > 0.03f && heave < 0.4f);

    ecs_fini(world);
}

void Vessel_without_route_comes_to_rest(void) {
    // controllers/seat, controllers/drive: a pilot drives off, and lets go
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {0, 0, 8}, max_turn: {0, 0.5, 0}, steerage: 2}\n"
        "  VesselSeat: {}\n"
        "  floor { Position: {0, -0.5, 0}; Box: {4, 1, 4} }");
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 60, 11.7f, 30 });
    ecs_add(world, fp, FirstPersonController);
    vessel_run(world, 1);

    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);
    test_assert(ecs_get(world, e, VesselStatus)->pilot == fp);
    test_assert(vessel_status(world)->pilot == 0);

    vessel_hold(world, KeyW, 6);
    const VesselStatus *s = ecs_get(world, e, VesselStatus);
    test_assert(s->speed > 2);
    test_assert(s->z > 32);

    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 20);
    s = ecs_get(world, e, VesselStatus);
    test_assert(s->pilot == 0);
    test_int(s->mode, VesselSteered);
    test_flt(s->speed, 0);
    test_assert(ecs_get(world, fp, FirstPersonController)->actions ==
        ecs_lookup(world, "box.controllers.first_person"));

    ecs_fini(world);
}

void Vessel_losing_seat_frees_pilot(void) {
    // controllers/seat
    ecs_world_t *world = vessel_world();
    ecs_entity_t fp = vessel_take(world);
    ecs_remove(world, vessel_ship(world), VesselSeat);
    vessel_run(world, 0.3f);

    test_assert(vessel_status(world)->pilot == 0);
    test_assert(vessel_status(world)->mode != VesselSteered);
    test_assert(ecs_get(world, fp, FirstPersonController)->actions ==
        ecs_lookup(world, "box.controllers.first_person"));

    ecs_fini(world);
}

void Vessel_invalid_route_stays(void) {
    // controllers/vessel: a route whose path is not there yet is not a vessel without a route
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world, "VesselRoute: {wait: 1}");
    vessel_run(world, 3);
    test_bool(ecs_get(world, e, VesselStatus)->placed, false);
    test_assert(fabs(ecs_get(world, e, Position)->x - 60) < 1e-6);

    ecs_get_mut(world, e, VesselRoute)->path = ecs_lookup(world, "route");
    ecs_progress(world, VESSEL_DT);
    const VesselStatus *s = ecs_get(world, e, VesselStatus);
    test_int(s->mode, VesselStopped);
    test_assert(fabsf(s->x) < 1e-4f);

    ecs_fini(world);
}

void Vessel_hull_alone_stays_dry(void) {
    // controllers/water, controllers/hull: a hull that is no vessel keeps the sea out too
    ecs_world_t *world = vessel_load("test/assets/controller/hold.flecs");
    ecs_entity_t ship = vessel_ship(world);
    ecs_remove(world, ship, Vessel);
    vessel_run(world, 0.3f);

    ecs_entity_t fp = vessel_walker(world, 1, -0.3f, 4);
    vessel_run(world, 1);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, false);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_remove(world, ship, VesselHull);
    vessel_run(world, 1);
    test_bool(ecs_get(world, fp, FirstPersonController)->swimming, true);

    ecs_fini(world);
}

void Vessel_bus_turns_only_rolling(void) {
    // controllers/drive: steered by its controls alone, with the steerage of wheels
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {0, 0, 14}, max_turn: {0, 0.6, 0}, accel: 2, steerage: 3}");
    const VesselStatus *s = vessel_steer(world, e, (VesselControls){ .turn = { 0, 1, 0 } }, 3);
    test_assert(fabsf(s->heading) < 1e-4f);

    s = vessel_steer(world, e, (VesselControls){ { 0, 0, 0.5f }, { 0, 1, 0 } }, 3);
    test_assert(s->heading > 0.3f);
    test_assert(fabsf(s->speed - 7) < 1e-3f);
    test_assert(fabsf(s->y - 10) < 1e-4f);

    ecs_fini(world);
}

void Vessel_helicopter_flies_over_and_lands(void) {
    // controllers/drive, controllers/hull
    ecs_world_t *world = vessel_world();
    vessel_quay(world, 60, 30, 0, (Box){ 60, 2, 60 });
    vessel_quay(world, 60, 90, 0, (Box){ 60, 30, 20 });
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {6, 5, 20}, max_turn: {0, 1, 0}, accel: 4}\n"
        "  VesselHull: {outline: hull_outline, bottom: -1, top: 2}");

    /* Lands on the ground, whose top is at 1, without a bump */
    const VesselStatus *s = vessel_steer(world, e, (VesselControls){ .move = { 0, -1, 0 } }, 15);
    test_assert(s->y >= 2 - 1e-3f && s->y < 2.3f);
    test_int(s->bumps, 0);

    /* Rises straight up and turns on the spot, half a turn and back */
    s = vessel_steer(world, e, (VesselControls){ { 0, 1, 0 }, { 0, 1, 0 } }, 4);
    test_assert(s->y > 15);
    test_assert(s->heading > 1);
    test_assert(fabsf(s->x - 60) < 1e-3f && fabsf(s->z - 30) < 1e-3f);
    s = vessel_steer(world, e, (VesselControls){ .turn = { 0, 0, 0 } }, 5);
    ecs_get_mut(world, e, VesselStatus)->heading = 0;

    /* Passes over the building, whose top is at 15, and slides sideways past it */
    s = vessel_steer(world, e, (VesselControls){ .move = { 0, 0, 1 } }, 8);
    test_assert(s->y > 16.3f);
    test_assert(s->z > 110);
    test_int(s->bumps, 0);
    s = vessel_steer(world, e, (VesselControls){ .move = { 1, 0, 0 } }, 6);
    test_assert(s->x > 70);

    /* Rises to a roof whose underside is 5 above its top, and no further */
    s = vessel_steer(world, e, (VesselControls){ .move = { 0, 0, 0 } }, 5);
    float y = s->y;
    ecs_entity_t roof = vessel_quay(world, s->x, s->z, 0, (Box){ 40, 2, 40 });
    ecs_set(world, roof, Position, { s->x, y + 8, s->z });
    s = vessel_steer(world, e, (VesselControls){ .move = { 0, 1, 0 } }, 5);
    test_assert(s->y > y + 4.5f && s->y <= y + 5 + 1e-3f);
    test_int(s->bumps, 0);

    ecs_fini(world);
}

void Vessel_reverse_limits_controls(void) {
    // controllers/drive, controllers/autopilot: whoever writes the controls
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world, "VesselDrive: {max_speed: {0, 0, 10}, reverse: 0}");
    const VesselStatus *s = vessel_steer(world, e, (VesselControls){ .move = { 0, 0, -1 } }, 3);
    test_flt(s->speed, 0);

    ecs_get_mut(world, e, VesselDrive)->reverse = 0.2f;
    s = vessel_steer(world, e, (VesselControls){ .move = { 0, 0, -1 } }, 5);
    test_assert(fabsf(s->speed + 2) < 1e-3f);

    ecs_fini(world);
}

void Vessel_pilot_moves_every_axis(void) {
    // controllers/seat, controllers/autopilot: each action its axis and way, then back on a route
    static const struct { Key key; int32_t axis; float way; } keys[] = {
        { KeyZ, 0, 1 }, { KeyC, 0, -1 }, { KeyE, 1, 1 }, { KeyQ, 1, -1 }, { KeyW, 2, 1 },
        { KeyS, 2, -1 }, { KeyI, 3, 1 }, { KeyK, 3, -1 }, { KeyA, 4, 1 }, { KeyD, 4, -1 },
        { KeyL, 5, 1 }, { KeyJ, 5, -1 }
    };
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {5, 5, 20}, max_turn: {0.5, 1, 0.5}, cruise: 10, accel: 4}\n"
        "  VesselRoute: {path: slope, wait: 100}\n"
        "  VesselSeat: {}\n"
        "  floor { Position: {0, -0.5, 0}; Box: {4, 1, 4} }");
    ecs_entity_t fp = ecs_new(world);
    vessel_run(world, 0.1f);
    ecs_set(world, fp, Position, { 300, 11.7f, 0 });
    ecs_add(world, fp, FirstPersonController);
    vessel_run(world, 1);
    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);
    test_assert(ecs_get(world, e, VesselStatus)->pilot == fp);

    for (int32_t i = 0; i < 12; i ++) {
        box_input_key(world, keys[i].key, true);
        vessel_run(world, 0.3f);
        const VesselControls *c = ecs_get(world, e, VesselControls);
        for (int32_t k = 0; k < 6; k ++) {
            float control = k < 3 ? c->move[k] : c->turn[k - 3];
            test_assert(k == keys[i].axis ? control * keys[i].way > 0.2f : control == 0);
        }

        box_input_key(world, keys[i].key, false);
        vessel_run(world, 0.5f);
    }

    /* Let go high above the route, it comes down to it: only within 3 of it does it cruise */
    float y = ecs_get(world, e, VesselStatus)->y;
    vessel_hold(world, KeyE, 5);
    test_assert(ecs_get(world, e, VesselStatus)->y > y + 15);
    box_input_key_press(world, KeyF, 1);
    vessel_run(world, 0.3f);
    test_int(ecs_get(world, e, VesselStatus)->mode, VesselRejoining);
    for (int32_t i = 0; i < 60 * 60; i ++) {
        ecs_progress(world, VESSEL_DT);
        if (ecs_get(world, e, VesselStatus)->mode == VesselCruising) {
            break;
        }
    }

    const VesselStatus *s = ecs_get(world, e, VesselStatus);
    test_int(s->mode, VesselCruising);
    test_assert(s->y > 7 && s->y < 33);
    test_assert(fabsf(s->tilt[0]) < 0.05f && fabsf(s->tilt[1]) < 0.05f);

    ecs_fini(world);
}

void Vessel_submarine_dives_to_ground(void) {
    // controllers/drive, controllers/hull, controllers/water: in the sea of the scene, whose
    // surface is at 0, down to ground whose top is at -8
    ecs_world_t *world = vessel_load("test/assets/controller/hold.flecs");
    ecs_entity_t ground = vessel_quay(world, 60, 30, 0, (Box){ 60, 2, 60 });
    ecs_set(world, ground, Position, { 60, -9, 30 });
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {0, 2, 6}, max_turn: {0, 0.2, 0}, steerage: 2}\n"
        "  VesselHull: {outline: hull_outline, bottom: -1, top: 3}\n"
        "  floor { Position: {0, -0.5, 0}; Box: {6, 1, 20} }");
    ecs_entity_t fp = vessel_walker(world, 60, 11.7f, 30);
    vessel_run(world, 1);
    test_assert(ecs_get(world, fp, FirstPersonController)->carrier == e);

    const VesselStatus *s = vessel_steer(world, e, (VesselControls){ .move = { 0, -1, 0 } }, 20);
    test_assert(s->y >= -7 - 1e-3f && s->y < -6.8f);
    test_int(s->bumps, 0);

    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->swimming, false);
    test_bool(c->grounded, true);
    test_assert(c->carrier == e);

    ecs_fini(world);
}

void Vessel_plane_climbs_and_banks(void) {
    // controllers/drive, controllers/vessel: the nose up climbs, and a turn leans it inward
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {0, 0, 60}, max_turn: {0.3, 0.3, 1}, cruise: 50, accel: 20,\n"
        "    steerage: 40}\n"
        "  VesselSway: {lean: 0.1, max_lean: 0.6}");
    const VesselStatus *s = vessel_steer(world, e,
        (VesselControls){ .move = { 0, 0, 1 }, .turn = { -1, 0, 0 } }, 4);
    test_assert(s->tilt[0] > 0.3f);
    test_assert(s->y > 20);
    test_assert(ecs_get(world, e, Rotation)->x < -0.3f);

    /* The nose to the left rolls it to the left, about the forward axis against the clock */
    s = vessel_steer(world, e, (VesselControls){ { 0, 0, 1 }, { 0, 1, 0 } }, 4);
    test_assert(s->heading > 0.3f);
    test_assert(s->roll < -0.3f);

    ecs_fini(world);
}

void Vessel_train_keeps_to_its_route(void) {
    // controllers/autopilot: bound to a route up a slope, steered or not
    ecs_world_t *world = vessel_world();
    ecs_entity_t e = vessel_other(world,
        "VesselDrive: {max_speed: {5, 5, 20}, max_turn: {0, 1, 0}, cruise: 10, accel: 2}\n"
        "  VesselRoute: {path: slope, wait: 1}\n"
        "  VesselRouteBound");
    vessel_run(world, 8);
    const VesselStatus *s = ecs_get(world, e, VesselStatus);
    test_int(s->mode, VesselCruising);
    test_assert(s->z > 20 && s->z < 100);
    test_assert(fabsf(s->x - 300) < 1e-3f);
    test_assert(fabsf(s->y - (10 + s->z * 0.2f)) < 1e-2f);
    test_assert(fabsf(s->tilt[0] - atanf(0.2f)) < 1e-2f);

    /* Steered, it moves along the route only, whatever it is asked for */
    ecs_get_mut(world, e, VesselStatus)->mode = VesselSteered;
    float z = s->z;
    s = vessel_steer(world, e, (VesselControls){ { 1, 1, -0.2f }, { 0, 1, 0 } }, 9);
    test_int(s->mode, VesselSteered);
    test_assert(s->speed < 0);
    test_assert(s->z < z + 25);
    test_assert(fabsf(s->x - 300) < 1e-3f);
    test_assert(fabsf(s->y - (10 + s->z * 0.2f)) < 1e-2f);

    ecs_fini(world);
}
