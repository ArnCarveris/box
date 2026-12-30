/**
 * @file Walker.c
 * @brief The first person walker of the portal bunker: high steps, ladders, swimming, triangle
 * colliders and running, on the courses of test/assets/controller/walker.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Frame time of the tests */
#define WALKER_DT (1.0f / 60.0f)

/** Eye height of the walker */
#define WALKER_EYE (1.65f)

/** Load a script of courses into a new world.
 *
 * @param file The script, from the root of the repository
 * @return The world
 */
static ecs_world_t* walker_load(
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

/** Load the courses into a new world.
 *
 * @return The world
 */
static ecs_world_t* walker_world(void) {
    return walker_load("test/assets/controller/walker.flecs");
}

/** Create a walker with the original demo's tuning, its eye at a position.
 *
 * @param world The world
 * @param x Eye x
 * @param y Eye y
 * @param z Eye z
 * @param yaw Yaw, 0 walks along -z
 * @return The walker
 */
static ecs_entity_t walker_new(
    ecs_world_t *world,
    float x,
    float y,
    float z,
    float yaw)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { x, y, z });
    ecs_set(world, e, Rotation, { 0, yaw, 0 });

    FirstPersonController *c = ecs_ensure(world, e, FirstPersonController);
    c->speed = 4.2f;
    c->run_speed = 7.5f;
    c->eye = WALKER_EYE;
    c->step = 0.55f;
    c->ladder_speed = 2.4f;
    ecs_modified(world, e, FirstPersonController);

    return e;
}

/** Run frames of the world.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void walker_run(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, WALKER_DT);
    }
}

/** Get the height of the feet of a walker: its eye, less the height of the eye above them.
 *
 * @param world The world
 * @param e The walker
 * @return The height of the feet
 */
static float walker_feet(
    ecs_world_t *world,
    ecs_entity_t e)
{
    float height = ecs_get(world, e, FirstPersonController)->height;
    return ecs_get(world, e, Position)->y - (height > 0 ? height : WALKER_EYE);
}

/** Get the controller of a walker.
 *
 * @param world The world
 * @param e The walker
 * @return The controller
 */
static const FirstPersonController* walker_get(
    ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_get(world, e, FirstPersonController);
}

void Walker_high_step(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 0, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 40);

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -2.3f);
    test_assert(fabsf(walker_feet(world, fp) - 0.5f) < 0.01f);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_step_eases(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 0, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    /* Up onto the ledge and down off it again: the feet step, the eye follows them */
    float y = ecs_get(world, fp, Position)->y;
    float most = 0, top = 0;
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 90; i ++) {
        walker_run(world, 1);
        float now = ecs_get(world, fp, Position)->y;
        most = fmaxf(most, fabsf(now - y));
        top = fmaxf(top, walker_feet(world, fp));
        y = now;
    }

    test_assert(ecs_get(world, fp, Position)->z < -5);
    test_assert(fabsf(top - 0.5f) < 0.01f);
    test_assert(most < 0.1f);

    box_input_key(world, KeyW, false);
    walker_run(world, 60);
    test_assert(fabsf(walker_feet(world, fp)) < 0.01f);
    test_assert(fabsf(ecs_get(world, fp, Position)->y - WALKER_EYE) < 0.01f);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_high_step_needs_step(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 0, WALKER_EYE, 0, 0);
    ecs_ensure(world, fp, FirstPersonController)->step = 0.3f;
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 40);

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -1.75f);
    test_assert(fabsf(walker_feet(world, fp)) < 0.01f);

    ecs_fini(world);
}

