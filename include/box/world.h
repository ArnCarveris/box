/**
 * @file box/world.h
 * @brief Open world: the focus that streaming systems follow, the chunk grids they stream and
 * the scatters that place content in them.
 *
 * Positions are f64 (box/transform.h), so content keeps its precision anywhere in a large world
 * and never moves to follow the camera: the renderer draws relative to an origin near it.
 */

#ifndef BOX_WORLD_H
#define BOX_WORLD_H

#include "types.h"

#ifdef BOX_WORLD_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Marks the entities that streaming systems follow, such as a player or a camera.
 *
 * The systems take every WorldFocus entity; without any they follow the camera of the first
 * View. The renderer draws relative to an origin that follows the first of them
 * (box_world_focus).
 */
extern ECS_TAG_DECLARE(WorldFocus);

/** Most ring radii of a ChunkGrid */
#define BOX_WORLD_CHUNK_LEVELS (8)

/** Streams a template around the foci: a child entity per cell of a 2D or 3D grid in range.
 *
 * Cells are child entities of the grid entity with the template set on them. The template gets
 * the props it declares of cell_x, cell_y, cell_z (i32 absolute cell), level (i32), size (cell
 * size, a vec3 or the X of it for a number) and seed; the Position of a cell is its corner.
 *
 * A cell is at level l when its nearest point is within levels[l] of a focus, in 3D for a 3D
 * grid, horizontally for a 2D grid. Loads go nearest first, more detail before less, within the
 * budget; a cell moves past a radius by hysteresis before it changes level or unloads.
 */
ECS_STRUCT(ChunkGrid, {
    ecs_entity_t template; /**< Script template on every cell, 0 for bare cells of a pcg.Area */
    vec3 cell_size;      /**< Size of a cell in meters, Y 0 for a 2D grid in XZ, default 32 0 32 */
    float levels[8];     /**< Increasing ring radii in meters, the first 0 ends them; beyond the
                          *   last a cell unloads, default 128 */
    float hysteresis;    /**< Meters past a radius before a cell changes level or unloads,
                          *   default 8 */
    int32_t budget;      /**< Cells created or changed per frame, 0 for no limit, default 16 */
    float budget_ms;     /**< Milliseconds of creations, level changes and deletions per
                          *   frame, 0 for no limit, default 0; at least one cell loads and
                          *   one unloads per frame, the others wait for the next frames */
    int32_t extent[3];   /**< Cells span -extent to extent - 1 along an axis, 0 for unbounded */
    int32_t seed;        /**< Set as the seed prop of the cells */
    ecs_entity_t ground; /**< Terrain whose heights under a cell the grid requests
                          *   (box_terrain_request) at its query_spacing before the cell loads
                          *   or changes level, for box.terrain.height in its template; 0 none */
});

/** Cells of a ChunkGrid, written by the engine next to it in every frame in which the grid
 * has work and in the frame after it */
ECS_STRUCT(ChunkGridStatus, {
    int32_t loaded[8];   /**< Loaded cells per level */
    int32_t cells;       /**< Loaded cells */
    int32_t pending;     /**< Cells waiting to load or change level */
    int32_t held;        /**< Of the pending cells, those a ChunkGridGate holds back */
    int32_t created;     /**< Cells created this frame */
    int32_t changed;     /**< Cells that changed level this frame */
    int32_t deleted;     /**< Cells deleted this frame */
    int32_t unloading;   /**< Cells out of range that wait for the budget_ms of a later frame
                          *   to be deleted */
    float time_ms;       /**< Milliseconds the grid took this frame */
    float create_ms;     /**< Of time_ms, the creations and level changes: the evaluation of
                          *   the template and everything its entities trigger */
    float delete_ms;     /**< Of time_ms, the deletions of cells */
});

/** Cell of a ChunkGrid, set by the grid on every cell entity before its template */
ECS_STRUCT(ChunkGridCell, {
    int32_t cell[3];     /**< Absolute cell coordinate */
    int32_t level;       /**< Level of the cell */
    vec3 size;           /**< Cell size of the grid, its absolute corner is cell * size */
});

/** Callback of a ChunkGridGate: whether a cell may load or change level now.
 *
 * @param world The world
 * @param grid The ChunkGrid entity
 * @param cell The absolute cell
 * @param level The level it would get
 * @param ctx The ctx of the gate
 * @return Whether the cell goes ahead, else it waits and asks again next frame
 */
