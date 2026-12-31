/**
 * @file Render.c
 * @brief Tests for the errors, names and files of the capture and render commands.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include "../../../../src/posix.h"
#include "render.h"
#include <box_render_null.h>

void Render_capture_unknown_camera(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "capture nope", &error);
    test_bool(error, true);
    test_assert(strstr(out,
        "error: invalid argument 'nope' for parameter 'camera' of command 'capture'") != NULL);
    ecs_os_free(out);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_capture_no_active_camera(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "capture", &error);
    test_bool(error, true);
    test_str(out, "error: no active camera");
    ecs_os_free(out);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_active_camera_of_window(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    /* A screen in the scene shows its own camera, and is made before the window and its view */
    test_assert(ecs_script(world, { .code =
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.texture\n"
        "screen_cam { Camera: {} }\n"
        "feed { Texture: {} }\n"
        "views { view { View: {camera: screen_cam, order: -1} } }\n"
        "monitor {\n"
        "  Surface: {width: 64, height: 32, texture: feed, view_root: views}\n"
        "}\n"
        "eye { Camera: {} }\n"
        "window { Surface: {width: 320, height: 200} }\n"
        "view { View: {camera: eye} }\n" }) != 0);
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    char *out = box_command_run(world, s, "camera", NULL);
    test_assert(out != NULL);
    test_assert(strstr(out, "eye") != NULL);
    test_assert(strstr(out, "screen_cam") == NULL);
    ecs_os_free(out);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_render_scene_deleted_next_frame(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t prefab = ecs_entity(world, { .name = "Crate" });
    ecs_add_id(world, prefab, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);

    ecs_os_free(box_command_run(world, s, "render Crate", NULL));
    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), 1);

    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), 0);
    test_assert(ecs_is_alive(world, prefab));
    test_assert(ecs_has(world, prefab, Box));

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_render_entity_copy(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t car = ecs_entity(world, { .name = "car" });
    ecs_set(world, car, Position, {5, 0, 0});
    ecs_set(world, car, Box, {2, 1, 1});
    ecs_set(world, car, Rgb, {10, 20, 30});
    ecs_entity_t wheel = ecs_entity(world, { .name = "car.wheel" });
    ecs_set(world, wheel, Position, {1, -0.5f, 0});
    ecs_set(world, wheel, Sphere, {.radius = 0.3f});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Box, {1, 1, 1});
    ecs_set(world, other, Position, {0, 0, 0});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);

    char *out = box_command_run(world, s, "render car", NULL);
    test_str(out, "{\"name\":\"1\", \"content_type\":\"image/png\"}");
    ecs_os_free(out);
    ecs_progress(world, 0);

    ecs_entity_t scene = 0;
    ecs_iter_t sit = ecs_each(world, Scene);
    while (ecs_each_next(&sit)) {
        test_int(sit.count, 1);
        scene = sit.entities[0];
    }

    test_assert(scene != 0);
    ecs_entity_t copy = 0;
    ecs_iter_t it = ecs_children(world, scene);
    while (ecs_children_next(&it)) {
        test_int(it.count, 1);
        copy = it.entities[0];
    }

    test_assert(copy != 0);
    test_assert(copy != car);
    test_assert(ecs_get_name(world, copy) == NULL);
    test_flt(ecs_get(world, copy, Position)->x, 5);
    test_flt(ecs_get(world, copy, Box)->x, 2);
    test_int(ecs_get(world, copy, Rgb)->g, 20);
    test_int(ecs_count_id(world, ecs_childof(copy)), 1);
    test_assert(ecs_is_alive(world, wheel));
    test_assert(ecs_has_pair(world, wheel, EcsChildOf, car));
    test_flt(ecs_get(world, car, Position)->x, 5);
    test_assert(ecs_is_alive(world, other));

    ecs_progress(world, 0);
    test_assert(!ecs_is_alive(world, copy));
    test_assert(ecs_is_alive(world, car));
    test_assert(ecs_is_alive(world, wheel));

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_render_unknown(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "render nope", &error);
    test_bool(error, true);
    test_assert(strstr(out,
        "error: invalid argument 'nope' for parameter 'subject' of command 'render'") != NULL);
    ecs_os_free(out);

    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_render_builtin(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, s, "render flecs.core", &error);
    test_bool(error, true);
    test_str(out, "error: cannot render 'flecs.core', it is in the flecs scope");
    ecs_os_free(out);
    test_int(ecs_count(world, Scene), 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_render_session_closed(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t prefab = ecs_entity(world, { .name = "Crate" });
    ecs_add_id(world, prefab, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);

    ecs_os_free(box_command_run(world, s, "render Crate", NULL));
    ecs_delete(world, s);
    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), 0);

    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, prefab));
    test_assert(ecs_has(world, prefab, Box));

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_names_unique(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_entity(world, { .name = "cam" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t prefab = ecs_entity(world, { .name = "Crate" });
    ecs_add_id(world, prefab, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);

    char *out = box_command_run(world, s, "capture cam", NULL);
    test_str(out, "{\"name\":\"1\", \"content_type\":\"image/png\"}");
    ecs_os_free(out);
    out = box_command_run(world, s, "capture cam", NULL);
    test_str(out, "{\"name\":\"2\", \"content_type\":\"image/png\"}");
    ecs_os_free(out);
    out = box_command_run(world, s, "render Crate", NULL);
    test_str(out, "{\"name\":\"3\", \"content_type\":\"image/png\"}");
    ecs_os_free(out);
    out = box_command_run(world, s, "render Crate", NULL);
    test_str(out, "{\"name\":\"4\", \"content_type\":\"image/png\"}");
    ecs_os_free(out);

    ecs_fini(world);
    box_render_null_free(null);
}

void Render_resources_in_tmp_dir(void) {
    // command/render
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_entity(world, { .name = "cam" });
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    test_assert(ecs_singleton_get(world, AppStatus)->tmp_dir == NULL);

    ecs_os_free(box_command_run(world, s, "capture cam", NULL));
    char *tmp = flecs_asprintf("/tmp/box/%d", (int)getpid());
    char *expect = flecs_asprintf("%s/shell/%llu/1", tmp, (unsigned long long)s);
    char *path = box_command_resource_file(world, s, "1");
    test_str(path, expect);
    test_assert(access(path, F_OK) == 0);

    ecs_delete(world, s);
    test_assert(access(path, F_OK) != 0);
    ecs_fini(world);
    test_assert(access(tmp, F_OK) != 0);

    ecs_os_free(path);
    ecs_os_free(expect);
    ecs_os_free(tmp);
    box_render_null_free(null);
}

