/**
 * @file box/terrain.h
 * @brief Terrains: a flat grid of tiles of a kind, drawn with hand painted transition atlases
 * where kinds meet, and height fields of a texture graph drawn as tiles with levels of detail.
 *
 * The box.terrain module registers TileTerrain as a shape and turns its grid into the image the
 * texture_blend variant of the mesh pipeline reads. A Terrain makes the tiles around the focus
 * of the world (box/world.h), each a shape displaced on the GPU by the heights of its tile.
 */

#ifndef BOX_TERRAIN_H
#define BOX_TERRAIN_H

#include "types.h"

#ifdef BOX_TERRAIN_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Kinds a TileTerrain draws with at most */
#define BOX_TERRAIN_KINDS (48)

/** A kind of tile of a TileTerrain: the symbol that stands for it in the grid and the entity
 * whose PbrTextures hold its atlases. In script {'#', cobble}. */
ECS_STRUCT(TileKind, {
    char symbol;            /**< Character of the kind in TileTerrain.tiles, not whitespace */
    ecs_entity_t textures;  /**< Entity with the PbrTextures atlases of the kind, 0 for white */
});

/** Flat terrain of square tiles in the XZ plane, centered on the entity, each tile of a kind.
 * On an entity with a Terrain the tiles of the Terrain draw its kinds on their heights instead.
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
    ecs_vec(TileKind) kinds; /**< Kinds in the order they draw, at most BOX_TERRAIN_KINDS */
    char *tiles;            /**< The grid, a line of symbols per row */
});

/** A tile of the grid of a TileTerrain under a ray, the result of box_tile_terrain_cell and of
 * the script function box.terrain.tile_ray(terrain, origin, dir) */
ECS_STRUCT(TileCell, {
    bool valid;             /**< The ray meets the plane of the terrain in front of its origin */
    bool inside;            /**< The tile is in the grid */
    int32_t x;              /**< Column of the tile, 0 the first from -x */
    int32_t z;              /**< Row of the tile, 0 the first from -z */
});

/** @defgroup tile_terrain_edit Editing the grid of a TileTerrain
 *
 * The grid text a function returns keeps the whitespace of the text it edits, so a grid laid out
 * in a script stays laid out. In script box.terrain has paint, resize, columns and rows, which
 * take the terrain entity, and tile_ray and tile_point.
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
 * tile, a row of pixels per row of tiles from -z. In script box.terrain.image_tiles(path,
 * symbols), so a TileTerrain takes its tiles from an image:
 * @code
 * TileTerrain: {size: 2, kinds: [...], tiles: box.terrain.image_tiles("ground.png", ".:#")}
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
 * transform of the terrain; on a Terrain where it hits its resident heights.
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
 * corner at -x and -z of the first tile and (columns, rows) the opposite corner. On a Terrain
 * the point is on its resident heights.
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

/** Levels of detail a Terrain has at most */
#define BOX_TERRAIN_LEVELS (16)

/** Materials the palette of a Terrain holds at most */
#define BOX_TERRAIN_MATERIALS (64)

/** Layers of a Biome a Terrain draws at most */
#define BOX_TERRAIN_BIOME_LAYERS (64)

/** A material of the palette of a Terrain, on an entity with PbrTextures: the albedo, orm,
 * normal and height (red, stored) images of the ground it draws, and how it tiles and blends.
 *
 * @code
 * rock {
 *   PbrTextures: {albedo: rock_albedo, normal: rock_normal, orm: rock_orm, height: rock_height}
 *   TerrainMaterial: {size: 4, sharpness: 8, triplanar: true}
 * }
 * @endcode
 */
ECS_STRUCT(TerrainMaterial, {
    float size;             /**< Meters a repeat of the images covers, default 2 */
    float sharpness;        /**< Contrast of the height blend against the materials it meets, 0
                             *   cross fades, default 4 */
    float height_bias;      /**< -1..1 added to its height where it meets other materials */
    bool triplanar;         /**< Project on the steep axes too, for rock */
    TextureVariation variation; /**< Hex tiling and macro variation, default as TextureVariation */
});

/** A range of a value a layer of a Biome covers: a weight of 1 from min to max, fading to 0 over
 * fade beyond each end; a step at each end without fade. All zero for no range. */
ECS_STRUCT(BiomeRange, {
    float min;              /**< Lowest value of full weight */
    float max;              /**< Highest value of full weight */
    float fade;             /**< Distance beyond each end over which the weight fades to 0 */
});

