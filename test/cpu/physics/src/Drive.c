/**
 * @file Drive.c
 * @brief Wheels, DriveControls and the DriveSeat of a first person controller.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Places of the wheels of the car: front left, front right, back left, back right */
static const vec3 drive_wheels[4] = {
    { 0.8f, -0.3f, 1.3f }, { -0.8f, -0.3f, 1.3f }, { 0.8f, -0.3f, -1.3f }, { -0.8f, -0.3f, -1.3f }
};

/** A car on a floor */
typedef struct drive_car_t {
    ecs_entity_t body;     /**< The body, with a DriveSeat */
    ecs_entity_t wheel[4]; /**< The wheels, as in drive_wheels */
} drive_car_t;

/** Progress a world by frames of a 60th of a second.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void drive_frames(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

/** Create a wide floor at 0 and a car of a ton on it, its front to +Z.
 *
 * @param world The world
 * @return The car
 */
static drive_car_t drive_car(
    ecs_world_t *world)
{
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, { 0, -0.5, 0 });
    ecs_set(world, floor, Box, { 400, 1, 400 });
    ecs_set(world, floor, RigidBody, { .kind = RigidBodyStatic, .friction = 0.8f });

    drive_car_t car = { .body = ecs_new(world) };
    ecs_set(world, car.body, Position, { 0, 0.7, 0 });
    ecs_set(world, car.body, Box, { 1.4f, 0.4f, 3.6f });
    ecs_set(world, car.body, RigidBody, { .density = 500, .friction = 0.4f });
    ecs_add(world, car.body, DriveSeat);
    glm_vec3_copy((vec3){ 0.35f, 0.9f, 0 }, ecs_get_mut(world, car.body, DriveSeat)->place);
    glm_vec3_copy((vec3){ 1.8f, -0.65f, 0 }, ecs_get_mut(world, car.body, DriveSeat)->exit);
    for (int32_t i = 0; i < 4; i ++) {
        const float *at = drive_wheels[i];
        ecs_entity_t e = car.wheel[i] = ecs_new_w_pair(world, EcsChildOf, car.body);
        ecs_set(world, e, Position, { at[0], at[1], at[2] });
        ecs_set(world, e, RigidBody, { .density = 300, .friction = 1.5f });
        ecs_add(world, e, Wheel);
        Wheel *wheel = ecs_get_mut(world, e, Wheel);
        wheel->steer = i < 2 ? 0.5f : 0;
        wheel->torque = 400;
        ecs_entity_t tire = ecs_new_w_pair(world, EcsChildOf, e);
        ecs_set(world, tire, Rotation, { 0, 0, GLM_PI_2f });
        ecs_set(world, tire, Cylinder, {
            .segments = 32, .smooth = true, .length = 0.25f, .radius = 0.35f
        });
    }

    return car;
}

/** Give a car a gearbox whose first gear ends at about 7 units per second.
 *
 * @param world The world
 * @param car The car
 */
static void drive_gears(
    ecs_world_t *world,
    const drive_car_t *car)
{
    ecs_set(world, car->body, Gearbox, {
        .ratios = { 3, 1.5f, 1 }, .reverse = 3, .idle = 900, .redline = 6000, .shift = 0.2f,
        .drag = 0.15f
    });
    for (int32_t i = 0; i < 4; i ++) {
        Wheel *wheel = ecs_get_mut(world, car->wheel[i], Wheel);
        wheel->torque = 130;
        wheel->spin = 60;
    }
}

/** Create a first person controller.
 *
 * @param world The world
 * @param x X of its eye
 * @param z Z of its eye
 * @return The controller
 */
static ecs_entity_t drive_walker(
    ecs_world_t *world,
    double x,
    double z)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { x, 1.7, z });
    ecs_add(world, e, FirstPersonController);

    return e;
}

/** Press a key for one frame.
 *
 * @param world The world
 * @param key The key
 */