void Walker_short_treads(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 10, WALKER_EYE, -0.5f, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 65);

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -4);
    test_assert(fabsf(walker_feet(world, fp) - 1.5f) < 0.01f);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_ladder_climb(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 20, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 45);

    test_bool(walker_get(world, fp)->climbing, true);
    test_assert(walker_feet(world, fp) > 1);
    test_assert(walker_feet(world, fp) < 2.5f);

    walker_run(world, 80);

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -1.5f);
    test_assert(fabsf(walker_feet(world, fp) - 3.5f) < 0.01f);
    test_bool(walker_get(world, fp)->climbing, false);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_ladder_down(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 20, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 50);
    box_input_key(world, KeyW, false);
    box_input_key(world, KeyS, true);
    ecs_progress(world, WALKER_DT);
    float high = walker_feet(world, fp);
    walker_run(world, 20);

    test_bool(walker_get(world, fp)->climbing, true);
    test_assert(walker_feet(world, fp) < high - 0.6f);

    walker_run(world, 120);

    test_assert(fabsf(walker_feet(world, fp)) < 0.01f);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_ladder_needs_climbable(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 30, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    walker_run(world, 60);

    test_bool(walker_get(world, fp)->climbing, false);
    test_assert(fabsf(walker_feet(world, fp)) < 0.01f);

    ecs_fini(world);
}

void Walker_ladder_top_walks(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 170, 3 + WALKER_EYE, 0, 0);
    walker_run(world, 10);
    test_bool(walker_get(world, fp)->grounded, true);

    /* Up to the edge of the hatch: the rails of its ladder stand 1 cm proud of the floor, within
     * reach, and Forward walks on the floor without taking hold of them */
    box_input_key(world, KeyW, true);
    int32_t frames = 0;
    while (ecs_get(world, fp, Position)->z > -2.65f && frames < 120) {
        walker_run(world, 1);
        frames ++;
        test_bool(walker_get(world, fp)->climbing, false);
        test_bool(walker_get(world, fp)->grounded, true);
        test_assert(fabsf(ecs_get(world, fp, Position)->y - 3 - WALKER_EYE) < 0.01f);
    }

    test_assert(frames < 120);

    ecs_fini(world);
}

void Walker_ladder_top_steps_off(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 170, WALKER_EYE, -3.5f, GLM_PIf);
    walker_run(world, 10);

    /* Up the ladder of the hatch from below and off its top onto the floor: the eye rises, drops
     * no more than the 1 cm the rails stand proud of the floor, nor rises over its height on the
     * floor, and the walker takes hold of the ladder once, without falling off its top */
    box_input_key(world, KeyW, true);
    float y = ecs_get(world, fp, Position)->y;
    float drop = 0, most = 0;
    int32_t holds = 0;
    bool held = false;
    for (int32_t i = 0; i < 150; i ++) {
        walker_run(world, 1);
        float now = ecs_get(world, fp, Position)->y;
        bool climbing = walker_get(world, fp)->climbing;
        drop = fmaxf(drop, y - now);
        most = fmaxf(most, now);
        holds += climbing && !held;
        held = climbing;
        y = now;
    }

    test_int(holds, 1);
    test_assert(drop < 0.015f);
    test_assert(most < 3 + WALKER_EYE + 0.02f);
    test_bool(walker_get(world, fp)->grounded, true);
    test_assert(fabsf(walker_feet(world, fp) - 3) < 0.01f);
    test_assert(ecs_get(world, fp, Position)->z > -2);

    ecs_fini(world);
}

void Walker_ladder_framed_top_steps_off(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 180, WALKER_EYE, -3.5f, GLM_PIf);
    walker_run(world, 10);

    /* Up the ladder of the framed hatch, over its frame and down onto the floor: the walker takes
     * hold of the ladder once, and steps down off the frame without taking hold of it again */
    box_input_key(world, KeyW, true);
    int32_t holds = 0;
    bool held = false;
    for (int32_t i = 0; i < 150; i ++) {
        walker_run(world, 1);
        bool climbing = walker_get(world, fp)->climbing;
        holds += climbing && !held;
        held = climbing;
    }

    test_int(holds, 1);
    test_bool(walker_get(world, fp)->grounded, true);
    test_assert(fabsf(walker_feet(world, fp) - 3) < 0.01f);
    test_assert(ecs_get(world, fp, Position)->z > -2);

    ecs_fini(world);
}