/** Patches of a layer of a Biome: a weight of 1 where a noise of the ground is above threshold,
 * fading over fade around it. A scale of 0 for no patches. */
ECS_STRUCT(BiomeNoise, {
    float scale;            /**< Meters across a patch, 0 for none */
    float threshold;        /**< Noise above which the layer shows, 0..1, 0.5 for half the
                             *   ground */
    float fade;             /**< Width of the fade around the threshold in noise units */
    int32_t seed;           /**< Seed of the noise */
});

/** How a layer of a Biome composites with the layers before it */
ECS_ENUM(BiomeBlend, {
    BlendOver = 0,          /**< Covers the layers before it by its weight, the default */
    BlendAdd = 1,           /**< Adds its weight to its material, the others keep theirs */
    BlendMultiply = 2,      /**< Multiplies the weight its material had by its weight */
    BlendMax = 3            /**< Raises the weight of its material to its weight */
});

/** A layer of a Biome: a material and the weight it has at every point of the ground, the
 * product of the weight node, of each range that is set, of the noise and of amount.
 *
 * Slope is in degrees, height in meters, curvature a laplacian in meters clamped to -1..1,
 * negative in gullies, edge in meters inside the edge of an area. The engine lowers them to texture
 * graph nodes, which a tile evaluates once however many layers share them.
 *
 * Layers composite bottom up by their blend; the weights are normalized after the last. */
ECS_STRUCT(BiomeLayer, {
    ecs_entity_t material;  /**< Entity with PbrTextures and TerrainMaterial */
    ecs_entity_t weight;    /**< Scalar texture graph node of the weight, 0..1, 0 for 1 */
    BiomeRange slope;       /**< Degrees of the slope of the ground */
    BiomeRange height;      /**< Meters of the height of the ground */
    BiomeRange curvature;   /**< Curvature of the ground, negative in gullies */
    BiomeRange edge;        /**< Meters inside the edge of the TerrainArea the biome is drawn
                             *   by, ignored on the biome of the terrain */
    BiomeNoise noise;       /**< Patches */
    float amount;           /**< Factor of the weight, 0 for 1 */
    BiomeBlend blend;       /**< How it composites, default BlendOver */
});

/** The layers that choose the materials of the ground of a Terrain, a reusable entity named by
 * Terrain.biome. A Terrain draws the first BOX_TERRAIN_BIOME_LAYERS layers.
 *
 * A 4 m cell of the ground (8 height intervals, doubling with each level) draws the four
 * materials that weigh the most around it. Where more meet, the lightest fade out over the cell,
 * counted in TerrainStatus.over_budget.
 *
 * @code
 * meadow {
 *   Biome: {layers: [
 *     {material: grass},
 *     {material: rock, slope: {min: 35, max: 90, fade: 5}},
 *     {material: snow, height: {min: 400, max: 10000, fade: 40}, noise: {scale: 20}}
 *   ]}
 * }
 * @endcode
 */
ECS_STRUCT(Biome, {
    ecs_vec(BiomeLayer) layers; /**< Layers, bottom first */
});

/** Ellipse on the ground in the XZ plane of its entity, centered on it, for the shape of a
 * TerrainArea */
ECS_STRUCT(Ellipse, {
    vec2 radius;            /**< Half sizes along x and z */
});

/** Rectangle on the ground in the XZ plane of its entity, centered on it, for the shape of a
 * TerrainArea */
ECS_STRUCT(Rectangle, {
    vec2 size;              /**< Sizes along x and z */
});

/** Ragged edge of a TerrainArea: a noise of the ground shifts the edge in and out */
ECS_STRUCT(AreaNoise, {
    float amplitude;        /**< Meters the edge moves at most, 0 for a smooth edge */
    float scale;            /**< Meters across a bump of the edge, 0 for 8 */
    int32_t seed;           /**< Seed of the noise */
});

/** How a TerrainArea composites its biome with the materials below it */
ECS_ENUM(AreaMode, {
    AreaOver = 0,           /**< Covers what is below by its coverage, the default */
    AreaAdd = 1,            /**< Adds its materials to those below: leaves under trees */
    AreaMultiply = 2        /**< Scales the materials below by one less its weights: no moss on
                             *   a trampled yard */
});

/** Most areas that draw on one tile of a Terrain, the topmost are left out */
#define BOX_TERRAIN_TILE_AREAS (16)