static void drive_press(
    ecs_world_t *world,
    Key key)
{
    box_input_key(world, key, true);
    drive_frames(world, 1);
    box_input_key(world, key, false);
    drive_frames(world, 1);
}

/** Get the greatest distance of a wheel from its place on the body, as they are drawn.
 *
 * @param world The world
 * @param car The car
 * @param across Receives the greatest distance without the travel of the springs, may be NULL
 * @return The distance
 */
static float drive_slack(
    const ecs_world_t *world,
    const drive_car_t *car,
    float *across)
{
    const WorldTransform *t = ecs_get(world, car->body, WorldTransform);
    float result = 0, flat = 0;
    for (int32_t i = 0; i < 4; i ++) {
        const WorldTransform *w = ecs_get(world, car->wheel[i], WorldTransform);
        vec3 d = {
            (float)(w->position[0] - t->position[0]), (float)(w->position[1] - t->position[1]),
            (float)(w->position[2] - t->position[2])
        };
        vec3 local;
        for (int32_t k = 0; k < 3; k ++) {
            local[k] = glm_vec3_dot(d, ECS_CONST_CAST(float*, t->basis[k])) - drive_wheels[i][k];
        }

        result = fmaxf(result, glm_vec3_norm(local));
        flat = fmaxf(flat, hypotf(local[0], local[2]));
    }

    if (across) {
        *across = flat;
    }

    return result;
}

/** Get how far up the up axis of the car points, 1 when it is level.
 *
 * @param world The world
 * @param car The car
 * @return The height of the axis
 */
static float drive_up(
    const ecs_world_t *world,
    const drive_car_t *car)
{
    return ecs_get(world, car->body, WorldTransform)->basis[1][1];
}

void Drive_settles(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    drive_frames(world, 180);
    const Position *p = ecs_get(world, car.body, Position);
    test_assert(p->y > 0.5 && p->y < 0.75);
    test_assert(fabs(p->x) < 0.05 && fabs(p->z) < 0.05);
    test_assert(drive_up(world, &car) > 0.99f);
    test_assert(drive_slack(world, &car, NULL) < 0.16f);

    ecs_fini(world);
}

void Drive_drives_and_steers(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    drive_frames(world, 60);
    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 180);
    test_assert(ecs_get(world, car.body, Position)->z > 5);
    test_assert(fabs(ecs_get(world, car.body, Position)->x) < 1);
    test_assert(ecs_get(world, car.body, RigidBody)->velocity[2] > 4);

    double x = ecs_get(world, car.body, Position)->x;
    ecs_set(world, car.body, DriveControls, { .move = 1, .turn = 1 });
    drive_frames(world, 60);
    test_assert(ecs_get(world, car.body, Position)->x > x + 0.5);
    test_assert(ecs_get(world, car.body, RigidBody)->angular_velocity[1] > 0.2f);
    drive_frames(world, 300);
    test_assert(drive_up(world, &car) > 0.9f);

    ecs_fini(world);
}

void Drive_wheels_stay_attached(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 300);
    test_assert(ecs_get(world, car.body, RigidBody)->velocity[2] > 8);
    for (int32_t i = 0; i < 60; i ++) {
        float across;
        drive_frames(world, 1);
        test_assert(drive_slack(world, &car, &across) < 0.16f);
        test_assert(across < 0.02f);
    }

    test_assert(fabsf(ecs_get(world, car.body, Rotation)->y) < 0.05f);
    ecs_fini(world);
}

void Drive_rebuild_keeps_wheels(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 120);
    float speed = ecs_get(world, car.body, RigidBody)->velocity[2];
    ecs_get_mut(world, car.body, RigidBody)->friction = 0.3f;
    ecs_modified(world, car.body, RigidBody);
    ecs_get_mut(world, car.wheel[0], RigidBody)->friction = 1.2f;
    ecs_modified(world, car.wheel[0], RigidBody);
    drive_frames(world, 2);
    test_assert(ecs_get(world, car.body, RigidBody)->velocity[2] > speed * 0.8f);
    drive_frames(world, 120);
    float across;
    test_assert(drive_slack(world, &car, &across) < 0.16f);
    test_assert(across < 0.02f);
    test_assert(ecs_get(world, car.body, RigidBody)->velocity[2] > speed);

    ecs_fini(world);
}

