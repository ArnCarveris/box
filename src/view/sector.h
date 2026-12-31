/**
 * @file view/sector.h
 * @brief Index of the sectors of a world: their outlines, slots, owner codes and movers.
 */

#ifndef BOX_SECTOR_PRIVATE_H
#define BOX_SECTOR_PRIVATE_H

#include <box.h>
#include "../spatial/bvh.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Owner code (box_sector_owner_code) of what the outdoors owns */
#define BOX_SECTOR_OWNER_OUTDOORS (1u)

/** Factor of the second sector in an owner code: a sector index plus one below it, the second
 * sector index plus one times it */
#define BOX_SECTOR_OWNER_SECOND (4096u)

/** Bit of the owner code of a draw whose instances a PortalActor carries: each fragment is lit as
 * in the sector it is in, as the body may be in a doorway (sector_fragment_owned, sectors.wgsl) */
#define BOX_SECTOR_OWNER_ACTOR (1u << 30)

/** A room of the index: its outline in world x and z and its height range.
 *
 * A sector keeps its index, its slot, while other sectors come and go, so its owner code stays.
 * The slot of a sector that is gone is a hole until another sector takes it: entity 0, no
 * outline, no boxes, no portals and a scene no view has (BOX_SECTOR_HOLE_SCENE).
 */
typedef struct box_sector_t {
    ecs_entity_t entity;    /**< Entity with the Sector, 0 for the outdoors and holes */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    int32_t point_first;    /**< First corner of its outline in the points of the index */
    int32_t point_count;    /**< Corners of its outline */
    float y;                /**< Height of the floor */
    float top;              /**< Height of the ceiling */
    vec2 min;               /**< Smallest x and z of the outline */
    vec2 max;               /**< Largest x and z of the outline */
    int32_t box_first;      /**< First of its boxes in the boxes of the index */
    int32_t box_count;      /**< Boxes that cover its volume */
    bool exact;             /**< The boxes cover its volume and nothing else */
    int32_t mover;          /**< Slot of the mover that carries it in the movers of the index, -1
                             *   when it does not move */
    bool closed;            /**< It is not Loaded (StreamingStatus): its portals are shut */
    bool apart;             /**< SectorApart: the point lookup skips it, and an actor in it
                             *   stays in it wherever it stands */
} box_sector_t;

/** Scene of a hole in the sectors of the index, which no view or scene has */
#define BOX_SECTOR_HOLE_SCENE (EcsWildcard)

/** An axis aligned box of the volume of a sector, as the cull pass tests it */
typedef struct box_sector_box_t {
    vec3 min;               /**< Smallest corner */
    vec3 max;               /**< Largest corner */
    int32_t sector;         /**< Index of its sector */
    bool exact;             /**< The boxes of its sector cover the sector and nothing else */
} box_sector_box_t;

/** An entity with DynamicTransform that carries sectors of the index, or what
 * other indexes place on it, such as portals and occluders.
 *
 * What it carries is kept at its rest, where the mover stood when the index was built but not
 * turned, in the rest arrays of the index; the arrays the traversal reads hold it placed where
 * the mover is now.
 */
typedef struct box_sector_mover_t {
    ecs_entity_t entity;    /**< The mover */
    mat4 rest;              /**< Its world transform when the index was built, without its
                             *   rotation */
    mat4 placed;            /**< Its world transform when what it carries was last placed */
    mat4 delta;             /**< From the rest to where it is: placed times inverse rest */
    mat4 inverse;           /**< From where it is to the rest: the inverse of delta */
    bool moved;             /**< It is away from its rest */
    bool level;             /**< delta keeps the axes of the world: boxes stay exact */
    bool unplaced;          /**< It had no computed world transform when the index was built */
} box_sector_mover_t;

