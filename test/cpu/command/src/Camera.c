/**
 * @file Camera.c
 * @brief Tests for the camera and camera.cascades commands.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

void Camera_status(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera", &error);
    test_bool(error, false);
    test_str(out, "camera, freeze off, cascades off");
    ecs_os_free(out);
    out = box_command_run(world, s, "camera.freeze on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    out = box_command_run(world, s, "camera", &error);
    test_bool(error, false);
    test_str(out, "camera, freeze on, cascades off");
    ecs_os_free(out);
    out = box_command_run(world, s, "camera.cascades on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    out = box_command_run(world, s, "camera", &error);
    test_bool(error, false);
    test_str(out, "camera, freeze on, cascades on");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), true);

    ecs_fini(world);
}

void Camera_freeze_not_global(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "freeze", &error);
    test_bool(error, true);
    test_assert(strstr(out, "unknown command") != NULL);
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Camera_state_arguments(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t alone = ecs_entity(world, { .name = "alone" });
    ecs_set(world, alone, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t views[3] = { ecs_new(world), ecs_new(world), ecs_new(world) };
    ecs_set(world, views[0], View, { .camera = camera });
    ecs_set(world, views[1], View, { .camera = camera, .order = 1 });
    ecs_set(world, views[2], View, { .camera = other, .order = 2 });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);

    /* camera.freeze and camera.cascades take the same [state] [camera] arguments: without a
     * state they toggle, a camera without one is the camera of the first view, and every view
     * of the camera follows */
    const char *commands[] = { "camera.freeze", "camera.cascades" };
    const struct {
        const char *args;
        bool error;
        const char *out;
        bool on[3];
    } steps[] = {
        { "", false, "true", { true, true, false } },
        { "", false, "false", { false, false, false } },
        { " on", false, "true", { true, true, false } },
        { " on", false, "true", { true, true, false } },
        { " off", false, "false", { false, false, false } },
        { " off", false, "false", { false, false, false } },
        { " maybe", true, "maybe", { false, false, false } },
        { " on alone", true, "no view renders", { false, false, false } },
        { " on other", false, "true", { false, false, true } }
    };

    for (int32_t c = 0; c < 2; c ++) {
        for (int32_t i = 0; i < (int32_t)(sizeof(steps) / sizeof(steps[0])); i ++) {
            char *line = flecs_asprintf("%s%s", commands[c], steps[i].args);
            bool error = !steps[i].error;
            char *out = box_command_run(world, s, line, &error);
            test_bool(error, steps[i].error);
            if (steps[i].error) {
                test_assert(strstr(out, steps[i].out) != NULL);
            } else {
                test_str(out, steps[i].out);
            }

            for (int32_t v = 0; v < 3; v ++) {
                bool on = c ? ecs_get(world, views[v], View)->debug.cascades :
                    ecs_has(world, views[v], ViewFreeze);
                test_bool(on, steps[i].on[v]);
            }

            ecs_os_free(out);
            ecs_os_free(line);
        }
    }

    ecs_fini(world);
}

