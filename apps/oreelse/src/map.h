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

/** An ore deposit on one tile, registered in the tile grid of OreMap when it is set */
ECS_STRUCT(OreDeposit, {
    ecs_entity_t resource; /**< Item prefab the deposit yields (resources.flecs) */
    int32_t amount;        /**< Ore left, the deposit is deleted at 0 */
    int32_t capacity;      /**< Ore of the full deposit */
    int32_t row;           /**< Row of its tile, set when it registers, -1 off the grid */
    int32_t col;           /**< Column of its tile, set when it registers, -1 off the grid */
});

/** A plant of the flora (scenery.flecs), registered in the tile grid of OreMap when it is set.
 *
 * ore_map_purge deletes a plant on a tile another plant took or on a deposit's tile; a plant under
 * a building sinks cfg.floraSink below the ground until the building is gone. A plant off the
 * grid keeps row and col at -1 and stays as it is.
 */
ECS_STRUCT(OreFlora, {
    int32_t row; /**< Row of its tile, set when it registers, -1 off the grid */
    int32_t col; /**< Column of its tile, set when it registers, -1 off the grid */
});

/** The tile grid, a singleton: the deposit, the building and the plant on every tile. A deposit
 * and a building can share a tile (a drill sits on a deposit). The cells clear themselves when
 * their entities are deleted, so a restart that deletes the run's entities empties it.
 */
ECS_STRUCT(OreMap, {
    int32_t rows;              /**< Rows of the grid, cfg.rows once a cell was registered */
    int32_t cols;              /**< Columns of the grid, cfg.cols once a cell was registered */
ECS_PRIVATE                    /**< The cells are not reflected */
    ecs_entity_t *deposits;    /**< Deposit of every tile, row major, 0 for none */
    ecs_entity_t *buildings;   /**< Building of every tile, row major, 0 for none */
    ecs_entity_t *links;       /**< Connector of the east (2 i) and south (2 i + 1) edge of
                                *   every tile i, 0 for none */
    ecs_entity_t *flora;       /**< Plant of every tile, row major, 0 for none */
    ecs_vec_t rejected;        /**< Deposits and plants that registered on a taken tile, deleted
                                *   by ore_map_purge: an entity cannot be deleted while the
                                *   script that creates it still sets it */
    ecs_vec_t dirty;           /**< Tiles (row major indices) whose building changed, the
                                *   connectors of their edges to sync */
    ecs_vec_t flora_new;       /**< Plants that registered (or whose tile got a deposit) since
                                *   the last ore_map_purge, to check against the deposits once
                                *   every script of the run created its entities */
    ecs_vec_t flora_dirty;     /**< Tiles (row major indices) whose building changed, their
                                *   plants to sink or raise */
});

/** The geometry of the tile grid, read from cfg once per system run */
typedef struct ore_grid_t {
    int32_t rows; /**< Rows, cfg.rows */
    int32_t cols; /**< Columns, cfg.cols */
    float tile;   /**< Edge of a tile, cfg.tile */
    float x0;     /**< X of the center of column 0, cfg.x0 */
    float z0;     /**< Z of the center of row 0, cfg.z0 */
} ore_grid_t;

/** Read the geometry of the tile grid from cfg.
 *
 * @param world The world
 * @return The grid
 */
ore_grid_t ore_grid_get(
    const ecs_world_t *world);

/** Get the x of the center of a column.
 *
 * @param grid The grid
 * @param col The column
 * @return x0 + col * tile
 */
float ore_tile_x(
    const ore_grid_t *grid,
    int32_t col);

/** Get the z of the center of a row.
 *
 * @param grid The grid
 * @param row The row
 * @return z0 + row * tile
 */
float ore_tile_z(
    const ore_grid_t *grid,
    int32_t row);

/** Get the column of the tile an x lies in.
 *
 * @param grid The grid
 * @param x World x
 * @return floor((x - x0) / tile + 0.5), possibly off the grid
 */
int32_t ore_col_at(
    const ore_grid_t *grid,
    float x);

/** Get the row of the tile a z lies in.
 *
 * @param grid The grid
 * @param z World z
 * @return floor((z - z0) / tile + 0.5), possibly off the grid
 */
int32_t ore_row_at(
    const ore_grid_t *grid,
    float z);

/** Check whether a tile is on the grid.
 *
 * @param grid The grid
 * @param row The row
 * @param col The column
 * @return Whether row and col are within the rows and columns
 */
bool ore_on_grid(
    const ore_grid_t *grid,
    int32_t row,
    int32_t col);

/** Get the deposit cell of a tile.
 *
 * @param map The tile grid
 * @param row The row
 * @param col The column
 * @return The cell, NULL off the grid or before the first registration
 */
ecs_entity_t* ore_map_deposit(
    OreMap *map,
    int32_t row,
    int32_t col);

/** Get the building cell of a tile.
 *
 * @param map The tile grid
 * @param row The row
 * @param col The column
 * @return The cell, NULL off the grid or before the first registration
 */
ecs_entity_t* ore_map_building(
    OreMap *map,
    int32_t row,
    int32_t col);

/** Get the connector cell of the edge between a tile and its east or south neighbor.
 *
 * @param map The tile grid
 * @param row The row
 * @param col The column
 * @param vertical The edge to the south neighbor, else to the east one
 * @return The cell, NULL off the grid or before the first registration
 */
ecs_entity_t* ore_map_link(
    OreMap *map,
    int32_t row,
    int32_t col,
    bool vertical);

/** Give the map the cells of a grid, empty, unless it has them already.
 *
 * @param map The tile grid
 * @param grid The grid of cfg
 */
void ore_map_fit(
    OreMap *map,
    const ore_grid_t *grid);

/** Get the plant cell of a tile.
 *
 * @param map The tile grid
 * @param row The row
 * @param col The column
 * @return The cell, NULL off the grid or before the first registration
 */
ecs_entity_t* ore_map_flora(
    OreMap *map,
    int32_t row,
    int32_t col);

/** Mark a tile whose building changed, so the connectors of its edges and its plant are
 * synced.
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

/** Delete the deposits that registered on a tile another deposit holds and the plants that
 * registered on a tile another plant holds, then sync the flora (ore_flora_sync). The OnLoad
 * phase does it every frame, restart() right after it reloaded the scripts of the run.
 *
 * @param world The world or a stage
 */
void ore_map_purge(
    ecs_world_t *world);

/** Sync the flora with the tile grid: delete the plants that registered since the last sync on
 * a deposit's tile, and sink the plants of those and of the tiles whose building changed under
 * a building (cfg.floraSink below the ground) or raise them back to it.
 *
 * @param world The world or a stage
 * @param map The tile grid
 */
void ore_flora_sync(
    ecs_world_t *world,
    OreMap *map);

/** Register the map: the tile grid and the deposits that register in it.
 *
 * @param world The world
 */
void ore_map_import(
    ecs_world_t *world);

/** Register the flora: the plants that register in the tile grid.
 *
 * @param world The world
 */
void ore_flora_import(
    ecs_world_t *world);

#endif