/** The sectors of a world, in world space, and the movers that carry them */
typedef struct box_sector_index_t {
    ecs_vec_t sectors;      /**< box_sector_t, the first is the outdoors */
    ecs_vec_t points;       /**< vec2, the outlines of the sectors */
    ecs_vec_t boxes;        /**< box_sector_box_t, the boxes of the sectors */
    ecs_vec_t movers;       /**< box_sector_mover_t, the movers that carry sectors or what other
                             *   indexes place on them (box_sector_mover_slot) */
    ecs_vec_t rest_sectors; /**< box_sector_t, the sectors at the rest of their movers */
    ecs_vec_t rest_boxes;   /**< box_sector_box_t, the boxes at the rest of their movers */
    int32_t placements;     /**< Times a mover moved what it carries */
    ecs_map_t frames;       /**< Entities whose world transform placed a sector; the index is
                             *   rebuilt when one of them moves */
    ecs_map_t owners;       /**< Owner code (box_sector_owner_code) of each owner entity, keyed
                             *   by the entity */
    ecs_map_t slots;        /**< Slot of each sector entity, kept across builds */
    ecs_vec_t free_slots;   /**< int32_t, slots of sectors that are gone */
    int32_t slot_count;     /**< Slots handed out, the outdoors included */
    box_bvh_t tree;         /**< Boxes (items) of the sectors no mover carries */
    ecs_vec_t carried;      /**< int32_t, sectors a mover carries, tested one by one */
    ecs_query_t *sector_query; /**< Entities with Sector */
    int32_t statuses;       /**< Times a sector turned Loaded or stopped being Loaded */
    bool dirty;             /**< A component or a transform changed since it was built */
    int32_t builds;         /**< Times it was built */
} box_sector_index_t;

/** Singleton through which the functions below find the sector index of a world */
typedef struct SectorIndex {
    box_sector_index_t *index; /**< The index */
} SectorIndex;

extern ECS_COMPONENT_DECLARE(SectorIndex);

/** Get the sector index of a world, built again when a sector or a transform changed, with what
 * its movers carry placed where they are now.
 *
 * @param world The world
 * @return The index, NULL when the world does not import box.view
 */
box_sector_index_t* box_sector_index(
    ecs_world_t *world);

/** Register Scene, TerrainShaderFeatures and the cached query that knows the scene of every
 * entity in a scene.
 *
 * @param world The world
 */
void box_view_scenes_init(
    ecs_world_t *world);

/** Register the components of sectors and create the sector index.
 *
 * @param world The world

 */
void box_view_sectors_init(
    ecs_world_t *world);

/** Create the sector index of a world and the observers that mark it changed.
 *
 * @param world The world
 */
void box_sector_index_import(
    ecs_world_t *world);

/** Give every sector a StreamingStatus and close the sectors that are not Loaded. box.portal calls
 * it once it imported box.streaming, whose system has to run after the portal sensors.
 *
 * @param world The world
 */
void box_sector_index_streaming_import(
    ecs_world_t *world);

/** Get the world transform of the frame of an entity: that of the entity or of its nearest
 * ancestor with one, which is added to frames so that its move marks the index changed.
 *
 * @param world The world
 * @param frames Map of the frames of an index
 * @param e The entity
 * @param out Receives the transform, the identity when nothing has one
 */
void box_sector_frame(
    const ecs_world_t *world,
    ecs_map_t *frames,
    ecs_entity_t e,
    mat4 out);

/** Get the owner code of an opening between two sectors: front plus one, plus back plus one
 * times BOX_SECTOR_OWNER_SECOND.
 *
 * @param front Index of one sector
 * @param back Index of the other sector
 * @return The code, 0 when a slot is too high for a code
 */
uint32_t box_sector_pair_code(
    int32_t front,
    int32_t back);

/** Write the owner codes of the sectors of the index again, dropping every other owner unless
 * told to keep them; the index of whatever else owns entities (such as portals) then adds them
 * again with box_sector_owner_set.
 *
 * A sector build keeps the others, so that an owner such as an opening keeps its code until its
 * own index is built again: slots stay, so its code mostly stays right meanwhile.
 *
 * @param index The index
 * @param keep_others Whether owners that are not sectors keep their codes
 */
void box_sector_owners_index(
    box_sector_index_t *index,
    bool keep_others);

