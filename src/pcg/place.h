/**
 * @file pcg/place.h
 * @brief GPU placement: the placement program a pcg.Area with gpu compiles to, the ids that
 * pcg_place.wgsl derives alike on the CPU, the tile jobs and the records they read back.
 */

#ifndef BOX_PCG_PLACE_H
#define BOX_PCG_PLACE_H

#include "pcg.h"

/** Classes of placement tiles: a class c tile is a terrain tile of level c */
#define BOX_PCG_CLASSES (3)

/** Units of a meter of the fixed point positions */
#define BOX_PCG_FIXED (1024)

/** Words of the header of a program */
#define BOX_PCG_HEADER_WORDS (32)

/** Words of a node, option, item, condition, relation, kind and shape of a program */
#define BOX_PCG_NODE_WORDS (32)
#define BOX_PCG_OPTION_WORDS (4)
#define BOX_PCG_ITEM_WORDS (4)
#define BOX_PCG_WHEN_WORDS (24)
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

/** Grid lists of a job: imported objects, candidates of thinned groups, then one per stratum */
#define BOX_PCG_LIST_IMPORT (0)
#define BOX_PCG_LIST_PRE (1)
#define BOX_PCG_LISTS (2 + BOX_PCG_STRATA)

/** Words of a job of a batch */
#define BOX_PCG_JOB_WORDS (32)

/** Words of a work range of a batch */
#define BOX_PCG_WORK_WORDS (8)

/** Jobs of a batch at most */
#define BOX_PCG_BATCH_JOBS (16)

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
} box_pcg_root_t;

/** A prefab item of a place node of a program */
typedef struct box_pcg_item_t {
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

/** Bit of the mask of a node for the places of a class and a stratum below it */
#define BOX_PCG_MASK_BIT(c, s) (1u << ((uint32_t)(c) * BOX_PCG_STRATA + (uint32_t)(s)))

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
    uint64_t hash;             /**< Hash of the words and the items */
    bool valid;                /**< Compiled without an operation the GPU cannot run */
    int32_t demoted;           /**< Places moved to a finer class by a relation or a group */
    int32_t clamped;           /**< Strata whose margin was clamped to a tile */
} box_pcg_gpu_t;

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

#endif
