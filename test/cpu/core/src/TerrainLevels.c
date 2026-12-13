/**
 * @file TerrainLevels.c
 * @brief Tests for the levels a Terrain keeps resident under finer tiles for GPU placement
 * (box_terrain_retain): wanted across the window of the level, never drawn, the drawn tiles as
 * without them.
 */

#include <box.h>
#include <bake_test.h>
#include "texture.h"
#include "terrain.h"

/** Edge of a tile of level 0 in the tests */
#define TL_TILE (16.0f)

/** Range of level 0 in the tests */
#define TL_RANGE (48.0f)

/** Create a world with a focus at the origin and a terrain of a constant height node.
 *
 * @param terrain Receives the terrain
 * @return The world
 */
static ecs_world_t* tl_world(
    ecs_entity_t *terrain)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t focus = ecs_new(world);
    ecs_set(world, focus, Position, {0, 10, 0});
    ecs_add_id(world, focus, WorldFocus);
    ecs_entity_t node = ecs_new(world);
    ecs_set(world, node, TexConstant, {.value = {5, 5, 5, 5}});
    *terrain = ecs_new(world);
    ecs_set(world, *terrain, Terrain, {.height = node, .tile_size = TL_TILE, .resolution = 17,
        .levels = 4, .lod_distance = TL_RANGE, .budget = 1000});

    return world;
}

/** Mark the heights of every tile of a terrain ready.
 *
 * @param world The world
 * @param terrain The terrain
 */
static void tl_ready(
    ecs_world_t *world,
    ecs_entity_t terrain)
{
    int32_t count, i;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        ecs_set(world, tiles[i]->shape.texture, TextureStatus, {
            .state = LoadReady, .revision = 1 });
    }
}

/** Find the wanted tile of a node.
 *
 * @param tiles The tiles
 * @param count Number of tiles
 * @param level Level of the node
 * @param ix Column
 * @param iz Row
 * @return The tile, NULL for none
 */
static const box_terrain_tile_t* tl_find(
    box_terrain_tile_t *const *tiles,
    int32_t count,
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    const box_terrain_tile_t *result = NULL;
    int32_t i;
    for (i = 0; i < count && !result; i ++) {
        const TerrainTile *s = &tiles[i]->shape;
        if (tiles[i]->wanted && s->level == level && s->ix == ix && s->iz == iz) {
            result = tiles[i];
        }
    }

    return result;
}

/** Hash the drawn tiles of a terrain.
 *
 * @param world The world
 * @param terrain The terrain
 * @param drawn Receives the drawn tiles
 * @return The hash
 */
static uint64_t tl_drawn(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *drawn)
{
    int32_t count, i, l;
    uint64_t result = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    *drawn = 0;
    for (l = 0; l < 4; l ++) {
        for (i = 0; i < count; i ++) {
            const TerrainTile *s = &tiles[i]->shape;
            if (tiles[i]->drawn && s->level == l) {
                result += (uint64_t)(s->level * 1000003 + s->ix * 1009 + s->iz) * 2654435761u;
                (*drawn) ++;
            }
        }
    }

    return result;
}

void TerrainLevels_retained_under_finer(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    test_uint(box_terrain_retained(world, terrain), 6);
    ecs_progress(world, 0);
    int32_t count, i, retained = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *t = tiles[i];
        int32_t level = t->shape.level, l;
        retained += t->retained;
        if (!t->wanted || t->retained) {
            continue;
        }

        for (l = level + 1; l <= 2; l ++) {
            int32_t shift = l - level;
            const box_terrain_tile_t *a = tl_find(tiles, count, l, t->shape.ix >> shift,
                t->shape.iz >> shift);
            test_assert(a != NULL);
            test_bool(a->retained, true);
        }
    }

    test_assert(retained > 0);
    ecs_fini(world);
}

void TerrainLevels_retained_not_drawn(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    ecs_progress(world, 0);
    tl_ready(world, terrain);
    ecs_progress(world, 0);
    int32_t count, i, resident = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *t = tiles[i];
        if (t->retained) {
            test_bool(t->drawn, false);
            test_bool(t->enabled, false);
            test_bool(t->resident, true);
            resident ++;
        } else {
            test_bool(t->resident, false);
        }
    }

    test_assert(resident > 0);
    ecs_fini(world);
}

void TerrainLevels_drawn_unchanged(void) {
    ecs_entity_t a, b;
    ecs_world_t *wa = tl_world(&a), *wb = tl_world(&b);
    int32_t da, db;
    ecs_progress(wa, 0);
    ecs_progress(wb, 0);
    box_terrain_retain(wb, b, (1u << 1) | (1u << 2));
    ecs_progress(wa, 0);
    ecs_progress(wb, 0);
    tl_ready(wa, a);
    tl_ready(wb, b);
    ecs_progress(wa, 0);
    ecs_progress(wb, 0);
    test_assert(tl_drawn(wa, a, &da) == tl_drawn(wb, b, &db));
    test_int(da, db);
    test_assert(da > 0);
    ecs_fini(wa);
    ecs_fini(wb);
}

void TerrainLevels_none_without_retain(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    ecs_progress(world, 0);
    int32_t count, i;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    test_assert(count > 0);
    for (i = 0; i < count; i ++) {
        test_bool(tiles[i]->retained, false);
    }

    test_uint(box_terrain_retained(world, terrain), 0);
    ecs_fini(world);
}

void TerrainLevels_release_drops(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    int32_t before, after, i, k;
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    ecs_progress(world, 0);
    box_terrain_tiles(world, terrain, &before);
    tl_ready(world, terrain);
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, 0);
    for (k = 0; k < 4; k ++) {
        ecs_progress(world, 0);
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &after);
    test_assert(after < before);
    for (i = 0; i < after; i ++) {
        test_bool(tiles[i]->retained, false);
        test_bool(tiles[i]->resident, false);
    }

    ecs_fini(world);
}

void TerrainLevels_retained_lean(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    ecs_progress(world, 0);
    int32_t count, i, lean = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *t = tiles[i];
        if (t->retained && t->lean) {
            test_assert(t->shape.rough == 0);
            test_assert(t->shape.texture != 0);
            lean ++;
        } else if (t->wanted && !t->retained) {
            test_bool(t->lean, false);
            test_assert(t->shape.rough != 0);
        }
    }

    test_assert(lean > 0);
    ecs_fini(world);
}

void TerrainLevels_retained_drawn_whole(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = tl_world(&terrain);
    ecs_progress(world, 0);
    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    ecs_progress(world, 0);
    int32_t count, i, j, k, lean = 0, whole = 0;
    box_terrain_tile_t *was[256];
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count && lean < 256; i ++) {
        if (tiles[i]->lean) {
            was[lean ++] = tiles[i];
        }
    }

    test_assert(lean > 0);
    ecs_entity_t focus = 0;
    ecs_iter_t it = ecs_each_id(world, WorldFocus);
    while (ecs_each_next(&it)) {
        focus = it.entities[0];
    }

    ecs_set(world, focus, Position, {70, 10, 0});
    for (k = 0; k < 4; k ++) {
        ecs_progress(world, 0);
    }

    tiles = box_terrain_tiles(world, terrain, &count);
    for (i = 0; i < count; i ++) {
        for (j = 0; j < lean; j ++) {
            if (tiles[i] == was[j] && tiles[i]->wanted && !tiles[i]->retained) {
                test_bool(tiles[i]->lean, false);
                test_assert(tiles[i]->shape.rough != 0);
                whole ++;
            }
        }
    }

    test_assert(whole > 0);
    ecs_fini(world);
}
