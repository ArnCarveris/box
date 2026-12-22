/**
 * @file pcg/place_area.h
 * @brief The state of the placement on the GPU of an area: its tiles, the records they read
 * back and how the records of its items exist, as entities or drawn from the records.
 */

#ifndef BOX_PCG_PLACE_AREA_H
#define BOX_PCG_PLACE_AREA_H

#include "place.h"

/** Foci the rings follow at most */
#define BOX_PCG_FOCI (4)

/** A tile of a class of an area */
typedef struct box_pcg_tile_t {
    int32_t stats[3];           /**< Candidate, thinned and filtered counts */
    double record_center[3];    /**< Center of record bounds in the local frame */
    double record_radius;       /**< Radius of the record bounds */
    float max_scale;            /**< Largest scale of a placement */
    uint64_t key;              /**< Key in the tiles of the area */
    int32_t c;                 /**< Class */
    int32_t tx;                /**< Column */
    int32_t tz;                /**< Row */
    double rect[4];            /**< The rectangle it owns in the frame of the terrain */
    uint64_t inputs;           /**< Inputs of its records, 0 before any */
    uint64_t want;             /**< Inputs of this frame */
    uint64_t running;          /**< Inputs of its job in flight, 0 for none */
    uint64_t generation;       /**< Raised when its records change */
    uint64_t retry;            /**< Frame before which its job does not run again */
    int32_t entry_cap;         /**< Entries its job has room for */
    int32_t record_cap;        /**< Records its job has room for */
    bool wanted;               /**< A ring holds it this frame */
    bool held;                 /**< A ring held it the last frame */
    uint64_t checked;          /**< box_pcg_world_t.epoch its inputs were found at, 0 for never */
    bool ready;                /**< What its job reads is there */
    bool apply;                /**< Its records changed since its instances were made */
    double distance;           /**< Distance to the nearest focus */
    ecs_vec_t records;         /**< uint32_t, BOX_PCG_RECORD_WORDS per record, by id */
    ecs_vec_t entities;        /**< ecs_entity_t of its instances */
    ecs_vec_t shown;           /**< uint8_t, whether each record draws without an entity */
    ecs_vec_t is_entity;       /**< uint8_t, whether each record is an entity */
    uint64_t shown_revision;   /**< Raised when shown changes */
    int32_t visible;           /**< Records that draw without an entity */
    bool hybrid;               /**< Records of hybrid or entity items, whose entities follow
                                *   the foci */
} box_pcg_tile_t;

/** The placement on the GPU of an area */
typedef struct box_pcg_gpu_area_t {
    bool from_chunks;           /**< Whether records come from evaluated chunks */
    box_pcg_gpu_t program;     /**< Its program */
    uint64_t compiled;         /**< Hash of what the program was compiled from */
    uint64_t items;            /**< Hash of the program and the prefabs of its items */
    bool active;               /**< It places on the GPU */
    bool warned;               /**< It warned that the GPU cannot run its rules */
    double frame[3];           /**< Position of the frame of the terrain */
    double applied[3];         /**< Frame the records of its tiles were made instances in */
    double tile_size;          /**< Edge of a tile of level 0 */
    double extent;             /**< Half size of a bounded terrain, 0 unbounded */
    ecs_entity_t terrain;      /**< The terrain */
    ecs_map_t tiles;           /**< Key to box_pcg_tile_t* */
    double bounds[4];          /**< Rectangle of its roots in the frame of the terrain */
    double focus[2];           /**< First focus of the last frame in the frame of the terrain */
    double velocity[2];        /**< Its velocity */
    bool focused;              /**< focus holds a position */
    int32_t jobs;              /**< Jobs that finished */
    ecs_vec_t fixed;           /**< box_pcg_fixed_t, the instances of the regions of its layout */
    ecs_vec_t scatters;        /**< box_pcg_scatter_t, the scatters of the regions of its layout */
    ecs_vec_t fixed_items;     /**< int32_t item of each fixed point */
    ecs_map_t fixed_ids;       /**< Id of a fixed point to its index plus one */
    int32_t fixed_revision;    /**< box_pcg_area_t.fixed_revision of fixed */
    int32_t fixed_class;       /**< Class whose tiles record the fixed points */
    uint64_t kinds;            /**< Kinds its items and fixed points place */
    bool mutual;               /**< It warned that it reads kinds of an area that reads its
                                *   kinds */
    bool laid;                 /**< Its layout is evaluated and what it emitted resolved */
    ecs_vec_t looks;           /**< box_pcg_look_t of each item */
    ecs_vec_t parts;           /**< box_pcg_part_t of the looks */
    float look_reach;           /**< Maximum distance a visual reaches from its origin */
    uint64_t looks_hash;       /**< Hash of the looks and parts */
    uint64_t looked;           /**< box_pcg_world_t.looks_epoch the looks were found at, 0 for
                                *   never */
    uint64_t looked_items;     /**< items the looks were found for */
    double entity_radius;      /**< Meters from a focus within which hybrid and entity records
                                *   are entities */
    double foci[2 * (BOX_PCG_FOCI + 1)]; /**< Foci of the rings this frame, x and z */
    int32_t declared;          /**< box_pcg_area_t.declared the tiles were shown for */
    int32_t focus_count;       /**< Foci in foci */
    double shown_foci[2 * (BOX_PCG_FOCI + 1)]; /**< foci the tiles were last shown for */
    int32_t shown_count;       /**< Foci in shown_foci */
    double shown_radius;       /**< entity_radius the tiles were last shown for */
    int32_t checks;            /**< Tiles whose inputs were found */
    int32_t walks;             /**< Times the looks were found */
} box_pcg_gpu_area_t;