/** Turning rate of the ship of the ladder tests, radians per second */
#define WALKER_SHIP_TURN (0.6f)

/** Speed of the ship of the ladder tests, units per second */
#define WALKER_SHIP_SPEED (9.0f)

/** Sail the ship of test/assets/controller/ship_ladder.flecs to where it is at a time: at full
 * speed along a turn, heaving on a swell, heeled over and pitching when it heels.
 *
 * @param world The world
 * @param ship The ship
 * @param t Seconds since it set off
 * @param heel Radians it heels over, about its length
 * @param m Receives its transform
 */
static void walker_sail(
    ecs_world_t *world,
    ecs_entity_t ship,
    float t,
    float heel,
    mat4 m)
{
    float yaw = WALKER_SHIP_TURN * t;
    float r = WALKER_SHIP_SPEED / WALKER_SHIP_TURN;
    Position p = { r * (cosf(yaw) - 1), 0.3f * sinf(1.3f * t), -r * sinf(yaw) };
    Rotation q = { 0.3f * heel * sinf(0.9f * t), yaw, heel };
    ecs_set_ptr(world, ship, Position, &p);
    ecs_set_ptr(world, ship, Rotation, &q);
    glm_translate_make(m, (vec3){ p.x, p.y, p.z });
    mat4 turn;
    glm_euler_yxz((vec3){ q.x, q.y, q.z }, turn);
    glm_mat4_mul(m, turn, m);
}

/** Get where the feet of a walker are in the frame of a transform.
 *
 * @param world The world
 * @param e The walker
 * @param m The transform
 * @param out Receives the feet in its frame
 */
static void walker_local(
    ecs_world_t *world,
    ecs_entity_t e,
    mat4 m,
    vec3 out)
{
    const Position *p = ecs_get(world, e, Position);
    mat4 inv;
    glm_mat4_inv(m, inv);
    glm_mat4_mulv3(inv, (vec3){ p->x, walker_feet(world, e), p->z }, 1.0f, out);
}

/** Put a walker on the far floor of the ship of test/assets/controller/ship_ladder.flecs,
 * facing its hatch, and let it settle.
 *
 * @param world The world
 * @param m Transform of the ship
 * @return The walker
 */
static ecs_entity_t walker_aboard(
    ecs_world_t *world,
    mat4 m)
{
    vec3 feet;
    glm_mat4_mulv3(m, (vec3){ 0, 10, -4.5f }, 1.0f, feet);
    ecs_entity_t e = walker_new(world, feet[0], feet[1] + WALKER_EYE, feet[2], GLM_PIf);
    walker_run(world, 10);
    test_assert(walker_get(world, e)->carrier == ecs_lookup(world, "ship"));

    return e;
}

void Walker_ladder_on_ship(void) {
    // controllers/walker
    ecs_world_t *still = walker_load("test/assets/controller/ship_ladder.flecs");
    ecs_world_t *world = walker_load("test/assets/controller/ship_ladder.flecs");
    ecs_entity_t still_ship = ecs_lookup(still, "ship");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    mat4 rest, m;
    vec3 a, b;
    glm_mat4_identity(rest);
    walker_sail(world, ship, 0, 0, m);
    ecs_entity_t still_fp = walker_aboard(still, rest);
    ecs_entity_t fp = walker_aboard(world, m);

    /* On the far floor, facing the hatch: Forward walks into it, takes hold of the ladder on its
     * far side falling, climbs it and steps off onto the near floor, keeping the ship as its
     * carrier every frame, also on the edge of the hatch. The ship sails 9 m/s along a turn and
     * heaves on a swell, and the walker goes the way it goes on a ship that stays still */
    box_input_key(still, KeyW, true);
    box_input_key(world, KeyW, true);
    bool climbed = false;
    float most = 0;
    for (int32_t i = 1; i <= 150; i ++) {
        walker_sail(world, ship, WALKER_DT * (float)i, 0, m);
        walker_run(still, 1);
        walker_run(world, 1);
        walker_local(still, still_fp, rest, a);
        walker_local(world, fp, m, b);
        most = fmaxf(most, glm_vec3_distance(a, b));
        climbed = climbed || walker_get(still, still_fp)->climbing;
        test_assert(walker_get(still, still_fp)->carrier == still_ship);
        test_assert(walker_get(world, fp)->carrier == ship);
    }

    test_bool(climbed, true);
    test_bool(walker_get(world, fp)->grounded, true);
    test_bool(walker_get(world, fp)->climbing, false);
    test_assert(fabsf(b[1] - 10) < 0.01f);
    test_assert(b[2] > -0.5f);
    test_assert(most < 0.01f);

    ecs_fini(still);
    ecs_fini(world);
}

