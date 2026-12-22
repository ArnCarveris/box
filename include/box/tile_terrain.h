/**
 * @file box/tile_terrain.h
 * @brief Tile terrains: a flat grid of tiles of a kind, drawn with hand painted transition
 * atlases where kinds meet, for tile based games.
 *
 * The box.tiles module registers TileTerrain as a shape and turns its grid into the image
 * the texture_blend variant of the mesh pipeline reads. It shares nothing with the height field
 * Terrain of box/terrain.h but TextureVariation.
 */

#ifndef BOX_TILE_TERRAIN_H
#define BOX_TILE_TERRAIN_H

#include "types.h"

#ifdef BOX_TILE_TERRAIN_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Kinds a TileTerrain draws with at most */
#define BOX_TILE_TERRAIN_KINDS (48)

/** A kind of tile of a TileTerrain: the symbol that stands for it in the grid and the entity
 * whose PbrTextures hold its atlases. In script {'#', cobble}. */
ECS_STRUCT(TileKind, {
    char symbol;            /**< Character of the kind in TileTerrain.tiles, not whitespace */
    ecs_entity_t textures;  /**< Entity with the PbrTextures atlases of the kind, 0 for white */
});

/** Flat terrain of square tiles in the XZ plane, centered on the entity, each tile of a kind.
 *
 * Kinds draw in list order, each over the ones before it, on the dual grid: a cell between the
 * centers of four tiles draws the lowest of their kinds whole and each higher one through the
 * variant of its atlas for the corners of that kind or higher.
 *
 * Needs a scene with texture_blend. The size of the shape follows the grid; Rgb, PbrMaterial,
 * Tint and Emissive apply as they do with a TextureBlend.
 *
 * @par Grid
 * tiles has a line per row of tiles from -z to +z and a symbol per tile from -x to +x,
 * whitespace ignored. Rows shorter than the longest are padded with the first kind, as is an
 * unknown symbol, which is an error.
 *
 * @par Atlas
 * The albedo, ORM and normal of the PbrTextures of a kind are a grid of 4 by 4 variants,
 * variant i in column i % 4 and row i / 4. Bit 0 of i is the top left corner of a cell (-x,
 * -z), bit 1 the top right, bit 2 the bottom left and bit 3 the bottom right; the albedo alpha
 * covers what is below. Variant 15 is the whole tile and 0 is unused. An atlas twice as wide
 * holds 16 more whole tiles, variants 16..31, which half of the whole cells pick at random.
 * Atlases are scaled to the largest of a terrain; cells of a power of two pixels keep each mip
 * level within its cell. A whole tile tiles with itself and with the edges of every variant.
 *
 * @par A road through grass:
 * @code
 * grass { PbrTextures: {albedo: grass_atlas, normal: grass_atlas_n} }
 * road { PbrTextures: {albedo: road_atlas, normal: road_atlas_n} }
 * terrain {
 *   TileTerrain: {size: 1, kinds: [{'.', grass}, {'#', road}], tiles: `
 *     ...##...
 *     ...##...
 *     ..##....
 *   `}
 * }
 * @endcode
 */
ECS_STRUCT(TileTerrain, {
    float size;             /**< Edge of a tile in world units, not positive or finite is 1 */
    ecs_vec(TileKind) kinds; /**< Kinds in the order they draw, at most BOX_TILE_TERRAIN_KINDS */
    char *tiles;            /**< The grid, a line of symbols per row */
});

/** A tile of the grid of a TileTerrain under a ray, the result of box_tile_terrain_cell and of
 * the script function box.tiles.ray(terrain, origin, dir) */
ECS_STRUCT(TileCell, {
    bool valid;             /**< The ray meets the plane of the terrain in front of its origin */
    bool inside;            /**< The tile is in the grid */
    int32_t x;              /**< Column of the tile, 0 the first from -x */
    int32_t z;              /**< Row of the tile, 0 the first from -z */
});

/** @defgroup tile_terrain_edit Editing the grid of a TileTerrain
 *
 * The grid text a function returns keeps the whitespace of the text it edits, so a grid laid out
 * in a script stays laid out. In script box.tiles has paint, resize, columns, rows, ray
 * and point, which take the terrain entity, and image.
 * @{
 */

/** Paint the tiles a square brush covers as it moves along a line of tiles.
 *
 * The brush covers size tiles along x and z, the tile it is at and the ones after it, centered
 * for an odd size. Tiles outside the grid are left alone; a short row is padded with the first
 * kind up to a tile the brush paints.
 *
 * @param terrain The terrain
 * @param x0 Column the line starts at
 * @param z0 Row the line starts at
 * @param x1 Column the line ends at
 * @param z1 Row the line ends at
 * @param size Tiles along an edge of the brush, at least 1
 * @param symbol Symbol of the kind to paint
 * @return The grid text, owned by the caller
 */
char* box_tile_terrain_paint(
    const TileTerrain *terrain,
    int32_t x0,
    int32_t z0,
    int32_t x1,
    int32_t z1,
    int32_t size,
    char symbol);

/** Change the number of columns and rows of the grid of a TileTerrain. Columns are added and
 * removed at +x and rows at +z; new tiles are of the first kind and new rows have the
 * indentation of the last row.
 *
 * @param terrain The terrain
 * @param columns Columns of the grid, at least 1
 * @param rows Rows of the grid, at least 1
 * @return The grid text, owned by the caller
 */
char* box_tile_terrain_resize(
    const TileTerrain *terrain,
    int32_t columns,
    int32_t rows);

/** Make the grid text of an index image: the red of a pixel is the index of the symbol of its
 * tile, a row of pixels per row of tiles from -z. In script box.tiles.image(path,
 * symbols), so a TileTerrain takes its tiles from an image:
 * @code
 * TileTerrain: {size: 2, kinds: [...], tiles: box.tiles.image("ground.png", ".:#")}
 * @endcode
 *
 * @param path The image, located as a texture is
 * @param symbols The symbol of each index; a larger index is the first, an error
 * @return The grid text, empty when the image cannot be read, owned by the caller
 */
char* box_tile_terrain_image(
    const char *path,
    const char *symbols);

/** Find the tile of a TileTerrain where a ray meets the plane of the terrain, through the world
 * transform of the terrain.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param origin Origin of the ray in the world
 * @param dir Direction of the ray, need not be normalized
 * @param out Receives the tile; not valid when the ray misses the plane
 * @return Whether the ray meets the grid
 */
bool box_tile_terrain_cell(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const vec3 origin,
    const vec3 dir,
    TileCell *out);

/** Get the world position of a point of the grid of a TileTerrain in tiles: (0, 0) is the
 * corner at -x and -z of the first tile and (columns, rows) the opposite corner.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x Columns from the corner at -x
 * @param z Rows from the corner at -z
 * @param out Receives the position, the position of the entity without a TileTerrain
 */
void box_tile_terrain_point(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    float x,
    float z,
    vec3 out);

/** @} */

/** Register the box.tiles module.
 *
 * @param world The world
 */
void BoxTilesImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