/** Find how the records of the items of an area exist and what draws them without an entity,
 * again when its items changed or an entity of a prefab it looked at changed, such as a mesh
 * that resolved later.
 *
 * @param world The world
 * @param pw The relations
 * @param area The pcg.Area entity
 * @param p The placement
 * @return Whether the looks changed
 */
bool box_pcg_looks_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t area,
    box_pcg_gpu_area_t *p);

/** Check whether a record of a tile of an area is an entity: an entity or hybrid item near a
 * focus, a record promoted or declared by a script.
 *
 * @param world The world
 * @param a The area runtime
 * @param p The placement
 * @param r The record
 * @param was Whether it is an entity now, for the margin of the entity radius
 * @return Whether it is an entity
 */
bool box_pcg_record_entity(
    const ecs_world_t *world,
    const box_pcg_area_t *a,
    const box_pcg_gpu_area_t *p,
    const uint32_t *r,
    bool was);

/** Get the relations of a world.
 *
 * @param world The world
 * @return The relations, NULL without the pcg system
 */
box_pcg_world_t* box_pcg_world_get(
    const ecs_world_t *world);

/** Free the looks of a placement.
 *
 * @param p The placement
 */
void box_pcg_looks_fini(
    box_pcg_gpu_area_t *p);

/** Get the key of a tile of a class or a level.
 *
 * @param c The class or level
 * @param tx Column
 * @param tz Row
 * @return The key
 */
uint64_t box_pcg_tile_key(
    int32_t c,
    int32_t tx,
    int32_t tz);

/** Get the edge of the tiles of a class.
 *
 * @param p The placement
 * @param c The class
 * @return The edge in meters
 */
double box_pcg_class_size(
    const box_pcg_gpu_area_t *p,
    int32_t c);

/** Get how far beyond its tile the job of a class reads and lists objects.
 *
 * @param p The placement
 * @param c The class
 * @return The margin in meters
 */
double box_pcg_class_margin(
    const box_pcg_gpu_area_t *p,
    int32_t c);

/** Gather the objects a job imports: the records of the coarser tiles of the area and the
 * objects placed by hand with the kinds its class reads.
 *
 * @param pw The relations
 * @param p The placement
 * @param t The tile of the job
 * @param job Index of the job in its batch
 * @param out Receives the imports, NULL to only check and hash
 * @param h The hash, updated
 * @return Whether the coarser tiles it reads have records
 */
bool box_pcg_imports(
    const box_pcg_world_t *pw,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *out,
    uint64_t *h);

