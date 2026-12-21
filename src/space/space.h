/**
 * @file space/space.h
 * @brief Index of the spaces of a world: their outlines, slots, owner codes and movers.
 */

#ifndef BOX_SPACE_PRIVATE_H
#define BOX_SPACE_PRIVATE_H

#include <box.h>
#include "../spatial/bvh.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Owner code (box_space_owner_code) of what the outdoors owns */
#define BOX_SPACE_OWNER_OUTDOORS (1u)

/** Factor of the second space in an owner code: a space index plus one below it, the second
 * space index plus one times it */
#define BOX_SPACE_OWNER_SECOND (4096u)

/** A room of the index: its outline in world x and z and its height range.
 *
 * A space keeps its index, its slot, while other spaces come and go, so its owner code stays.
 * The slot of a space that is gone is a hole until another space takes it: entity 0, no
 * outline, no boxes, no portals and a scene no view has (BOX_SPACE_HOLE_SCENE).
 */
typedef struct box_space_t {
    ecs_entity_t entity;    /**< Entity with the VisSpace, 0 for the outdoors and holes */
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
    bool closed;            /**< It is not Loaded (SpaceStatus): its portals are shut */
    bool apart;             /**< VisSpace.apart: the point lookup skips it, and an actor in it
                             *   stays in it wherever it stands */
} box_space_t;

/** Scene of a hole in the spaces of the index, which no view or scene has */
#define BOX_SPACE_HOLE_SCENE (EcsWildcard)

/** An axis aligned box of the volume of a space, as the cull pass tests it */
typedef struct box_space_box_t {
    vec3 min;               /**< Smallest corner */
    vec3 max;               /**< Largest corner */
    int32_t space;          /**< Index of its space */
    bool exact;             /**< The boxes of its space cover the space and nothing else */
} box_space_box_t;

/** An entity with DynamicTransform that carries spaces of the index, or what
 * other indexes place on it, such as portals and occluders.
 *
 * What it carries is kept as it was when the index was built, its rest, in the rest arrays of
 * the index; the arrays the traversal reads hold it placed where the mover is now.
 */
typedef struct box_space_mover_t {
    ecs_entity_t entity;    /**< The mover */
    mat4 rest;              /**< Its world transform when the index was built */
    mat4 placed;            /**< Its world transform when what it carries was last placed */
    mat4 delta;             /**< From the rest to where it is: placed times inverse rest */
    mat4 inverse;           /**< From where it is to the rest: the inverse of delta */
    bool moved;             /**< It is away from its rest */
    bool level;             /**< delta keeps the axes of the world: boxes stay exact */
} box_space_mover_t;

/** The spaces of a world, in world space, and the movers that carry them */
typedef struct box_space_index_t {
    ecs_vec_t spaces;       /**< box_space_t, the first is the outdoors */
    ecs_vec_t points;       /**< vec2, the outlines of the spaces */
    ecs_vec_t boxes;        /**< box_space_box_t, the boxes of the spaces */
    ecs_vec_t movers;       /**< box_space_mover_t, the movers that carry spaces or what other
                             *   indexes place on them (box_space_mover_slot) */
    ecs_vec_t rest_spaces;  /**< box_space_t, the spaces at the rest of their movers */
    ecs_vec_t rest_boxes;   /**< box_space_box_t, the boxes at the rest of their movers */
    int32_t placements;     /**< Times a mover moved what it carries */
    ecs_map_t frames;       /**< Entities whose world transform placed a space; the index is
                             *   rebuilt when one of them moves */
    ecs_map_t owners;       /**< Owner code (box_space_owner_code) of each owner entity, keyed
                             *   by the entity */
    ecs_map_t slots;        /**< Slot of each space entity, kept across builds */
    ecs_vec_t free_slots;   /**< int32_t, slots of spaces that are gone */
    int32_t slot_count;     /**< Slots handed out, the outdoors included */
    box_bvh_t tree;         /**< Boxes (items) of the spaces no mover carries */
    ecs_vec_t carried;      /**< int32_t, spaces a mover carries, tested one by one */
    ecs_query_t *space_query; /**< Entities with VisSpace */
    int32_t statuses;       /**< Times a space turned Loaded or stopped being Loaded */
    bool dirty;             /**< A component or a transform changed since it was built */
    int32_t builds;         /**< Times it was built */
} box_space_index_t;