typedef bool (*box_chunk_ready_t)(
    ecs_world_t *world,
    ecs_entity_t grid,
    const int32_t cell[3],
    int32_t level,
    void *ctx);

/** Holds cells back until a condition is met, on a ChunkGrid entity or as a singleton for all.
 *
 * Every gate that applies must agree. A held cell does not count against the budget.
 */
typedef struct ChunkGridGate {
    box_chunk_ready_t ready; /**< Whether a cell may go ahead, NULL for always */
    void *ctx;               /**< Passed to ready */
} ChunkGridGate;

extern ECS_COMPONENT_DECLARE(ChunkGridGate);

/** Prefabs a Scatter places at most */
#define BOX_WORLD_SCATTER_ITEMS (16)

/** Scatter entities a Scatter keeps clear of at most */
#define BOX_WORLD_SCATTER_AVOID (4)

/** Kinds a Scatter includes and excludes at most, each */
#define BOX_WORLD_SCATTER_KINDS (8)

/** How a Scatter spreads its candidates */
ECS_ENUM(ScatterMode, {
    ScatterJittered,     /**< One candidate per cell of a grid as large as the density asks,
                          *   jittered within it but spacing from the edges of the cell */
    ScatterPoisson,      /**< Poisson disk: candidates on a grid of spacing / sqrt(2), each
                          *   kept when no candidate within spacing has a higher priority */
    ScatterRandom
});

/** A prefab of a Scatter and how often it is picked. In script {tree, 3}. */
ECS_STRUCT(ScatterItem, {
    ecs_entity_t prefab; /**< The prefab, 0 for an unused slot */
    float weight;        /**< Weight of the prefab among the items, 0 or less for never */
});

/** Places instances of weighted prefabs over a region, as IsA root entities that the entity
 * owns: they have absolute positions and are deleted with the Scatter.
 *
 * The region is the cell of the nearest ChunkGrid ancestor (ChunkGridCell), or extent meters
 * along X and Z from the entity. Placement is a function of absolute positions and the seed, so
 * adjacent cells join without seams or duplicates and a revisited cell is the same.
 *
 * Candidates are thinned by density, then filtered by a mask channel of the ground (its soft
 * edge thins them gradually), the kind of the tile of a TileTerrain they stand on (likewise),
 * the materials of its biome, height and slope, and kept clear of the instances the avoid
 * entities would place. Instances get Position, Rotation and Scale and are created in bulk.
 *
 * @par Ground
 * On a ground Terrain the GPU places them on its heights through an implicit pcg.Area below the
 * entity, which waits until the terrain tiles under the region are resident; the Scatters of the
 * template of a ChunkGrid lower to one pcg.Area below the grid, and the grid makes no cells for
 * a template that holds nothing else. Without a ground they stand on the plane Y 0 of the parent
 * of the entity, flat, placed on the GPU with gpu, else on the CPU. A Scatter on the GPU avoids
 * only Scatters that place on the GPU on the same ground. Positions assume that the entity and
 * its ancestors up to the cell are neither rotated nor scaled.
 *
 * @par Kinds
 * With tiles, an entity with a TileTerrain, kinds and exclude_kinds filter by the kind of the
 * tile under a candidate, named by the textures entity of its TileKind, through the position of
 * the TileTerrain entity. A candidate stays when its tile is of one of kinds, or kinds is empty,
 * and of none of exclude_kinds. Outside the grid there is no kind: such a candidate stays unless
 * kinds names some. A named entity that no kind of the TileTerrain has matches no tile. A kind
 * in both lists is excluded. The kinds are read from the TileTerrain itself. Without tiles the
 * filter is ignored.
 *
 * exclude_kinds cuts hard: kind_edge fades the density only over tiles of other kinds around the
 * tiles that pass, never onto a tile of an excluded kind.
 *
 * @par Materials
 * When the ground Terrain has a biome, a candidate stays where the weights of the listed
 * materials under it (box_terrain_material) sum to at least material_min. The scatter waits for
 * the materials to be resident under its region as for the heights.
 *
 * @code
 * Scatter: {items: [{oak, 2}, {birch, 1}], density: 2, spacing: 4, ground: hills,
 *           mask_channel: 1, mask_min: 0.5, mask_max: 1, mask_edge: 0.2, slope_max: 30}
 * Scatter: {items: [{reed, 1}], density: 4, tiles: island, kinds: [bank, mud],
 *           exclude_kinds: [road], kind_edge: 1.5}
 * Scatter: {items: [{boulder, 1}], density: 1, ground: hills, materials: [rock, scree]}
 * @endcode
 */
