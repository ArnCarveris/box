/**
 * @file TerrainArea.c
 * @brief Tests for the areas of a Terrain: the order of their stack from the hierarchy and their
 * priorities, and the tiles an edit of an area dirties.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <box_render_null.h>
#include "render.h"
#include "tileset.h"
#include "texture.h"

void TerrainArea_stack_order(void) {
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
    ecs_entity_t base = ecs_new(world), ground = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, ground, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = dirt };
    ecs_modified(world, ground, Biome);
    ecs_entity_t terrain = ecs_entity(world, { .name = "land" });
    ecs_set(world, terrain, Terrain, {.height = height, .biome = base, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});

    ecs_entity_t town = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, town, Rectangle, {.size = {20, 20}});
    ecs_set(world, town, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_entity_t market = ecs_entity(world, { .name = "market", .parent = town });
    ecs_set(world, market, Ellipse, {.radius = {4, 4}});
    ecs_set(world, market, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1,
        .priority = -5});
    ecs_entity_t well = ecs_entity(world, { .name = "well", .parent = market });
    ecs_set(world, well, Ellipse, {.radius = {1, 1}});
    ecs_set(world, well, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_entity_t farm = ecs_entity(world, { .name = "farm", .parent = terrain });
    ecs_set(world, farm, Rectangle, {.size = {10, 10}});
    ecs_set(world, farm, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_entity_t road = ecs_entity(world, { .name = "road", .parent = terrain });
    ecs_set(world, road, Rectangle, {.size = {30, 2}});
    ecs_set(world, road, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1,
        .priority = 1});
    ecs_entity_t meadow = ecs_entity(world, { .name = "meadow", .parent = terrain });
    ecs_set(world, meadow, Rectangle, {.size = {40, 40}});
    ecs_set(world, meadow, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1,
        .priority = -1});
    ecs_entity_t hidden = ecs_entity(world, { .name = "hidden", .parent = terrain });
    ecs_set(world, hidden, Rectangle, {.size = {10, 10}});
    ecs_set(world, hidden, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_enable(world, hidden, false);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    test_assert(p != NULL);
    test_assert(p->areas != NULL);
    ecs_entity_t expect[] = { meadow, farm, town, market, well, road };
    test_int(ecs_vec_count(&p->areas->list), 6);
    box_terrain_area_t **list = ecs_vec_first(&p->areas->list);
    int32_t i, k, count = 0, checked = 0;
    for (i = 0; i < 6; i ++) {
        test_assert(list[i]->entity == expect[i]);
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        if (tiles[i]->shape.level != 0 || tiles[i]->shape.ix != 0 || tiles[i]->shape.iz != 0) {
            continue;
        }

        test_int(tiles[i]->area_count, 6);
        for (k = 0; k < 6; k ++) {
            test_assert(tiles[i]->areas[k] == expect[k]);
        }

        checked ++;
    }

    test_int(checked, 1);

    ecs_set(world, farm, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1,
        .priority = 2});
    ecs_progress(world, 0);
    ecs_entity_t moved[] = { meadow, town, market, well, road, farm };
    list = ecs_vec_first(&p->areas->list);
    for (i = 0; i < 6; i ++) {
        test_assert(list[i]->entity == moved[i]);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainArea_dirty_rects(void) {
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
    ecs_entity_t base = ecs_new(world), ground = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, ground, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = dirt };
    ecs_modified(world, ground, Biome);
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .biome = base, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, patch, Position, {8, 0, 8});
    ecs_set(world, patch, Rectangle, {.size = {4, 4}});
    ecs_set(world, patch, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    int32_t dirty = -1, count = 0, i, k, before[1024];
    test_assert(box_terrain_area_dirty(world, terrain, &dirty) == NULL);
    test_int(dirty, 0);
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0 && count <= 1024);
    for (i = 0; i < count; i ++) {
        before[i] = tiles[i]->restacks;
    }

    ecs_set(world, patch, Position, {40, 0, 8});
    ecs_progress(world, 0);
    const double *r = box_terrain_area_dirty(world, terrain, &dirty);
    test_int(dirty, 2);
    double expect[8] = { 5.5, 5.5, 10.5, 10.5, 37.5, 5.5, 42.5, 10.5 };
    for (i = 0; i < 8; i ++) {
        test_assert(fabs(r[i] - expect[i]) < 1e-4);
    }

    int32_t touched = 0, untouched = 0, n = 0;
    tiles = box_terrain_tiles(world, terrain, &n);
    test_int(n, count);
    int32_t intervals = box_terrain_cell_intervals(17);
    for (i = 0; i < count; i ++) {
        const TerrainTile *s = &tiles[i]->shape;
        double size = 16.0 * (double)(1 << s->level);
        double margin = 2.0 * size / 16.0 * (double)(intervals + 1);
        double w[4] = { s->ix * size - margin, s->iz * size - margin,
            (s->ix + 1) * size + margin, (s->iz + 1) * size + margin };
        bool hit = false;
        for (k = 0; k < 2; k ++) {
            const double *e = &expect[k * 4];
            hit |= !(e[0] > w[2] || e[2] < w[0] || e[1] > w[3] || e[3] < w[1]);
        }

        test_int(tiles[i]->restacks - before[i], hit ? 1 : 0);
        touched += hit;
        untouched += !hit;
        before[i] = tiles[i]->restacks;
    }

    test_assert(touched > 0);
    test_assert(untouched > 0);

    ecs_progress(world, 0);
    test_assert(box_terrain_area_dirty(world, terrain, &dirty) == NULL);
    tiles = box_terrain_tiles(world, terrain, &n);
    for (i = 0; i < count; i ++) {
        test_int(tiles[i]->restacks, before[i]);
    }

    ecs_delete(world, patch);
    ecs_progress(world, 0);
    r = box_terrain_area_dirty(world, terrain, &dirty);
    test_int(dirty, 1);
    for (i = 0; i < 4; i ++) {
        test_assert(fabs(r[i] - expect[4 + i]) < 1e-4);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

/** Once the areas settled, a frame in which nothing they read changed does not update the
 * modifiers and the areas of the terrain, nor does the camera moving over it. */
