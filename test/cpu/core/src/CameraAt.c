/**
 * @file CameraAt.c
 * @brief Tests for the --camera-at option.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include <box_render_null.h>

void CameraAt_parse(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const struct {
        const char *arg;
        float distance;
        float angle;
    } rows[] = {
        {"town.church", 0, 0},
        {"town.church,12.5", 12.5f, 0},
        {"town.church,12.5,-45", 12.5f, -45},
        {"town.church,,90", 0, 90}
    };
    int32_t i;
    for (i = 0; i < 4; i ++) {
        char *argv[] = {"boxrun", "--camera-at", ECS_CONST_CAST(char*, rows[i].arg)};
        test_int(box_app_parse(world, 3, argv), 0);
        const App *app = ecs_singleton_get(world, App);
        test_str(app->camera_at, "town.church");
        test_flt(app->camera_at_distance, rows[i].distance);
        test_flt(app->camera_at_angle, rows[i].angle);
    }

    ecs_fini(world);
}

void CameraAt_parse_invalid(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *values[] = {
        "", ",5", "--headless", "a,0", "a,-1", "a,x", "a,1,x", "a,1,2,3", "a,1,2,", "a,inf",
        "a,1,nan"
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(values) / sizeof(values[0])); i ++) {
        char *argv[] = {"boxrun", "--camera-at", values[i]};
        test_int(box_app_parse(world, 3, argv), -1);
        test_assert(ecs_singleton_get(world, App)->camera_at == NULL);
    }

    char *missing[] = {"boxrun", "--camera-at"};
    test_int(box_app_parse(world, 2, missing), -1);
    char *design[] = {"boxrun", "--design", "--camera-at", "a"};
    test_int(box_app_parse(world, 4, design), -1);

    ecs_fini(world);
}

void CameraAt_distance(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 5, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);
    test_assert(t->position[2] > -30);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_angle(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20,90"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 5, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);
    test_assert(t->position[0] > 28);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_default_distance(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 5, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - (sqrtf(3.0f) / (sinf(glm_rad(30)) * 0.9f))) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_child_bounds(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,30"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {100, 0, 0});
    ecs_entity_t left = ecs_entity(world, { .parent = target });
    ecs_set(world, left, Position, {10, 0, 0});
    ecs_set(world, left, Box, {2, 2, 2});
    ecs_entity_t right = ecs_entity(world, { .parent = target });
    ecs_set(world, right, Position, {20, 4, 0});
    ecs_set(world, right, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {115, 2, 0}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 30) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_no_mesh(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,10"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {3, 4, 5});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {3, 4, 5}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 10) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_camera_with_parent(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20,30"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t rig = ecs_entity(world, { .name = "rig" });
    ecs_set(world, rig, Position, {50, 6, 7});
    ecs_set(world, rig, Rotation, {0.3f, 1.1f, 0.2f});
    ecs_entity_t camera = ecs_entity(world, { .parent = rig, .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 5, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_raises_far(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,500"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {0, 0, 0});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    test_assert(ecs_get(world, camera, Camera)->far_ > 501);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_named_camera(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera", "other", "--camera-at", "target,20"};
    test_int(box_app_parse(world, 5, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_set(world, other, Position, {1, 1, 1});
    ecs_set(world, other, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, other, WorldTransform);
    vec3 at = {10, 5, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);
    test_flt(ecs_get(world, camera, Position)->x, 0);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_first_person_flies(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_add(world, camera, FirstPersonController);
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 50, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    test_bool(ecs_get(world, camera, FirstPersonController)->flying, true);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 50, -30}, offset, forward;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    glm_vec3_negate_to((float*)t->basis[2], forward);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);
    glm_vec3_normalize(offset);
    test_assert(glm_vec3_dot(offset, forward) > 0.9999f);
    test_assert(fabsf(t->basis[0][1]) < 0.001f);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_large_world(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {4000000.25, 0, 0});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    test_assert(fabs(t->position[0] - 4000000.25) < 0.001);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_unknown_entity(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "nope"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_log_set_level(-4);
    test_assert(box_app_run(world) != 0);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_no_camera(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {0, 0, 0});
    ecs_set(world, target, Box, {2, 2, 2});
    ecs_log_set_level(-4);
    test_assert(box_app_run(world) != 0);

    ecs_fini(world);
    box_render_null_free(backend);
}

void CameraAt_view_without_camera(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *backend = box_render_null_new();
    box_render_backend_t api = box_render_null_backend(backend);
    box_render_set_backend(world, &api);
    ecs_singleton_set(world, App, {
        .headless = true, .frames = 1, .unguarded = true, .unpaced = true,
        .surface_width = 800, .surface_height = 600
    });
    char *argv[] = {"boxrun", "--camera-at", "target,20"};
    test_int(box_app_parse(world, 3, argv), 0);
    ecs_entity_t empty = ecs_new(world);
    ecs_set(world, empty, View, { .camera = 0 });
    ecs_entity_t camera = ecs_entity(world, { .name = "camera" });
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, { .camera = camera });
    ecs_entity_t target = ecs_entity(world, { .name = "target" });
    ecs_set(world, target, Position, {10, 5, -30});
    ecs_set(world, target, Box, {2, 2, 2});
    test_int(box_app_run(world), 0);
    const WorldTransform *t = ecs_get(world, camera, WorldTransform);
    vec3 at = {10, 5, -30}, offset;
    glm_vec3_sub(at, (vec3){(float)t->position[0], (float)t->position[1],
        (float)t->position[2]}, offset);
    test_assert(fabsf(glm_vec3_norm(offset) - 20) < 0.01f);

    ecs_fini(world);
    box_render_null_free(backend);
}