ECS_STRUCT(Scatter, {
    ScatterItem items[16]; /**< Prefabs with their weights, unused slots 0 */
    float density;       /**< Instances per 100 square meters, default 1; spacing caps it */
    float spacing;       /**< Least distance between two instances in meters, default 0 */
    ScatterMode mode;    /**< How candidates spread, default ScatterJittered */
    int32_t seed;        /**< Seed of the placement */
    float extent[2];     /**< Size of the region along X and Z from the entity, 0 0 for the
                          *   cell of the ChunkGrid ancestor */
    ecs_entity_t ground; /**< Terrain to place on, 0 for the plane Y 0 of the parent */
    int32_t mask_channel; /**< Channel 0 to 3 of the masks of the ground Terrain that filters,
                          *   -1 for none, default -1 */
    float mask_min;      /**< Least value of the mask channel, default 0.5 */
    float mask_max;      /**< Greatest value of the mask channel, default 1 */
    float mask_edge;     /**< Width of the band outside min and max over which the density
                          *   fades to 0, default 0 */
    ecs_entity_t tiles;  /**< Entity with the TileTerrain whose kinds filter, 0 for none */
    ecs_entity_t kinds[8]; /**< Textures entities of the TileKinds of tiles a candidate must
                          *   stand on, unused slots 0, none to allow every kind */
    ecs_entity_t exclude_kinds[8]; /**< Textures entities of the TileKinds it must not stand on,
                          *   with a hard edge, kind_edge does not reach them */
    float kind_edge;     /**< Width in meters of the band outside the tiles that pass the kind
                          *   filter over which the density fades to 0, at most 32 tiles,
                          *   default 0 */
    ecs_entity_t materials[8]; /**< TerrainMaterials of the biome of the ground Terrain a
                          *   candidate must stand on, unused slots 0, none for any ground */
    float material_min;  /**< Least summed weight of materials under a candidate, default 0.5 */
    float height_min;    /**< Least height of the ground, applies when below height_max */
    float height_max;    /**< Greatest height of the ground, default 0 for no height filter */
    float slope_min;     /**< Least slope of the ground in degrees, default 0 */
    float slope_max;     /**< Greatest slope of the ground in degrees, default 90 */
    float align;         /**< 0 stands upright, 1 along the normal of the ground, default 0 */
    float yaw;           /**< Random yaw range in degrees, default 360 */
    float scale_min;     /**< Least uniform scale, default 1 */
    float scale_max;     /**< Greatest uniform scale, default 1 */
    float sink;          /**< Meters an instance is lowered into the ground, default 0 */
    ecs_entity_t avoid[4]; /**< Scatter entities whose instances these keep clear of: their
                          *   placement is evaluated where it would be, across cells */
    float avoid_radius;  /**< Least distance from the instances of avoid in meters */
    bool spatial_ignore; /**< Add box.spatial.SpatialIgnore to the instances */
    bool gpu;            /**< Place on the plane on the GPU when a GPU backend runs; a Scatter
                          *   on a ground Terrain always places on the GPU */
});

/** What the last evaluation of a Scatter placed, written by the engine next to it */
ECS_STRUCT(ScatterStatus, {
    int32_t instances;   /**< Instances placed */
    int32_t candidates;  /**< Candidates in the region */
    int32_t thinned;     /**< Candidates removed by the density or the Poisson spacing */
    int32_t filtered;    /**< Candidates removed by the mask, kind, height or slope filters, or
                          *   where the ground is not known */
    int32_t avoided;     /**< Candidates removed by avoid */
    int32_t evaluations; /**< Evaluations since the Scatter was added */
    bool waiting;        /**< Waits for the heights of the ground under its region */
    float time_ms;       /**< Milliseconds of the last evaluation, deletion included */
    float create_ms;     /**< Of time_ms, the bulk creation of the instances */
    float delete_ms;     /**< Of time_ms, the deletion of the instances before */
    float per_ms;        /**< Instances placed per millisecond of time_ms */
});

/** Items a PathPlace places at most */
#define BOX_WORLD_PATH_ITEMS (8)

/** Points of a PathPlace that get a prefab of their own at most */
#define BOX_WORLD_PATH_AT (16)

