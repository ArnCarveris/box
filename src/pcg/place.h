/**
 * @file pcg/place.h
 * @brief GPU placement: the placement program a pcg.Area with gpu compiles to, the ids that
 * pcg_place.wgsl derives alike on the CPU, the tile jobs and the records they read back.
 */

#ifndef BOX_PCG_PLACE_H
#define BOX_PCG_PLACE_H

#include "pcg.h"

/** Classes of placement tiles: a class c tile is a terrain tile of level c */
#define BOX_PCG_CLASSES (8)

/** Classes the kinds of what a place adds and the fixed points of a layout take at most */
#define BOX_PCG_NEAR_CLASSES (3)

/** Tiles of its class from a focus to the farthest tile a class places */
#define BOX_PCG_RING (4.0)

/** Part of the range of a level of the terrain a ring of its class reaches at most, leaving
 * room for the height of the focus above the ground */
#define BOX_PCG_RANGE (0.8)

/** Units of a meter of the fixed point positions */
#define BOX_PCG_FIXED (1024)

/** Words of the header of a program */
#define BOX_PCG_HEADER_WORDS (32)

/** Words of a node, option, item, condition, relation, kind and shape of a program */
#define BOX_PCG_NODE_WORDS (32)
#define BOX_PCG_OPTION_WORDS (4)
#define BOX_PCG_ITEM_WORDS (4)
#define BOX_PCG_WHEN_WORDS (24)

/** Words of the head of a kind grid, before its tiles of 2 bits each */
#define BOX_PCG_KIND_GRID_WORDS (8)

/** Tiles at most that the fade of a kind grid reaches */
#define BOX_PCG_KIND_REACH (32)
#define BOX_PCG_REL_WORDS (8)
#define BOX_PCG_KIND_WORDS (4)
#define BOX_PCG_SHAPE_WORDS (16)
#define BOX_PCG_MATERIAL_WORDS (2)

/** Operations of the nodes of a program */
#define BOX_PCG_OP_SCATTER (1u)
#define BOX_PCG_OP_CLUSTER (2u)
#define BOX_PCG_OP_CHOICE (3u)
#define BOX_PCG_OP_PLACE (4u)

/** What a node or an option hands its elements to */
#define BOX_PCG_EMIT_NONE (0u)
#define BOX_PCG_EMIT_RULE (1u)
#define BOX_PCG_EMIT_NODE (2u)

/** Flags of a node */
#define BOX_PCG_NODE_WHEN (1u)
#define BOX_PCG_NODE_GROUP_RELATION (2u)
#define BOX_PCG_NODE_BROKEN (4u)
#define BOX_PCG_NODE_POISSON (8u)

/** Salt of the id of an instance from its element */
#define BOX_PCG_GPU_PLACE_KEY (0x91ACE5u)

/** Words of a record a job reads back: x, y, z, rotation x, y, z, scale, node << 8 | item, id */
#define BOX_PCG_RECORD_WORDS (10)

/** Words of an entry of the spatial grid of a job */
#define BOX_PCG_ENTRY_WORDS (10)

/** Words of the counters of a job */
#define BOX_PCG_COUNTER_WORDS (16)

/** Counters of a job */
#define BOX_PCG_COUNT_ENTRIES (0)
#define BOX_PCG_COUNT_RECORDS (1)
#define BOX_PCG_COUNT_CANDIDATES (2)
#define BOX_PCG_COUNT_THINNED (3)
#define BOX_PCG_COUNT_FILTERED (4)
#define BOX_PCG_COUNT_MISSING (5)
#define BOX_PCG_COUNT_OVERFLOW (6)

/** Words of a record: x, y, z in the frame of the terrain, the rotation, the scale, the item and
 * the id */
#define BOX_PCG_REC_X (0)
#define BOX_PCG_REC_Y (1)
#define BOX_PCG_REC_Z (2)
#define BOX_PCG_REC_ROTATION (3)
#define BOX_PCG_REC_SCALE (6)
#define BOX_PCG_REC_ITEM (7)
#define BOX_PCG_REC_ID (8)