void TerrainArea_idle_derives_nothing(void) {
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
    ecs_entity_t base = ecs_new(world), ground = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, ground, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = dirt };
    ecs_modified(world, ground, Biome);
    ecs_entity_t terrain = ecs_entity(world, { .name = "land" });
    ecs_set(world, terrain, Terrain, {.height = height, .biome = base, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, patch, Position, {8, 0, 8});
    ecs_set(world, patch, Rectangle, {.size = {4, 4}});
    ecs_set(world, patch, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    int32_t derived = box_terrain_derived(world);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    test_int(box_terrain_derived(world), derived);
    ecs_set(world, camera, Position, {3, 20, 5});
    ecs_progress(world, 0);
    ecs_set(world, camera, Position, {6, 20, 9});
    ecs_progress(world, 0);
    test_int(box_terrain_derived(world), derived);
    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    test_int(ecs_vec_count(&p->areas->list), 1);

    ecs_fini(world);
    box_render_null_free(null);
}

/** Each input of the areas updates them again: the transform of an ancestor, the shape of a
 * shape entity, the layers of a biome, an area enabled, an area moved under the terrain and the
 * name that orders two areas. */
void TerrainArea_inputs_derive_again(void) {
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
    ecs_entity_t base = ecs_new(world), ground = ecs_new(world);
    Biome *b = ecs_ensure(world, base, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, base, Biome);
    b = ecs_ensure(world, ground, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = dirt };
    ecs_modified(world, ground, Biome);
    ecs_entity_t terrain = ecs_entity(world, { .name = "land" });
    ecs_set(world, terrain, Terrain, {.height = height, .biome = base, .tile_size = 16,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_entity_t group = ecs_entity(world, { .name = "group", .parent = terrain });
    ecs_set(world, group, Position, {0, 0, 0});
    ecs_entity_t outline = ecs_new(world);
    ecs_set(world, outline, Position, {8, 0, 8});
    ecs_set(world, outline, Rectangle, {.size = {4, 4}});
    ecs_entity_t b_area = ecs_entity(world, { .name = "b", .parent = group });
    ecs_set(world, b_area, Position, {0, 0, 0});
    ecs_set(world, b_area, TerrainArea, {.shape = outline, .biome = ground, .falloff = 1,
        .opacity = 1});
    ecs_entity_t c_area = ecs_entity(world, { .name = "c", .parent = group });
    ecs_set(world, c_area, Position, {0, 0, 0});
    ecs_set(world, c_area, Ellipse, {.radius = {2, 2}});
    ecs_set(world, c_area, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_entity_t off = ecs_entity(world, { .name = "off", .parent = terrain });
    ecs_set(world, off, Rectangle, {.size = {4, 4}});
    ecs_set(world, off, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    ecs_enable(world, off, false);
    ecs_entity_t elsewhere = ecs_new(world);
    ecs_entity_t stray = ecs_entity(world, { .name = "stray", .parent = elsewhere });
    ecs_set(world, stray, Rectangle, {.size = {4, 4}});
    ecs_set(world, stray, TerrainArea, {.biome = ground, .falloff = 1, .opacity = 1});
    int32_t i, dirty = 0;
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    test_int(ecs_vec_count(&p->areas->list), 2);
    box_terrain_area_t **list = ecs_vec_first(&p->areas->list);
    test_assert(list[0]->entity == b_area);
    test_assert(list[1]->entity == c_area);
    double b_was = list[0]->bounds[0], c_was = list[1]->bounds[0];

    int32_t derived = box_terrain_derived(world);
    ecs_set(world, group, Position, {20, 0, 0});
    ecs_progress(world, 0);
    test_assert(box_terrain_derived(world) > derived);
    test_assert(box_terrain_area_dirty(world, terrain, &dirty) != NULL);
    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    test_assert(list[1]->entity == c_area);
    test_assert(fabs(list[1]->bounds[0] - (c_was + 20.0)) < 1e-4);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    derived = box_terrain_derived(world);
    ecs_set(world, outline, Rectangle, {.size = {12, 12}});
    ecs_progress(world, 0);
    test_assert(box_terrain_derived(world) > derived);
    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    test_assert(list[0]->entity == b_area);
    test_assert(list[0]->bounds[0] != b_was);
    double b_now = list[0]->bounds[0];
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    derived = box_terrain_derived(world);
    ecs_set(world, outline, Position, {2, 0, 8});
    ecs_progress(world, 0);
    test_assert(box_terrain_derived(world) > derived);
    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    test_assert(list[0]->bounds[0] != b_now);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    uint64_t lowering = list[0]->lowering;
    b = ecs_ensure(world, ground, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){ .material = grass };
    ecs_modified(world, ground, Biome);
    ecs_progress(world, 0);
    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    test_assert(list[0]->lowering != lowering);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
    }

    ecs_enable(world, off, true);
    ecs_progress(world, 0);
    p = ecs_get(world, terrain, TerrainPalette);
    test_int(ecs_vec_count(&p->areas->list), 3);

    ecs_add_pair(world, stray, EcsChildOf, terrain);
    ecs_progress(world, 0);
    p = ecs_get(world, terrain, TerrainPalette);
    test_int(ecs_vec_count(&p->areas->list), 4);

    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    int32_t b_at = -1, c_at = -1;
    for (i = 0; i < 4; i ++) {
        b_at = list[i]->entity == b_area ? i : b_at;
        c_at = list[i]->entity == c_area ? i : c_at;
    }

    test_assert(b_at < c_at);
    ecs_set_name(world, b_area, "d");
    ecs_progress(world, 0);
    p = ecs_get(world, terrain, TerrainPalette);
    list = ecs_vec_first(&p->areas->list);
    for (i = 0; i < 4; i ++) {
        b_at = list[i]->entity == b_area ? i : b_at;
        c_at = list[i]->entity == c_area ? i : c_at;
    }

    test_assert(b_at > c_at);

    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainArea_remove_with_queued_edits(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    ecs_set(world, ecs_new(world), View, {.camera = camera});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {0});
    ecs_entity_t material = ecs_new(world), biome = ecs_new(world);
    ecs_set(world, material, TerrainMaterial, {.size = 2});
    Biome *b = ecs_ensure(world, biome, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){.material = material};
    ecs_modified(world, biome, Biome);
    ecs_entity_t land = ecs_new(world), area = ecs_new_w_pair(world, EcsChildOf, land);
    ecs_set(world, land, Terrain, {.height = height, .biome = biome, .tile_size = 8,
        .resolution = 17, .levels = 2, .lod_distance = 48, .budget = 1000});
    ecs_set(world, area, Rectangle, {.size = {64, 64}});
    ecs_set(world, area, TerrainArea, {.biome = biome, .opacity = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    int32_t count = 0, covered = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
    for (int32_t i = 0; i < count; i ++) {
        covered += tiles[i]->area_count != 0;
    }
    test_assert(covered > 2);
    ecs_get_mut(world, land, Terrain)->budget = 1;
    ecs_modified(world, land, Terrain);
    ecs_delete(world, area);
    ecs_progress(world, 0);
    tiles = box_terrain_tiles(world, land, &count);
    for (int32_t i = 0; i < count; i ++) {
        test_int(tiles[i]->area_count, 0);
        const TerrainTile *tile = &tiles[i]->shape;
        for (int32_t r = 0; r < tile->rule_count; r ++) {
            const TextureGraph *graph = ecs_get(world, tile->rules[r], TextureGraph);
            test_assert(graph && ecs_is_alive(world, graph->output));
        }
    }
    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainArea_independent_rules(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t flat = ecs_new(world), biome = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t m = ecs_new(world);
    ecs_set(world, m, TerrainMaterial, {.size = 2});
    Biome *b = ecs_ensure(world, biome, Biome);
    for (int i = 0; i < 5; i ++) {
        *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){
            .material = m, .noise = {.scale = 4, .seed = i + 1} };
    }
    ecs_modified(world, biome, Biome);
    ecs_set(world, land, Terrain, {.height = flat, .biome = biome, .tile_size = 32,
        .resolution = 65, .levels = 1, .lod_distance = 48});
    ecs_progress(world, 0);
    const TerrainPalette *p = ecs_get(world, land, TerrainPalette);
    test_assert(p != NULL);
    test_int(p->rules, 2);
    ecs_entity_t first = p->groups[0], second = p->groups[1];
    ecs_entity_t noise = ecs_get(world, p->outputs[0], TexCombine)->r;
    b = ecs_get_mut(world, biome, Biome);
    ecs_vec_get_t(&b->layers, BiomeLayer, 4)->noise.seed ++;
    ecs_modified(world, biome, Biome);
    ecs_progress(world, 0);
    p = ecs_get(world, land, TerrainPalette);
    test_assert(p->groups[0] == first);
    test_assert(p->groups[1] != second);
    test_assert(!ecs_is_alive(world, second));
    test_assert(ecs_is_alive(world, noise));
    test_assert(ecs_get(world, p->outputs[0], TexCombine)->r == noise);
    ecs_fini(world);
}

void TerrainArea_opacity_node(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t flat = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t m = ecs_new(world), biome = ecs_new(world);
    ecs_set(world, m, TerrainMaterial, {.size = 2});
    Biome *b = ecs_ensure(world, biome, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){.material = m};
    ecs_modified(world, biome, Biome);
    ecs_set(world, land, Terrain, {.height = flat, .biome = biome, .tile_size = 32,
        .resolution = 17, .levels = 1, .lod_distance = 48});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, land);
    ecs_set(world, patch, Rectangle, {.size = {5, 5}});
    float values[] = {1, 0.25f, 0, 1};
    ecs_entity_t scale = 0, layer = 0;
    for (int i = 0; i < 4; i ++) {
        ecs_set(world, patch, TerrainArea, {.biome = biome, .opacity = values[i]});
        ecs_progress(world, 0);
        const TerrainPalette *p = ecs_get(world, land, TerrainPalette);
        test_int(ecs_vec_count(&p->areas->list), 1);
        box_terrain_area_t *a = *ecs_vec_first_t(&p->areas->list, box_terrain_area_t*);
        const TexCombine *c = ecs_get(world, a->outputs[0], TexCombine);
        test_assert(c != NULL);
        if (!i) {
            scale = c->r;
            layer = c->g;
        }
        test_assert(c->r == scale && c->g == layer);
        const TexMultiply *mul = ecs_get(world, scale, TexMultiply);
        test_assert(mul && mul->b_value[0] == values[i]);
    }
    ecs_fini(world);
}

void TerrainArea_path_dirty_extent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t flat = ecs_new(world), biome = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t material = ecs_new(world);
    ecs_set(world, material, TerrainMaterial, {.size = 2});
    Biome *b = ecs_ensure(world, biome, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){.material = material};
    ecs_modified(world, biome, Biome);
    ecs_set(world, land, Terrain, {.height = flat, .biome = biome, .tile_size = 8,
        .resolution = 65, .levels = 1, .lod_distance = 16});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, land);
    Path3D *path = ecs_ensure(world, patch, Path3D);
    *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
        .kind = PathLine, .end = {8, 0, 0} };
    ecs_modified(world, patch, Path3D);
    ecs_set(world, patch, TerrainArea, {.width = 2, .opacity = 1, .biome = biome,
        .falloff = 0.5f, .edge_noise = {.amplitude = 0.25f, .scale = 4}});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_set(world, patch, Position, {0, 0, 1});
    ecs_progress(world, 0);
    int32_t count = 0;
    const double *r = box_terrain_area_dirty(world, land, &count);
    test_int(count, 2);
    for (int32_t i = 0; i < count; i ++) {
        test_assert(fabs(r[i * 4] + 1.5) < 1e-4);
        test_assert(fabs(r[i * 4 + 1] - (i - 1.5)) < 1e-4);
        test_assert(fabs(r[i * 4 + 2] - 9.5) < 1e-4);
        test_assert(fabs(r[i * 4 + 3] - (i + 1.5)) < 1e-4);
    }
    ecs_fini(world);
}

void TerrainArea_shared_graph_updates(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_singleton_get_mut(world, App)->async_loads = true;
    ecs_singleton_get_mut(world, AppStatus)->running = true;
    ecs_singleton_ensure(world, LoadSamples);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t flat = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_set(world, land, Terrain, {.height = flat, .tile_size = 16, .resolution = 65,
        .levels = 1, .lod_distance = 128, .budget = 1000});
    ecs_entity_t independent = ecs_new(world);
    ecs_set(world, independent, TextureGraph, {.output = flat, .width = 8});
    for (int i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60);
    }

    ecs_get_mut(world, land, Terrain)->budget = 2;
    ecs_modified(world, land, Terrain);
    int32_t count;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
    test_assert(count > 16);
    int32_t pending = 0;
    for (int i = 1; i <= 3; i ++) {
        ecs_set(world, flat, TexConstant, {.value = {(float)i}});
        ecs_progress(world, 1.0f / 60);
        box_terrain_work_t work = box_terrain_main_work(world);
        test_assert(work.edits > 0);
        test_assert(work.cpu_pending > 0);
        test_assert(work.oldest <= i);
        pending = work.cpu_pending;
        test_assert(!ecs_get(world, independent, TextureEntry)->texture->graph_dirty);
    }

    for (int i = 0; i <= count && pending; i ++) {
        ecs_progress(world, 1.0f / 60);
        int32_t next = box_terrain_main_work(world).cpu_pending;
        test_assert(next < pending);
        pending = next;
    }
    test_int(pending, 0);
    tiles = box_terrain_tiles(world, land, &count);
    for (int i = 0; i < count; i ++) {
        const TerrainTile *tile = &tiles[i]->shape;
        ecs_entity_t heights[] = {tile->texture, tile->rough};
        for (int j = 0; j < 2; j ++) {
            const TextureEntry *entry = ecs_get(world, heights[j], TextureEntry);
            test_assert(entry && entry->texture->graph && !entry->texture->graph_dirty);
            float height;
            ecs_os_memcpy(&height, entry->texture->graph->params, ECS_SIZEOF(float));
            test_flt(height, 3);
        }
    }
    ecs_delete(world, land);
    ecs_set(world, flat, TexConstant, {0});
    ecs_progress(world, 1.0f / 60);
    test_int(box_terrain_main_work(world).cpu_pending, 0);
    ecs_fini(world);
}

void TerrainArea_path_extremum_edits(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_add_id(world, camera, WorldFocus);
    ecs_entity_t flat = ecs_new(world), biome = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_entity_t material = ecs_new(world);
    ecs_set(world, material, TerrainMaterial, {.size = 2});
    Biome *b = ecs_ensure(world, biome, Biome);
    *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){.material = material};
    ecs_modified(world, biome, Biome);
    ecs_set(world, land, Terrain, {.height = flat, .biome = biome, .tile_size = 8,
        .resolution = 65, .levels = 1, .lod_distance = 16});
    ecs_entity_t patch = ecs_new_w_pair(world, EcsChildOf, land);
    Path3D *path = ecs_ensure(world, patch, Path3D);
    path->start[0] = -1.8f;
    for (int32_t i = 1; i <= 12; i ++) {
        *ecs_vec_append_t(NULL, &path->segments, PathSegment3D) = (PathSegment3D){
            .kind = PathLine, .end = {4 * i, 0, 0} };
    }
    ecs_modified(world, patch, Path3D);
    ecs_set(world, patch, TerrainArea, {.width = 2, .opacity = 1, .biome = biome,
        .falloff = 0.5f});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    path = ecs_get_mut(world, patch, Path3D);
    path->start[0] = -2.45f;
    ecs_modified(world, patch, Path3D);
    ecs_progress(world, 0);
    int32_t count = 0;
    const double *r = box_terrain_area_dirty(world, land, &count);
    test_int(count, 2);
    const TerrainArea *area = ecs_get(world, patch, TerrainArea);
    double reach = 0.5 * (area->width + area->falloff);
    for (int32_t i = 0; i < count; i ++) {
        test_assert(fabs(r[i * 4 + 2] - (4 + reach)) < 1e-4);
    }
    ecs_fini(world);
}