/** Find the slot of an anchor in a batch, added when missing.
 *
 * @param anchors The anchors of the batch
 * @param e The anchor entity, 0 for none
 * @return The slot plus one, 0 for none
 */
uint32_t box_pcg_anchor_slot(
    ecs_vec_t *anchors,
    ecs_entity_t e);

/** Gather the fixed points of the job of a tile: those its tile records and those it imports,
 * and check that the gates of their anchors are evaluated.
 *
 * @param world The world
 * @param p The placement
 * @param t The tile
 * @param job Index of the job in its batch
 * @param fixed Receives the words of the fixed points it records, NULL to only check and hash
 * @param imports Receives the imports, NULL to only check and hash
 * @param anchors The anchors of the batch, NULL to only check and hash
 * @param h The hash, updated
 * @return Whether the gates of their anchors are evaluated
 */
bool box_pcg_fixed_add(
    const ecs_world_t *world,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *fixed,
    ecs_vec_t *imports,
    ecs_vec_t *anchors,
    uint64_t *h);

/** Report once that an area reads kinds of another area that reads its kinds, which neither
 * imports from the other.
 *
 * @param world The world
 * @param pw The relations
 * @param a The area runtime
 * @param p The placement
 */
void box_pcg_cross_check(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a,
    box_pcg_gpu_area_t *p);

/** Gather the objects a job imports from the other areas that place on the GPU on the same
 * ground: the records of their tiles and their fixed points with the kinds its class reads. A
 * tile of another area its ring holds that has no records yet holds the job back.
 *
 * @param world The world
 * @param pw The relations
 * @param p The placement
 * @param t The tile of the job
 * @param job Index of the job in its batch
 * @param out Receives the imports, NULL to only check and hash
 * @param anchors The anchors of the batch, NULL to only check and hash
 * @param h The hash, updated
 * @return Whether the tiles and the gates of the fixed points it reads are there
 */
bool box_pcg_cross_imports(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *out,
    ecs_vec_t *anchors,
    uint64_t *h);

/** Select the prefab variants of generated placements.
 *
 * @param world The world
 * @param placements Generated placements
 */
void box_pcg_select_variants(
    const ecs_world_t *world,
    ecs_vec_t *placements);

/** Reconcile placements with the named children held by a tile.
 *
 * @param world The world
 * @param a Placement area
 * @param key Cache key
 * @param held Instances retained from the previous evaluation
 * @param placements Generated placements
 * @param status Counters to update
 */
void box_pcg_instances_apply(
    ecs_world_t *world,
    box_pcg_area_t *a,
    uint64_t key,
    ecs_vec_t *held,
    ecs_vec_t *placements,
    PcgStatus *status);

/** Allocate placement storage for an area.
 *
 * @param a Placement area
 * @return New placement state
 */
box_pcg_gpu_area_t* box_pcg_records_new(
    box_pcg_area_t *a);

/** Allocate and index a placement tile.
 *
 * @param p Placement data of the area
 * @param key Cache key
 * @return New tile
 */
box_pcg_tile_t* box_pcg_records_tile(
    box_pcg_gpu_area_t *p,
    uint64_t key);

/** Free the records and visibility flags of a tile.
 *
 * @param t Placement tile
 */
void box_pcg_records_free(
    box_pcg_tile_t *t);

/** Compute the bounds and maximum scale of a set of placement records.
 *
 * @param t Placement tile
 */
void box_pcg_record_bounds(
    box_pcg_tile_t *t);

/** Decode a placement record including its fixed transform overrides.
 *
 * @param p Placement data of the area
 * @param r Packed placement record
 * @param pl Receives the decoded placement
 * @return Whether the record resolved
 */
bool box_pcg_record_read(
    const box_pcg_gpu_area_t *p,
    const uint32_t *r,
    box_pcg_placement_t *pl);

/** Replace a visible record with an entity at the same transform.
 *
 * @param world The world
 * @param a Placement area
 * @param t Placement tile
 * @param index Index of the element
 */
void box_pcg_chunk_promote(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_tile_t *t,
    int32_t index);

#endif