/** Words of an entry: x, z, kinds, origin, rank, group, level (stratum plus one, 0 for an object
 * placed by hand) and the next entry of its list, the job of an import */
#define BOX_PCG_E_X (0)
#define BOX_PCG_E_Z (1)
#define BOX_PCG_E_KINDS (2)
#define BOX_PCG_E_ORIGIN (4)
#define BOX_PCG_E_RANK (6)
#define BOX_PCG_E_GROUP (7)
#define BOX_PCG_E_LEVEL (8)
#define BOX_PCG_E_NEXT (9)

/** End of a list of entries */
#define BOX_PCG_NONE (0xFFFFFFFFu)

/** Cells along an edge of the spatial grid of a job */
#define BOX_PCG_GRID (16)

/** Head words of a job: a head per list and cell */
#define BOX_PCG_HEAD_WORDS (BOX_PCG_LISTS * BOX_PCG_GRID * BOX_PCG_GRID)

/** Words of a job: program, class, tile, core, slabs, grid, level, margins */
#define BOX_PCG_J_PROGRAM (0)
#define BOX_PCG_J_CLASS (1)
#define BOX_PCG_J_TILE (2)
#define BOX_PCG_J_CORE (4)
#define BOX_PCG_J_ENTRIES (8)
#define BOX_PCG_J_ENTRY_CAP (9)
#define BOX_PCG_J_RECORDS (10)
#define BOX_PCG_J_RECORD_CAP (11)
#define BOX_PCG_J_GRID (12)
#define BOX_PCG_J_LEVEL (15)
#define BOX_PCG_J_NEED (16)
#define BOX_PCG_J_PRE (24)

/** Words of a work range: job, root node, first cell, cells, first thread, whether it counts.
 *
 * Then the region of the layout it runs on: kind, 0 for the area, seed, anchor plus one, and
 * middle, unit axis, half sizes, start and end inside the edge of a rectangle or band */
#define BOX_PCG_W0_JOB (0)
#define BOX_PCG_W0_NODE (1)
#define BOX_PCG_W0_CELL (2)
#define BOX_PCG_W0_SIZE (4)
#define BOX_PCG_W0_THREAD (6)
#define BOX_PCG_W0_COUNT (7)
#define BOX_PCG_W0_REGION (8)
#define BOX_PCG_W0_SEED (9)
#define BOX_PCG_W0_ANCHOR (10)
#define BOX_PCG_W0_MIDDLE (11)
#define BOX_PCG_W0_AXIS (13)
#define BOX_PCG_W0_HALF (15)
#define BOX_PCG_W0_FROM (17)
#define BOX_PCG_W0_TO (18)
#define BOX_PCG_W0_LANES (19)

/** Kinds of the region of a work range */
#define BOX_PCG_WR_AREA (0u)
#define BOX_PCG_WR_RECT (1u)
#define BOX_PCG_WR_BAND (2u)

/** Modes of a dispatch */
#define BOX_PCG_PASS_PREPARE (0u)
#define BOX_PCG_PASS_IMPORT (1u)
#define BOX_PCG_PASS_PRE (2u)
#define BOX_PCG_PASS_WALK (3u)
#define BOX_PCG_PASS_FIXED (4u)

/** Words of a fixed point of a job: x, z, y above the ground, rotation, scale, item, id, the
 * anchor of its gate plus one, 0 for none, the job, its tilt toward the normal, ground flags.
 *
 * Then half length, heading, the node whose condition the GPU tests plus one, 0 for none, and
 * the random value that condition compares its weight with */