/** How a PathPlace puts its items along the path */
ECS_ENUM(PathPlaceMode, {
    PathPlaceSpacing,    /**< An item every spacing meters along the path, picked by weight */
    PathPlaceFit,        /**< Items end to end along every segment by their lengths, longest
                          *   first, stretched to fill the segment exactly */
    PathPlacePoints      /**< No items, only the joints and the prefabs at the points */
});

/** Which side of the path the +Z of the instances faces */
ECS_ENUM(PathPlaceSide, {
    PathSideOutside,     /**< Away from the inside of a closed path, right of an open one */
    PathSideInside,      /**< Toward the inside of a closed path, left of an open one */
    PathSideRight,       /**< Right of the direction of the path, seen from above */
    PathSideLeft         /**< Left of the direction of the path */
});

/** How a PathPlace puts its instances on the ground */
ECS_ENUM(PathPlaceGround, {
    PathGroundNone,      /**< At the height of the path */
    PathGroundEach,      /**< Every instance on the ground under its origin */
    PathGroundStepped    /**< Every item level at the highest ground under its length, a
                          *   skirt filling down to the lowest; points on the ground */
});

/** An item of a PathPlace. In script {wall_6, 6} or {lamp, 0, 2}. */
ECS_STRUCT(PathPrefab, {
    ecs_entity_t prefab; /**< The prefab, 0 for an unused slot */
    float length;        /**< Length along the path in meters, from -length / 2 to length / 2
                          *   along the X of the prefab, needed by PathPlaceFit */
    float weight;        /**< Weight among the items of the same length, 0 for 1 */
});

/** A prefab at a point of the path. In script {0, tower}. */
ECS_STRUCT(PathPlacePoint, {
    int32_t point;       /**< Index of the point: 0 the start, i the end of segment i - 1,
                          *   negative from the end, -1 the last point */
    ecs_entity_t prefab; /**< The prefab, in place of the joint; 0 for an unused slot */
});

/** Places instances of prefabs along the Path3D or Path2D of an entity, the line counterpart of
 * Scatter, as children of the PathPlace entity.
 *
 * An instance runs along its +X with the path, its +Z faces the side, its origin is on the path
 * and its Y 0 on the ground. The points of the path are in the space of the PathPlace entity; a
 * Path2D lies in its XZ plane, its y on Z. Items go between the points by the mode; a joint goes
 * at every point between two segments and every point of a closed path, turned to the bisector
 * of the segments; the at list puts a prefab of its own at chosen points instead.
 *
 * Instances are named after their slot: item_<segment>_<k> (fit), item_<k> (spacing),
 * point_<i>, and skirt_<segment>_<k> or skirt_<k>. They are evaluated again when the path, the
 * PathPlace or the place of the entity changes. The engine owns their IsA, Position, Rotation
 * and Scale; anything else set on an instance is an override that stays with its slot, so a
 * script that declares a slot child with an override (wall { item_2_0 { Rgb: ... } }) keeps it
 * across save and load. A slot the path no longer has is deleted unless a script declares it,
 * and an override waits until the path has the slot again.
 *
 * @par Ground
 * With a ground_mode, a ground Terrain places instances on its heights on the GPU, through an
 * implicit pcg.Area below the entity that waits until they are resident under the path; without
 * one they stand on the meshes below them. Ground placement assumes that the PathPlace entity is
 * not tilted.
 *
 * @code
 * PathPlace: {mode: PathPlaceFit, items: [{wall_12, 12}, {wall_6, 6}, {wall_3, 3}],
 *             joint: joint, at: [{0, tower}], ground: hills, ground_mode: PathGroundStepped,
 *             skirt: footing}
 * @endcode
 */
