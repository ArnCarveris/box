/**
 * @file Texture.c
 * @brief Tests for sampling textures in PBR texture layers on the GPU.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

void Texture_gpu_emissive_layer(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/halves.png", tmp);
    uint8_t px[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 64; i ++) {
        bool left = (i % 8) < 4;
        px[i * 4 + 0] = left ? 255 : 0;
        px[i * 4 + 1] = left ? 0 : 255;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 8, 8, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Position, {0, 3.2f, 0});
    ecs_set(world, plain, Quad, {12, 0.4f});
    ecs_set(world, plain, Rgb, {0, 0, 0});
    ecs_set(world, plain, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, plain, Emissive, {.strength = 1, .color = {0, 0, 255}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "emissive.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/emissive.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 12) * 4];
    unsigned char *right = &img[(16 * 64 + 52) * 4];
    unsigned char *top = &img[(1 * 64 + 32) * 4];
    test_assert(left[0] > 240);
    test_assert(left[1] < 20);
    test_assert(right[0] < 20);
    test_assert(right[1] > 240);
    test_assert(top[2] > 240);
    test_assert(top[0] < 20);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_emissive_layer_added(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/halves.png", tmp);
    uint8_t px[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 64; i ++) {
        bool left = (i % 8) < 4;
        px[i * 4 + 0] = left ? 255 : 0;
        px[i * 4 + 1] = left ? 0 : 255;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 8, 8, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "emissive.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    // Without a map the pipeline skips the sample: the emissive color is white on both halves
    char *path = flecs_asprintf("%s/emissive.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 12) * 4];
    unsigned char *right = &img[(16 * 64 + 52) * 4];
    test_assert(left[0] > 240);
    test_assert(left[1] > 240);
    test_assert(right[0] > 240);
    test_assert(right[1] > 240);
    stbi_image_free(img);

    // The map added at run time switches the batch to a pipeline that samples it
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    left = &img[(16 * 64 + 12) * 4];
    right = &img[(16 * 64 + 52) * 4];
    test_assert(left[0] > 240);
    test_assert(left[1] < 20);
    test_assert(right[0] < 20);
    test_assert(right[1] > 240);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_albedo_layer(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/blue.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 20;
        px[i * 4 + 1] = 40;
        px[i * 4 + 2] = 255;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_entity_t textured = ecs_new(world);
    ecs_set(world, textured, Position, {-3, 0, 0});
    ecs_set(world, textured, Quad, {5, 5});
    ecs_set(world, textured, Rgb, {255, 255, 255});
    ecs_set(world, textured, PbrMaterial, {.roughness = 1});
    ecs_set(world, textured, PbrTextures, {.albedo = tex});
    ecs_entity_t tinted = ecs_new(world);
    ecs_set(world, tinted, Position, {3, 0, 0});
    ecs_set(world, tinted, Quad, {5, 5});
    ecs_set(world, tinted, Rgb, {255, 0, 0});
    ecs_set(world, tinted, PbrMaterial, {.roughness = 1});
    ecs_set(world, tinted, PbrTextures, {.albedo = tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "albedo.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/albedo.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 18) * 4];
    unsigned char *right = &img[(16 * 64 + 46) * 4];
    test_assert(left[2] > 80);
    test_assert(left[2] > left[0] + 50);
    test_assert(left[2] > left[1] + 40);
    test_assert(right[0] < 40);
    test_assert(right[1] < 40);
    test_assert(right[2] < 40);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_wrap(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/halves.png", tmp);
    uint8_t px[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 64; i ++) {
        bool left = (i % 8) < 4;
        px[i * 4 + 0] = left ? 255 : 0;
        px[i * 4 + 1] = left ? 0 : 255;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 8, 8, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_set(world, quad, TextureTransform, {.scale_x = 2, .scale_y = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "wrap.png",
        .resolution_scale = 1});
    char *path = flecs_asprintf("%s/wrap.png", tmp);
    const TextureWrap wraps[3] = {WrapRepeat, WrapClamp, WrapMirror};
    const int32_t at_38[3] = {0, 1, 1}, at_52[3] = {1, 1, 0};
    for (i = 0; i < 3; i ++) {
        ecs_set(world, quad, TextureWrap, {wraps[i]});
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_assert(img[(16 * 64 + 10) * 4 + 0] > 240);
        test_assert(img[(16 * 64 + 24) * 4 + 1] > 240);
        test_assert(img[(16 * 64 + 38) * 4 + at_38[i]] > 240);
        test_assert(img[(16 * 64 + 38) * 4 + 1 - at_38[i]] < 20);
        test_assert(img[(16 * 64 + 52) * 4 + at_52[i]] > 240);
        stbi_image_free(img);
    }

    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_transform_change(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/halves.png", tmp);
    uint8_t px[8 * 8 * 4];
    int32_t i;
    for (i = 0; i < 64; i ++) {
        bool left = (i % 8) < 4;
        px[i * 4 + 0] = left ? 255 : 0;
        px[i * 4 + 1] = left ? 0 : 255;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 8, 8, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t still = ecs_new(world);
    ecs_set(world, still, Position, {0, 1.6f, 0});
    ecs_set(world, still, Quad, {12, 3});
    ecs_set(world, still, Rgb, {0, 0, 0});
    ecs_set(world, still, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, still, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, still, PbrTextures, {.emissive = tex});
    ecs_entity_t moving = ecs_new(world);
    ecs_add(world, moving, DynamicMaterial);
    ecs_set(world, moving, Position, {0, -1.6f, 0});
    ecs_set(world, moving, Quad, {12, 3});
    ecs_set(world, moving, Rgb, {0, 0, 0});
    ecs_set(world, moving, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, moving, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, moving, PbrTextures, {.emissive = tex});
    ecs_set(world, moving, TextureTransform, {.scale_x = 1, .scale_y = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "offset.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/offset.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(9 * 64 + 16) * 4 + 0] > 240);
    test_assert(img[(9 * 64 + 48) * 4 + 1] > 240);
    test_assert(img[(23 * 64 + 16) * 4 + 0] > 240);
    test_assert(img[(23 * 64 + 48) * 4 + 1] > 240);
    stbi_image_free(img);

    ecs_set(world, still, TextureTransform, {.scale_x = 1, .scale_y = 1, .offset_x = 0.5f});
    TextureTransform *uv = ecs_get_mut(world, moving, TextureTransform);
    uv->offset_x = 0.5f;
    ecs_progress(world, 0);
    box_render_sync(world);

    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(9 * 64 + 16) * 4 + 1] > 240);
    test_assert(img[(9 * 64 + 48) * 4 + 0] > 240);
    test_assert(img[(23 * 64 + 16) * 4 + 1] > 240);
    test_assert(img[(23 * 64 + 48) * 4 + 0] > 240);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_anisotropy(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/stripes.png", tmp);
    uint8_t px[8 * 8 * 4];
    int32_t i, x, y;
    for (i = 0; i < 64; i ++) {
        uint8_t v = (i % 8) < 4 ? 255 : 0;
        px[i * 4 + 0] = v;
        px[i * 4 + 1] = v;
        px[i * 4 + 2] = v;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 8, 8, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0.5f, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, 0, -100});
    ecs_set(world, floor, Rotation, {-(float)GLM_PI_2, 0, 0});
    ecs_set(world, floor, Quad, {20, 200});
    ecs_set(world, floor, Rgb, {0, 0, 0});
    ecs_set(world, floor, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, floor, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, floor, PbrTextures, {.emissive = tex});
    ecs_set(world, floor, TextureTransform, {.scale_x = 10, .scale_y = 100});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "aniso.png",
        .anisotropy = AnisotropyOff, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/aniso.png", tmp);
    int w = 0, h = 0, n = 0;
    int32_t contrast[2] = {0, 0};
    for (i = 0; i < 2; i ++) {
        if (i) {
            Surface *s = ecs_get_mut(world, e, Surface);
            s->anisotropy = AnisotropyUltra;
            ecs_modified(world, e, Surface);
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        for (y = 17; y < 19; y ++) {
            int32_t lo = 255, hi = 0;
            for (x = 16; x < 48; x ++) {
                int32_t v = img[(y * 64 + x) * 4 + 1];
                lo = v < lo ? v : lo;
                hi = v > hi ? v : hi;
            }

            contrast[i] = hi - lo > contrast[i] ? hi - lo : contrast[i];
        }

        stbi_image_free(img);
    }

    test_assert(contrast[1] > contrast[0] + 40);

    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_normal_layer(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *toward = flecs_asprintf("%s/toward.png", tmp);
    char *away = flecs_asprintf("%s/away.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 204;
        px[i * 4 + 1] = 128;
        px[i * 4 + 2] = 230;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(toward, 4, 4, 4, px, 4 * 4) != 0);
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 51;
    }

    test_assert(stbi_write_png(away, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t lit = ecs_new(world);
    ecs_set(world, lit, TexturePath, {.path = toward});
    ecs_entity_t dark = ecs_new(world);
    ecs_set(world, dark, TexturePath, {.path = away});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Position, {-3.5f, 0, 0});
    ecs_set(world, a, Quad, {6, 6});
    ecs_set(world, a, Rgb, {200, 200, 200});
    ecs_set(world, a, PbrMaterial, {.roughness = 1});
    ecs_set(world, a, PbrTextures, {.normal = lit});
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, {3.5f, 0, 0});
    ecs_set(world, b, Quad, {6, 6});
    ecs_set(world, b, Rgb, {200, 200, 200});
    ecs_set(world, b, PbrMaterial, {.roughness = 1});
    ecs_set(world, b, PbrTextures, {.normal = dark});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "normal.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/normal.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 16) * 4];
    unsigned char *right = &img[(16 * 64 + 48) * 4];
    test_assert(left[1] > right[1] + 40);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(toward);
    ecs_os_free(away);
    ecs_fini(world);
}

void Texture_gpu_reload_changes_image(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *red = flecs_asprintf("%s/red.png", tmp);
    char *green = flecs_asprintf("%s/green.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 255;
        px[i * 4 + 1] = 0;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(red, 4, 4, 4, px, 4 * 4) != 0);
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 0;
        px[i * 4 + 1] = 255;
    }

    test_assert(stbi_write_png(green, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = red});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "reload.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/reload.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 0] > 240);
    test_assert(img[(16 * 64 + 32) * 4 + 1] < 20);
    stbi_image_free(img);

    ecs_set(world, tex, TexturePath, {.path = green});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 0] < 20);
    test_assert(img[(16 * 64 + 32) * 4 + 1] > 240);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(red);
    ecs_os_free(green);
    ecs_fini(world);
}

void Texture_gpu_deleted_texture_unbinds(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/red.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 255;
        px[i * 4 + 1] = 0;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "unbind.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/unbind.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 1] < 20);
    stbi_image_free(img);

    ecs_delete(world, tex);
    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 0] > 240);
    test_assert(img[(16 * 64 + 32) * 4 + 1] > 240);
    test_assert(img[(16 * 64 + 32) * 4 + 2] > 240);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_inherited_from_prefab(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *red = flecs_asprintf("%s/red.png", tmp);
    char *green = flecs_asprintf("%s/green.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 255;
        px[i * 4 + 1] = 0;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(red, 4, 4, 4, px, 4 * 4) != 0);
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 0;
        px[i * 4 + 1] = 255;
    }

    test_assert(stbi_write_png(green, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t red_tex = ecs_new(world);
    ecs_set(world, red_tex, TexturePath, {.path = red});
    ecs_entity_t green_tex = ecs_new(world);
    ecs_set(world, green_tex, TexturePath, {.path = green});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, PbrTextures, {.emissive = red_tex});
    ecs_entity_t quad = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    test_assert(!ecs_owns(world, quad, PbrTextures));
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "prefab.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/prefab.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 0] > 240);
    test_assert(img[(16 * 64 + 32) * 4 + 1] < 20);
    stbi_image_free(img);

    ecs_set(world, prefab, PbrTextures, {.emissive = green_tex});
    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_assert(img[(16 * 64 + 32) * 4 + 0] < 20);
    test_assert(img[(16 * 64 + 32) * 4 + 1] > 240);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(red);
    ecs_os_free(green);
    ecs_fini(world);
}

void Texture_gpu_svg_colors(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/halves.svg", tmp);
    FILE *f = fopen(file, "w");
    test_assert(f != NULL);
    fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"8\" height=\"8\">"
        "<rect width=\"4\" height=\"8\" fill=\"#0000ff\"/>"
        "<rect x=\"4\" width=\"4\" height=\"8\" fill=\"#ffff00\"/></svg>", f);
    fclose(f);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file, .width = 64, .height = 64});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Quad, {12, 6});
    ecs_set(world, quad, Position, {0, 0, 0});
    ecs_set(world, quad, Rgb, {0, 0, 0});
    ecs_set(world, quad, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, quad, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, quad, PbrTextures, {.emissive = tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "svg.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, tex, Texture)->width, 64);
    char *path = flecs_asprintf("%s/svg.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 12) * 4];
    unsigned char *right = &img[(16 * 64 + 52) * 4];
    test_assert(left[0] < 20);
    test_assert(left[1] < 20);
    test_assert(left[2] > 240);
    test_assert(right[0] > 240);
    test_assert(right[1] > 240);
    test_assert(right[2] < 20);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_albedo_mip_linear_average(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/checker.png", tmp);
    char *grey_file = flecs_asprintf("%s/grey.png", tmp);
    uint8_t checker[16 * 16 * 4], grey[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = v;
            grey[i * 4 + c] = 188;
        }

        checker[i * 4 + 3] = 255;
        grey[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(grey_file, 16, 16, 4, grey, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t grey_tex = ecs_new(world);
    ecs_set(world, grey_tex, TexturePath, {.path = grey_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-3, 0, 0});
    ecs_set(world, far, Quad, {5, 5});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.roughness = 1});
    ecs_set(world, far, PbrTextures, {.albedo = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {3, 0, 0});
    ecs_set(world, flat, Quad, {5, 5});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.roughness = 1});
    ecs_set(world, flat, PbrTextures, {.albedo = grey_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "mips.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/mips.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 18) * 4];
    unsigned char *reference = &img[(16 * 64 + 46) * 4];
    test_assert(reference[1] > 60);
    test_assert(reference[1] < 250);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(grey_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_orm_mip_stored_average(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/rough_checker.png", tmp);
    char *half_file = flecs_asprintf("%s/rough_half.png", tmp);
    uint8_t checker[16 * 16 * 4], half[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        checker[i * 4 + 0] = 255;
        checker[i * 4 + 1] = v;
        checker[i * 4 + 2] = 255;
        checker[i * 4 + 3] = 255;
        half[i * 4 + 0] = 255;
        half[i * 4 + 1] = 128;
        half[i * 4 + 2] = 255;
        half[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(half_file, 16, 16, 4, half, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t half_tex = ecs_new(world);
    ecs_set(world, half_tex, TexturePath, {.path = half_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {0, 0, 3});
    ecs_set(world, light, PointLight, {.intensity = 2 * GLM_PIf, .range = 20});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-1.5f, 0, 0});
    ecs_set(world, far, Quad, {2.5f, 2.5f});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, far, PbrTextures, {.orm = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {1.5f, 0, 0});
    ecs_set(world, flat, Quad, {2.5f, 2.5f});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, flat, PbrTextures, {.orm = half_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "rough.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/rough.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 29) * 4];
    unsigned char *reference = &img[(16 * 64 + 34) * 4];
    test_assert(reference[1] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(half_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_orm_graph_mip_stored_average(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    int32_t c;
    ecs_entity_t uv = ecs_new(world), u = ecs_new(world), cell = ecs_new(world);
    ecs_entity_t stripe = ecs_new(world), orm = ecs_new(world);
    ecs_set(world, uv, TexCoords, {.scale = 8});
    ecs_set(world, u, TexSplit, {.input = uv, .channel = ChannelR});
    ecs_set(world, cell, TexFract, {.input = u});
    ecs_set(world, stripe, TexStep, {.input = cell, .edge_value = {0.5f, 0.5f, 0.5f, 0.5f}});
    ecs_set(world, orm, TexCombine, {.g = stripe, .r_value = 1, .b_value = 1, .a_value = 1});
    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TextureGraph, {.output = orm, .width = 16, .height = 16,
        .format = GraphLinear});
    ecs_entity_t half_orm = ecs_new(world);
    ecs_set(world, half_orm, TexCombine, {.r_value = 1, .g_value = 0.5f, .b_value = 1,
        .a_value = 1});
    ecs_entity_t half_tex = ecs_new(world);
    ecs_set(world, half_tex, TextureGraph, {.output = half_orm, .width = 16, .height = 16,
        .format = GraphLinear});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {0, 0, 3});
    ecs_set(world, light, PointLight, {.intensity = 2 * GLM_PIf, .range = 20});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-1.5f, 0, 0});
    ecs_set(world, far, Quad, {2.5f, 2.5f});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, far, PbrTextures, {.orm = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {1.5f, 0, 0});
    ecs_set(world, flat, Quad, {2.5f, 2.5f});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, flat, PbrTextures, {.orm = half_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "rough_graph.png",
        .resolution_scale = 1});
    for (c = 0; c < 10; c ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/rough_graph.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 29) * 4];
    unsigned char *reference = &img[(16 * 64 + 34) * 4];
    test_assert(reference[1] > 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_fini(world);
}

void Texture_gpu_mip_data_then_color(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/checker.png", tmp);
    char *grey_file = flecs_asprintf("%s/grey.png", tmp);
    uint8_t checker[16 * 16 * 4], grey[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = v;
            grey[i * 4 + c] = 188;
        }

        checker[i * 4 + 3] = 255;
        grey[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(grey_file, 16, 16, 4, grey, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t grey_tex = ecs_new(world);
    ecs_set(world, grey_tex, TexturePath, {.path = grey_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-3, 0, 0});
    ecs_set(world, far, Quad, {5, 5});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.roughness = 1});
    ecs_set(world, far, PbrTextures, {.orm = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {3, 0, 0});
    ecs_set(world, flat, Quad, {5, 5});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.roughness = 1});
    ecs_set(world, flat, PbrTextures, {.albedo = grey_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "data_color.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_set(world, far, PbrTextures, {.albedo = checker_tex});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/data_color.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 18) * 4];
    unsigned char *reference = &img[(16 * 64 + 46) * 4];
    test_assert(reference[1] > 60);
    test_assert(reference[1] < 250);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(grey_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_mip_shared_color_and_data(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/checker.png", tmp);
    char *grey_file = flecs_asprintf("%s/grey.png", tmp);
    uint8_t checker[16 * 16 * 4], grey[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = v;
            grey[i * 4 + c] = 188;
        }

        checker[i * 4 + 3] = 255;
        grey[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(grey_file, 16, 16, 4, grey, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t grey_tex = ecs_new(world);
    ecs_set(world, grey_tex, TexturePath, {.path = grey_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-3, 0, 0});
    ecs_set(world, far, Quad, {5, 5});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.roughness = 1});
    ecs_set(world, far, PbrTextures, {.albedo = checker_tex, .orm = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {3, 0, 0});
    ecs_set(world, flat, Quad, {5, 5});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.roughness = 1});
    ecs_set(world, flat, PbrTextures, {.albedo = grey_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "shared.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/shared.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 18) * 4];
    unsigned char *reference = &img[(16 * 64 + 46) * 4];
    test_assert(reference[1] > 60);
    test_assert(reference[1] < 250);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(grey_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_mip_reload_keeps_color(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/checker.png", tmp);
    char *grey_file = flecs_asprintf("%s/grey.png", tmp);
    uint8_t checker[16 * 16 * 4], grey[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = v;
            grey[i * 4 + c] = 188;
        }

        checker[i * 4 + 3] = 255;
        grey[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(grey_file, 16, 16, 4, grey, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t grey_tex = ecs_new(world);
    ecs_set(world, grey_tex, TexturePath, {.path = grey_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-3, 0, 0});
    ecs_set(world, far, Quad, {5, 5});
    ecs_set(world, far, Rgb, {255, 255, 255});
    ecs_set(world, far, PbrMaterial, {.roughness = 1});
    ecs_set(world, far, PbrTextures, {.albedo = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {3, 0, 0});
    ecs_set(world, flat, Quad, {5, 5});
    ecs_set(world, flat, Rgb, {255, 255, 255});
    ecs_set(world, flat, PbrMaterial, {.roughness = 1});
    ecs_set(world, flat, PbrTextures, {.albedo = grey_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "reloaded.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    char *inverted_file = flecs_asprintf("%s/inverted.png", tmp);
    for (i = 0; i < 256; i ++) {
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = (uint8_t)(255 - checker[i * 4 + c]);
        }
    }

    test_assert(stbi_write_png(inverted_file, 16, 16, 4, checker, 16 * 4) != 0);
    ecs_set(world, checker_tex, TexturePath, {.path = inverted_file});
    int32_t frames = 0;
    while (ecs_get(world, checker_tex, TextureStatus)->state == LoadPending &&
        frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, checker_tex, TextureStatus)->revision, 2);
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_os_free(inverted_file);

    char *path = flecs_asprintf("%s/reloaded.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 18) * 4];
    unsigned char *reference = &img[(16 * 64 + 46) * 4];
    test_assert(reference[1] > 60);
    test_assert(reference[1] < 250);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(grey_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_emissive_mip_linear_average(void) {
    // lighting_fixes/albedo_mips
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *checker_file = flecs_asprintf("%s/checker.png", tmp);
    char *grey_file = flecs_asprintf("%s/grey.png", tmp);
    uint8_t checker[16 * 16 * 4], grey[16 * 16 * 4];
    int32_t i, c;
    for (i = 0; i < 256; i ++) {
        uint8_t v = ((i % 16) + (i / 16)) % 2 ? 255 : 0;
        for (c = 0; c < 3; c ++) {
            checker[i * 4 + c] = v;
            grey[i * 4 + c] = 188;
        }

        checker[i * 4 + 3] = 255;
        grey[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(checker_file, 16, 16, 4, checker, 16 * 4) != 0);
    test_assert(stbi_write_png(grey_file, 16, 16, 4, grey, 16 * 4) != 0);

    ecs_entity_t checker_tex = ecs_new(world);
    ecs_set(world, checker_tex, TexturePath, {.path = checker_file});
    ecs_entity_t grey_tex = ecs_new(world);
    ecs_set(world, grey_tex, TexturePath, {.path = grey_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {-3, 0, 0});
    ecs_set(world, far, Quad, {5, 5});
    ecs_set(world, far, Rgb, {0, 0, 0});
    ecs_set(world, far, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, far, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, far, PbrTextures, {.emissive = checker_tex});
    ecs_set(world, far, TextureTransform, {.scale_x = 64, .scale_y = 64});
    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Position, {3, 0, 0});
    ecs_set(world, flat, Quad, {5, 5});
    ecs_set(world, flat, Rgb, {0, 0, 0});
    ecs_set(world, flat, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, flat, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_set(world, flat, PbrTextures, {.emissive = grey_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "emissive_mips.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/emissive_mips.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *averaged = &img[(16 * 64 + 18) * 4];
    unsigned char *reference = &img[(16 * 64 + 46) * 4];
    test_assert(reference[1] > 60);
    test_assert(reference[1] < 250);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(averaged[c] - reference[c]) < 12);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(grey_file);
    ecs_os_free(checker_file);
    ecs_fini(world);
}

void Texture_gpu_mips_many_textures_one_frame(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/many_mips.png", tmp);
    uint8_t *pixels = ecs_os_malloc(64 * 64 * 4);
    int32_t i;
    for (i = 0; i < 64 * 64; i ++) {
        pixels[i * 4 + 0] = (uint8_t)(i % 64 * 4);
        pixels[i * 4 + 1] = (uint8_t)(i / 64 * 4);
        pixels[i * 4 + 2] = 128;
        pixels[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 64, 64, 4, pixels, 64 * 4) != 0);
    ecs_os_free(pixels);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    for (i = 0; i < 50; i ++) {
        ecs_entity_t tex = ecs_new(world);
        ecs_set(world, tex, TexturePath, {.path = file});
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {(float)(i % 10) * 0.08f - 0.4f,
            (float)(i / 10) * 0.08f - 0.2f, 0});
        ecs_set(world, e, Quad, {0.08f, 0.08f});
        ecs_set(world, e, Rgb, {255, 255, 255});
        ecs_set(world, e, PbrTextures, {.albedo = tex});
    }

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "many_mips.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/many_mips.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 64);
    test_int(h, 64);
    unsigned char *center = &img[(32 * 64 + 32) * 4];
    test_assert(center[0] + center[1] + center[2] > 0);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_orm_roughness_green(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/orm_smooth.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 255;
        px[i * 4 + 1] = 25;
        px[i * 4 + 2] = 255;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    ecs_entity_t left_light = ecs_new(world);
    ecs_set(world, left_light, Position, {-1.5f, 0, 2});
    ecs_set(world, left_light, PointLight, {.intensity = 4 * GLM_PIf, .range = 10});
    ecs_entity_t right_light = ecs_new(world);
    ecs_set(world, right_light, Position, {1.5f, 0, 2});
    ecs_set(world, right_light, PointLight, {.intensity = 4 * GLM_PIf, .range = 10});
    ecs_entity_t rough = ecs_new(world);
    ecs_set(world, rough, Position, {-1.5f, 0, 0});
    ecs_set(world, rough, Quad, {2.5f, 2.5f});
    ecs_set(world, rough, Rgb, {255, 255, 255});
    ecs_set(world, rough, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_entity_t smooth = ecs_new(world);
    ecs_set(world, smooth, Position, {1.5f, 0, 0});
    ecs_set(world, smooth, Quad, {2.5f, 2.5f});
    ecs_set(world, smooth, Rgb, {255, 255, 255});
    ecs_set(world, smooth, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, smooth, PbrTextures, {.orm = tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 128, .height = 64, .write_to_file = "orm_green.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/orm_green.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    int32_t x, y, rough_peak = 0, smooth_peak = 0, rough_bright = 0, smooth_bright = 0;
    for (y = 24; y < 40; y ++) {
        for (x = 42; x < 58; x ++) {
            rough_peak = glm_max(rough_peak, img[(y * 128 + x) * 4 + 1]);
            smooth_peak = glm_max(smooth_peak, img[(y * 128 + x + 28) * 4 + 1]);
        }
    }

    for (y = 24; y < 40; y ++) {
        for (x = 42; x < 58; x ++) {
            rough_bright += img[(y * 128 + x) * 4 + 1] * 2 > rough_peak;
            smooth_bright += img[(y * 128 + x + 28) * 4 + 1] * 2 > smooth_peak;
        }
    }

    test_assert(rough_peak > 20);
    test_assert(smooth_peak > rough_peak + 40);
    test_assert(smooth_bright * 4 < rough_bright);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_orm_metallic_blue(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *dielectric_file = flecs_asprintf("%s/orm_dielectric.png", tmp);
    char *metal_file = flecs_asprintf("%s/orm_metal.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i, c;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 255;
        px[i * 4 + 1] = 255;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(dielectric_file, 4, 4, 4, px, 4 * 4) != 0);
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 2] = 255;
    }

    test_assert(stbi_write_png(metal_file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t dielectric_tex = ecs_new(world);
    ecs_set(world, dielectric_tex, TexturePath, {.path = dielectric_file});
    ecs_entity_t metal_tex = ecs_new(world);
    ecs_set(world, metal_tex, TexturePath, {.path = metal_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_singleton_set(world, AmbientLight, {
        .sky = {255, 255, 255}, .ground = {255, 255, 255}, .intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, DirectionalLight, {.intensity = 0});
    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Position, {-4, 0, 0});
    ecs_set(world, plain, Quad, {3, 3});
    ecs_set(world, plain, Rgb, {60, 200, 60});
    ecs_set(world, plain, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_entity_t dielectric = ecs_new(world);
    ecs_set(world, dielectric, Position, {0, 0, 0});
    ecs_set(world, dielectric, Quad, {3, 3});
    ecs_set(world, dielectric, Rgb, {60, 200, 60});
    ecs_set(world, dielectric, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, dielectric, PbrTextures, {.orm = dielectric_tex});
    ecs_entity_t metal = ecs_new(world);
    ecs_set(world, metal, Position, {4, 0, 0});
    ecs_set(world, metal, Quad, {3, 3});
    ecs_set(world, metal, Rgb, {60, 200, 60});
    ecs_set(world, metal, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, metal, PbrTextures, {.orm = metal_tex});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 128, .height = 64, .write_to_file = "orm_blue.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/orm_blue.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *reference = &img[(32 * 128 + 27) * 4];
    unsigned char *diffuse = &img[(32 * 128 + 64) * 4];
    unsigned char *metallic = &img[(32 * 128 + 101) * 4];
    test_assert(reference[1] > 150);
    test_assert(reference[1] > reference[0] + 60);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(diffuse[c] - reference[c]) < 4);
    }

    test_assert(diffuse[1] > metallic[1] + 30);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(metal_file);
    ecs_os_free(dielectric_file);
    ecs_fini(world);
}

void Texture_gpu_orm_occlusion_indirect_only(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/orm_occluded.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i, c;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 0;
        px[i * 4 + 1] = 255;
        px[i * 4 + 2] = 255;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_singleton_set(world, AmbientLight, {
        .sky = {255, 255, 255}, .ground = {255, 255, 255}, .intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 0});
    ecs_entity_t occluded = ecs_new(world);
    ecs_set(world, occluded, Position, {-2, 0, 0});
    ecs_set(world, occluded, Quad, {3, 3});
    ecs_set(world, occluded, Rgb, {200, 200, 200});
    ecs_set(world, occluded, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_set(world, occluded, PbrTextures, {.orm = tex});
    ecs_entity_t open = ecs_new(world);
    ecs_set(world, open, Position, {2, 0, 0});
    ecs_set(world, open, Quad, {3, 3});
    ecs_set(world, open, Rgb, {200, 200, 200});
    ecs_set(world, open, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "orm_red.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/orm_red.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *left = &img[(16 * 64 + 22) * 4];
    unsigned char *right = &img[(16 * 64 + 41) * 4];
    test_assert(right[1] > 100);
    for (c = 0; c < 3; c ++) {
        test_assert(left[c] < 4);
    }

    stbi_image_free(img);

    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    left = &img[(16 * 64 + 22) * 4];
    right = &img[(16 * 64 + 41) * 4];
    test_assert(right[1] > 100);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(left[c] - right[c]) < 4);
    }

    stbi_image_free(img);

    ecs_set(world, sun, DirectionalLight, {.intensity = 0});
    ecs_set(world, occluded, Emissive, {.strength = 1, .color = {255, 120, 40}});
    ecs_set(world, open, Emissive, {.strength = 1, .color = {255, 120, 40}});
    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    left = &img[(16 * 64 + 22) * 4];
    right = &img[(16 * 64 + 41) * 4];
    test_assert(right[0] > 200);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(left[c] - right[c]) < 4);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}

void Texture_gpu_orm_missing_layer_unchanged(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *white_file = flecs_asprintf("%s/orm_white.png", tmp);
    char *occluded_file = flecs_asprintf("%s/orm_black_red.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i;
    memset(px, 255, sizeof(px));
    test_assert(stbi_write_png(white_file, 4, 4, 4, px, 4 * 4) != 0);
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 0;
    }

    test_assert(stbi_write_png(occluded_file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t white_tex = ecs_new(world);
    ecs_set(world, white_tex, TexturePath, {.path = white_file});
    ecs_entity_t occluded_tex = ecs_new(world);
    ecs_set(world, occluded_tex, TexturePath, {.path = occluded_file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {-1, 0.5f, 2});
    ecs_set(world, light, PointLight, {.intensity = 3 * GLM_PIf, .range = 10});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Position, {-1.5f, 0, 0});
    ecs_set(world, quad, Quad, {2.5f, 2.5f});
    ecs_set(world, quad, Rgb, {200, 140, 90});
    ecs_set(world, quad, PbrMaterial, {.metallic = 0.5f, .roughness = 0.4f});
    ecs_set(world, quad, Emissive, {.strength = 0.2f, .color = {40, 80, 255}});
    ecs_entity_t probe = ecs_new(world);
    ecs_set(world, probe, Position, {1.5f, 0, 0});
    ecs_set(world, probe, Quad, {2.5f, 2.5f});
    ecs_set(world, probe, Rgb, {200, 200, 200});
    ecs_set(world, probe, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "orm_missing.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/orm_missing.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *before = ecs_os_malloc(64 * 32 * 4);
    ecs_os_memcpy(before, img, 64 * 32 * 4);
    stbi_image_free(img);

    ecs_set(world, quad, PbrTextures, {.orm = white_tex});
    ecs_set(world, probe, PbrTextures, {.orm = occluded_tex});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *probe_before = &before[(16 * 64 + 39) * 4];
    unsigned char *probe_after = &img[(16 * 64 + 39) * 4];
    test_assert(probe_before[1] > probe_after[1] + 10);
    int32_t x, y, c;
    for (y = 0; y < 32; y ++) {
        for (x = 0; x < 32; x ++) {
            for (c = 0; c < 3; c ++) {
                test_int(img[(y * 64 + x) * 4 + c], before[(y * 64 + x) * 4 + c]);
            }
        }
    }

    stbi_image_free(img);
    ecs_os_free(before);
    ecs_os_free(path);
    ecs_os_free(occluded_file);
    ecs_os_free(white_file);
    ecs_fini(world);
}

void Texture_gpu_orm_back_face_plain(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_set(world, ecs_new(world), MeshShader, {.double_sided = true});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *file = flecs_asprintf("%s/orm_back.png", tmp);
    uint8_t px[4 * 4 * 4];
    int32_t i, c;
    for (i = 0; i < 16; i ++) {
        px[i * 4 + 0] = 0;
        px[i * 4 + 1] = 25;
        px[i * 4 + 2] = 0;
        px[i * 4 + 3] = 255;
    }

    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = true});
    ecs_singleton_set(world, AmbientLight, {
        .sky = {255, 255, 255}, .ground = {255, 255, 255}, .intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, DirectionalLight, {.intensity = 0});
    ecs_entity_t front = ecs_new(world);
    ecs_set(world, front, Position, {-4, 0, 0});
    ecs_set(world, front, Quad, {3, 3});
    ecs_set(world, front, Rgb, {200, 200, 200});
    ecs_set(world, front, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, front, PbrTextures, {.orm = tex});
    ecs_entity_t back = ecs_new(world);
    ecs_set(world, back, Position, {0, 0, 0});
    ecs_set(world, back, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, back, Quad, {3, 3});
    ecs_set(world, back, Rgb, {200, 200, 200});
    ecs_set(world, back, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, back, PbrTextures, {.orm = tex});
    ecs_set(world, back, BackFaceMode, {BackFacePlain});
    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Position, {4, 0, 0});
    ecs_set(world, plain, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, plain, Quad, {3, 3});
    ecs_set(world, plain, Rgb, {200, 200, 200});
    ecs_set(world, plain, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, plain, BackFaceMode, {BackFacePlain});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 128, .height = 64, .write_to_file = "orm_back.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/orm_back.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    unsigned char *textured = &img[(32 * 128 + 27) * 4];
    unsigned char *backside = &img[(32 * 128 + 64) * 4];
    unsigned char *reference = &img[(32 * 128 + 101) * 4];
    test_assert(reference[1] > 60);
    test_assert(textured[1] < 4);
    for (c = 0; c < 3; c ++) {
        test_assert(abs(backside[c] - reference[c]) < 4);
    }

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(file);
    ecs_fini(world);
}
