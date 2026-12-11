/**
 * @file ParallaxOcclusion.c
 * @brief Tests for the parallax occlusion mapping of a ParallaxOcclusion, checked on PNG captures.
 *
 * Two planes 4 units square stand side by side at x -3 and 3, facing +z, with an emissive checker
 * of cells 1 unit wide on a black, rough metal, seen by an ortho camera turned 60 degrees about y,
 * 32 pixels per unit. Their centers are 96 pixels apart in the 256 x 128 capture. The right plane
 * has the ParallaxOcclusion; a height of 0 everywhere puts its whole texture depth below the face,
 * so it shows moved toward the camera by depth * sin(60) * 32 pixels, 8.3 for a depth of 0.3.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include <math.h>
#include "render.h"
#include "../app/watch.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void ParallaxOcclusion_offset_toward_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {0, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex, .height = height});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_offset_toward_camera.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_offset_toward_camera.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_assert(shifts[0] >= 6 && shifts[0] <= 11);
    test_assert(shifts[1] <= -6 && shifts[1] >= -11);

    ecs_os_free(checker);
    ecs_fini(world);
}

void ParallaxOcclusion_uv_offset_toward_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {0, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingUv});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex, .height = height});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingUv});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_uv_offset_toward_camera.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_uv_offset_toward_camera.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_assert(shifts[0] >= 6 && shifts[0] <= 11);
    test_assert(shifts[1] <= -6 && shifts[1] >= -11);

    ecs_os_free(checker);
    ecs_fini(world);
}

void ParallaxOcclusion_triplanar_offset_toward_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true, .triplanar = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {0, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingObject, .size = 4, .blend = 0.3f});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex, .height = height});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingObject, .size = 4, .blend = 0.3f});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_triplanar_offset_toward_camera.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_triplanar_offset_toward_camera.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_assert(shifts[0] >= 6 && shifts[0] <= 11);
    test_assert(shifts[1] <= -6 && shifts[1] >= -11);

    ecs_os_free(checker);
    ecs_fini(world);
}

void ParallaxOcclusion_every_varying_offset_toward_camera(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true, .triplanar = true,
        .diffuse_transmission = true, .fresnel = true, .texture_scroll = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {0, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingObject, .size = 4, .blend = 0.3f});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex, .height = height});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingObject, .size = 4, .blend = 0.3f});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});
    for (i = 0; i < 2; i ++) {
        ecs_set(world, planes[i], DiffuseTransmission, {.factor = 0.5f, .color = {255, 255, 255}});
        ecs_set(world, planes[i], Fresnel, {.strength = 0.01f, .power = 5});
        ecs_set(world, planes[i], TextureScroll, {.normal_velocity = {0.001f, 0}});
    }

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_every_varying_offset_toward_camera.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_every_varying_offset_toward_camera.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_assert(shifts[0] >= 6 && shifts[0] <= 11);
    test_assert(shifts[1] <= -6 && shifts[1] >= -11);

    ecs_os_free(checker);
    ecs_fini(world);
}

void ParallaxOcclusion_no_offset_without_height(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {0, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_no_offset_without_height.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_no_offset_without_height.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_int(shifts[0], 0);
    test_int(shifts[1], 0);
    test_assert(sads[0] < 37 * 68 * 2);
    test_assert(sads[1] < 37 * 68 * 2);

    ecs_os_free(checker);
    ecs_fini(world);
}

void ParallaxOcclusion_no_offset_at_full_height(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t level = ecs_new(world), height = ecs_new(world);
    ecs_set(world, level, TexConstant, {.value = {1, 0, 0, 1}});
    ecs_set(world, height, TextureGraph, {.output = level, .width = 4, .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
    }

    ecs_set(world, planes[0], PbrTextures, {.emissive = tex});
    ecs_set(world, planes[0], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], PbrTextures, {.emissive = tex, .height = height});
    ecs_set(world, planes[1], TextureMapping, {.mode = MappingObject, .size = 4});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 32});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_no_offset_at_full_height.png", .resolution_scale = 1});

    const float angles[2] = {1.0471976f, -1.0471976f};
    int32_t shifts[2] = {0}, k;
    int64_t sads[2] = {0};
    for (k = 0; k < 2; k ++) {
        ecs_set(world, camera, Position, {10 * sinf(angles[k]), 0, 10 * cosf(angles[k])});
        ecs_set(world, camera, Rotation, {0, angles[k], 0});
        int32_t frames = 0;
        ecs_progress(world, 0);
        while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
            ecs_progress(world, 0);
            frames ++;
        }

        test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/parallax_no_offset_at_full_height.png", tmp);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        test_int(w, 256);
        test_int(h, 128);

        int64_t best = INT64_MAX, lo = 255, hi = 0;
        int32_t s, x, y;
        for (s = -12; s <= 12; s ++) {
            int64_t sad = 0;
            for (y = 30; y < 98; y ++) {
                for (x = 62; x < 99; x ++) {
                    int32_t a = img[(y * 256 + x) * 4 + 1];
                    int32_t b = img[(y * 256 + x + 96 + s) * 4 + 1];
                    sad += abs(a - b);
                    lo = a < lo ? a : lo;
                    hi = a > hi ? a : hi;
                }
            }

            if (sad < best) {
                best = sad;
                shifts[k] = s;
            }
        }

        test_assert(hi - lo > 100);
        sads[k] = best;
        stbi_image_free(img);
        ecs_os_free(path);
    }

    test_int(shifts[0], 0);
    test_int(shifts[1], 0);
    test_assert(sads[0] < 37 * 68 * 2);
    test_assert(sads[1] < 37 * 68 * 2);

    ecs_os_free(checker);
    ecs_fini(world);
}


void ParallaxOcclusion_steps_converge_at_grazing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    ecs_set(world, ecs_new(world), MeshShader, {.parallax = true});

    char *checker = box_file_locate("test/integration/visual/assets/checker.png");
    test_assert(checker != NULL);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = checker});
    ecs_entity_t bumps = ecs_new(world), height = ecs_new(world);
    ecs_set(world, bumps, TexNoise, {.frequency = 3, .octaves = 1, .seed = 7});
    ecs_set(world, height, TextureGraph, {.output = bumps, .width = 256,
        .format = GraphSingle});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 100});
    ecs_set(world, ecs_new(world), View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});

    ecs_entity_t planes[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        planes[i] = ecs_new(world);
        ecs_set(world, planes[i], Position, {i ? 3.0f : -3.0f, 0, 0});
        ecs_set(world, planes[i], Box, {4, 4, 0.1f});
        ecs_set(world, planes[i], Rgb, {0, 0, 0});
        ecs_set(world, planes[i], PbrMaterial, {.metallic = 1, .roughness = 1});
        ecs_set(world, planes[i], Emissive, {.strength = 1, .color = {255, 255, 255}});
        ecs_set(world, planes[i], PbrTextures, {.emissive = tex, .height = height});
        ecs_set(world, planes[i], TextureMapping, {.mode = MappingObject, .size = 4});
    }

    ecs_set(world, planes[0], ParallaxOcclusion, {.depth = 0.3f, .steps = 4});
    ecs_set(world, planes[1], ParallaxOcclusion, {.depth = 0.3f, .steps = 64});

    ecs_set(world, ecs_new(world), Surface, {.width = 256, .height = 128,
        .write_to_file = "parallax_steps_converge_at_grazing.png", .resolution_scale = 1});

    const float angle = acosf(0.3125f);
    ecs_set(world, camera, Position, {10 * sinf(angle), 0, 10 * cosf(angle)});
    ecs_set(world, camera, Rotation, {0, angle, 0});
    int32_t frames = 0;
    ecs_progress(world, 0);
    while ((ecs_get(world, tex, TextureStatus)->state == LoadPending ||
        !ecs_get(world, height, TextureStatus) ||
        ecs_get(world, height, TextureStatus)->state == LoadPending) && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    test_int(ecs_get(world, height, TextureStatus)->state, LoadReady);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/parallax_steps_converge_at_grazing.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 256);
    test_int(h, 128);

    int64_t sad = 0, lo = 255, hi = 0;
    int32_t x, y;
    for (y = 30; y < 98; y ++) {
        for (x = 82; x < 114; x ++) {
            int32_t a = img[(y * 256 + x) * 4 + 1];
            int32_t b = img[(y * 256 + x + 60) * 4 + 1];
            sad += abs(a - b);
            lo = a < lo ? a : lo;
            hi = a > hi ? a : hi;
        }
    }

    test_assert(hi - lo > 100);
    test_assert(sad < 4 * 32 * 68);

    stbi_image_free(img);
    ecs_os_free(path);
    ecs_os_free(checker);
    ecs_fini(world);
}