ECS_STRUCT(PathPlace, {
    ecs_entity_t path;   /**< Entity with a Path3D or a Path2D, 0 for this entity */
    PathPlaceMode mode;  /**< How items go along the path, default PathPlaceSpacing */
    PathPrefab items[8]; /**< Items, unused slots 0 */
    ecs_entity_t joint;  /**< Prefab at the points between segments, 0 for none */
    PathPlacePoint at[16]; /**< Prefabs at chosen points, unused slots 0 */
    float spacing;       /**< Meters between items of PathPlaceSpacing, default 1; on a
                          *   closed path the nearest spacing that divides its length */
    float start;         /**< Meters along an open path before the first item of
                          *   PathPlaceSpacing */
    float clearance;     /**< Meters items keep from a point with an at prefab; joints
                          *   overlap the items, which run from point to point */
    bool stretch;        /**< Stretch the items of PathPlaceFit along X to fill a segment,
                          *   else center them, default true */
    PathPlaceSide side;  /**< Side the +Z of the instances faces, default PathSideOutside */
    vec3 offset;         /**< Offset of the instances in their own frame: X along the path, Y
                          *   up and Z to the side */
    float yaw;           /**< Turn of the instances about Y in degrees */
    float jitter_yaw;    /**< Random turn about Y up to this many degrees either way */
    float jitter_offset; /**< Random offset along X and Z up to this many meters either way */
    float scale_min;     /**< Least random uniform scale, default 1 */
    float scale_max;     /**< Greatest random uniform scale, default 1 */
    int32_t seed;        /**< Seed of the picks and the jitter */
    PathPlaceGround ground_mode; /**< How instances meet the ground, default PathGroundNone */
    ecs_entity_t ground; /**< Terrain to place on, 0 for the meshes below the path */
    float sink;          /**< Meters an instance is lowered into the ground */
    bool level;          /**< Keep instances level, else tilt them along the slope of the
                          *   path or the ground, default true */
    ecs_entity_t skirt;  /**< Prefab under the items of PathGroundStepped: 1 meter along X and
                          *   1 meter down from its origin, scaled to the item and the depth */
    bool gpu;            /**< Ignored: instances on a ground Terrain with a ground_mode are
                          *   always grounded on the GPU through an implicit pcg.Area below
                          *   the entity */
});

/** What the last evaluation of a PathPlace placed, written by the engine next to it */
ECS_STRUCT(PathPlaceStatus, {
    int32_t instances;   /**< Instances placed */
    int32_t items;       /**< Of the instances, items */
    int32_t points;      /**< Of the instances, joints and at prefabs */
    int32_t skirts;      /**< Of the instances, skirts */
    float length;        /**< Length of the path in meters */
    int32_t evaluations; /**< Evaluations since the PathPlace was added */
    bool waiting;        /**< Waits for the heights of the ground under the path */
    bool invalid;        /**< The path is missing or invalid */
});

/** Marks an instance a PathPlace placed, a child of the PathPlace entity */
extern ECS_TAG_DECLARE(PathPlaced);

/** A focus of the streaming systems: a WorldFocus entity or the camera of the first View */
typedef struct box_world_focus_t {
    ecs_entity_t entity; /**< The focus entity */
    ecs_entity_t scene;  /**< Scene of the entity, 0 for the default scene */
    dvec3 position;      /**< World position: the Position of a root, else the translation
                          *   of its WorldTransform */
} box_world_focus_t;

/** Get the focus positions that streaming systems follow: every WorldFocus entity with a
 * place in the world, or without any the camera of the first View by order.
 *
 * @param world The world
 * @param out Receives the foci, NULL to count them
 * @param max Foci out holds
 * @return Number of foci, which can be more than max
 */
int32_t box_world_focus(
    const ecs_world_t *world,
    box_world_focus_t *out,
    int32_t max);

/** Get the loaded cell of a ChunkGrid at an absolute cell coordinate.
 *
 * @param world The world
 * @param grid The ChunkGrid entity
 * @param cell The absolute cell, Y 0 for a 2D grid
 * @param level Receives the level of the cell, NULL to ignore it
 * @return The cell entity, 0 when the cell is not loaded
 */
ecs_entity_t box_chunk_grid_cell(
    const ecs_world_t *world,
    ecs_entity_t grid,
    const int32_t cell[3],
    int32_t *level);

/** Get the instances a Scatter placed in its last finished evaluation. The pointer is valid
 * until the scatter is evaluated again or its ScatterState is removed.
 *
 * @param world The world
 * @param e The scatter entity
 * @param count Receives the number of instances
 * @return The instances, NULL when it has none
 */
const ecs_entity_t* box_scatter_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count);

/** Get the instances a PathPlace placed in its last finished evaluation. The pointer is valid
 * until the PathPlace is evaluated again or its state is removed.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param count Receives the number of instances
 * @return The instances, NULL when it has none
 */
const ecs_entity_t* box_path_place_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count);

/** Register the box.world module.
 *
 * @param world The world
 */
void BoxWorldImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