void Walker_ladder_on_heeled_ship(void) {
    // controllers/walker
    ecs_world_t *world = walker_load("test/assets/controller/ship_ladder.flecs");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    mat4 m;
    vec3 b, hold = { 0 };
    walker_sail(world, ship, 0, 0.1f, m);
    ecs_entity_t fp = walker_aboard(world, m);

    /* The same way on the ship heeled over 0.1 rad and pitching: the climb goes up the ladder, as
     * it leans with the ship, not straight up away from it */
    box_input_key(world, KeyW, true);
    int32_t climbing = 0;
    float most = 0;
    for (int32_t i = 1; i <= 150; i ++) {
        walker_sail(world, ship, WALKER_DT * (float)i, 0.1f, m);
        walker_run(world, 1);
        walker_local(world, fp, m, b);
        test_assert(walker_get(world, fp)->carrier == ship);
        if (!walker_get(world, fp)->climbing || b[1] > 9.8f) {
            continue;
        }

        if (!climbing ++) {
            glm_vec3_copy(b, hold);
        }

        most = fmaxf(most, fmaxf(fabsf(b[0] - hold[0]), fabsf(b[2] - hold[2])));
    }

    test_assert(climbing > 10);
    test_assert(most < 0.02f);
    test_bool(walker_get(world, fp)->grounded, true);
    test_assert(fabsf(b[1] - 10) < 0.01f);
    test_assert(b[2] > -0.5f);

    ecs_fini(world);
}

void Walker_ladder_holds_on_pitching_ship(void) {
    // controllers/walker
    ecs_world_t *world = walker_load("test/assets/controller/ship_ladder.flecs");
    ecs_entity_t ship = ecs_lookup(world, "ship");
    ecs_entity_t fp = walker_new(world, 0, 8 + WALKER_EYE, -1.5f, GLM_PIf);

    /* In the hatch 2 m under the deck, the rails of the ladder just within reach: Forward takes
     * hold of it and climbs, as the ship pitches its bow up, so the feet under the eye it carries
     * creep off the ladder. The walker holds on up to the deck and takes hold once */
    box_input_key(world, KeyW, true);
    int32_t holds = 0;
    bool held = false;
    mat4 m;
    vec3 b;
    for (int32_t i = 1; i <= 120; i ++) {
        ecs_set(world, ship, Rotation, { -0.05f * WALKER_DT * (float)i, 0, 0 });
        walker_run(world, 1);
        bool climbing = walker_get(world, fp)->climbing;
        holds += climbing && !held;
        held = climbing;
    }

    glm_euler_yxz((vec3){ -0.05f * WALKER_DT * 120, 0, 0 }, m);
    walker_local(world, fp, m, b);
    test_int(holds, 1);
    test_bool(walker_get(world, fp)->grounded, true);
    test_assert(fabsf(b[1] - 10) < 0.02f);
    test_assert(b[2] > -0.5f);

    ecs_fini(world);
}

