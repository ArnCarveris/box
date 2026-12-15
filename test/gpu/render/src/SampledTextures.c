/**
 * @file SampledTextures.c
 * @brief Tests for the mesh variants that declare the most sampled textures, which draw with
 * every lighting feature of the scene on and within the 16 sampled textures per shader stage
 * that WebGPU devices bind by default.
 *
 * Each case renders a shape of the variant in front of an opaque box and checks that no device
 * error, no shader or pipeline error and no error message occurred, and that the shape drew.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** RGB PNG of 16 by 16 pixels of (128, 200, 50) */
#define MASK_RGB_PNG "test/assets/textures/mask_rgb.png"

/** Water with PlanarReflection and TextureLayers, the variant with the most sampled textures */
void SampledTextures_water_planar_layers(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.water = true, .planar_reflection = true,
        .texture_layers = true});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}, .lighting = {.enabled = true}});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {-1, 0.5f, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t spot = ecs_new(world);
    ecs_set(world, spot, Position, {0, 4, 2});
    ecs_set(world, spot, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, spot, SpotLight, {.intensity = 20, .range = 20, .inner_angle = 20,
        .outer_angle = 40, .shadows = true});

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = MASK_RGB_PNG});
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, TextureLayer, {.amount = 1, .direction = {0, 1, 0}, .contrast = 8,
        .albedo = LayerMix, .roughness = LayerKeep, .metallic = LayerKeep,
        .occlusion = LayerKeep, .normal = LayerMix});
    ecs_set(world, layer, PbrTextures, {.albedo = tex, .normal = tex});

    ecs_entity_t water = ecs_new(world);
    ecs_set(world, water, Position, {0, 0, 0});
    ecs_set(world, water, Box, {40, 0.02f, 40});
    ecs_set(world, water, Rgb, {255, 255, 255});
    ecs_set(world, water, PbrMaterial, {.metallic = 0, .roughness = 0.05f});
    ecs_set(world, water, Water, {.shallow_color = {40, 120, 160}, .deep_color = {10, 40, 80},
        .depth = 1, .visibility = 2, .absorption = {255, 255, 255}, .foam_scale = 1});
    ecs_set(world, water, PlanarReflection, {.resolution = 1, .clip_offset = 0.02f,
        .distortion = 0.02f});
    ecs_set(world, water, TextureLayers, {.layers = {layer}});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {0, 1.5f, 0});
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Rgb, {255, 0, 0});
    ecs_set(world, box, Emissive, {.strength = 4, .color = {255, 0, 0}});

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .write_to_file = "sampled_water_planar_layers.png", .resolution_scale = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t stats;
    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.count.errors, 0);
    test_int(stats.count.shader_errors, 0);
    test_int(ecs_singleton_get(world, AppStatus)->errors, 0);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
        "sampled_water_planar_layers.png");
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 64);
    unsigned char *p = &img[(60 * 64 + 32) * 4];
    test_assert(p[0] > 4 || p[1] > 4 || p[2] > 4);
    stbi_image_free(img);
    ecs_os_free(path);
    ecs_fini(world);
}

/** A transmissive shape with a TextureBlend, which samples the opaque snapshot and its depth */
void SampledTextures_glass_texture_blend(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.transmission = true, .texture_blend = true});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}, .lighting = {.enabled = true}});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t spot = ecs_new(world);
    ecs_set(world, spot, Position, {0, 0, 4});
    ecs_set(world, spot, SpotLight, {.intensity = 20, .range = 20, .inner_angle = 20,
        .outer_angle = 40, .shadows = true});

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = MASK_RGB_PNG});
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, PbrTextures, {.albedo = tex});

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -2});
    ecs_set(world, wall, Box, {20, 20, 0.1f});
    ecs_set(world, wall, Rgb, {0, 0, 0});
    ecs_set(world, wall, Emissive, {.strength = 2, .color = {0, 0, 255}});
    ecs_entity_t glass = ecs_new(world);
    ecs_set(world, glass, Position, {0, 0, 0});
    ecs_set(world, glass, Quad, {3, 3});
    ecs_set(world, glass, Rgb, {255, 255, 255});
    ecs_set(world, glass, PbrMaterial, {.metallic = 0, .roughness = 0.1f});
    ecs_set(world, glass, Transmission, {.transmission_factor = 1, .ior = 1.5f,
        .attenuation_distance = 100, .attenuation_color = {255, 255, 255}});
    ecs_set(world, glass, TextureBlend, {.layers = {layer}});

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 32,
        .write_to_file = "sampled_glass_texture_blend.png", .resolution_scale = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t stats;
    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.count.errors, 0);
    test_int(stats.count.shader_errors, 0);
    test_int(ecs_singleton_get(world, AppStatus)->errors, 0);
    test_assert(stats.count.transmission_snapshots > 0);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
        "sampled_glass_texture_blend.png");
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 64);
    unsigned char *center = &img[(16 * 64 + 32) * 4];
    unsigned char *edge = &img[(16 * 64 + 2) * 4];
    test_assert(center[2] > 4);
    test_assert(abs(center[0] - edge[0]) + abs(center[1] - edge[1]) +
        abs(center[2] - edge[2]) > 3);
    stbi_image_free(img);
    ecs_os_free(path);
    ecs_fini(world);
}

/** An alpha blended shape with TextureLayers */
void SampledTextures_blended_layers(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend, .texture_layers = true});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}, .lighting = {.enabled = true}});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t spot = ecs_new(world);
    ecs_set(world, spot, Position, {0, 0, 4});
    ecs_set(world, spot, SpotLight, {.intensity = 20, .range = 20, .inner_angle = 20,
        .outer_angle = 40, .shadows = true});

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = MASK_RGB_PNG});
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, TextureLayer, {.amount = 1, .direction = {0, 1, 0}, .contrast = 8,
        .albedo = LayerMix, .roughness = LayerKeep, .metallic = LayerKeep,
        .occlusion = LayerKeep});
    ecs_set(world, layer, PbrTextures, {.albedo = tex});

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -2});
    ecs_set(world, wall, Box, {20, 20, 0.1f});
    ecs_set(world, wall, Rgb, {0, 0, 0});
    ecs_set(world, wall, Emissive, {.strength = 2, .color = {0, 0, 255}});
    ecs_entity_t pane = ecs_new(world);
    ecs_set(world, pane, Position, {0, 0, 0});
    ecs_set(world, pane, Quad, {3, 3});
    ecs_set(world, pane, Rgb, {255, 255, 255});
    ecs_set(world, pane, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_set(world, pane, Opacity, {0.5f});
    ecs_set(world, pane, TextureLayers, {.layers = {layer}});

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 32,
        .write_to_file = "sampled_blended_layers.png", .resolution_scale = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t stats;
    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.count.errors, 0);
    test_int(stats.count.shader_errors, 0);
    test_int(ecs_singleton_get(world, AppStatus)->errors, 0);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
        "sampled_blended_layers.png");
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 64);
    unsigned char *center = &img[(16 * 64 + 32) * 4];
    test_assert(center[0] > 4 || center[1] > 4);
    test_assert(center[2] > 4);
    stbi_image_free(img);
    ecs_os_free(path);
    ecs_fini(world);
}
