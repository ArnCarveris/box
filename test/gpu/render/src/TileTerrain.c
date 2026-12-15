/**
 * @file TileTerrain.c
 * @brief Tests for drawing a TileTerrain on the GPU backend.
 *
 * A terrain turned to face the camera on the left is compared with a plain quad on the right
 * whose color is the atlas variant the dual cell under pixel 16 of row 16 should draw. The
 * atlases of gen_tile_atlases.py hold one color per variant.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** One terrain, its grid and kinds changed between frames: a corner variant, kinds in another
 * order, a whole tile, a 3x2 extended variant and a half transparent variant over the base. */
void TileTerrain_variants(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, Scene, {0});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_blend = true});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Rotation, {0, (float)GLM_PI, 0});
    ecs_set(world, light, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 32,
        .write_to_file = "tiles.png", .resolution_scale = 1});

    const char *paths[4] = {"test/assets/textures/tiles_base.png",
        "test/assets/textures/tiles_variants.png", "test/assets/textures/tiles_extended.png",
        "test/assets/textures/tiles_half.png"};
    ecs_entity_t mat[4];
    int32_t i, c, step;
    for (i = 0; i < 4; i ++) {
        ecs_entity_t tex = ecs_new(world);
        ecs_set(world, tex, TexturePath, {.path = ECS_CONST_CAST(char*, paths[i])});
        mat[i] = ecs_new(world);
        ecs_set(world, mat[i], PbrTextures, {.albedo = tex});
    }

    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Rotation, {(float)GLM_PI_2, 0, 0});
    ecs_set(world, terrain, Rgb, {255, 255, 255});
    ecs_set(world, terrain, PbrMaterial, {.metallic = 0, .roughness = 1});
    ecs_entity_t plain = ecs_new(world);
    ecs_set(world, plain, Position, {3.46f, 0, 0});
    ecs_set(world, plain, Quad, {3, 3});
    ecs_set(world, plain, PbrMaterial, {.metallic = 0, .roughness = 1});

    const struct {
        char k0, k1;
        int32_t m0, m1;
        const char *tiles;
        float x;
        Rgb expect;
    } steps[5] = {
        {'.', '#', 0, 1, "..\n.#", -3.46f, {136, 127, 128}},
        {'#', '.', 0, 1, "..\n.#", -3.46f, {120, 143, 128}},
        {'.', '#', 0, 1, "##\n##", -3.46f, {248, 15, 128}},
        {'#', 0, 2, -1, "###\n###", -3.96f, {168, 40, 200}},
        {'.', '#', 0, 3, "..\n.#", -3.46f, {152, 51, 51}}
    };
    char *path = flecs_asprintf("%s/tiles.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    for (step = 0; step < 5; step ++) {
        ecs_set(world, terrain, Position, {steps[step].x, 0, 0});
        if (steps[step].m1 < 0) {
            ecs_set(world, terrain, TileTerrain, {.size = 1,
                .kinds = BOX_VEC_VIEW(TileKind, {steps[step].k0, mat[steps[step].m0]}),
                .tiles = ECS_CONST_CAST(char*, steps[step].tiles)});
        } else {
            ecs_set(world, terrain, TileTerrain, {.size = 1,
                .kinds = BOX_VEC_VIEW(TileKind, {steps[step].k0, mat[steps[step].m0]},
                    {steps[step].k1, mat[steps[step].m1]}),
                .tiles = ECS_CONST_CAST(char*, steps[step].tiles)});
        }

        ecs_set_ptr(world, plain, Rgb, &steps[step].expect);
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
        }

        box_render_sync(world);
        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        int w = 0, h = 0, n = 0;
        unsigned char *img = stbi_load(path, &w, &h, &n, 4);
        test_assert(img != NULL);
        unsigned char *left = &img[(16 * 64 + 16) * 4];
        unsigned char *right = &img[(16 * 64 + 48) * 4];
        test_assert(left[0] > 32);
        for (c = 0; c < 3; c ++) {
            if (abs(left[c] - right[c]) > 3) {
                printf("step %d channel %d left %d right %d\n", step, c, left[c], right[c]);
            }

            test_assert(abs(left[c] - right[c]) <= 3);
        }

        stbi_image_free(img);
    }

    ecs_os_free(path);
    ecs_fini(world);
}