#define BOX_PCG_FIXED_WORDS (18)
#define BOX_PCG_F_X (0)
#define BOX_PCG_F_Z (1)
#define BOX_PCG_F_Y (2)
#define BOX_PCG_F_ROTATION (3)
#define BOX_PCG_F_SCALE (6)
#define BOX_PCG_F_ITEM (7)
#define BOX_PCG_F_ID (8)
#define BOX_PCG_F_ANCHOR (10)
#define BOX_PCG_F_JOB (11)
#define BOX_PCG_F_ALIGN (12)
#define BOX_PCG_F_GROUND (13)
#define BOX_PCG_F_HALF (14)
#define BOX_PCG_F_HEADING (15)
#define BOX_PCG_F_COND (16)
#define BOX_PCG_F_RANDOM (17)

/** Words of a dispatch: mode, stratum, first word of its work or imports, ranges or imports,
 * threads, threads of a row of workgroups, jobs, first word of the jobs */
#define BOX_PCG_PASS_WORDS (8)

/** Grid lists of a job: imported objects, candidates of thinned groups, then one per stratum */
#define BOX_PCG_LIST_IMPORT (0)
#define BOX_PCG_LIST_PRE (1)
#define BOX_PCG_LISTS (2 + BOX_PCG_STRATA)

/** Words of a job of a batch */
#define BOX_PCG_JOB_WORDS (32)

/** Words of a work range of a batch */
#define BOX_PCG_WORK_WORDS (20)

/** Jobs of a batch at most */
#define BOX_PCG_BATCH_JOBS (16)
#define BOX_PCG_CLUSTER_LANES (32u)

/** Jobs of placement on the GPU for a terrain, built on the main thread for one frame */
typedef struct box_pcg_batch_t {
    uint64_t serial;           /**< Serial of the batch, nonzero */
    ecs_entity_t terrain;      /**< Terrain the jobs sample */
    ecs_vec_t inputs;          /**< uint32_t: programs, jobs, work ranges and imports */
    ecs_vec_t passes;          /**< uint32_t, BOX_PCG_PASS_WORDS per dispatch */
    int32_t jobs;              /**< Jobs */
    uint32_t entry_words;      /**< Words of the entries of the jobs */
    uint32_t record_words;     /**< Words of the counters and records of the jobs */
    ecs_vec_t anchors;         /**< ecs_entity_t, the TerrainAnchor entities whose gates the
                                *   fixed points and imports read, by slot */
} box_pcg_batch_t;

/** The counters and records of a batch the GPU ran, read back */
typedef struct box_pcg_result_t {
    uint64_t serial;           /**< Serial of the batch */
    uint32_t *words;           /**< Counters and records of the jobs, NULL when it failed */
    uint32_t count;            /**< Words */
} box_pcg_result_t;

/** A 64 bit id as two 32 bit words, as WGSL holds it */
typedef struct box_pcg_id_t {
    uint32_t lo;               /**< Low word */
    uint32_t hi;               /**< High word */
} box_pcg_id_t;

/** A root scatter of a program: its lattice in fixed point, for the work ranges of jobs */
typedef struct box_pcg_root_t {
    int32_t node;              /**< Node of the scatter */
    int32_t lattice;           /**< Edge of a cell of the lattice */
    int32_t jitter;            /**< Range of a candidate in its cell */
    int32_t margin;            /**< Offset of the range in its cell */
    double bounds[4];          /**< Bounds of the region in the frame of the terrain, meters */
    bool region;               /**< Runs on each region of the layout that reaches it */
    double reach[BOX_PCG_CLASSES][BOX_PCG_STRATA]; /**< Maximum reach by class and stratum */
    uint8_t lanes[BOX_PCG_CLASSES][BOX_PCG_STRATA]; /**< Placement lanes by class and stratum */
} box_pcg_root_t;

/** State accumulated while traversing placement rules */
typedef struct box_pcg_walk_t {
    uint64_t kinds;             /**< Kinds encountered on the path */
    double reach;               /**< Distance from the root reached so far */
    double range;               /**< Active placement range */
    int32_t depth;              /**< Recursion depth */
    uint32_t lanes;             /**< Parallel candidate lanes */
} box_pcg_walk_t;