void Walker_swim_floats(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 40, 2 + WALKER_EYE, -5, 0);

    /* It falls in deeper than it floats, comes up again and rests there */
    float lowest = 0;
    for (int32_t i = 0; i < 90; i ++) {
        walker_run(world, 1);
        lowest = fminf(lowest, walker_feet(world, fp));
    }

    const FirstPersonController *c = walker_get(world, fp);
    test_assert(lowest < -c->swim_depth - 0.1f);
    test_assert(lowest > -5);
    walker_run(world, 300);
    c = walker_get(world, fp);
    test_bool(c->swimming, true);
    test_bool(c->grounded, false);
    test_assert(fabsf(walker_feet(world, fp) + c->swim_depth) < 0.01f);

    ecs_fini(world);
}

void Walker_swim_speed(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 38, WALKER_EYE, -1, 0);
    walker_run(world, 120);
    test_bool(walker_get(world, fp)->swimming, true);

    /* Its first strokes only take it up to speed */
    box_input_key(world, KeyW, true);
    walker_run(world, 10);
    test_assert(-walker_get(world, fp)->velocity[2] < walker_get(world, fp)->speed * 0.4f);
    walker_run(world, 80);
    float z = ecs_get(world, fp, Position)->z;
    walker_run(world, 60);

    const FirstPersonController *c = walker_get(world, fp);
    float moved = z - ecs_get(world, fp, Position)->z;
    test_assert(fabsf(moved - c->speed * c->swim_speed) < 0.05f);

    ecs_fini(world);
}

void Walker_swim_dives(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 40, WALKER_EYE - 1.3f, -5, 0);
    ecs_ensure(world, fp, FirstPersonController)->ground = -20;
    walker_run(world, 60);

    /* It swims down to where it looks, to the floor 6 m deep, and stays in the water there */
    ecs_set(world, fp, Rotation, { -1.5f, 0, 0 });
    box_input_key(world, KeyW, true);
    walker_run(world, 300);
    test_assert(walker_feet(world, fp) < -5.9f);
    test_bool(walker_get(world, fp)->swimming, true);
    box_input_key(world, KeyW, false);

    /* Let go of it rises by itself, faster with Jump, and does not leap out */
    walker_run(world, 60);
    float drift = walker_feet(world, fp) + 6;
    test_assert(drift > 0.2f && drift < 1);
    box_input_key(world, KeySpace, true);
    float highest = -6;
    for (int32_t i = 0; i < 300; i ++) {
        walker_run(world, 1);
        highest = fmaxf(highest, walker_feet(world, fp));
    }

    box_input_key(world, KeySpace, false);
    test_assert(highest < -0.8f);
    walker_run(world, 120);
    test_assert(fabsf(walker_feet(world, fp) + walker_get(world, fp)->swim_depth) < 0.02f);

    /* The lift and the drag hold in long frames too */
    for (int32_t i = 0; i < 40; i ++) {
        ecs_progress(world, 0.5f);
        test_assert(fabsf(walker_feet(world, fp) + 1.3f) < 0.6f);
    }

    ecs_fini(world);
}

void Walker_swim_climb_out(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 43, WALKER_EYE, -5, -(float)GLM_PI_2);
    walker_run(world, 120);
    test_bool(walker_get(world, fp)->swimming, true);

    box_input_key(world, KeyW, true);
    walker_run(world, 120);
    box_input_key(world, KeyW, false);
    walker_run(world, 30);

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->x > 45.3f);
    test_assert(p->x < 49.7f);
    test_assert(fabsf(walker_feet(world, fp) - 0.5f) < 0.01f);
    test_bool(walker_get(world, fp)->swimming, false);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_covered_water_dry(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 60, -3 + WALKER_EYE, -5, 0);

    // The first frame moves the walker before the transforms place the room: a ground plane
    // above it would lift it onto the roof, as it lifts a controller spawned under the plane.
    ecs_ensure(world, fp, FirstPersonController)->ground = -20;
    walker_run(world, 60);

    const FirstPersonController *c = walker_get(world, fp);
    test_bool(c->swimming, false);
    test_bool(c->grounded, true);
    test_assert(fabsf(walker_feet(world, fp) + 4) < 0.01f);

    ecs_fini(world);
}