/** A region of a Terrain drawn with a biome of its own, a child of the terrain or of another area.
 * The materials of the terrain are a stack: the biome of the terrain, then the areas depth first,
 * a child above its parent, siblings by priority, then by name.
 *
 * The coverage of an area is 1 inside its shape and 0 outside, a smoothstep over falloff across
 * the edge, shifted by the edge noise, times the mask and the opacity. Its biome then covers what
 * is below; where its layers leave a gap the materials in keep show, the rest its first layer.
 *
 * A shape with a TerrainPaint is painted: the coverage is the channel of its masks, times the mask
 * and the opacity, without falloff and edge noise.
 *
 * @code
 * town {
 *   Rectangle: {size: {120, 80}}
 *   TerrainArea: {biome: town_biome, falloff: 6, edge_noise: {amplitude: 3}, keep: [grass]}
 *   square { Position: {10, 0, 5}, Ellipse: {radius: {14, 10}}, TerrainArea: {biome: paved} }
 * }
 * @endcode
 */
ECS_STRUCT(TerrainArea, {
    ecs_entity_t shape;     /**< Entity with a Path2D (x and y on x and z), Path3D (y ignored),
                             *   Ellipse, Rectangle or TerrainPaint, placed by its transform; 0
                             *   for this one */
    int32_t channel;        /**< Mask of a TerrainPaint shape the coverage reads, 0 to 3 */
    float width;            /**< Meters across a band along the outline: a road on an open path */
    ecs_entity_t mask;      /**< Scalar texture graph node multiplied into the coverage, 0 for 1 */
    ecs_entity_t biome;     /**< Biome the area draws */
    int32_t priority;       /**< Order among its siblings, higher is on top */
    float falloff;          /**< Meters across the edge over which the coverage fades, 1 when
                             *   the component is added */
    AreaNoise edge_noise;   /**< Makes the edge ragged */
    float opacity;          /**< Factor of the coverage, 1 when the component is added */
    AreaMode mode;          /**< How it composites, default AreaOver */
    ecs_vec(ecs_entity_t) keep; /**< Materials below that show through the gaps of its biome */
    bool keep_all;          /**< Every material below shows through its gaps */
});

/** What a TerrainModifier does to the heights below it */
ECS_ENUM(TerrainModifierOp, {
    ModifierFlatten = 0,    /**< Moves the ground toward a target height: squares, lots, road beds,
                             *   ramps, terraces */
    ModifierAdd = 1,        /**< Raises or lowers the ground by height meters: mounds, ditches, a
                             *   moat */
    ModifierSmooth = 2,     /**< Blurs the ground over smooth meters: softens a ridge or the banks
                             *   of other modifiers */
    ModifierImage = 3,      /**< Adds the source times height, or replaces the ground by it:
                             *   craters, stamps */
    ModifierSculpt = 4      /**< Adds the height deltas of its TerrainSculpt tiles: the brushes */
});

/** The height a ModifierFlatten moves the ground toward */
ECS_ENUM(TerrainModifierTarget, {
    TargetFixed = 0,        /**< The world y of the modifier entity plus height */
    TargetGround = 1,       /**< The ground below the modifier at its entity, sampled once, plus
                             *   height */
    TargetPath = 2,         /**< The world y of the points of the Path3D of its shape,
                             *   interpolated along it, plus height: ramps */
    TargetPathGround = 3    /**< The ground below the modifier at the points of its path,
                             *   interpolated along it, plus height: road beds */
});

/** Which way a ModifierFlatten may move the ground */
ECS_ENUM(TerrainModifierLimit, {
    LimitNone = 0,          /**< Up and down, the default */
    LimitCut = 1,           /**< Only down: cuts what is above the target */
    LimitFill = 2           /**< Only up: fills what is below the target, a causeway */
});

/** Most modifiers that shape one tile of a Terrain, the topmost are left out */
#define BOX_TERRAIN_TILE_MODIFIERS (32)

/** Meters a bank widens the falloff of a TerrainModifier at most */
#define BOX_TERRAIN_BANK_REACH (64.0f)