void Drive_teleport_takes_wheels(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    drive_frames(world, 60);
    ecs_set(world, car.body, Position, { 50, 0.7, 20 });
    drive_frames(world, 2);
    test_assert(drive_slack(world, &car, NULL) < 0.16f);
    drive_frames(world, 60);
    test_assert(fabs(ecs_get(world, car.body, Position)->x - 50) < 0.1);
    test_assert(drive_up(world, &car) > 0.99f);

    ecs_fini(world);
}

void Drive_teleport_and_rebuild(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    drive_frames(world, 60);
    ecs_set(world, car.body, Position, { 50, 0.7, 20 });
    ecs_set(world, car.body, RigidBody, { .density = 500, .friction = 0.4f });
    drive_frames(world, 2);
    test_assert(drive_slack(world, &car, NULL) < 0.16f);
    drive_frames(world, 60);
    test_assert(fabs(ecs_get(world, car.body, Position)->x - 50) < 0.1);
    test_assert(drive_up(world, &car) > 0.99f);

    ecs_fini(world);
}

void Drive_brakes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 180);
    ecs_set(world, car.body, DriveControls, { .brake = 1 });
    drive_frames(world, 180);
    test_assert(fabsf(ecs_get(world, car.body, RigidBody)->velocity[2]) < 0.05f);
    test_assert(drive_up(world, &car) > 0.99f);

    ecs_fini(world);
}

void Drive_take_seat_and_drive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_set(world, ecs_lookup(world, "box.controllers.first_person.Lower"), Binding,
        { .key = KeyQ });
    ecs_entity_t walker = drive_walker(world, 6, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    ecs_set(world, walker, Position, { 2, 1.7, 0 });
    drive_frames(world, 2);
    drive_press(world, KeyE);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, car.body);
    test_uint(ecs_get(world, car.body, DriveSeat)->driver, walker);

    box_input_key(world, KeyW, true);
    drive_frames(world, 120);
    test_assert(ecs_get(world, car.body, Position)->z > 2);
    box_input_key(world, KeyA, true);
    drive_frames(world, 30);
    test_flt(ecs_get(world, car.body, DriveControls)->turn, 1);
    test_int(ecs_get(world, car.body, DriveControls)->driven, 1);
    box_input_key(world, KeyQ, true);
    drive_frames(world, 20);
    test_flt(ecs_get(world, car.body, DriveControls)->lift, -1);
    box_input_key(world, KeyQ, false);
    box_input_key(world, KeyW, false);
    box_input_key(world, KeyA, false);
    box_input_key(world, KeySpace, true);
    drive_frames(world, 180);
    test_assert(glm_vec3_norm(ecs_get_mut(world, car.body, RigidBody)->velocity) < 0.05f);

    ecs_fini(world);
}

void Drive_prefab_seat_not_taken(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_add(world, prefab, DriveSeat);
    ecs_entity_t walker = drive_walker(world, 0, 0);

    drive_frames(world, 2);
    drive_press(world, KeyE);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    test_uint(ecs_get(world, prefab, DriveSeat)->driver, 0);

    ecs_fini(world);
}

void Drive_view_follows_seat(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    drive_frames(world, 30);
    box_input_key(world, KeyW, true);
    box_input_key(world, KeyA, true);
    for (int32_t i = 0; i < 180; i ++) {
        drive_frames(world, 1);
        const WorldTransform *t = ecs_get(world, car.body, WorldTransform);
        const WorldTransform *w = ecs_get(world, walker, WorldTransform);
        vec3 place;
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis),
            ecs_get_mut(world, car.body, DriveSeat)->place, place);
        test_assert(fabs(w->position[0] - t->position[0] - (double)place[0]) < 0.001);
        test_assert(fabs(w->position[1] - t->position[1] - (double)place[1]) < 0.001);
        test_assert(fabs(w->position[2] - t->position[2] - (double)place[2]) < 0.001);
        for (int32_t k = 0; k < 3; k ++) {
            test_assert(fabsf(w->basis[2][k] + t->basis[2][k]) < 0.001f);
        }
    }

    test_assert(fabsf(ecs_get(world, car.body, Rotation)->y) > 0.3f);
    ecs_fini(world);
}