void TerrainArea_shared_edit_across_seam(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    ecs_singleton_get_mut(world, App)->async_loads = true;
    ecs_singleton_get_mut(world, AppStatus)->running = true;
    ecs_singleton_ensure(world, LoadSamples);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 4, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t flat = ecs_new(world), land = ecs_new(world);
    ecs_set(world, flat, TexConstant, {0});
    ecs_set(world, land, Terrain, {.height = flat, .tile_size = 16, .resolution = 33,
        .levels = 1, .extent = 15, .budget = 1});
    int32_t count;
    for (int i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_terrain_tiles(world, land, &count);
        test_int(count, i < 4 ? i + 1 : 4);
    }

    for (int i = 1; i <= 3; i ++) {
        ecs_set(world, flat, TexConstant, {.value = {(float)i}});
        ecs_progress(world, 1.0f / 60);
        box_terrain_work_t work = box_terrain_main_work(world);
        test_int(work.requests, 4);
        test_int(work.edits, 4);
        test_int(work.cpu_pending, 0);
        test_int(work.superseded, 0);
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
        for (int j = 0; j < count; j ++) {
            const TextureEntry *entry = ecs_get(world, tiles[j]->shape.texture, TextureEntry);
            float height;
            ecs_os_memcpy(&height, entry->texture->graph->params, ECS_SIZEOF(float));
            test_flt(height, i);
        }
    }
    ecs_fini(world);
}
