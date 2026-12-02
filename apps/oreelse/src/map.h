/**
 * @file map.h
 * @brief The tile grid: the deposits, buildings, connectors and plants on its tiles, the tile under
 * the cursor and the imports of src/map.c and src/flora.c, included by game.h.
 */

#ifndef OREELSE_MAP_H
#define OREELSE_MAP_H

/** The tile under the cursor, a singleton: where the cursor ray of the world view (OreView)
 * meets the ground y = 0. Mining, placement and the pipette read it. Modified when it changes.
 */
ECS_STRUCT(OreHover, {
    bool on_grid; /**< The ray meets the ground on a tile of the grid; else there is no tile */
    int32_t row;  /**< Row of the tile, -1 without one */
    int32_t col;  /**< Column of the tile, -1 without one */
    float fx;     /**< Fraction of the point inside the tile along x, 0 to 1 */
    float fz;     /**< Fraction of the point inside the tile along z, 0 to 1 */
    vec3 point;   /**< Point on the ground, kept when the ray misses it */
});

/** An ore deposit, on the tile of its OreTile (layer Deposit) */
ECS_STRUCT(OreDeposit, {
    ecs_entity_t resource; /**< Item prefab the deposit yields (resources.flecs) */
    int32_t amount;        /**< Ore left, the deposit is deleted at 0 */
    int32_t capacity;      /**< Ore of the full deposit */
});

/** Layers of the tile grid, the type of OreTile.layer: what a cell of a tile holds */
ECS_ENUM(OreMapLayer, {
    OreMapLayerDeposit,   /**< The ore deposit on the tile */
    OreMapLayerBuilding,  /**< The building whose footprint covers the tile */
    OreMapLayerFlora,     /**< The plant on the tile (scenery.flecs) */
    OreMapLayerLinkEast,  /**< The connector on the edge to the east neighbor */
    OreMapLayerLinkSouth  /**< The connector on the edge to the south neighbor */
});

/** Number of layers of the tile grid */
#define ORE_MAP_LAYERS (5)

/** The cell of an entity in the tile grid, on the deposits, the plants and the connectors, set
 * once: it registers in the cell of its layer at (row, col). On a cell another entity holds it is
 * rejected, row and col -1, and deleted by ore_map_sync; off the grid row and col become -1.
 *
 * ore_map_sync deletes a plant on a deposit's tile; a plant under a building sinks
 * OreMapConfig.flora_sink below the ground until the building is gone.
 */
ECS_STRUCT(OreTile, {
    OreMapLayer layer; /**< The layer of the cell */
    int32_t row;       /**< Row of the tile, of the west or north tile of a connector's edge */
    int32_t col;       /**< Column of the tile, of the west or north tile of a connector's edge */
});

/** The tile grid, a singleton: the cells of every layer of every tile. A deposit and a building
 * can share a tile (a drill sits on a deposit).
 *
 * The cells clear themselves when their entities are deleted, so a restart that deletes the run's
 * entities empties it. Modified when ore_map_sync synced tiles whose cells changed.
 */
ECS_STRUCT(OreMap, {
    int32_t rows;          /**< Rows of the grid, OreMapConfig.rows once a cell was registered */
    int32_t cols;          /**< Columns of the grid, OreMapConfig.cols once a cell was
                            *   registered */
ECS_PRIVATE                /**< The cells are not reflected */
    ecs_entity_t *cells;   /**< Cells of every layer, layer major: layer l of tile i (row major)
                            *   at l * rows * cols + i, 0 for none */
    ecs_vec_t rejected;    /**< Entities that registered on a taken cell, deleted by
                            *   ore_map_sync: an entity cannot be deleted while the script that
                            *   creates it still sets it */
    ecs_vec_t dirty;       /**< Tiles (row major indices) whose cells changed, the connectors of
                            *   their edges and their plants to sync */
});