void Drive_get_out_and_walk(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    drive_frames(world, 30);
    drive_press(world, KeyE);
    drive_frames(world, 30);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    test_uint(ecs_get(world, car.body, DriveSeat)->driver, 0);
    test_flt(ecs_get(world, car.body, DriveControls)->brake, 1);
    drive_frames(world, 60);
    test_assert(fabs(ecs_get(world, walker, Position)->x - 1.8) < 0.1);
    test_assert(fabs(ecs_get(world, walker, Position)->y - 1.7) < 0.05);
    test_flt(ecs_get(world, walker, Rotation)->z, 0);

    double z = ecs_get(world, walker, Position)->z, car_z = ecs_get(world, car.body, Position)->z;
    box_input_key(world, KeyW, true);
    drive_frames(world, 60);
    test_assert(ecs_get(world, walker, Position)->z > z + 3);
    test_assert(fabs(ecs_get(world, car.body, Position)->z - car_z) < 0.05);

    ecs_fini(world);
}

void Drive_seat_without_a_jump(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);
    Position last;
    vec3 ahead;
    float step = 0, turn = 1;

    drive_frames(world, 30);
    last = *ecs_get(world, walker, Position);
    glm_vec3_copy(ecs_get_mut(world, walker, WorldTransform)->basis[2], ahead);
    for (int32_t i = 0; i < 120; i ++) {
        box_input_key(world, KeyE, i % 60 == 0);
        drive_frames(world, 1);
        const Position *p = ecs_get(world, walker, Position);
        float *now = ecs_get_mut(world, walker, WorldTransform)->basis[2];
        step = fmaxf(step, glm_vec3_norm((vec3){
            (float)(p->x - last.x), (float)(p->y - last.y), (float)(p->z - last.z)
        }));
        turn = fminf(turn, glm_vec3_dot(ahead, now));
        glm_vec3_copy(now, ahead);
        last = *p;
        test_uint(ecs_get(world, car.body, DriveSeat)->driver, i < 80 ? walker : i > 90 ? 0 :
            ecs_get(world, car.body, DriveSeat)->driver);
    }

    test_assert(step < 0.15f);
    test_assert(turn > cosf(0.25f));
    test_assert(fabs(last.x - 1.8) < 0.1);

    ecs_fini(world);
}

void Drive_blocked_side_exit(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 1.9, 1, 0 });
    ecs_set(world, wall, Box, { 1, 2, 6 });
    drive_frames(world, 30);
    drive_press(world, KeyE);
    drive_frames(world, 30);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    test_assert(fabs(ecs_get(world, walker, Position)->x + 1.8) < 0.1);

    ecs_fini(world);
}

void Drive_driver_deleted(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    box_input_key(world, KeyW, true);
    drive_frames(world, 60);
    ecs_delete(world, walker);
    drive_frames(world, 1);
    test_uint(ecs_get(world, car.body, DriveSeat)->driver, 0);
    test_flt(ecs_get(world, car.body, DriveControls)->move, 0);
    test_flt(ecs_get(world, car.body, DriveControls)->brake, 1);

    ecs_fini(world);
}

void Drive_car_deleted(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_entity_t walker = drive_walker(world, 2, 0);

    drive_frames(world, 30);
    drive_press(world, KeyE);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, car.body);
    ecs_delete(world, car.body);
    drive_frames(world, 60);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    test_assert(fabs(ecs_get(world, walker, Position)->y - 1.7) < 0.05);

    ecs_fini(world);
}