/** A change of the heights of a Terrain inside a shape, a child of the terrain or of an entity
 * below it. Modifiers never read materials and areas never change heights; a road has both on one
 * entity, which share its path.
 *
 * The modifiers form a stack over the height node of the terrain, ordered as areas: depth first,
 * a child above its parent, siblings by priority, then by name. Each applies to the heights below
 * it, with a coverage of 1 in its shape fading to 0 over falloff outside it, times strength.
 *
 * Every tile, query tile and rule image reads the heights the stack makes, through the modifiers
 * whose bounds reach its window. A target of the ground is sampled once below the modifier, which
 * takes effect when TerrainModifierStatus has it.
 *
 * @code
 * square {
 *   Rectangle: {size: {30, 20}}
 *   TerrainModifier: {op: ModifierFlatten, target: TargetGround, falloff: 6, bank: 30}
 * }
 * road {
 *   Path2D: {start: {-60, 0}, segments: [{kind: Line, end: {60, 10}}]}
 *   TerrainModifier: {width: 6, target: TargetPathGround, smooth: 20, falloff: 4}
 * }
 * @endcode
 */
ECS_STRUCT(TerrainModifier, {
    TerrainModifierOp op;   /**< What it does, default ModifierFlatten */
    ecs_entity_t shape;     /**< Entity with a Path2D (x and y on x and z), Path3D, Ellipse or
                             *   Rectangle, placed by its transform; 0 for this one */
    float width;            /**< Meters across a band along the outline: a road on an open path */
    TerrainModifierTarget target; /**< Height of a ModifierFlatten, default TargetFixed */
    float height;           /**< Meters added to the target, of a ModifierAdd the meters it raises,
                             *   of a ModifierImage the factor of its source, 0 for 1 */
    float falloff;          /**< Meters outside the shape over which the effect fades, at least a
                             *   texel of the heights it shapes */
    float bank;             /**< Steepest slope of the fade in degrees: widens the falloff where
                             *   the cut or fill is deep, by at most BOX_TERRAIN_BANK_REACH; 0 for
                             *   the falloff alone */
    TerrainModifierLimit limit; /**< Which way a ModifierFlatten moves the ground */
    float smooth;           /**< Of a path target the meters over which the profile along the
                             *   path is smoothed, of a ModifierSmooth the radius of its blur */
    ecs_entity_t source;    /**< Of a ModifierImage a texture entity, whose red spans its shape,
                             *   or a scalar texture graph node over the world */
    bool replace;           /**< A ModifierImage replaces the heights by its source instead of
                             *   adding it */
    float strength;         /**< Factor of the effect, 0..1, 1 when the component is added */
    int32_t priority;       /**< Order among its siblings, higher applies later */
    AreaNoise edge_noise;   /**< Makes the outline of the effect ragged */
});

/** The target heights of a TerrainModifier, written by the engine on the modifier entity, read
 * only for applications */
ECS_STRUCT(TerrainModifierStatus, {
    bool resolved;          /**< Its target is known, so it shapes the heights */
    float target;           /**< Target of TargetFixed and TargetGround in the frame of the
                             *   terrain, without height */
    ecs_vec(float) heights; /**< Of a path target, the target at each sample along the path in
                             *   the frame of the terrain, without height */
});

/** Edge of a tile of a TerrainSculpt in meters */
#define BOX_TERRAIN_SCULPT_SIZE (32)

/** Height deltas along the edge of a tile of a TerrainSculpt, half a meter apart */
#define BOX_TERRAIN_SCULPT_TEXELS (64)

/** Meters a height delta of a TerrainSculpt reaches up and down at most */
#define BOX_TERRAIN_SCULPT_RANGE (256.0f)

/** The painted heights of a ModifierSculpt: sparse tiles of BOX_TERRAIN_SCULPT_SIZE meters with
 * a height delta every half meter, which the brushes (box.terrain.sculpt_raise and the others)
 * write. A tile the brushes never touched is absent and adds nothing.
 *
 * The tiles of a sculpt with a folder are one PNG each, named x_z.png by the column and row of
 * the tile in the frame of the terrain: the delta in 16 bits over red (high) and green (low),
 * 32768 for 0, BOX_TERRAIN_SCULPT_RANGE / 32768 meters a step. */
ECS_STRUCT(TerrainSculpt, {
    char *path;             /**< Folder of the tiles, loaded when set and written by
                             *   box.terrain.sculpt_save; NULL keeps them in memory */
});

/** Edge of a tile of a TerrainPaint in meters */
#define BOX_TERRAIN_PAINT_SIZE (32)

/** Texels along the edge of a tile of a TerrainPaint, half a meter apart */
#define BOX_TERRAIN_PAINT_TEXELS (64)