/** Kinds generated by a placement root */
typedef struct box_pcg_masks_t {
    uint64_t all, grouped;      /**< All kinds and the subset in thinned groups */
    box_pcg_root_t *root;       /**< Root being analyzed */
} box_pcg_masks_t;

/** A prefab item of a place node of a program */
typedef struct box_pcg_item_t {
    ecs_entity_t variant_set;   /**< Eligible variants for this item */
    ecs_entity_t prefab;       /**< The prefab */
    ecs_entity_t tags[BOX_PCG_PLACE_KINDS]; /**< Kind tags added to it, unused 0 */
    uint64_t kinds;            /**< Kinds of its instances, by link */
    int32_t node;              /**< Node of the place */
} box_pcg_item_t;

/** Words of the header of a program */
#define BOX_PCG_H_NODES (0)
#define BOX_PCG_H_NODE_COUNT (1)
#define BOX_PCG_H_OPTIONS (2)
#define BOX_PCG_H_ITEMS (3)
#define BOX_PCG_H_WHENS (4)
#define BOX_PCG_H_RELS (5)
#define BOX_PCG_H_KINDS (6)
#define BOX_PCG_H_SHAPES (7)
#define BOX_PCG_H_SHAPE_COUNT (8)
#define BOX_PCG_H_POINTS (9)
#define BOX_PCG_H_MATERIALS (10)
#define BOX_PCG_H_RULES (11)
#define BOX_PCG_H_RULE_COUNT (12)
#define BOX_PCG_H_REGION (13)
#define BOX_PCG_H_STRATA (14)
#define BOX_PCG_H_KIND_COUNT (15)
#define BOX_PCG_H_GRIDS (16)
#define BOX_PCG_H_PLANE (17)
#define BOX_PCG_H_PLANE_Y (18)

/** Words of a node: what it is, where it sits in the strata and what it hands on */
#define BOX_PCG_N_OP (0)
#define BOX_PCG_N_INDEX (1)
#define BOX_PCG_N_STRATUM (2)
#define BOX_PCG_N_GROUP (3)
#define BOX_PCG_N_RANK (4)
#define BOX_PCG_N_FLAGS (5)
#define BOX_PCG_N_WHEN (6)
#define BOX_PCG_N_EMIT_KIND (7)
#define BOX_PCG_N_EMIT (8)
#define BOX_PCG_N_CLASS (9)
#define BOX_PCG_N_MASK (10)
#define BOX_PCG_N_PRE_MASK (11)
#define BOX_PCG_N_MATERIAL (12)
#define BOX_PCG_N_MASK_HI (13)
#define BOX_PCG_N_PRE_MASK_HI (14)
#define BOX_PCG_N_ARGS (16)

/** Words of a condition: ranges of four words (low, high, fade, on) and what follows */
#define BOX_PCG_W_SLOPE (0)
#define BOX_PCG_W_HEIGHT (4)
#define BOX_PCG_W_EDGE (8)
#define BOX_PCG_W_FIELD (12)
#define BOX_PCG_W_CHANNEL (16)
#define BOX_PCG_W_CHANCE (17)
#define BOX_PCG_W_MATERIAL_MIN (18)
#define BOX_PCG_W_MATERIALS (19)
#define BOX_PCG_W_REL_FIRST (20)
#define BOX_PCG_W_REL_COUNT (21)
#define BOX_PCG_W_GRID (22)

/** Words of the head of a kind grid */
#define BOX_PCG_K_X (0)
#define BOX_PCG_K_Z (1)
#define BOX_PCG_K_TILE (2)
#define BOX_PCG_K_COLUMNS (3)
#define BOX_PCG_K_ROWS (4)
#define BOX_PCG_K_OUTSIDE (5)
#define BOX_PCG_K_REACH (6)
#define BOX_PCG_K_EDGE (7)