void Drive_neutral_revs(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);

    drive_frames(world, 60);
    test_assert(fabsf(ecs_get(world, car.body, DriveStatus)->rpm - 900) < 10);
    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 60);
    test_assert(ecs_get(world, car.body, DriveStatus)->rpm > 5900);
    test_assert(fabs(ecs_get(world, car.body, Position)->z) < 0.05);

    ecs_fini(world);
}

void Drive_gears_drive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);

    drive_frames(world, 60);
    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = 1 });
    drive_frames(world, 5);
    test_int(ecs_get(world, car.body, DriveStatus)->gear, 0);
    drive_frames(world, 295);
    const DriveStatus *status = ecs_get(world, car.body, DriveStatus);
    test_int(status->gear, 1);
    test_assert(status->speed > 6 && status->speed < 7.5f);
    test_assert(status->rpm > 5500);
    test_assert(status->slip < 1);

    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = 2 });
    drive_frames(world, 30);
    status = ecs_get(world, car.body, DriveStatus);
    test_int(status->gear, 2);
    test_assert(status->rpm < 4000);
    drive_frames(world, 240);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed > 9);

    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = 1 });
    for (int32_t i = 0; i < 60; i ++) {
        drive_frames(world, 1);
        test_assert(ecs_get(world, car.body, DriveStatus)->rpm <= 6000);
    }

    ecs_fini(world);
}

void Drive_reverse_is_a_gear(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);

    drive_frames(world, 60);
    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = -5 });
    drive_frames(world, 120);
    test_int(ecs_get(world, car.body, DriveControls)->gear, -1);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed < -2);
    test_assert(ecs_get(world, car.body, DriveStatus)->rpm > 1500);

    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = 1 });
    drive_frames(world, 240);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed > 4);
    ecs_set(world, car.body, DriveControls, { .move = -1, .gear = 1 });
    drive_frames(world, 240);
    test_assert(fabsf(ecs_get(world, car.body, DriveStatus)->speed) < 0.05f);

    ecs_fini(world);
}

void Drive_locked_wheels_slip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);

    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 240);
    test_assert(ecs_get(world, car.body, DriveStatus)->slip < 3);
    for (int32_t i = 0; i < 4; i ++) {
        ecs_get_mut(world, car.wheel[i], Wheel)->brake = 1e5f;
    }

    ecs_set(world, car.body, DriveControls, { .brake = 1 });
    drive_frames(world, 10);
    test_assert(ecs_get(world, car.body, DriveStatus)->slip > 8);

    ecs_fini(world);
}

/** Keep the gear that was last told of a change of DriveControls.
 *
 * @param it Iterator over the changed controls, with the gear to write as its context
 */
static void drive_gear_told(
    ecs_iter_t *it)
{
    *(int32_t*)it->ctx = ecs_field(it, DriveControls, 0)->gear;
}

void Drive_keys_shift_gears(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    int32_t told = 0;
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(DriveControls) }},
        .events = { EcsOnSet },
        .callback = drive_gear_told,
        .ctx = &told
    });
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);
    ecs_entity_t walker = drive_walker(world, 2, 0);
    ecs_entity_t keys = ecs_entity(world, { .name = "keys" });
    const char *names[] = { "Use", "Raise", "Lower" };
    const Key codes[] = { KeyF, KeyE, KeyQ };
    for (int32_t i = 0; i < 3; i ++) {
        ecs_entity_t action = ecs_entity(world, { .name = names[i], .parent = keys });
        ecs_add(world, action, Action);
        ecs_set(world, action, Binding, { .key = codes[i] });
    }

    ecs_get_mut(world, walker, FirstPersonController)->actions = keys;
    drive_frames(world, 30);
    drive_press(world, KeyE);
    drive_press(world, KeyF);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, car.body);
    test_int(ecs_get(world, car.body, DriveControls)->gear, 0);
    drive_press(world, KeyE);
    test_int(ecs_get(world, car.body, DriveControls)->gear, 1);
    for (int32_t i = 0; i < 5; i ++) {
        drive_press(world, KeyE);
    }

    test_int(ecs_get(world, car.body, DriveControls)->gear, 3);
    test_int(told, 3);
    for (int32_t i = 0; i < 6; i ++) {
        drive_press(world, KeyQ);
    }

    test_int(ecs_get(world, car.body, DriveControls)->gear, -1);
    test_int(told, -1);
    drive_press(world, KeyF);
    drive_frames(world, 30);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, 0);
    test_int(ecs_get(world, car.body, DriveControls)->gear, 0);

    ecs_fini(world);
}