/** Singleton through which the functions below find the space index of a world */
typedef struct SpaceIndex {
    box_space_index_t *index; /**< The index */
} SpaceIndex;

extern ECS_COMPONENT_DECLARE(SpaceIndex);

/** Get the space index of a world, built again when a space or a transform changed, with what
 * its movers carry placed where they are now.
 *
 * @param world The world
 * @return The index, NULL when the world does not import box.space
 */
box_space_index_t* box_space_index(
    ecs_world_t *world);

/** Create the space index of a world and the observers that mark it changed.
 *
 * @param world The world
 */
void box_space_index_import(
    ecs_world_t *world);

/** Get the scene of an entity.
 *
 * @param world The world
 * @param e The entity
 * @return The scene, 0 for the default scene
 */
ecs_entity_t box_space_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the world transform of the frame of an entity: that of the entity or of its nearest
 * ancestor with one, which is added to frames so that its move marks the index changed.
 *
 * @param world The world
 * @param frames Map of the frames of an index
 * @param e The entity
 * @param out Receives the transform, the identity when nothing has one
 */
void box_space_frame(
    const ecs_world_t *world,
    ecs_map_t *frames,
    ecs_entity_t e,
    mat4 out);

/** Get the owner code of an opening between two spaces: front plus one, plus back plus one
 * times BOX_SPACE_OWNER_SECOND.
 *
 * @param front Index of one space
 * @param back Index of the other space
 * @return The code, 0 when a slot is too high for a code
 */
uint32_t box_space_pair_code(
    int32_t front,
    int32_t back);

/** Write the owner codes of the spaces of the index again, dropping every other owner unless
 * told to keep them; the index of whatever else owns entities (such as portals) then adds them
 * again with box_space_owner_set.
 *
 * A space build keeps the others, so that an owner such as an opening keeps its code until its
 * own index is built again: slots stay, so its code mostly stays right meanwhile.
 *
 * @param index The index
 * @param keep_others Whether owners that are not spaces keep their codes
 */
void box_space_owners_index(
    box_space_index_t *index,
    bool keep_others);

/** Give an owner entity that is not a space its owner code, unless it has one.
 *
 * @param index The index
 * @param owner The owner entity
 * @param code Its code, 0 for none
 */
void box_space_owner_set(
    box_space_index_t *index,
    ecs_entity_t owner,
    uint32_t code);

/** Keep the rest of the spaces and boxes of a freshly built index.
 *
 * @param index The index
 */
void box_space_movers_rest(
    box_space_index_t *index);

/** Place the spaces' height range and box and the boxes of every mover that moved since it was
 * last placed, and count a placement when one did.
 *
 * @param world The world
 * @param index The index
 */
void box_space_movers_place(
    const ecs_world_t *world,
    box_space_index_t *index);

/** Check whether a scene has spaces.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @return Whether a space of the index is in the scene
 */
bool box_space_index_has(
    const box_space_index_t *index,
    ecs_entity_t scene);

/** Find the space of a scene that holds a point.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Index of the space that holds it, the lowest when several do, 0 for the outdoors;
 *   never an apart space (VisSpace.apart)
 */
int32_t box_space_index_at(
    const box_space_index_t *index,
    ecs_entity_t scene,
    const float *p);

/** Find the space of a scene that holds a point, keeping the space it was in.
 *
 * Spaces may share a position: then only the space it was in tells them apart. A space that is
 * not Loaded is never entered this way, as its portals are shut.
 * An apart space is never left this way.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @param current Space it was in, -1 for none
 * @return current when it holds the point, is apart or the space that holds it is not Loaded,
 *   else as box_space_index_at
 */
int32_t box_space_index_kept(
    const box_space_index_t *index,
    ecs_entity_t scene,
    const float *p,
    int32_t current);

/** Find the space an entity names.
 *
 * @param index The index
 * @param space Entity with the VisSpace, 0 for the outdoors
 * @return Index of the space, 0 for the outdoors, -1 when the index has no such space
 */
int32_t box_space_index_of(
    const box_space_index_t *index,
    ecs_entity_t space);

