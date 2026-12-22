/**
 * @file TerrainPaint.c
 * @brief Tests for the painted masks of a TerrainPaint: the strokes, their files and the area
 * they shape.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "../../../../src/posix.h"
#include <box_render_null.h>
#include "render.h"
#include "tileset.h"
#include "texture.h"

void TerrainPaint_stroke_and_erase(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t worn = ecs_entity(world, { .name = "worn" });
    ecs_set(world, worn, TerrainPaint, {0});

    test_bool(box_terrain_paint_stroke(world, worn, 1, 5, 5, 4, 1), true);
    test_flt(box_terrain_paint_mask(world, worn, 1, 5, 5), 1);
    test_flt(box_terrain_paint_mask(world, worn, 0, 5, 5), 0);
    test_assert(fabsf(box_terrain_paint_mask(world, worn, 1, 7, 5) - 143.0f / 255.0f) < 1e-5f);
    test_flt(box_terrain_paint_mask(world, worn, 1, 9.5, 5), 0);
    test_assert(fabsf(box_terrain_paint_mask(world, worn, 1, 7.25, 5) -
        0.5f * (143.0f + 95.0f) / 255.0f) < 1e-5f);

    test_bool(box_terrain_paint_stroke(world, worn, 2, 32, -1, 2, 0.5f), true);
    test_assert(fabsf(box_terrain_paint_mask(world, worn, 2, 32, -1) - 128.0f / 255.0f) < 1e-5f);
    test_assert(box_terrain_paint_mask(world, worn, 2, 31.5, -0.5) > 0.2f);
    test_assert(box_terrain_paint_mask(world, worn, 2, 32.5, -1.5) > 0.2f);
    box_terrain_paint_t *paint = box_terrain_paint_get(world, worn);
    double bounds[4];
    test_bool(box_terrain_paint_bounds(paint, bounds), true);
    test_flt(bounds[0], 0);
    test_flt(bounds[1], -32);
    test_flt(bounds[2], 64);
    test_flt(bounds[3], 32);

    test_bool(box_terrain_paint_stroke(world, worn, 4, 5, 5, 4, 1), false);
    test_bool(box_terrain_paint_stroke(world, worn, 1, 5, 5, 0, 1), false);
    test_bool(box_terrain_paint_stroke(world, worn, 1, 5, 5, 4, 0), false);
    test_bool(box_terrain_paint_stroke(world, worn, 1, -100, 5, 4, -1), false);
    test_bool(box_terrain_paint_stroke(world, ecs_new(world), 1, 5, 5, 4, 1), false);

    test_bool(box_terrain_paint_stroke(world, worn, 2, 32, -1, 4, -1), true);
    test_bool(box_terrain_paint_stroke(world, worn, 1, 5, 5, 8, -1), true);
    test_flt(box_terrain_paint_mask(world, worn, 1, 5, 5), 0);
    test_bool(box_terrain_paint_bounds(paint, bounds), false);
    ecs_fini(world);
}

void TerrainPaint_save_load(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *dir = flecs_asprintf("/tmp/box_paint_%d", (int)getpid());
    char *first = flecs_asprintf("%s/0_0.png", dir), *second = flecs_asprintf("%s/-1_0.png", dir);
    ecs_entity_t worn = ecs_entity(world, { .name = "worn" });
    ecs_set(world, worn, TerrainPaint, {.path = dir});
    test_assert(ecs_script_run(world, "paint",
        "const r = box.terrain.paint_stroke(worn, 0, 10, 10, 4, 1)\n"
        "const s = box.terrain.paint_stroke(worn, 3, -0.5, 10, 3, 0.5)\n"
        "const t = box.terrain.paint_save(worn)\n"
        "worn_probe { box.transform.Position: "
        "{box.terrain.paint_mask(worn, 0, 10, 10), box.terrain.paint_mask(worn, 3, -0.5, 10), "
        "box.terrain.paint_mask(worn, 1, 10, 10)} }\n", NULL) == 0);
    const Position *probe = ecs_get(world, ecs_lookup(world, "worn_probe"), Position);
    test_assert(probe != NULL);
    test_flt(probe->x, 1);
    test_assert(fabs(probe->y - 128.0 / 255.0) < 1e-5);
    test_flt(probe->z, 0);
    test_assert(access(first, F_OK) == 0);
    test_assert(access(second, F_OK) == 0);
    ecs_fini(world);

    world = ecs_init();
    ECS_IMPORT(world, Box);
    worn = ecs_entity(world, { .name = "worn" });
    ecs_set(world, worn, TerrainPaint, {.path = dir});
    test_flt(box_terrain_paint_mask(world, worn, 0, 10, 10), 1);
    test_assert(fabsf(box_terrain_paint_mask(world, worn, 3, -0.5, 10) - 128.0f / 255.0f) < 1e-5f);
    test_assert(fabsf(box_terrain_paint_mask(world, worn, 0, 12, 10) - 143.0f / 255.0f) < 1e-5f);

    test_bool(box_terrain_paint_stroke(world, worn, 3, -0.5, 10, 4, -1), true);
    test_bool(box_terrain_paint_save(world, worn), true);
    test_assert(access(second, F_OK) != 0);
    test_assert(access(first, F_OK) == 0);
    ecs_fini(world);

    unlink(first);
    unlink(second);
    rmdir(dir);
    ecs_os_free(first);
    ecs_os_free(second);
    ecs_os_free(dir);
}

void TerrainPaint_shapes_area(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t grass = ecs_new(world), dirt = ecs_new(world);
    ecs_set(world, grass, TerrainMaterial, {.size = 2});
    ecs_set(world, dirt, TerrainMaterial, {.size = 3});
    ecs_entity_t base = ecs_new(world), path = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, path, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = dirt };
    ecs_modified(world, path, Biome);
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .biome = base, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t worn = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, worn, TerrainPaint, {0});
    ecs_set(world, worn, TerrainArea, {.biome = path, .channel = 2, .opacity = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    test_assert(p != NULL && p->areas != NULL);
    test_int(ecs_vec_count(&p->areas->list), 1);
    box_terrain_area_t *a = *ecs_vec_first_t(&p->areas->list, box_terrain_area_t*);
    test_bool(a->drawn, false);
    int32_t dirty = -1, count = 0, i, before[1024];
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0 && count <= 1024);
    for (i = 0; i < count; i ++) {
        before[i] = tiles[i]->restacks;
        test_int(tiles[i]->area_count, 0);
    }

    test_bool(box_terrain_paint_stroke(world, worn, 2, 6, 6, 2, 1), true);
    ecs_progress(world, 0);
    test_bool(a->drawn, true);
    test_assert(fabs(a->bounds[0] - -0.5) < 1e-6 && fabs(a->bounds[1] - -0.5) < 1e-6);
    test_assert(fabs(a->bounds[2] - 32.5) < 1e-6 && fabs(a->bounds[3] - 32.5) < 1e-6);
    test_assert(box_terrain_area_dirty(world, terrain, &dirty) != NULL);
    test_assert(dirty >= 1);
    tiles = box_terrain_tiles(world, terrain, &count);
    int32_t stacked = 0;
    for (i = 0; i < count; i ++) {
        if (tiles[i]->shape.level == 0 && tiles[i]->shape.ix == 0 && tiles[i]->shape.iz == 0) {
            test_int(tiles[i]->area_count, 1);
            test_assert(tiles[i]->areas[0] == worn);
            stacked ++;
        }

        before[i] = tiles[i]->restacks;
    }

    test_int(stacked, 1);
    ecs_progress(world, 0);
    test_assert(box_terrain_area_dirty(world, terrain, &dirty) == NULL);

    test_bool(box_terrain_paint_stroke(world, worn, 2, 20, 20, 1, 1), true);
    ecs_progress(world, 0);
    const double *r = box_terrain_area_dirty(world, terrain, &dirty);
    test_int(dirty, 1);
    test_assert(fabs(r[0] - 18.5) < 1e-6 && fabs(r[1] - 18.5) < 1e-6);
    test_assert(fabs(r[2] - 21.5) < 1e-6 && fabs(r[3] - 21.5) < 1e-6);
    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainPaint_partial_atlas(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t scene = ecs_new(world);
    for (int i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, TerrainPaint, {0});
        test_assert(box_terrain_paint_stroke(world, e, 1, -32, -12, 2, 1));
        test_assert(box_terrain_paint_stroke(world, e, 0, 76, 70, 4, 1));
        box_terrain_paint_t *paint = box_terrain_paint_get(world, e);
        if (!i) {
            box_terrain_paint_flush(world, paint, scene, NULL);
        }
        test_assert(box_terrain_paint_stroke(world, e, 2, -32, -12, 3, 1));
        test_assert(box_terrain_paint_stroke(world, e, 1, -32, -12, 1, -1));
        box_terrain_paint_flush(world, paint, scene, NULL);
    }

    ecs_iter_t it = ecs_each(world, TexturePixels);
    const TexturePixels *reference = NULL;
    int count = 0;
    while (ecs_each_next(&it)) {
        const TexturePixels *images = ecs_field(&it, TexturePixels, 0);
        for (int i = 0; i < it.count; i ++) {
            if (ecs_get_parent(world, ecs_get_parent(world, it.entities[i])) != scene) {
                continue;
            }
            const TexturePixels *image = &images[i];
            if (reference) {
                test_int(image->width, reference->width);
                test_int(image->height, reference->height);
                test_int(memcmp(image->pixels, reference->pixels,
                    image->width * image->height * 4), 0);
            }
            reference = image;
            count ++;
        }
    }
    test_int(count, 2);
    ecs_fini(world);
}
