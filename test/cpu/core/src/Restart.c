/**
 * @file Restart.c
 * @brief Tests for box_app_restart, which reloads the scripts that created Restartable roots.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include "../../../../src/posix.h"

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

void Restart_deletes_runtime_children(void) {
    // app/restart
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *run_a = box_app_locate("test/assets/app/restart_a.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_a" }), .filename = run_a
    }) != 0);
    ecs_os_free(run_a);

    ecs_entity_t root = ecs_lookup(world, "root_a");
    test_assert(root != 0);
    ecs_entity_t spawned = ecs_new_w_pair(world, EcsChildOf, root);

    test_int(box_app_restart(world), 1);

    test_assert(!ecs_is_alive(world, spawned));
    test_assert(ecs_lookup(world, "root_a") != 0);

    ecs_fini(world);
}

void Restart_parse_error_keeps_run(void) {
    // app/restart
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *path = flecs_asprintf("/tmp/box_core_restart_%d.flecs", (int)getpid());
    FILE *f = fopen(path, "w");
    test_assert(f != NULL);
    fprintf(f, "root_t {\n  box.app.Restartable\n  kid {}\n}\n");
    fclose(f);

    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "run_t" }), .filename = path
    }) != 0);

    ecs_entity_t root = ecs_lookup(world, "root_t");
    ecs_entity_t kid = ecs_lookup(world, "root_t.kid");
    test_assert(root != 0);
    test_assert(kid != 0);
    ecs_entity_t spawned = ecs_new_w_pair(world, EcsChildOf, root);

    f = fopen(path, "w");
    test_assert(f != NULL);
    fprintf(f, "root_t {\n  box.app.Restartable\n  kid {\n}\n");
    fclose(f);

    ecs_log_set_level(-4);
    test_int(box_app_restart(world), -1);
    ecs_log_set_level(-1);

    test_assert(ecs_lookup(world, "root_t") == root);
    test_assert(ecs_lookup(world, "root_t.kid") == kid);
    test_assert(ecs_is_alive(world, spawned));

    unlink(path);
    ecs_os_free(path);
    ecs_fini(world);
}