/** Find the owner of an entity: the target of the InSpace of the entity or of its nearest
 * ancestor that has one, or its nearest ancestor (or itself) with SpaceOwner (every VisSpace,
 * and VisPortal) when that comes first.
 *
 * @param world The world
 * @param e The entity
 * @return The space or portal entity, 0 for an entity the outdoors owns
 */
ecs_entity_t box_space_owner(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the owner code of an owner, which the cull pass and box_portal_block_sees take: the index
 * of its space plus one, or for a portal that of its front space plus that of its back space
 * times BOX_SPACE_OWNER_SECOND.
 *
 * @param index The index
 * @param owner The owner (box_space_owner), 0 for the outdoors
 * @return The code, BOX_SPACE_OWNER_OUTDOORS for the outdoors, 0 for an owner the index does
 *         not hold, which every view sees
 */
uint32_t box_space_owner_code(
    const box_space_index_t *index,
    ecs_entity_t owner);

/** Check whether an owner code belongs to a space: the space owns it, a portal of the space owns
 * it, or the index does not hold its owner (the code 0).
 *
 * @param owner The owner code
 * @param space Index of the space, 0 for the outdoors
 * @return Whether the space holds what the code owns
 */
bool box_space_owner_admits(
    uint32_t owner,
    int32_t space);

/** Check whether a space owns an entity (box_space_admits, with the index at hand).
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param space Index of the space, 0 for the outdoors
 * @return Whether the space, or an opening of it, owns the entity, or the index does not know
 * its owner
 */
bool box_space_entity_admits(
    const ecs_world_t *world,
    const box_space_index_t *index,
    ecs_entity_t e,
    int32_t space);

/** Find the space an entity carries: the target of its own InSpace, which an actor keeps as it
 * passes portals (PortalActor) and which tells spaces that share a position apart. An actor
 * without one is outdoors.
 *
 * @param world The world
 * @param index The index
 * @param e The entity, 0 for none
 * @return Index of the space, -1 when it is no actor and has no InSpace of a space of the index
 */
int32_t box_space_carried(
    const ecs_world_t *world,
    const box_space_index_t *index,
    ecs_entity_t e);

/** Find the mover that carries an entity: the entity or its nearest ancestor that owns
 * DynamicTransform (not through the DynamicTransformSpread its descendants inherit).
 *
 * @param world The world
 * @param e The entity
 * @return The mover, 0 when nothing carries it
 */
ecs_entity_t box_space_mover_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the slot of the mover that carries an entity in the movers of an index, adding the mover
 * at its current transform when it is not there yet.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @return The slot, -1 when nothing carries the entity
 */
int32_t box_space_mover_slot(
    const ecs_world_t *world,
    box_space_index_t *index,
    ecs_entity_t e);

/** Bring a world point into the rest of the mover of a space: the point itself for a space
 * whose mover is at its rest or that does not move.
 *
 * @param index The index
 * @param space Index of the space
 * @param p The point, in world space
 * @param out Receives the point at the rest of the space
 * @return Whether the mover is away from its rest: the space is then tested at its rest, in
 *         the rest spaces of the index
 */
bool box_space_mover_to_rest(
    const box_space_index_t *index,
    int32_t space,
    const float *p,
    vec3 out);

/** Write the rows of the world to rest matrix of a mover, which the blocks carry so that the
 * GPU tests world points and boxes against the boxes of its spaces at their rest.
 *
 * @param index The index
 * @param slot Slot of the mover in the movers of the index
 * @param out Receives the first three rows, the last is 0, 0, 0, 1
 */
void box_space_mover_rows(
    const box_space_index_t *index,
    int32_t slot,
    vec4 *out);

/** Bring a world box into the frame of world to rest rows: its center by the rows, its extent
 * by their absolute values, so the box holds the turned world box.
 *
 * @param rows The three rows (box_space_mover_rows)
 * @param center Center of the world box
 * @param extent Half its size
 * @param out_center Receives the center in the frame
 * @param out_extent Receives half the size in the frame
 */
void box_space_rows_box(
    const vec4 *rows,
    const float *center,
    const float *extent,
    vec3 out_center,
    vec3 out_extent);

#ifdef __cplusplus
}
#endif

#endif