/** Give an owner entity that is not a sector its owner code, unless it has one.
 *
 * @param index The index
 * @param owner The owner entity
 * @param code Its code, 0 for none
 */
void box_sector_owner_set(
    box_sector_index_t *index,
    ecs_entity_t owner,
    uint32_t code);

/** Keep the rest of the sectors and boxes of a freshly built index, built at the rest of their
 * movers, and place them where the movers are.
 *
 * @param index The index
 */
void box_sector_movers_rest(
    box_sector_index_t *index);

/** Place the sectors' height range and box and the boxes of every mover that moved since it was
 * last placed, and count a placement when one did. Marks the index changed when a mover it was built
 * without a transform for has one now.
 *
 * @param world The world
 * @param index The index
 */
void box_sector_movers_place(
    const ecs_world_t *world,
    box_sector_index_t *index);

/** Check whether a scene has sectors.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @return Whether a sector of the index is in the scene
 */
bool box_sector_index_has(
    const box_sector_index_t *index,
    ecs_entity_t scene);

/** Find the sector of a scene that holds a point.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Index of the sector that holds it, the lowest when several do, 0 for the outdoors;
 *   never an apart sector (SectorApart)
 */
int32_t box_sector_index_at(
    const box_sector_index_t *index,
    ecs_entity_t scene,
    const float *p);

/** Find the sector of a scene that holds a point, keeping the sector it was in.
 *
 * Sectors may share a position: then only the sector it was in tells them apart. A sector that is
 * not Loaded is never entered this way, as its portals are shut.
 * An apart sector is never left this way.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @param current Sector it was in, -1 for none
 * @return current when it holds the point, is apart or the sector that holds it is not Loaded,
 *   else as box_sector_index_at
 */
int32_t box_sector_index_kept(
    const box_sector_index_t *index,
    ecs_entity_t scene,
    const float *p,
    int32_t current);

/** Find the sector an entity names.
 *
 * @param index The index
 * @param sector Entity with the Sector, 0 for the outdoors
 * @return Index of the sector, 0 for the outdoors, -1 when the index has no such sector
 */
int32_t box_sector_index_of(
    const box_sector_index_t *index,
    ecs_entity_t sector);

/** Find the owner of an entity: the target of the InSector of the entity or of its nearest
 * ancestor that has one, or its nearest ancestor (or itself) with SectorOwner (every Sector,
 * and Portal) when that comes first.
 *
 * @param world The world
 * @param e The entity
 * @return The sector or portal entity, 0 for an entity the outdoors owns
 */