/** Words of a relation */
#define BOX_PCG_R_KIND (0)
#define BOX_PCG_R_LO (1)
#define BOX_PCG_R_HI (2)
#define BOX_PCG_R_FADE (3)
#define BOX_PCG_R_ON (4)
#define BOX_PCG_R_GROUP (5)
#define BOX_PCG_R_REACH (6)
#define BOX_PCG_R_TAG (7)

/** Words of a shape */
#define BOX_PCG_S_KIND (0)
#define BOX_PCG_S_WIDTH (1)
#define BOX_PCG_S_COS (2)
#define BOX_PCG_S_SIN (3)
#define BOX_PCG_S_HALF (4)
#define BOX_PCG_S_CENTER (6)
#define BOX_PCG_S_ORIGIN (8)
#define BOX_PCG_S_POINT_FIRST (10)
#define BOX_PCG_S_POINT_COUNT (11)
#define BOX_PCG_S_BOUNDS (12)

/** Bit of the mask of a node for the places of a class and a stratum below it, of the 64 bits
 * of its two words */
#define BOX_PCG_MASK_BIT(c, s) (1ull << ((uint64_t)(c) * BOX_PCG_STRATA + (uint64_t)(s)))

/** A high bound that stands for none */
#define BOX_PCG_NO_LIMIT (3.0e38f)

/** The placement program of a pcg.Area with gpu: the words pcg_place.wgsl interprets and what
 * the CPU schedules its tile jobs with.
 */
typedef struct box_pcg_gpu_t {
    ecs_vec_t words;           /**< uint32_t of the program buffer */
    ecs_vec_t roots;           /**< box_pcg_root_t */
    ecs_vec_t items;           /**< box_pcg_item_t, by item index of a record */
    ecs_vec_t nodes;           /**< int32_t production of each node, -1 for an emitted prefab */
    int32_t strata;            /**< Strata of its places */
    uint32_t classes;          /**< Classes of its places, a bit each */
    uint32_t grouped;          /**< Strata with places of thinned groups, a bit each */
    double reach[BOX_PCG_CLASSES]; /**< Meters from a root point its places of a class reach */
    double need[BOX_PCG_CLASSES][BOX_PCG_STRATA]; /**< Meters beyond a tile places of a class
                              *   and stratum are made for the strata that read them */
    double group_reach;        /**< Meters a thinned group reads its own candidates within */
    double read_reach;         /**< Meters the relations to placed kinds read within at most */
    uint64_t reads[BOX_PCG_CLASSES]; /**< Kinds the jobs of a class import, by link */
    double ring[BOX_PCG_CLASSES]; /**< Meters from a focus within which the tiles of a class are
                              *   placed, from the ranges of its scatters, 0 for its default */
    uint64_t hash;             /**< Hash of the words and the items */
    bool valid;                /**< Compiled without an operation the GPU cannot run */
    bool regions;              /**< The layout runs productions on regions, whose instances
                                *   are fixed points of the jobs */
    int32_t base_items;        /**< Items of its places, before those of its fixed points */
    int32_t demoted;           /**< Places moved to a finer class by a relation or a group */
    int32_t clamped;           /**< Strata whose margin was clamped to a tile */
} box_pcg_gpu_t;

/** How the instances of an item exist: drawn from the records, entities near the foci and
 * drawn beyond, or entities */
#define BOX_PCG_VISUAL (0)
#define BOX_PCG_HYBRID (1)
#define BOX_PCG_ENTITY (2)

/** A static mesh of a prefab an item places: an entity of the prefab with its mesh and material
 * and its transform relative to the prefab */
typedef struct box_pcg_part_t {
    ecs_entity_t entity;       /**< The entity of the prefab with the mesh */
    WorldTransform local;      /**< Its transform relative to the prefab */
    uint32_t mesh;             /**< Its mesh handle */
} box_pcg_part_t;

