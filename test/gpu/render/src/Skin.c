/**
 * @file Skin.c
 * @brief Tests for skinned meshes on the GPU: the vertex stages of the forward pass and of the
 * shadow casters move the vertices of a Skin instance to the pose of its clip, a playing clip
 * moves them without uploads, and a switch of clips fades from the pose of the clip before.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

#define SKIN_SIZE (128)

static const char *skin_gpu_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.animation\n"
    "using box.curve\n"
    "using box.camera\n"
    "using box.view\n"
    "using box.light\n"
    "$ { AmbientLight: {intensity: 0.2} }\n"
    "shaders {\n"
    "  plain { MeshShader: {} }\n"
    "  skinned { MeshShader: {wind: true, surfaces: true, vertex_data: true} }\n"
    "}\n"
    "camera { Position: {0, 12, 0}; Rotation: {-1.5707963, 0, 0}; Camera: {fov: 60} }\n"
    "view { View: {camera: camera, clear: {enabled: true, color: {0, 0, 0, 255}},"
    "  shadows: {enabled: true}} }\n"
    "sun { Rotation: {0.7853982, 0, 0}; DirectionalLight: {intensity: 3.1415927} }\n"
    "floor { Position: {0, -0.1, 0}; Box: {40, 0.2, 40}; Rgb: {255, 255, 255} }\n"
    "slide {\n"
    "  Clip: {duration: 2}\n"
    "  move { Track: {component: Position, member: \"x\", target: \"arm\","
    "    curve: {keys: [{0, 0}, {2, 4}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  body { Position: {-3, 0.5, 0}; Box: {1, 1, 1}; Rgb: {255, 0, 0} }\n"
    "  arm {\n"
    "    Position: {0, 2, 0}\n"
    "    hand { Position: {0, 0, 0}; Box: {1, 0.2, 1}; Rgb: {0, 0, 255} }\n"
    "  }\n"
    "}\n"
    "hold {\n"
    "  Clip: {duration: 2}\n"
    "  move { Track: {component: Position, member: \"x\", target: \"arm\","
    "    curve: {keys: [{0, 4}, {2, 4}]}} }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [slide]}; Rgb: {255, 255, 255} }\n"
    "prefab FadeHero { Skin: {rig: Rig, clips: [slide, hold], fade: 1}; Rgb: {255, 255, 255} }\n";

void Skin_clip_moves_vertices_and_shadow(void) {
    float blue_x[2] = {0, 0}, shadow_x[2] = {0, 0};
    int32_t pass, blue_count[2] = {0, 0}, red_count[2] = {0, 0};
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        test_int(ecs_script_run(world, "skin", skin_gpu_scene, NULL), 0);
        ecs_entity_t hero = ecs_new_w_pair(world, EcsIsA, ecs_lookup(world, "Hero"));
        ecs_set(world, hero, Position, {0, 0, 0});
        ecs_set(world, hero, Animator, {.clip = ecs_lookup(world, "slide"),
            .time = pass ? 1.0f : 0.0f, .speed = 1, .mode = AnimationLoop, .paused = true});

        ecs_entity_t surface = ecs_new(world);
        ecs_set(world, surface, Surface, {.width = SKIN_SIZE, .height = SKIN_SIZE,
            .write_to_file = "skin_pose.png", .resolution_scale = 1});
        int32_t i;
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 1.0f / 64.0f);
            box_render_sync(world);
        }

        ecs_delete(world, surface);
        char *path = flecs_asprintf("%s/skin_pose.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);
        test_int(w, SKIN_SIZE);
        test_int(h, SKIN_SIZE);

        int32_t x, y, shadows = 0;
        for (y = 0; y < h; y ++) {
            for (x = 0; x < w; x ++) {
                const unsigned char *p = &px[(y * w + x) * 4];
                if (p[2] > 60 && p[2] > 2 * p[0] && p[2] > 2 * p[1]) {
                    blue_x[pass] += (float)x;
                    blue_count[pass] ++;
                } else if (p[0] > 60 && p[0] > 2 * p[1] && p[0] > 2 * p[2]) {
                    red_count[pass] ++;
                } else if (p[0] < 110 && p[1] > 30 && p[1] < 110 && p[2] < 130) {
                    shadow_x[pass] += (float)x;
                    shadows ++;
                }
            }
        }

        test_assert(blue_count[pass] > 40);
        test_assert(red_count[pass] > 40);
        test_assert(shadows > 80);
        blue_x[pass] /= (float)blue_count[pass];
        shadow_x[pass] /= (float)shadows;
        stbi_image_free(px);
        ecs_fini(world);
    }

    float moved = fabsf(blue_x[1] - blue_x[0]);
    test_assert(moved > 15.0f && moved < 24.0f);
    test_assert(fabsf(shadow_x[1] - shadow_x[0]) > 4.0f);
    test_assert(abs(blue_count[1] - blue_count[0]) < blue_count[0] / 3);
    test_assert(abs(red_count[1] - red_count[0]) < red_count[0] / 5);
}

void Skin_game_clock_pause_holds_pose(void) {
    float blue_x[2] = {0, 0};
    int32_t pass, blue_count[2] = {0, 0};
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        test_int(ecs_script_run(world, "skin", skin_gpu_scene, NULL), 0);
        ecs_singleton_set(world, GameClock, {.paused = true, .scale = 1});
        ecs_entity_t hero = ecs_new_w_pair(world, EcsIsA, ecs_lookup(world, "Hero"));
        ecs_set(world, hero, Position, {0, 0, 0});
        if (pass) {
            ecs_add_id(world, hero, UnscaledTime);
        }

        ecs_set(world, hero, Animator, {.clip = ecs_lookup(world, "slide"), .speed = 1,
            .mode = AnimationLoop});

        ecs_entity_t surface = ecs_new(world);
        ecs_set(world, surface, Surface, {.width = SKIN_SIZE, .height = SKIN_SIZE,
            .write_to_file = "skin_clock.png", .resolution_scale = 1});
        int32_t i;
        for (i = 0; i < 16; i ++) {
            ecs_progress(world, 1.0f / 16.0f);
            box_render_sync(world);
        }

        test_flt(ecs_get(world, hero, Animator)->time, pass ? 1.0f : 0.0f);
        ecs_delete(world, surface);
        char *path = flecs_asprintf("%s/skin_clock.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);

        int32_t x, y;
        for (y = 0; y < h; y ++) {
            for (x = 0; x < w; x ++) {
                const unsigned char *p = &px[(y * w + x) * 4];
                if (p[2] > 60 && p[2] > 2 * p[0] && p[2] > 2 * p[1]) {
                    blue_x[pass] += (float)x;
                    blue_count[pass] ++;
                }
            }
        }

        test_assert(blue_count[pass] > 40);
        blue_x[pass] /= (float)blue_count[pass];
        stbi_image_free(px);
        ecs_fini(world);
    }

    float moved = fabsf(blue_x[1] - blue_x[0]);
    test_assert(moved > 15.0f && moved < 24.0f);
}

void Skin_fade_mixes_clips(void) {
    float blue_x[3] = {0, 0, 0};
    int32_t pass, blue_count[3] = {0, 0, 0};
    for (pass = 0; pass < 3; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        test_int(ecs_script_run(world, "skin", skin_gpu_scene, NULL), 0);
        ecs_entity_t hero = ecs_new_w_pair(world, EcsIsA, ecs_lookup(world, "FadeHero"));
        ecs_set(world, hero, Position, {0, 0, 0});
        ecs_set(world, hero, Animator, {.clip = ecs_lookup(world, pass == 2 ? "hold" : "slide"),
            .speed = 1, .mode = AnimationLoop, .paused = true});

        ecs_entity_t surface = ecs_new(world);
        ecs_set(world, surface, Surface, {.width = SKIN_SIZE, .height = SKIN_SIZE,
            .write_to_file = "skin_fade.png", .resolution_scale = 1});
        int32_t i;
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 1.0f / 16.0f);
            box_render_sync(world);
        }

        if (pass == 1) {
            ecs_set(world, hero, Animator, {.clip = ecs_lookup(world, "hold"), .speed = 1,
                .mode = AnimationLoop, .paused = true});
            for (i = 0; i < 9; i ++) {
                ecs_progress(world, 1.0f / 16.0f);
                box_render_sync(world);
            }
        }

        ecs_delete(world, surface);
        char *path = flecs_asprintf("%s/skin_fade.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);

        int32_t x, y;
        for (y = 0; y < h; y ++) {
            for (x = 0; x < w; x ++) {
                const unsigned char *p = &px[(y * w + x) * 4];
                if (p[2] > 60 && p[2] > 2 * p[0] && p[2] > 2 * p[1]) {
                    blue_x[pass] += (float)x;
                    blue_count[pass] ++;
                }
            }
        }

        test_assert(blue_count[pass] > 40);
        blue_x[pass] /= (float)blue_count[pass];
        stbi_image_free(px);
        ecs_fini(world);
    }

    float full = blue_x[2] - blue_x[0];
    float mixed = (blue_x[1] - blue_x[0]) / full;
    test_assert(fabsf(full) > 15.0f);
    test_assert(mixed > 0.3f && mixed < 0.7f);
}