/** The painted shape of a TerrainArea: sparse tiles of BOX_TERRAIN_PAINT_SIZE meters with four
 * masks, 0 to 1, every half meter in the frame of the terrain, which box_terrain_paint_stroke
 * writes. A tile the strokes never touched is absent and covers nothing; a tile whose masks are
 * all 0 is deleted.
 *
 * The tiles of a paint with a folder are one RGBA PNG each, a mask per channel, named x_z.png by
 * the column and row of the tile. In script box.terrain has paint_stroke(entity, channel, x, z,
 * radius, amount), paint_mask(entity, channel, x, z) and paint_save(entity).
 *
 * @code
 * worn {
 *   TerrainPaint: {path: "town_paint/worn"}
 *   TerrainArea: {biome: dirt_biome, channel: 0}
 * }
 * @endcode */
ECS_STRUCT(TerrainPaint, {
    char *path;             /**< Folder of the tiles, loaded when set and written by
                             *   box_terrain_paint_save; NULL keeps them in memory */
});

/** Height field drawn as tiles around the WorldFocus entities (or the camera of the first View)
 * with levels of detail, its heights from a node of a texture graph over the world. Height fields
 * cannot overhang: cliffs are steep slopes, best textured triplanar.
 *
 * Each tile is a TextureGraph of the node on DomainWorld (GraphFloat) over its rectangle plus two
 * texels in the frame of the terrain (offset by its Position); tiles share the node entities. The
 * material components of the terrain apply, drawn with Scene.terrain.
 *
 * A tile of level L, tile_size * 2^L wide, splits while a focus (counting its height above the
 * terrain) is nearer than lod_distance * 2^(L - 1). Coarse tiles draw until finer ones are ready
 * and morph into the next level near their range end, so levels meet without holes or cracks.
 *
 * @par Masks
 * masks is a second node of the graph, a Vector whose four channels weigh the layers of a
 * TextureBlend of the terrain entity in place of TextureBlend.mask, so slope, height and noise
 * of the same graph (TexSlope, TexCurve, TexRemap on the height node, TexCells, TexNoise) paint
 * rock, grass, paths and forest floor. Each tile evaluates it as a TextureGraph (GraphLinear,
 * 0..1) over the window of its heights, and at the texels of the next coarser level, which the
 * tile fades to as its grid morphs, so tiles of adjacent levels meet without a seam in the
 * material. The tiles of a coarser level read the node through a TexBlur of about a texel of
 * their level, so distant slopes do not shimmer. The layers are mapped by the TextureMapping of
 * the terrain, MappingWorld of a size of 1 without one, continuous across tiles, with the
 * height based contrast of the TextureBlend; a triplanar blend keeps
 * steep rock from stretching and TextureLayers apply on top. The tiles still draw in one batch.
 * A terrain without masks, or without a TextureBlend, draws as before.
 *
 * @code
 * hills {
 *   noise { nodes.Noise: {frequency: 0.004, octaves: 5, fractal: NoiseRidged} }
 *   height { nodes.Multiply: {a: noise, b_value: {120, 120, 120, 120}} }
 *   Terrain: {height: height, tile_size: 32, levels: 6, max_height: 130}
 *   Rgb: {110, 130, 80}
 * }
 * @endcode
 */