/** How the instances of an item exist and what draws them without an entity */
typedef struct box_pcg_look_t {
    int32_t mode;              /**< BOX_PCG_VISUAL, BOX_PCG_HYBRID or BOX_PCG_ENTITY */
    int32_t part;              /**< First part */
    int32_t parts;             /**< Parts, 0 for an entity item */
    float center[3];           /**< Center of the bounds of its parts relative to the prefab */
    float radius;              /**< Radius of the bounds of its parts around center */
    ecs_entity_t impostor;     /**< The prefab when it has an Impostor, whose cards draw the
                                *   records beyond its distance, 0 for none */
} box_pcg_look_t;

/** A tile of an area in the rings whose records draw without entities */
typedef struct box_pcg_visual_t {
    ecs_entity_t area;         /**< The pcg.Area entity */
    uint64_t tile;             /**< Key of the tile */
    uint64_t generation;       /**< Raised when its records change */
    uint64_t shown_revision;   /**< Raised when which records draw changes */
    uint64_t looks;            /**< Hash of the looks and parts of the items */
    const uint32_t *records;   /**< BOX_PCG_RECORD_WORDS per record */
    const uint8_t *shown;      /**< Whether each record draws from the tile */
    int32_t count;             /**< Records */
    const double *frame;       /**< Position of the frame of the terrain of the records */
    const box_pcg_look_t *items; /**< Look of each item of a record */
    int32_t item_count;        /**< Items */
    const box_pcg_part_t *parts; /**< Parts of the looks */
    const box_pcg_fixed_t *fixed; /**< Fixed points of the area, whose records scale by them */
    const ecs_map_t *fixed_ids; /**< Id of a fixed point to its index plus one */
} box_pcg_visual_t;

/** Get the tiles in the rings of the areas that place on the GPU with records that draw without
 * entities.
 *
 * @param world The world
 * @param out Receives box_pcg_visual_t, valid until the next update of the areas
 */
void box_pcg_visuals(
    const ecs_world_t *world,
    ecs_vec_t *out);

/** Mix the bits of a word, the finalizer of pcg_place.wgsl.
 *
 * @param v The word
 * @return The mixed word
 */
uint32_t box_pcg_mix32(
    uint32_t v);

/** Hash an id with two words, as hash3 of pcg_place.wgsl.
 *
 * @param id The id
 * @param a First word
 * @param b Second word
 * @return The hash
 */
box_pcg_id_t box_pcg_id_hash(
    box_pcg_id_t id,
    uint32_t a,
    uint32_t b);

/** Get the random value of an id and a salt in [0, 1), as rand01 of pcg_place.wgsl.
 *
 * @param id The id
 * @param salt What the value is for
 * @return The value
 */
float box_pcg_id_random(
    box_pcg_id_t id,
    uint32_t salt);

/** Get the hash of a lattice cell of a seed and a salt, as cell_hash of pcg_place.wgsl.
 *
 * @param seed Seed of the lattice
 * @param ix Column of the cell
 * @param iz Row of the cell
 * @param salt What the hash is for
 * @return The hash
 */
box_pcg_id_t box_pcg_id_cell(
    uint32_t seed,
    int32_t ix,
    int32_t iz,
    uint32_t salt);

/** Get the 64 bit value of an id, the name of its instance.
 *
 * @param id The id
 * @return The value
 */
uint64_t box_pcg_id_value(
    box_pcg_id_t id);

/** Initialize a placement program.
 *
 * @param p The program
 */
void box_pcg_gpu_init(
    box_pcg_gpu_t *p);

/** Free a placement program.
 *
 * @param p The program
 */
void box_pcg_gpu_fini(
    box_pcg_gpu_t *p);

/** Compile the program of an area, compiled and linked, to a placement program.
 *
 * @param world The world
 * @param pw The relations
 * @param a The area
 * @param frame Absolute position of the frame of its ground terrain
 * @param tile_size Edge of a tile of level 0 of the terrain
 * @param out Receives the program, valid false when an operation cannot run on the GPU
 */
