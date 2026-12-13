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
    bool ready;                /**< What its job reads is there */
    bool apply;                /**< Its records changed since its instances were made */
    double distance;           /**< Distance to the nearest focus */
    ecs_vec_t records;         /**< uint32_t, BOX_PCG_RECORD_WORDS per record, by id */
    ecs_vec_t entities;        /**< ecs_entity_t of its instances */
    ecs_vec_t shown;           /**< uint8_t, whether each record draws without an entity */
    uint64_t shown_revision;   /**< Raised when shown changes */
    int32_t visible;           /**< Records that draw without an entity */
    bool hybrid;               /**< Records of hybrid items, whose entities follow the foci */
} box_pcg_tile_t;

/** The placement on the GPU of an area */
typedef struct box_pcg_gpu_area_t {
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
    uint64_t created;          /**< Frame it was made in */
    int32_t jobs;              /**< Jobs that finished */
    int32_t stats[3];          /**< Candidates, thinned and filtered of the jobs that finished
                                *   last */
    uint64_t stats_frame;      /**< Frame the jobs of stats finished in */
    ecs_vec_t fixed;           /**< box_pcg_fixed_t, the instances of the regions of its layout */
    ecs_vec_t fixed_items;     /**< int32_t item of each fixed point */
    ecs_map_t fixed_ids;       /**< Id of a fixed point to its index plus one */
    int32_t fixed_revision;    /**< box_pcg_area_t.fixed_revision of fixed */
    int32_t fixed_class;       /**< Class whose tiles record the fixed points */
    bool laid;                 /**< Its layout is evaluated and what it emitted resolved */
    ecs_vec_t looks;           /**< box_pcg_look_t of each item */
    ecs_vec_t parts;           /**< box_pcg_part_t of the looks */
    uint64_t looks_hash;       /**< Hash of the looks and parts */
    uint64_t looked;           /**< Frame the looks were found in, 0 for never */
    uint64_t looked_items;     /**< items the looks were found for */
    bool looks_pending;        /**< A mesh of a look had not resolved when they were found */
    ecs_map_t promoted;        /**< Ids of records made entities by box_pcg_promote */
    double entity_radius;      /**< Meters from a focus within which hybrid records are entities */
    double foci[2 * (BOX_PCG_FOCI + 1)]; /**< Foci of the rings this frame, x and z */
    int32_t declared;          /**< box_pcg_area_t.declared the tiles were shown for */
    int32_t focus_count;       /**< Foci in foci */
} box_pcg_gpu_area_t;

/** Find how the records of the items of an area exist and what draws them without an entity,
 * again when its items changed or now and then, for prefabs whose meshes resolved later.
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

/** Check whether a record of a tile of an area is an entity: an entity item, a hybrid item near
 * a focus, a record promoted or declared by a script.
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

#endif
