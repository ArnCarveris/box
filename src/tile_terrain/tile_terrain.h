/**
 * @file tile_terrain/tile_terrain.h
 * @brief The grid image of a TileTerrain, shared by box.tiles, the render extract and the
 * scatters that filter by kind.
 */

#ifndef BOX_TILE_TERRAIN_INTERNAL_H
#define BOX_TILE_TERRAIN_INTERNAL_H

#include <box.h>

/** The image the grid of a TileTerrain makes, on the terrain entity, set by the engine */
typedef struct TileTerrainGrid {
    ecs_entity_t texture;   /**< Child texture entity with the TexturePixels of the grid: an R8
                             *   pixel per tile with the index of its kind, rows from -z */
    int32_t columns;        /**< Tiles along x */
    int32_t rows;           /**< Tiles along z */
} TileTerrainGrid;

/** Component id of TileTerrainGrid */
extern ECS_COMPONENT_DECLARE(TileTerrainGrid);

/** Count the tiles of the grid of a TileTerrain.
 *
 * @param tiles The grid text, NULL for none
 * @param columns Receives the symbols of the longest row, at least 1
 * @param rows Receives the rows with a symbol, at least 1
 */
void box_tile_terrain_dims(
    const char *tiles,
    int32_t *columns,
    int32_t *rows);

/** Check whether a character of the grid of a TileTerrain is whitespace.
 *
 * @param ch The character
 * @return Whether it separates symbols
 */
bool box_tile_terrain_space(
    char ch);

/** Make the grid of the kinds of a TileTerrain: the index in kinds of the symbol of every tile,
 * rows from -z and tiles from -x. Short rows and unknown symbols are the first kind.
 *
 * @param t The terrain
 * @param columns Tiles along x, from box_tile_terrain_dims
 * @param rows Tiles along z, from box_tile_terrain_dims
 * @param unknown Receives the first symbol of the grid that is no kind, 0 when all are
 * @return The grid of columns * rows indices, owned by the caller
 */
uint8_t* box_tile_terrain_indices(
    const TileTerrain *t,
    int32_t columns,
    int32_t rows,
    char *unknown);

/** Get the edge of a tile of a TileTerrain.
 *
 * @param t The terrain
 * @return Its size, 1 when it is not positive and finite
 */
float box_tile_terrain_size(
    const TileTerrain *t);

/** Register the script functions that edit the grid of a TileTerrain (tile_edit.c).
 *
 * @param world The world
 */
void box_tile_terrain_edit_import(
    ecs_world_t *world);

#endif