/** Get how far the car turns in a second of braking into a corner.
 *
 * @param front Torque of the handbrake of the front wheels
 * @return The angle in radians
 */
static float drive_handbrake_turn(
    float front)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);
    for (int32_t i = 0; i < 2; i ++) {
        ecs_get_mut(world, car.wheel[i], Wheel)->handbrake = front;
    }

    ecs_set(world, car.body, DriveControls, { .move = 1, .gear = 1 });
    drive_frames(world, 300);
    ecs_set(world, car.body, DriveControls, { .turn = 1, .brake = 1, .gear = 1 });
    drive_frames(world, 60);
    const WorldTransform *t = ecs_get(world, car.body, WorldTransform);
    float result = atan2f(t->basis[2][0], t->basis[2][2]);
    ecs_fini(world);

    return result;
}

void Drive_handbrake_swings_the_back(void) {
    float all = drive_handbrake_turn(1500), back = drive_handbrake_turn(0);
    test_assert(back > all + 0.3f);
}

void Drive_automatic_shifts(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);
    ecs_get_mut(world, car.body, Gearbox)->automatic = true;
    const DriveStatus *status = ecs_get(world, car.body, DriveStatus);

    drive_frames(world, 60);
    test_int(status->gear, 0);
    ecs_set(world, car.body, DriveControls, { .move = 1 });
    int32_t last = 0;
    for (int32_t i = 0; i < 900; i ++) {
        drive_frames(world, 1);
        int32_t gear = ecs_get(world, car.body, DriveControls)->gear;
        test_assert(gear == last || gear == last + 1);
        last = gear;
    }

    test_int(last, 3);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed > 10);

    ecs_get_mut(world, car.body, DriveControls)->move = -1;
    for (int32_t i = 0; i < 600 && last > 0; i ++) {
        drive_frames(world, 1);
        last = ecs_get(world, car.body, DriveControls)->gear;
        test_assert(last > 0 || ecs_get(world, car.body, DriveStatus)->speed < 0.6f);
    }

    test_int(last, -1);
    drive_frames(world, 120);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed < -2);
    test_assert(ecs_get(world, car.body, DriveStatus)->rpm > 1500);

    ecs_get_mut(world, car.body, DriveControls)->move = 1;
    drive_frames(world, 240);
    test_assert(ecs_get(world, car.body, DriveControls)->gear > 0);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed > 2);

    ecs_fini(world);
}

void Drive_automatic_ignores_wheelspin(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);
    ecs_get_mut(world, car.body, Gearbox)->automatic = true;
    for (int32_t i = 0; i < 4; i ++) {
        ecs_get_mut(world, car.wheel[i], RigidBody)->friction = 0.01f;
        ecs_get_mut(world, car.wheel[i], Wheel)->torque = 1000;
    }

    drive_frames(world, 60);
    ecs_set(world, car.body, DriveControls, { .move = 1 });
    drive_frames(world, 90);
    test_assert(ecs_get(world, car.body, DriveStatus)->slip > 3);
    test_assert(ecs_get(world, car.body, DriveStatus)->rpm > 5000);
    test_int(ecs_get(world, car.body, DriveControls)->gear, 1);

    ecs_fini(world);
}