ECS_STRUCT(Terrain, {
    ecs_entity_t height;    /**< Texture graph node whose first channel is the height in meters */
    ecs_entity_t masks;     /**< Texture graph node whose four channels weigh the layers of the
                             *   TextureBlend of the terrain, 0 for TextureBlend.mask; also the
                             *   masks (such as rock, grass, snow) that box_terrain_mask reads */
    float tile_size;        /**< Meters along the edge of a tile of the finest level, 0 for 32 */
    int32_t resolution;     /**< Vertices along the edge of a tile, 0 for 65: rounded up to an
                             *   odd count, 5 to 257 */
    int32_t levels;         /**< Levels of detail, each doubling the tile size, 0 for 6, at most
                             *   BOX_TERRAIN_LEVELS */
    float lod_distance;     /**< Radius around a focus of the finest level in meters, each
                             *   coarser level twice the one before; 0 for 4 tile sizes,
                             *   clamped to 3 to 16 tile sizes */
    float extent;           /**< Half size of a bounded terrain around the entity in meters along
                             *   x and z, 0 for an unbounded terrain, whose coarsest level
                             *   reaches lod_distance * 2^(levels - 1) from each focus */
    float max_height;       /**< Highest height of the terrain, the top of the culling bounds of
                             *   the tiles; with min_height 0 or above it for -256 and 1024 */
    float min_height;       /**< Lowest height of the terrain, the bottom of the culling bounds */
    int32_t budget;         /**< Tiles made per frame at most, 0 for 4; four times as many are
                             *   dropped. Query tiles have a budget of their own as large */
    float query_spacing;    /**< Meters between the heights the CPU queries read near a focus,
                             *   0 for 0.5 */
    float query_radius;     /**< Radius around a focus in meters within which the heights are
                             *   on the CPU at query_spacing, 0 for 64; coarser heights reach
                             *   BOX_TERRAIN_QUERY_SCALE times as far */
    bool query_only;        /**< Keep only the query tiles and draw no tiles */
    float query_hold;       /**< Seconds the heights box_terrain_request asked for beyond
                             *   query_radius stay after the last request, 0 for 0.25; longer
                             *   keeps what neighboring requests share instead of remaking it */
    ecs_entity_t biome;     /**< Biome whose layers choose the materials of the ground, 0 for
                             *   none; masks must then be 0 */
});

/** Makes the height, normal and mask channels of a Terrain readable by world position from the
 * compute and vertex stages of the engine (etc/shaders/include/terrain_sample.wgsl).
 *
 * Each frame the renderer indexes the drawn tiles in a grid per level around the first focus,
 * pointing into the heights and mask atlas already on the GPU, so a sample answers from the finest
 * drawn tile, as the surface is drawn. A terrain without the tag has no grid and no extra cost.
 *
 * @code
 * hills {
 *   Terrain: {height: height, masks: masks}
 *   TerrainSampled
 * }
 * @endcode
 */
extern ECS_TAG_DECLARE(TerrainSampled);

/** Tiles of a Terrain, written by the engine on the terrain entity, read only for
 * applications */
ECS_STRUCT(TerrainStatus, {
    int32_t tiles[16];      /**< Tiles drawn per level, the finest first */
    int32_t drawn;          /**< Tiles drawn */
    int32_t pending;        /**< Tiles the focus needs whose heights are not computed yet */
    int32_t count;          /**< Tiles that exist, drawn, pending or kept until replaced */
    int32_t created;        /**< Tiles made since the terrain was set */
    int32_t dropped;        /**< Tiles deleted since the terrain was set */
    int32_t over_budget;    /**< Cells of the tiles drawn where more than four materials of the
                             *   biome meet, so the lightest fade out over the cell */
    int64_t gpu_bytes;      /**< Bytes of the height and mask images of the tiles and of their
                             *   copies the shaders read */
});

/** Query tiles of a Terrain, written by the engine on the terrain entity, read only for
 * applications */
ECS_STRUCT(TerrainQueryStatus, {
    int32_t tiles;          /**< Query tiles that exist, all levels */
    int32_t resident;       /**< Query tiles whose heights are on the CPU */
    int32_t pending;        /**< Query tiles the foci and requests want that are not resident */
    int32_t requested;      /**< Query tiles kept for box_terrain_request */
    int32_t materials;      /**< Query tiles whose materials are on the CPU */
    int64_t cpu_bytes;      /**< Bytes of the CPU copies of the heights, masks and materials */
});

/** Levels of the query tiles of a Terrain: the finest at query_spacing, each next one
 * BOX_TERRAIN_QUERY_SCALE times coarser and reaching as many times further */
#define BOX_TERRAIN_QUERY_LEVELS (2)

/** Factor between the spacing and the reach of two levels of query tiles */
#define BOX_TERRAIN_QUERY_SCALE (8)

