/**
 * @file ProbeVolume.c
 * @brief Tests for the irradiance probe volume of scenes with LightBake and the views that use it.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void ProbeVolume_ambient_probes_match_hemisphere(void) {
    // baked_lighting/probe_volume
    unsigned char *images[2] = {NULL, NULL};
    int w[2] = {0, 0}, h[2] = {0, 0};
    int i, lit = 0, largest = 0;

    for (i = 0; i < 2; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);

        if (i == 1) {
            ecs_singleton_set(world, LightBake, {.probe_spacing = 0.75f, .bounds_padding = 1,
                .compute = true});
        }

        ecs_singleton_set(world, AmbientLight, {.sky = {120, 160, 255},
            .ground = {200, 90, 40}, .intensity = 2});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 1, 6});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_set(world, view, View, {.camera = camera, .clear = {.enabled = true,
            .color = {10, 10, 20, 255}}, .lighting.enabled = true, .lighting.baked = true});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -1, 0});
        ecs_set(world, floor, Box, {10, 0.2f, 10});
        ecs_set(world, floor, Rgb, {200, 200, 200});
        ecs_entity_t ball = ecs_new(world);
        ecs_set(world, ball, Position, {-1, 0.5f, 0});
        ecs_set(world, ball, Rgb, {220, 220, 220});
        ecs_set(world, ball, Sphere, {.segments = 24, .smooth = true, .radius = 1});
        ecs_entity_t metal = ecs_new(world);
        ecs_set(world, metal, Position, {1.5f, 0, 0});
        ecs_set(world, metal, Rotation, {0, glm_rad(30), 0});
        ecs_set(world, metal, Box, {1, 2, 1});
        ecs_set(world, metal, PbrMaterial, {.metallic = 1, .roughness = 0.3f});
        ecs_entity_t mover = ecs_new(world);
        ecs_add(world, mover, DynamicTransform);
        ecs_set(world, mover, Position, {0, 3, -20});
        ecs_set(world, mover, Sphere, {.segments = 16, .radius = 2});
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Surface, {.width = 64, .height = 48, .write_to_file = "ambient.png",
            .resolution_scale = 1});
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/ambient.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int n = 0;
        images[i] = stbi_load(path, &w[i], &h[i], &n, 4);
        test_assert(images[i] != NULL);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(w[0], w[1]);
    test_int(h[0], h[1]);
    for (i = 0; i < w[0] * h[0] * 4; i ++) {
        int d = abs((int)images[0][i] - (int)images[1][i]);
        largest = d > largest ? d : largest;
        lit += (i % 4) != 3 && images[0][i] > 40;
    }

    test_assert(lit > 100);
    test_assert(largest <= 2);

    stbi_image_free(images[0]);
    stbi_image_free(images[1]);
}
