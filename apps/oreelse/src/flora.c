/**
 * @file flora.c
 * @brief The flora in the tile grid: plants register in their tiles, plants on a deposit or on
 * a tile another plant took are deleted, and plants under a building sink out of sight.
 *
 * A plant is an entity of scenery.flecs with a Frondstalk, Ashcup or Quillbulb and an OreTile in
 * the Flora layer, the first plant on a tile keeping it. It is decoration: nothing collides with
 * it.
 *
 * ore_flora_sync (ore_map_sync) deletes plants on deposits and sinks plants under buildings
 * OreMapConfig.flora_sink below the ground. Its state is the cells of OreMap that clear with their
 * entities, so a restart starts from the plants and deposits of the new map.
 */

#include "game.h"

/** Sink a plant under a building on its tile out of sight, or raise it back to the ground.
 *
 * @param world The world or a stage
 * @param map The tile grid
 * @param plant The plant
 * @param row Row of its tile
 * @param col Column of its tile
 * @param sink Depth a plant under a building sinks to, OreMapConfig.flora_sink
 */
static void ore_flora_place(
    ecs_world_t *world,
    OreMap *map,
    ecs_entity_t plant,
    int32_t row,
    int32_t col,
    float sink)
{
    ecs_entity_t *building = ore_map_cell(map, OreMapLayerBuilding, row, col);
    bool under = building && *building && ecs_is_alive(world, *building);
    const Position *p = ecs_get(world, plant, Position);
    float y = under ? -sink : 0;
    if (p && p->y != y) {
        ecs_set(world, plant, Position, { p->x, y, p->z });
    }
}

void ore_flora_sync(
    ecs_world_t *world,
    OreMap *map,
    const int32_t *tiles,
    int32_t count)
{
    float sink = ecs_singleton_get(world, OreMapConfig)->flora_sink;
    int32_t i;
    for (i = 0; i < count; i ++) {
        int32_t row = tiles[i] / map->cols;
        int32_t col = tiles[i] % map->cols;
        ecs_entity_t *cell = ore_map_cell(map, OreMapLayerFlora, row, col);
        ecs_entity_t *deposit = ore_map_cell(map, OreMapLayerDeposit, row, col);
        if (!cell || !*cell || !ecs_is_alive(world, *cell)) {
            continue;
        }

        if (deposit && *deposit && ecs_is_alive(world, *deposit)) {
            ecs_delete(world, *cell);
            *cell = 0;
        } else {
            ore_flora_place(world, map, *cell, row, col, sink);
        }
    }
}