void Walker_shore_walks_dry(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 120, 1 + WALKER_EYE, -1, 0);
    walker_run(world, 30);
    test_bool(walker_get(world, fp)->grounded, true);

    /* Water under dry ground is not water to climb out of: Forward walks on, every frame */
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 90; i ++) {
        walker_run(world, 1);
        const FirstPersonController *c = walker_get(world, fp);
        test_bool(c->climbing, false);
        test_bool(c->grounded, true);
        test_assert(fabsf(walker_feet(world, fp) - 1) < 0.01f);
    }

    test_assert(ecs_get(world, fp, Position)->z < -6);

    ecs_fini(world);
}

void Walker_rail_holds(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 140, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    /* Pressed against the wall, the walker stands still: it never steps onto the rail at its foot
     * only to slip off it again */
    box_input_key(world, KeyW, true);
    walker_run(world, 60);
    float z = ecs_get(world, fp, Position)->z;
    for (int32_t i = 0; i < 60; i ++) {
        walker_run(world, 1);
        float now = ecs_get(world, fp, Position)->z;
        test_assert(fabsf(now - z) < 0.001f);
        test_assert(fabsf(walker_feet(world, fp)) < 0.01f);
        test_bool(walker_get(world, fp)->grounded, true);
        z = now;
    }

    test_assert(z < -2.5f);

    ecs_fini(world);
}

void Walker_door_holds(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 150, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    /* Pressed against the closed door, the walker stands still: the step that tries to rise over
     * the panel meets the header, which pushes it back behind where the walk stopped, and loses */
    box_input_key(world, KeyW, true);
    walker_run(world, 60);
    float z = ecs_get(world, fp, Position)->z;
    for (int32_t i = 0; i < 60; i ++) {
        walker_run(world, 1);
        float now = ecs_get(world, fp, Position)->z;
        test_assert(fabsf(now - z) < 0.001f);
        test_assert(fabsf(walker_feet(world, fp)) < 0.01f);
        z = now;
    }

    test_assert(z < -2.5f);

    ecs_fini(world);
}

void Walker_sill_rolls(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 160, 1 + WALKER_EYE, -0.04f, 0);
    walker_run(world, 10);

    /* Over the sill and off it, the walker keeps its pace every frame: walking off the edge, it
     * rolls over it instead of being pushed off it. It starts where a frame ends just past the
     * edge, as a frame of the freighter did */
    float z = ecs_get(world, fp, Position)->z, top = 0;
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 90; i ++) {
        walker_run(world, 1);
        float now = ecs_get(world, fp, Position)->z;
        test_assert(z - now < 4.2f * WALKER_DT + 0.01f);
        test_assert(now <= z);
        test_bool(walker_get(world, fp)->grounded, true);
        top = fmaxf(top, walker_feet(world, fp));
        z = now;
    }

    test_assert(z < -5);
    test_assert(fabsf(top - 1.09f) < 0.01f);
    test_assert(fabsf(walker_feet(world, fp) - 1) < 0.01f);

    ecs_fini(world);
}

void Walker_triangle_ramp(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 80, 3 + WALKER_EYE, -1, 0);
    walker_run(world, 60);

    test_bool(walker_get(world, fp)->grounded, true);
    test_assert(fabsf(walker_feet(world, fp) - 0.2f) < 0.05f);

    box_input_key(world, KeyW, true);
    walker_run(world, 60);

    const Position *p = ecs_get(world, fp, Position);
    float surface = -p->z * 0.2f;
    test_assert(p->z < -4);
    test_assert(fabsf(walker_feet(world, fp) - surface) < 0.05f);
    test_bool(walker_get(world, fp)->grounded, true);

    ecs_fini(world);
}

void Walker_run(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 100, WALKER_EYE, 0, 0);
    walker_run(world, 10);

    box_input_key(world, KeyW, true);
    box_input_key(world, KeyShiftLeft, true);
    walker_run(world, 60);

    test_assert(fabsf(ecs_get(world, fp, Position)->z + 7.5f) < 0.2f);

    ecs_fini(world);
}