/** The geometry of the tile grid and the constants of the map, a singleton config.flecs sets */
ECS_STRUCT(OreMapConfig, {
    int32_t rows;     /**< Rows of the grid */
    int32_t cols;     /**< Columns of the grid */
    float tile;       /**< Edge of a tile */
    float x0;         /**< X of the center of column 0 */
    float z0;         /**< Z of the center of row 0 */
    float map_clamp;  /**< The astronaut and the critters stay within it of the center on x
                       *   and z */
    float flora_sink; /**< Depth a plant under a building sinks to */
});

/** Get the x of the center of a column.
 *
 * @param grid The grid
 * @param col The column
 * @return x0 + col * tile
 */
float ore_tile_x(
    const OreMapConfig *grid,
    int32_t col);

/** Get the z of the center of a row.
 *
 * @param grid The grid
 * @param row The row
 * @return z0 + row * tile
 */
float ore_tile_z(
    const OreMapConfig *grid,
    int32_t row);

/** Get the column of the tile an x lies in.
 *
 * @param grid The grid
 * @param x World x
 * @return floor((x - x0) / tile + 0.5), possibly off the grid
 */
int32_t ore_col_at(
    const OreMapConfig *grid,
    float x);

/** Get the row of the tile a z lies in.
 *
 * @param grid The grid
 * @param z World z
 * @return floor((z - z0) / tile + 0.5), possibly off the grid
 */
int32_t ore_row_at(
    const OreMapConfig *grid,
    float z);

/** Check whether a tile is on the grid.
 *
 * @param grid The grid
 * @param row The row
 * @param col The column
 * @return Whether row and col are within the rows and columns
 */
bool ore_on_grid(
    const OreMapConfig *grid,
    int32_t row,
    int32_t col);

/** Get the cell of a layer of a tile.
 *
 * @param map The tile grid
 * @param layer The layer
 * @param row The row
 * @param col The column
 * @return The cell, NULL off the grid or before the first registration
 */
ecs_entity_t* ore_map_cell(
    const OreMap *map,
    OreMapLayer layer,
    int32_t row,
    int32_t col);

/** Give the map the cells of a grid, empty, unless it has them already.
 *
 * @param map The tile grid
 * @param grid The grid
 */
void ore_map_fit(
    OreMap *map,
    const OreMapConfig *grid);

/** Mark a tile whose cells changed, so ore_map_sync syncs the connectors of its edges and its
 * plant.
 *
 * @param map The tile grid
 * @param row The row
 * @param col The column
 */
void ore_map_touch(
    OreMap *map,
    int32_t row,
    int32_t col);

/** Find the tile under the cursor: where the cursor ray of the world view meets the ground y = 0.
 *
 * @param world The world
 * @param view The view, whose cursor ray it follows
 * @param hover Receives the tile; its point is kept when the ray misses the ground
 * @return Whether the cursor is on a tile of the grid
 */
bool ore_hover_find(
    const ecs_world_t *world,
    const OreView *view,
    OreHover *hover);

/** Sync the tile grid: delete the entities that registered on a taken cell, then sync the
 * connectors (ore_connectors_sync) and the plants (ore_flora_sync) of the tiles whose cells
 * changed, and mark OreMap modified when there were any.
 *
 * The OnLoad phase does it every frame, restart() right after it reloaded the scripts of the run.
 *
 * @param world The world or a stage
 */
void ore_map_sync(
    ecs_world_t *world);

/** Sync the plants of tiles whose cells changed: delete a plant on a deposit's tile, sink one
 * under a building (OreMapConfig.flora_sink below the ground) or raise it back to the ground.
 *
 * @param world The world or a stage
 * @param map The tile grid
 * @param tiles The tiles, row major indices
 * @param count Number of tiles
 */
void ore_flora_sync(
    ecs_world_t *world,
    OreMap *map,
    const int32_t *tiles,
    int32_t count);

/** Register the map: the tile grid and the deposits, plants and connectors that register in
 * it (OreTile).
 *
 * @param world The world
 */
void ore_map_import(
    ecs_world_t *world);

#endif