/** @defgroup terrain_query Terrain queries
 *
 * A Terrain keeps CPU copies (TextureReadback) of its heights and masks in query tiles of its own,
 * at query_spacing within query_radius of each focus and coarser further out, independent of the
 * drawn tiles. The finest resident level answers; where none is, a query returns false and out 0.
 *
 * Queries take x and z in the frame of the terrain (relative to its Position) and give heights in
 * it. In script box.terrain has height, normal_x/y/z, slope (radians), mask (with a channel),
 * material (the heaviest material entity), material_weight (with a material), deficit (the
 * largest deficit of the cell), resident (at query_spacing) and known (any level), taking the
 * terrain and f64 x, z, 0 if unknown. palette(terrain) gives the materials of its slices and
 * ray_hit(terrain, origin, dir) where a world ray first hits the resident heights: x and z in
 * the frame of the terrain, the world y and 1, all 0 without a hit.
 * Where a point is not resident at query_spacing, height, normal_x/y/z, slope, mask and known ask
 * the terrain for it, and a reactive script (a template, a scene) evaluates the call again once it
 * is. An async block awaits box.terrain.ready(terrain, x0, z0, x1, z1) for a rectangle, or
 * box.terrain.scene_ready(entity, x0, z0, x1, z1) for the terrains of the scene of an entity:
 *
 * @code
 * template Rock {
 *   prop cell_x = i32: 0
 *   prop cell_z = i32: 0
 *   const x = cell_x * 32 + 16
 *   const z = cell_z * 32 + 16
 *   rock {
 *     Position: {16, box.terrain.height(hills, x, z), 16}
 *     Box: {}
 *   }
 * }
 * @endcode
 * @{
 */

/** Get the height of a Terrain at a point.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the height in meters in the frame of the terrain, 0 when not known
 * @return Whether the height there is resident
 */
bool box_terrain_height(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out);

/** Get the normal of a Terrain at a point, from the differences of its heights a spacing of
 * the level that answers apart.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the unit normal, up when not known
 * @return Whether the heights around the point are resident
 */
bool box_terrain_normal(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    vec3 out);

/** Get the slope of a Terrain at a point: the angle of its surface to the horizontal.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the angle in radians, 0 when not known
 * @return Whether the heights around the point are resident
 */
bool box_terrain_slope(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out);

/** Get the four mask channels of a Terrain at a point, the value of its masks node.
 *
 * @param world The world
 * @param terrain The terrain entity, with a masks node
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the channels, zero when not known
 * @return Whether the masks there are resident
 */
bool box_terrain_mask(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    vec4 out);

/** Get the materials of a Terrain with a biome at a point: the materials of the cell of the
 * ground it is in and their weights there, as the ground is drawn and grass grows on it.
 *
 * The first query of the materials of a terrain makes its query tiles carry them from then on:
 * each evaluates the rules of its biome and areas and resolves the four materials of each 4 m
 * cell (doubling with each level) and their weights on the CPU, as the GPU does for the drawn
 * tiles. Until they arrive the query returns false, and box_terrain_resident waits for them.
 *
 * @param world The world
 * @param terrain The terrain entity, with a biome
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param materials Receives the materials, heaviest first, 0 for the slots left
 * @param weights Receives their weights, which sum to 1, zero when not known
 * @return Whether the materials there are resident
 */
bool box_terrain_material(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    ecs_entity_t materials[4],
    float weights[4]);

/** Get the weight of one material of a Terrain with a biome at a point, as box_terrain_material.
 *
 * @param world The world
 * @param terrain The terrain entity, with a biome
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param material The TerrainMaterial entity
 * @param out Receives its weight, 0 where it does not draw or is not known
 * @return Whether the materials there are resident
 */
bool box_terrain_material_weight(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    ecs_entity_t material,
    float *out);

/** Get how much of the weight of the materials at a point of a Terrain with a biome went to
 * materials past the four its cell holds, the largest deficit of the cell, as the query tiles
 * resolve it. Above 1/16 the cell is counted over budget in TerrainStatus.over_budget.
 *
 * @param world The world
 * @param terrain The terrain entity, with a biome
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the deficit, 0 where not known
 * @return Whether the materials there are resident
 */
bool box_terrain_deficit(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out);

/** Paint a mask of the TerrainPaint of an entity around a point: add amount to it within radius
 * by a falloff of (1 - (d / r)^2)^2, clamped to 0 to 1, adding the tiles it reaches and deleting
 * those it leaves all 0. The terrain tiles under the stroke are resolved again.
 *
 * @param world The world
 * @param e The entity with TerrainPaint
 * @param channel The mask, 0 to 3
 * @param x X of the middle in the frame of the terrain
 * @param z Z of the middle
 * @param radius Meters the stroke reaches
 * @param amount Added at the middle, below 0 to erase
 * @return Whether a texel changed
 */
bool box_terrain_paint_stroke(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t channel,
    double x,
    double z,
    double radius,
    float amount);

/** Get a mask of the TerrainPaint of an entity at a point, bilinear between its texels.
 *
 * @param world The world
 * @param e The entity with TerrainPaint
 * @param channel The mask, 0 to 3
 * @param x X in the frame of the terrain
 * @param z Z
 * @return The mask, 0 outside its tiles
 */