void Drive_boost_pushes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    ecs_set(world, car.body, Booster, { .force = 8000 });
    ecs_set(world, car.body, Rotation, { 0, GLM_PI_2f, 0 });

    drive_frames(world, 180);
    test_assert(fabsf(ecs_get(world, car.body, DriveStatus)->speed) < 0.05f);
    ecs_set(world, car.body, DriveControls, { .boost = 1 });
    drive_frames(world, 60);
    test_assert(ecs_get(world, car.body, RigidBody)->velocity[0] > 3);
    float speed = ecs_get(world, car.body, DriveStatus)->speed;
    ecs_set(world, car.body, DriveControls, { 0 });
    drive_frames(world, 60);
    test_assert(ecs_get(world, car.body, DriveStatus)->speed < speed + 0.1f);

    ecs_fini(world);
}

void Drive_keys_switch_and_boost(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_gears(world, &car);
    ecs_entity_t walker = drive_walker(world, 2, 0);
    ecs_entity_t scope = ecs_lookup(world, "box.controllers.first_person");
    ecs_set(world, ecs_lookup_child(world, scope, "Automatic"), Binding, { .key = KeyM });
    ecs_set(world, ecs_lookup_child(world, scope, "Boost"), Binding, { .key = KeyN });
    ecs_set(world, ecs_lookup_child(world, scope, "Lower"), Binding, { .key = KeyQ });

    drive_frames(world, 30);
    drive_press(world, KeyM);
    test_bool(ecs_get(world, car.body, Gearbox)->automatic, false);
    drive_press(world, KeyE);
    test_uint(ecs_get(world, walker, FirstPersonController)->seat, car.body);
    drive_press(world, KeyM);
    test_bool(ecs_get(world, car.body, Gearbox)->automatic, true);
    drive_press(world, KeyQ);
    test_int(ecs_get(world, car.body, DriveControls)->gear, 0);
    drive_press(world, KeyM);
    test_bool(ecs_get(world, car.body, Gearbox)->automatic, false);
    drive_press(world, KeyQ);
    test_int(ecs_get(world, car.body, DriveControls)->gear, -1);

    box_input_key(world, KeyN, true);
    drive_frames(world, 2);
    test_flt(ecs_get(world, car.body, DriveControls)->boost, 1);
    box_input_key(world, KeyN, false);
    drive_frames(world, 2);
    test_flt(ecs_get(world, car.body, DriveControls)->boost, 0);

    ecs_fini(world);
}

/** Get the angle a front wheel has after a car went ahead and to its left for a moment.
 *
 * @param caster The caster of the wheel
 * @param speed Speed ahead, half of it to the left
 * @return The angle, positive to the left
 */
static float drive_slide_steer(
    float caster,
    float speed)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    drive_car_t car = drive_car(world);
    drive_frames(world, 60);
    for (int32_t i = 0; i < 2; i ++) {
        ecs_get_mut(world, car.wheel[i], Wheel)->caster = caster;
    }

    RigidBody body = *ecs_get(world, car.body, RigidBody);
    glm_vec3_copy((vec3){ speed / 2, 0, speed }, body.velocity);
    ecs_set_ptr(world, car.body, RigidBody, &body);
    drive_frames(world, 10);
    const WorldTransform *t = ecs_get(world, car.body, WorldTransform);
    const WorldTransform *w = ecs_get(world, car.wheel[0], WorldTransform);
    float *side = ECS_CONST_CAST(float*, w->basis[0]);
    float result = atan2f(-glm_vec3_dot(side, ECS_CONST_CAST(float*, t->basis[2])),
        glm_vec3_dot(side, ECS_CONST_CAST(float*, t->basis[0])));
    ecs_fini(world);

    return result;
}

void Drive_caster_steers_into_a_slide(void) {
    float with = drive_slide_steer(1.8f, 12), back = drive_slide_steer(1.8f, -12);

    test_assert(with > 0.2f && with < 0.55f);
    test_assert(fabsf(back) < 0.05f);
    test_assert(fabsf(drive_slide_steer(0, 12)) < 0.05f);
}
