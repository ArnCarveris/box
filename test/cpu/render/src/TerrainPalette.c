/**
 * @file TerrainPalette.c
 * @brief Tests for the palette of a Terrain with a Biome: the slices its materials take and keep,
 * the slices its tiles hold, and the records of its materials as the terrain shader reads them.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "draw_material.h"
#include <box_render_null.h>
#include "terrain.h"

void TerrainPalette_slices_stable(void) {
    TerrainPalette palette = {0};
    uint8_t slices[4] = {0};

    box_terrain_palette_assign(&palette, (ecs_entity_t[]){ 100, 200, 300 }, 3, slices);
    test_int(slices[0], 0);
    test_int(slices[1], 1);
    test_int(slices[2], 2);
    test_int(palette.count, 3);

    box_terrain_palette_assign(&palette, (ecs_entity_t[]){ 300, 100 }, 2, slices);
    test_int(slices[0], 2);
    test_int(slices[1], 0);
    test_int(palette.count, 3);
    test_uint(palette.materials[1], 0);

    box_terrain_palette_assign(&palette, (ecs_entity_t[]){ 400, 300, 100 }, 3, slices);
    test_int(slices[0], 1);
    test_int(slices[1], 2);
    test_int(slices[2], 0);
    test_int(palette.count, 3);

    box_terrain_palette_assign(&palette, (ecs_entity_t[]){ 400 }, 1, slices);
    test_int(slices[0], 1);
    test_int(palette.count, 2);
    test_uint(palette.materials[0], 0);
    test_uint(palette.materials[2], 0);
}

void TerrainPalette_biome_ids(void) {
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
    ecs_entity_t half = ecs_new(world), weight = ecs_new(world);
    ecs_set(world, half, TexConstant, {.value = {0.5f, 0.5f, 0.5f, 0.5f}});
    ecs_set(world, weight, TexSplit, {.input = half, .channel = ChannelR});
    ecs_entity_t grass = ecs_new(world), rock = ecs_new(world), dirt = ecs_new(world);
    ecs_set(world, grass, TerrainMaterial, {.size = 2});
    ecs_set(world, rock, TerrainMaterial, {.size = 4});
    ecs_set(world, dirt, TerrainMaterial, {.size = 3});
    ecs_entity_t biome = ecs_new(world);
    Biome *b = ecs_ensure(world, biome, Biome);
    ecs_vec_init_t(NULL, &b->layers, BiomeLayer, 3);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = rock,
        .weight = weight };
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass,
        .weight = weight };
    ecs_modified(world, biome, Biome);
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .biome = biome, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_progress(world, 0);

    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    test_assert(p != NULL);
    test_int(p->count, 2);
    test_int(p->layers, 3);
    test_uint(p->materials[0], grass);
    test_uint(p->materials[1], rock);
    test_int(p->rules, 1);
    test_uint(p->fallback, 0);
    test_assert(p->stack != 0);
    test_uint(p->ops[0], box_terrain_op(0, 0, BlendOver));
    test_uint(p->ops[1], box_terrain_op(1, 1, BlendOver));
    test_uint(p->ops[2], box_terrain_op(2, 0, BlendOver));
    uint32_t stack = p->stack;

    int32_t count, i;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0);
    for (i = 0; i < count; i ++) {
        test_assert(tiles[i]->shape.masks == 0);
        test_bool(tiles[i]->shape.palette, true);
        test_int(tiles[i]->shape.rule_count, 1);
        test_uint(tiles[i]->shape.stack, stack);
        test_assert(tiles[i]->shape.rules[0] != 0);
        test_assert(tiles[i]->shape.coarse_rules[0] != 0);
    }

    b = ecs_ensure(world, biome, Biome);
    ecs_vec_get_t(&b->layers, BiomeLayer, 0)->material = dirt;
    ecs_modified(world, biome, Biome);
    ecs_progress(world, 0);
    p = ecs_get(world, terrain, TerrainPalette);
    test_uint(p->materials[0], grass);
    test_uint(p->materials[1], rock);
    test_uint(p->materials[2], dirt);
    test_int(p->count, 3);
    test_uint(p->fallback, 2);
    test_uint(p->ops[0], box_terrain_op(0, 2, BlendOver));
    test_assert(p->stack != stack);
    tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        test_uint(tiles[i]->shape.stack, p->stack);
    }

    ecs_remove(world, terrain, Terrain);
    ecs_progress(world, 0);
    test_assert(!ecs_has(world, terrain, TerrainPalette));
    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainPalette_material_record(void) {
    box_render_terrain_material_t r;
    box_render_terrain_material_pack(NULL, NULL, &r);
    test_flt(r.scale, 0.5f);
    test_flt(r.sharpness, 4.0f);
    test_flt(r.height_bias, 0.0f);
    test_flt(r.macro, 1.0f / BOX_MATERIAL_VARIATION_MACRO_SCALE);
    test_uint(r.flags, 0);
    test_uint(r.variation & 0xFFu, 255);
    test_uint((r.variation >> 8) & 0xFFu, 255);
    test_uint((r.variation >> 16) & 0xFFu, 128);
    test_uint(r.variation >> 24, 0);

    TerrainMaterial m = { .size = 4, .sharpness = 8, .height_bias = 2, .triplanar = true,
        .variation = { .tiling = 0, .rotation = 0.5f, .macro = 0, .macro_scale = 20 } };
    PbrTextures t = { .albedo = 1, .normal = 2, .height = 3 };
    box_render_terrain_material_pack(&m, &t, &r);
    test_flt(r.scale, 0.25f);
    test_flt(r.sharpness, 8.0f);
    test_flt(r.height_bias, 1.0f);
    test_flt(r.macro, 0.05f);
    test_uint(r.flags, BOX_RENDER_MATERIAL_TRIPLANAR | BOX_RENDER_MATERIAL_NORMAL |
        BOX_RENDER_MATERIAL_HEIGHT);
    test_uint(r.variation & 0xFFu, 0);
    test_uint((r.variation >> 8) & 0xFFu, 128);
    test_uint((r.variation >> 16) & 0xFFu, 0);

    m = (TerrainMaterial){ .size = 0, .sharpness = -1, .height_bias = -3 };
    t = (PbrTextures){ .orm = 4 };
    box_render_terrain_material_pack(&m, &t, &r);
    test_flt(r.scale, 0.5f);
    test_flt(r.sharpness, 0.0f);
    test_flt(r.height_bias, -1.0f);
    test_uint(r.flags, BOX_RENDER_MATERIAL_ORM);
    test_int(ECS_SIZEOF(box_render_terrain_material_t), 32);
}