float box_terrain_paint_mask(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t channel,
    double x,
    double z);

/** Write the tiles of the TerrainPaint of an entity changed since they were loaded or saved to
 * the PNG files of its folder, made when missing, and delete the files of the tiles it deleted.
 *
 * @param world The world
 * @param e The entity with TerrainPaint
 * @return Whether every file was written
 */
bool box_terrain_paint_save(
    ecs_world_t *world,
    ecs_entity_t e);

/** Check whether the heights of a rectangle of a Terrain are resident at query_spacing, and its
 * masks too when it has a masks node, and its materials once they were queried.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x0 Minimum x in the frame of the terrain
 * @param z0 Minimum z in the frame of the terrain
 * @param x1 Maximum x
 * @param z1 Maximum z
 * @return Whether every point of the rectangle within the terrain is resident
 */
bool box_terrain_resident(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1);

/** Ask a Terrain to make the query tiles of a rectangle resident at query_spacing, also beyond
 * query_radius. The terrain keeps them for Terrain.query_hold seconds after it was last asked,
 * so ask again each frame until box_terrain_resident is true.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x0 Minimum x in the frame of the terrain
 * @param z0 Minimum z in the frame of the terrain
 * @param x1 Maximum x
 * @param z1 Maximum z
 */
void box_terrain_request(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1);

/** Function box_terrain_await calls once the heights it waits for are resident.
 *
 * @param world The world
 * @param resident Whether they are, false when the terrain lost its Terrain or the world ends
 * @param ctx The context passed to box_terrain_await
 */
typedef void (*box_terrain_ready_t)(
    ecs_world_t *world,
    bool resident,
    void *ctx);

/** Wait until the heights of a rectangle of a Terrain are resident at query_spacing, and its
 * masks too when it has a masks node: ask the terrain for them every frame until they are, then
 * call a function once. The heights are computed on the GPU and copied back without blocking,
 * so this is how C waits for them. The function runs at once when they are resident already,
 * else in the update of the terrain.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x0 Minimum x in the frame of the terrain
 * @param z0 Minimum z in the frame of the terrain
 * @param x1 Maximum x
 * @param z1 Maximum z
 * @param callback The function
 * @param ctx Context passed to the function
 */
void box_terrain_await(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1,
    box_terrain_ready_t callback,
    void *ctx);

/** Wait until the heights of every Terrain of a scene are resident over a rectangle of the
 * world, as box_terrain_await does for each.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param x0 Minimum world x
 * @param z0 Minimum world z
 * @param x1 Maximum world x
 * @param z1 Maximum world z
 * @param callback The function, called with whether every terrain is resident
 * @param ctx Context passed to the function
 */
void box_terrain_scene_await(
    ecs_world_t *world,
    ecs_entity_t scene,
    double x0,
    double z0,
    double x1,
    double z1,
    box_terrain_ready_t callback,
    void *ctx);

/** Get the world position of the origin of the frame of a Terrain: a point (x, h, z) of the
 * terrain is at origin + (x, h, z) in the world.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param out Receives the position
 */
void box_terrain_origin(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double out[3]);

/** Get the ground of a Terrain below a world point, as the controllers and particles collide
 * with it.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x World x
 * @param z World z
 * @param y Receives the world y of the surface, may be NULL
 * @param normal Receives the unit normal, may be NULL
 * @return Whether the terrain is resident there
 */
bool box_terrain_ground(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    double *y,
    vec3 normal);

/** Find where a ray first hits the surface of a Terrain of a scene, marching through its
 * resident heights. A ray that starts below a terrain hits it where it comes out and goes in
 * again; parts of the ray over heights that are not resident do not hit.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param origin Origin of the ray in the world
 * @param dir Direction of the ray, need not be normalized
 * @param max_distance Longest distance along the unit direction that counts, 0 for no limit
 * @param terrain Receives the terrain entity hit, may be NULL
 * @param distance Receives the distance of the hit along the unit direction, may be NULL
 * @return Whether the ray hit a terrain
 */
bool box_terrain_ray(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 origin,
    const vec3 dir,
    float max_distance,
    ecs_entity_t *terrain,
    float *distance);

/** @} */

/** Register the box.terrain module.
 *
 * @param world The world
 */
void BoxTerrainImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
