/**
 * @file Freeze.c
 * @brief Tests for the camera.freeze command.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

void Freeze_toggle(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), true);

    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Freeze_on_off(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.freeze on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), true);

    out = box_command_run(world, s, "camera.freeze on", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), true);

    out = box_command_run(world, s, "camera.freeze off", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    out = box_command_run(world, s, "camera.freeze off", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Freeze_named_camera(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, { .camera = other, .order = 1 });
    char *out;
    out = box_command_run(world, s, "camera.freeze on other", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    test_bool(ecs_has(world, second, ViewFreeze), true);

    ecs_fini(world);
}

void Freeze_every_view_of_camera(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    ecs_entity_t second = ecs_new(world);
    ecs_set(world, second, View, { .camera = camera, .order = 1 });
    char *out;
    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), true);

    test_bool(ecs_has(world, second, ViewFreeze), true);

    ecs_fini(world);
}

void Freeze_invalid_state(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.freeze maybe", &error);
    test_bool(error, true);
    test_assert(strstr(out, "maybe") != NULL);
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Freeze_camera_without_view(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    char *out;
    out = box_command_run(world, s, "camera.freeze on other", &error);
    test_bool(error, true);
    test_assert(strstr(out, "no view renders") != NULL);
    ecs_os_free(out);
    test_bool(ecs_has(world, view, ViewFreeze), false);

    ecs_fini(world);
}

void Freeze_captures_camera(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    test_bool(ecs_get(world, view, ViewFreeze)->captured, false);
    ecs_progress(world, 0);
    ecs_set(world, camera, Position, {50, 60, 70});
    ecs_progress(world, 0);

    const ViewFreeze *f = ecs_get(world, view, ViewFreeze);
    test_bool(f->captured, true);
    test_uint(f->camera, camera);
    test_flt(f->settings.fov, 60);
    test_flt((float)f->transform.position[0], 1);
    test_flt((float)f->transform.position[1], 2);
    test_flt((float)f->transform.position[2], 3);
    test_flt((float)ecs_get(world, camera, WorldTransform)->position[0], 50);

    ecs_fini(world);
}

void Freeze_keeps_focus(void) {
    // command/camera
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {1, 2, 3});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out;
    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "true");
    ecs_os_free(out);
    ecs_progress(world, 0);
    ecs_set(world, camera, Position, {5000, 0, 0});
    ecs_progress(world, 0);

    box_world_focus_t focus;
    test_int(box_world_focus(world, &focus, 1), 1);
    test_uint(focus.entity, camera);
    test_flt((float)focus.position[0], 1);

    out = box_command_run(world, s, "camera.freeze", &error);
    test_bool(error, false);
    test_str(out, "false");
    ecs_os_free(out);
    test_int(box_world_focus(world, &focus, 1), 1);
    test_flt((float)focus.position[0], 5000);

    ecs_fini(world);
}
