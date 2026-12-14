/**
 * @file Restart.c
 * @brief Tests for box_app_restart, which reloads the scripts that created Restartable roots.
 */

#include <box.h>
#include <bake_test.h>

void Restart_reloads_scripts_of_roots(void) {
    // app/restart
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *run_a = box_app_locate("test/assets/app/restart_a.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_a" }), .filename = run_a
    }) != 0);
    ecs_os_free(run_a);
    char *run_b = box_app_locate("test/assets/app/restart_b.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_b" }), .filename = run_b
    }) != 0);
    ecs_os_free(run_b);
    char *run_plain = box_app_locate("test/assets/app/restart_plain.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_plain" }), .filename = run_plain
    }) != 0);
    ecs_os_free(run_plain);

    ecs_set(world, ecs_lookup(world, "root_a"), Position, {9, 9, 9});
    ecs_set(world, ecs_lookup(world, "plain_d"), Position, {7, 7, 7});
    ecs_delete(world, ecs_lookup(world, "other_b"));
    test_assert(ecs_lookup(world, "other_b") == 0);

    test_int(box_app_restart(world), 2);

    const Position *p = ecs_get(world, ecs_lookup(world, "root_a"), Position);
    test_assert(p != NULL);
    test_flt(p->x, 1);
    test_flt(p->y, 2);
    test_flt(p->z, 3);
    test_assert(ecs_lookup(world, "other_b") != 0);
    p = ecs_get(world, ecs_lookup(world, "plain_d"), Position);
    test_assert(p != NULL);
    test_flt(p->x, 7);

    ecs_fini(world);
}

void Restart_without_roots(void) {
    // app/restart
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *run_plain = box_app_locate("test/assets/app/restart_plain.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_plain" }), .filename = run_plain
    }) != 0);
    ecs_os_free(run_plain);

    test_int(box_app_restart(world), 0);
    test_assert(ecs_lookup(world, "plain_d") != 0);

    ecs_fini(world);
}