void box_pcg_gpu_compile(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a,
    const double frame[3],
    double tile_size,
    box_pcg_gpu_t *out);

/** Get the instances the layout of a pcg.Area placed on the GPU placed on its regions, which
 * the GPU grounds (area.c).
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param count Receives the number of instances
 * @return The instances, NULL for none
 */
const box_pcg_fixed_t* box_pcg_area_fixed(
    const ecs_world_t *world,
    ecs_entity_t area,
    int32_t *count);

/** Set the stations of a pcg.Area placed on the GPU: instances at fixed X and Z that it grounds
 * with the fixed points of its layout, such as those of a PathPlace.
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param list The stations, Y above the ground
 * @param count Number of stations
 */
void box_pcg_area_stations(
    ecs_world_t *world,
    ecs_entity_t area,
    const box_pcg_fixed_t *list,
    int32_t count);

/** Compile the program of a pcg.Area that was evaluated to a placement program.
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param out Receives the program
 * @return Whether the area has a runtime and a ground terrain
 */
bool box_pcg_area_gpu_compile(
    const ecs_world_t *world,
    ecs_entity_t area,
    box_pcg_gpu_t *out);

/** Get the mask of a node: the classes and strata of the places below it.
 *
 * @param n The words of the node
 * @return The mask, BOX_PCG_MASK_BIT of each
 */
uint64_t box_pcg_gpu_mask(
    const uint32_t *n);

/** Get the node of a program with an index.
 *
 * @param p The program
 * @param node Index of the node
 * @return Its words, NULL for none
 */
const uint32_t* box_pcg_gpu_node(
    const box_pcg_gpu_t *p,
    int32_t node);

/** Get the header word of a program.
 *
 * @param p The program
 * @param word Index of the word
 * @return The word
 */
uint32_t box_pcg_gpu_header(
    const box_pcg_gpu_t *p,
    int32_t word);

/** Take the batches of placement the areas queued for the GPU this frame, which marks that a
 * GPU backend runs them.
 *
 * @param world The world
 * @param out Receives box_pcg_batch_t, owned by the caller (box_pcg_batch_fini)
 */
void box_pcg_place_take(
    ecs_world_t *world,
    ecs_vec_t *out);

/** Hand the results of batches back to the areas, which apply them in their next update.
 *
 * @param world The world
 * @param results The box_pcg_result_t, whose words the areas take
 * @param count Number of results
 */
void box_pcg_place_deliver(
    ecs_world_t *world,
    box_pcg_result_t *results,
    int32_t count);

/** Set how the jobs of placement on the GPU are batched, for tests.
 *
 * @param world The world
 * @param jobs Jobs of a batch at most, 0 for BOX_PCG_BATCH_JOBS
 * @param shuffle Seed of the order of the jobs in a batch, 0 for the nearest tiles first
 */
void box_pcg_place_order(
    ecs_world_t *world,
    int32_t jobs,
    uint32_t shuffle);

/** Get what an area placed on the GPU did since it started: the tiles whose inputs it found and
 * the times it found its looks, which a frame in which nothing they read changed does not do.
 *
 * @param world The world
 * @param area The pcg.Area entity
 * @param checks Receives the tiles whose inputs it found
 * @param looks Receives the times it found its looks
 * @return Whether the area places on the GPU
 */
bool box_pcg_place_counters(
    ecs_world_t *world,
    ecs_entity_t area,
    int32_t *checks,
    int32_t *looks);

/** Free a batch.
 *
 * @param b The batch
 */
void box_pcg_batch_fini(
    box_pcg_batch_t *b);

/** Whether a GPU backend runs the batches of the areas of a world */
typedef bool (*box_pcg_backend_t)(
    const ecs_world_t *world);

/** Set how the areas find whether a GPU backend runs the batches of their world, which the
 * renderer does once for every world.
 *
 * @param backend Whether a GPU backend runs the batches of a world
 */
void box_pcg_place_backend(
    box_pcg_backend_t backend);

#endif
