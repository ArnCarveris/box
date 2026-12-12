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

void Camera_help(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "help camera", &error);
    test_bool(error, false);
    test_assert(strstr(out, "camera.freeze [state] [camera]") != NULL);
    test_assert(strstr(out, "camera.cascades [state] [camera]") != NULL);
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);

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

void Camera_cascades_toggle(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.cascades", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, true);
    out = box_command_run(world, s, "camera.cascades", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Camera_cascades_on_off(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.cascades on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, true);
    out = box_command_run(world, s, "camera.cascades on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, true);
    out = box_command_run(world, s, "camera.cascades off", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);
    out = box_command_run(world, s, "camera.cascades off", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);

    ecs_fini(world);
}

void Camera_cascades_named_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, { .camera = other, .order = 1 });
    out = box_command_run(world, s, "camera.cascades on other", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);
    test_bool(ecs_get(world, second, View)->debug.cascades, true);

    ecs_fini(world);
}

void Camera_cascades_every_view_of_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, { .camera = camera, .order = 1 });
    out = box_command_run(world, s, "camera.cascades", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, true);
    test_bool(ecs_get(world, second, View)->debug.cascades, true);

    ecs_fini(world);
}

void Camera_cascades_invalid_state(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.cascades maybe", &error);
    test_bool(error, true);
    test_assert(strstr(out, "maybe") != NULL);
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);

    ecs_fini(world);
}

void Camera_cascades_camera_without_view(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    out = box_command_run(world, s, "camera.cascades on other", &error);
    test_bool(error, true);
    test_assert(strstr(out, "no view renders") != NULL);
    ecs_os_free(out);
    test_bool(ecs_get(world, view, View)->debug.cascades, false);

    ecs_fini(world);
}