ecs_entity_t box_sector_owner(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Find the place whose sun and sky an entity is part of: the apart sector (SectorApart) that owns
 * it, else its scene. What a place owns of them counts only there, and stands in for that of the
 * scene.
 *
 * @param world The world
 * @param e The entity
 * @param scene The scene of the entity, 0 for the default scene
 * @return The apart sector, or the scene
 */
ecs_entity_t box_sector_place(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t scene);

/** Get the owner code of an owner, which the cull pass and box_portal_block_sees take: the index
 * of its sector plus one, or for a portal that of its front sector plus that of its back sector
 * times BOX_SECTOR_OWNER_SECOND.
 *
 * @param index The index
 * @param owner The owner (box_sector_owner), 0 for the outdoors
 * @return The code, BOX_SECTOR_OWNER_OUTDOORS for the outdoors, 0 for an owner the index does
 *         not hold, which every view sees
 */
uint32_t box_sector_owner_code(
    const box_sector_index_t *index,
    ecs_entity_t owner);

/** Check whether an owner code belongs to a sector: the sector owns it, a portal of the sector owns
 * it, or the index does not hold its owner (the code 0).
 *
 * @param owner The owner code
 * @param sector Index of the sector, 0 for the outdoors
 * @return Whether the sector holds what the code owns
 */
bool box_sector_owner_admits(
    uint32_t owner,
    int32_t sector);

/** Check whether a sector owns an entity (box_view_sector_admits, with the index at hand).
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param sector Index of the sector, 0 for the outdoors
 * @return Whether the sector, or an opening of it, owns the entity, or the index does not know
 * its owner
 */
bool box_sector_entity_admits(
    const ecs_world_t *world,
    const box_sector_index_t *index,
    ecs_entity_t e,
    int32_t sector);

/** The sector something works in, which it finds only what belongs to: the sector option of the
 * queries of the spatial index. Zero for no sector, which finds everything. */
typedef struct box_sector_scope_t {
    const box_sector_index_t *index; /**< The index, NULL for no sector */
    int32_t sector;                  /**< Index of the sector, 0 for the outdoors */
} box_sector_scope_t;

/** Check whether a scope holds an entity (box_sector_entity_admits).
 *
 * @param world The world
 * @param scope The scope
 * @param e The entity
 * @return Whether it does, true for the scope of no sector
 */
bool box_sector_scope_admits(
    const ecs_world_t *world,
    const box_sector_scope_t *scope,
    ecs_entity_t e);

/** Find the sector an entity carries: the target of its own InSector, which an actor keeps as it
 * passes portals (PortalActor) and which tells sectors that share a position apart. An actor
 * without one is outdoors.
 *
 * @param world The world
 * @param index The index
 * @param e The entity, 0 for none
 * @return Index of the sector, -1 when it is no actor and has no InSector of a sector of the index
 */
int32_t box_sector_carried(
    const ecs_world_t *world,
    const box_sector_index_t *index,
    ecs_entity_t e);

/** Find the mover that carries an entity: the entity or its nearest ancestor that owns
 * DynamicTransform (not through the DynamicTransformSpread its descendants inherit).
 *
 * @param world The world
 * @param e The entity
 * @return The mover, 0 when nothing carries it
 */
ecs_entity_t box_sector_mover_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the slot of the mover that carries an entity in the movers of an index, adding the mover
 * at its current transform when it is not there yet: at the identity while that is all zero, as it
 * is until the transforms of movers are computed the first time.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @return The slot, -1 when nothing carries the entity
 */
int32_t box_sector_mover_slot(
    const ecs_world_t *world,
    box_sector_index_t *index,
    ecs_entity_t e);

/** Bring the frame of an entity from where its mover is into the rest of the mover.
 *
 * @param index The index
 * @param slot Slot of the mover (box_sector_mover_slot), -1 to leave the frame as it is
 * @param frame The world transform of the entity, receives it at the rest
 */
void box_sector_mover_frame(
    const box_sector_index_t *index,
    int32_t slot,
    mat4 frame);

/** Bring a world point into the rest of the mover of a sector: the point itself for a sector
 * whose mover is at its rest or that does not move.
 *
 * @param index The index
 * @param sector Index of the sector
 * @param p The point, in world space
 * @param out Receives the point at the rest of the sector
 * @return Whether the mover is away from its rest: the sector is then tested at its rest, in
 *         the rest sectors of the index
 */
bool box_sector_mover_to_rest(
    const box_sector_index_t *index,
    int32_t sector,
    const float *p,
    vec3 out);

/** Write the rows of the world to rest matrix of a mover, which the blocks carry so that the
 * GPU tests world points and boxes against the boxes of its sectors at their rest.
 *
 * @param index The index
 * @param slot Slot of the mover in the movers of the index
 * @param out Receives the first three rows, the last is 0, 0, 0, 1
 */
void box_sector_mover_rows(
    const box_sector_index_t *index,
    int32_t slot,
    vec4 *out);

/** Bring a world box into the frame of world to rest rows: its center by the rows, its extent
 * by their absolute values, so the box holds the turned world box.
 *
 * @param rows The three rows (box_sector_mover_rows)
 * @param center Center of the world box
 * @param extent Half its size
 * @param out_center Receives the center in the frame
 * @param out_extent Receives half the size in the frame
 */
void box_sector_rows_box(
    const vec4 *rows,
    const float *center,
    const float *extent,
    vec3 out_center,
    vec3 out_extent);

#ifdef __cplusplus
}
#endif

#endif
