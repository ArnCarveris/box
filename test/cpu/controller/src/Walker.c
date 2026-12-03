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

/** Load the courses into a new world.
 *
 * @return The world
 */
static ecs_world_t* walker_world(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = box_app_locate("test/assets/controller/walker.flecs");
    test_assert(path != NULL);

    ecs_entity_t s = ecs_script(world, {
        .filename = path
    });
    test_assert(s != 0);
    ecs_os_free(path);

    return world;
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
    c->run = 7.5f;
    c->eye = WALKER_EYE;
    c->step = 0.55f;
    c->climb = 2.4f;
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

void Walker_swim_floats(void) {
    // controllers/walker
    ecs_world_t *world = walker_world();
    ecs_entity_t fp = walker_new(world, 40, 2 + WALKER_EYE, -5, 0);
    walker_run(world, 120);

    const FirstPersonController *c = walker_get(world, fp);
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

    float z = ecs_get(world, fp, Position)->z;
    box_input_key(world, KeyW, true);
    walker_run(world, 60);

    const FirstPersonController *c = walker_get(world, fp);
    float moved = z - ecs_get(world, fp, Position)->z;
    test_assert(fabsf(moved - c->speed * c->swim_speed) < 0.05f);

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
