/**
 * @file portal/portal.h
 * @brief The portal-room index, traversal and visibility block of box.portal, shared with box
 * modules.
 *
 * The index holds the spaces, portals and occluders of every scene in world space. A traversal
 * starts in the space of the eye and reaches the other spaces, and the outdoors (space 0), only
 * through open portals. The visibility block packs what it saw for the cull pass.
 */

#ifndef BOX_PORTAL_PRIVATE_H
#define BOX_PORTAL_PRIVATE_H

#include <box.h>
#include "../spatial/bvh.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Entries a traversal visits at most; a traversal that needs more is truncated */
#define BOX_PORTAL_ENTRIES_MAX (127)

/** Portals a traversal looks through in a row at most */
#define BOX_PORTAL_DEPTH_MAX (12)

/** Planes through the eye and the edges of a clipped portal an entry keeps at most */
#define BOX_PORTAL_HULL_PLANES_MAX (7)

/** Planes of an entry at most: its hull, the plane of its portal and two of the camera */
#define BOX_PORTAL_PLANES_MAX (BOX_PORTAL_HULL_PLANES_MAX + 3)

/** Corners of a portal clipped by the planes of an entry at most */
#define BOX_PORTAL_POLY_MAX (4 + BOX_PORTAL_PLANES_MAX)

/** Distance from the plane of a portal within which an eye inside its opening looks through it
 * with the frustum it has */
#define BOX_PORTAL_NEAR_PASS (0.35f)

/** Planes of an entry in a visibility block: its hull and the plane of its portal */
#define BOX_PORTAL_BLOCK_PLANES (8)

/** Entries of one space in a visibility block at most; a space seen through more is seen whole */
#define BOX_PORTAL_BLOCK_SPACE_ENTRIES (4)

/** vec4 of a visibility block at most, the size the cull pass binds */
#define BOX_PORTAL_BLOCK_MAX (2048)

/** Owner code (box_portal_owner_code) of what the outdoors owns */
#define BOX_PORTAL_OWNER_OUTDOORS (1u)

/** Factor of the second space in an owner code: a space index plus one below it, the second
 * space index plus one times it */
#define BOX_PORTAL_OWNER_SECOND (4096u)

/** A room of the index: its outline in world x and z and its height range.
 *
 * A space keeps its index, its slot, while other spaces come and go, so its owner code stays.
 * The slot of a space that is gone is a hole until another space takes it: entity 0, no
 * outline, no boxes, no portals and a scene no view has (BOX_PORTAL_HOLE_SCENE).
 */
typedef struct box_portal_space_t {
    ecs_entity_t entity;    /**< Entity with the VisSpace, 0 for the outdoors and holes */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    int32_t point_first;    /**< First corner of its outline in the points of the index */
    int32_t point_count;    /**< Corners of its outline */
    float y;                /**< Height of the floor */
    float top;              /**< Height of the ceiling */
    vec2 min;               /**< Smallest x and z of the outline */
    vec2 max;               /**< Largest x and z of the outline */
    int32_t link_first;     /**< First of its portals in the links of the index */
    int32_t link_count;     /**< Portals on its sides */
    int32_t box_first;      /**< First of its boxes in the boxes of the index */
    int32_t box_count;      /**< Boxes that cover its volume */
    bool exact;             /**< The boxes cover its volume and nothing else */
    int32_t mover;          /**< Slot of the mover that carries it in the movers of the index, -1
                             *   when it does not move */
    bool closed;            /**< It is not Loaded (SpaceStatus): its portals are shut */
} box_portal_space_t;

/** Scene of a hole in the spaces of the index, which no view or scene has */
#define BOX_PORTAL_HOLE_SCENE (EcsWildcard)

/** An axis aligned box of the volume of a space, as the cull pass tests it */
typedef struct box_portal_box_t {
    vec3 min;               /**< Smallest corner */
    vec3 max;               /**< Largest corner */
    int32_t space;          /**< Index of its space */
    bool exact;             /**< The boxes of its space cover the space and nothing else */
} box_portal_box_t;

/** The transform of a warp, from one end to the other: T = end_b * flip * inverse(end_a), where
 * flip turns half a turn about the up axis of the opening, so what passes the front of a comes
 * out of the front of b facing out of it. A point p goes to to + rotation * (p - from), in f64.
 */
typedef struct box_portal_warp_t {
    mat3 rotation;          /**< Turn from the axes of end a to those of end b */
    dvec3 from;             /**< World center of end a */
    dvec3 to;               /**< World center of end b */
} box_portal_warp_t;

/** An opening of the index: a rectangle in world space between two spaces */
typedef struct box_portal_portal_t {
    ecs_entity_t entity;    /**< Entity with the VisPortal */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    vec3 verts[4];          /**< Corners, in order around the rectangle */
    vec3 center;            /**< Center */
    vec3 normal;            /**< Unit normal, from the front space toward the back space */
    vec3 right;             /**< Unit direction of its width */
    vec3 up;                /**< Unit direction of its height */
    float d;                /**< Plane offset: normal . p + d is 0 on the plane */
    float width;            /**< Width */
    float height;           /**< Height */
    vec3 min;               /**< Smallest corner of the box around it */
    vec3 max;               /**< Largest corner of the box around it */
    int32_t front;          /**< Space behind the normal, 0 for the outdoors */
    int32_t back;           /**< Space the normal points into, 0 for the outdoors */
    float open;             /**< How far it is open, 0 shut to 1 open */
    PortalSlide slide;      /**< Way its cover slid when it is partly open */
    VisPortal source;       /**< Its component when the index was built or last updated */
    bool pass_through;      /**< It does not narrow the frustum */
    bool double_side;       /**< It leads both ways whichever side the eye is on */
    bool sky_only;          /**< It lets the sky through, not what stands outdoors */
    int32_t mover;          /**< Slot of the mover that carries it, -1 when it does not move */
    dvec3 origin;           /**< Center in f64 world space */
    int32_t link;           /**< Portal at the other end of its warp, -1 when it is no warp. A
                             *   warp's back is the front of its link, the space it leads to,
                             *   and no space lists it in the links */
    box_portal_warp_t warp; /**< From it to its link, when it is a warp */
} box_portal_portal_t;

/** A flat blocker of the index */
typedef struct box_portal_occluder_t {
    ecs_entity_t entity;    /**< Entity with the VisOccluder */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    int32_t space;          /**< Space that owns it (box_portal_space_owned), else the one that
                             *   holds its center, 0 for the outdoors */
    vec3 center;            /**< Center */
    vec3 normal;            /**< Unit normal */
    vec2 size;              /**< Width and height */
    bool auto_orient_y;     /**< It turns about y to face the eye */
    int32_t mover;          /**< Slot of the mover that carries it, -1 when it does not move */
} box_portal_occluder_t;

/** An entity with DynamicTransform that carries spaces, portals or occluders of the index.
 *
 * What it carries is kept as it was when the index was built, its rest, in the rest arrays of
 * the index; the arrays the traversal reads hold it placed where the mover is now.
 */
typedef struct box_portal_mover_t {
    ecs_entity_t entity;    /**< The mover */
    mat4 rest;              /**< Its world transform when the index was built */
    mat4 placed;            /**< Its world transform when what it carries was last placed */
    mat4 delta;             /**< From the rest to where it is: placed times inverse rest */
    mat4 inverse;           /**< From where it is to the rest: the inverse of delta */
    bool moved;             /**< It is away from its rest */
    bool level;             /**< delta keeps the axes of the world: boxes stay exact */
} box_portal_mover_t;

/** The spaces, portals and occluders of a world, in world space */
typedef struct box_portal_index_t {
    ecs_vec_t spaces;       /**< box_portal_space_t, the first is the outdoors */
    ecs_vec_t points;       /**< vec2, the outlines of the spaces */
    ecs_vec_t boxes;        /**< box_portal_box_t, the boxes of the spaces */
    ecs_vec_t portals;      /**< box_portal_portal_t */
    ecs_vec_t links;        /**< int32_t, the portals of each space */
    ecs_vec_t occluders;    /**< box_portal_occluder_t */
    ecs_vec_t movers;       /**< box_portal_mover_t, the movers that carry part of it */
    ecs_vec_t rest_spaces;  /**< box_portal_space_t, the spaces at the rest of their movers */
    ecs_vec_t rest_boxes;   /**< box_portal_box_t, the boxes at the rest of their movers */
    ecs_vec_t rest_portals; /**< box_portal_portal_t, the portals at the rest of their movers */
    ecs_vec_t rest_occluders; /**< box_portal_occluder_t, the occluders at the rest of their
                               *   movers */
    int32_t placements;     /**< Times a mover moved what it carries */
    ecs_map_t frames;       /**< Entities whose world transform placed a space, a portal or an
                             *   occluder; the index is rebuilt when one of them moves */
    ecs_map_t owners;       /**< Owner code (box_portal_owner_code) of each space and portal
                             *   entity, keyed by the entity */
    ecs_map_t slots;        /**< Slot of each space entity, kept across builds */
    ecs_vec_t free_slots;   /**< int32_t, slots of spaces that are gone */
    int32_t slot_count;     /**< Slots handed out, the outdoors included */
    box_bvh_t tree;         /**< Boxes (items) of the spaces no mover carries */
    ecs_vec_t carried;      /**< int32_t, spaces a mover carries, tested one by one */
    ecs_query_t *space_query;    /**< Entities with VisSpace */
    ecs_query_t *portal_query;   /**< Entities with VisPortal */
    ecs_query_t *occluder_query; /**< Entities with VisOccluder */
    ecs_map_t frozen;       /**< box_portal_frozen_t of the views that keep a frozen traversal,
                             *   keyed by the view entity */
    ecs_map_t seen;         /**< Space entities a view saw, or saw a portal into, since the
                             *   streams last looked; kept across builds */
    bool dirty;             /**< A component or a transform changed since it was built */
    int32_t builds;         /**< Times it was built */
} box_portal_index_t;

/** Singleton through which the functions below find the index of a world */
typedef struct PortalIndex {
    box_portal_index_t *index; /**< The index */
} PortalIndex;

extern ECS_COMPONENT_DECLARE(PortalIndex);

/** The eye and the frustum a traversal starts with */
typedef struct box_portal_camera_t {
    vec3 eye;               /**< World position of the eye */
    int32_t space;          /**< Space the eye is in, kept while it holds the eye; -1 to find
                             *   it from the eye */
    bool pinned;            /**< The eye is in space wherever it stands (PortalFeedEye) */
    vec4 planes[6];         /**< World space planes of the frustum, inside where non negative;
                             *   the last two bound the depth */
} box_portal_camera_t;

/** A space as seen through a chain of portals */
typedef struct box_portal_entry_t {
    int32_t space;          /**< Index of the space, 0 for the outdoors */
    int32_t parent;         /**< Entry it was reached from, -1 for the space of the eye */
    int32_t via;            /**< Portal it was reached through, -1 for the space of the eye */
    int32_t depth;          /**< Portals between the eye and the space */
    bool from_front;        /**< The portal was crossed from its front space */
    bool sky_only;          /**< Only the sky is seen in it: nothing is looked on through */
    bool whole;             /**< It has the frustum of the camera: the space of the eye and what
                             *   an opening the eye stands in leads to */
    bool standing;          /**< The eye stands in the opening of the portal it was reached
                             *   through; a pass_through entry is whole without it */
    int32_t plane_count;    /**< Planes */
    int32_t hull_count;     /**< The first of them go through the eye and the edges of the
                             *   clipped portal; the plane of the portal follows them */
    vec4 planes[BOX_PORTAL_PLANES_MAX]; /**< World space planes, inside where non negative */
} box_portal_entry_t;

/** What a traversal saw */
typedef struct box_portal_vis_t {
    ecs_entity_t scene;     /**< Scene that was traversed */
    int32_t root;           /**< Index of the space that holds the eye, 0 for the outdoors */
    ecs_vec_t entries;      /**< box_portal_entry_t, parents before their children */
    ecs_vec_t pending;      /**< box_portal_entry_t still to visit, empty after a traversal */
    int32_t tested;         /**< Portals it looked at */
    int32_t passed;         /**< Portals it looked through */
    int32_t closed;         /**< Portals that were closed */
    int32_t occluded;       /**< Portals an occluder hid */
    bool sky;               /**< The outdoors is seen */
    bool truncated;         /**< It ran out of entries: spaces it did not reach may be seen */
    ecs_vec_t wanted;       /**< int32_t, spaces that are not Loaded behind portals that face
                             *   the eye within the frustum, open or not */
} box_portal_vis_t;

/** Get the index of a world, built again when a component or a transform changed.
 *
 * @param world The world
 * @return The index, NULL when the world does not import box.portal
 */
const box_portal_index_t* box_portal_index(
    ecs_world_t *world);

/** Create the index of a world and the observers that mark it changed.
 *
 * @param world The world
 */
void box_portal_index_import(
    ecs_world_t *world);

/** Check whether a scene has spaces.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @return Whether a space of the index is in the scene
 */
bool box_portal_index_has(
    const box_portal_index_t *index,
    ecs_entity_t scene);

/** Find the space of a scene that holds a point.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Index of the space that holds it, the lowest when several do, 0 for the outdoors
 */
int32_t box_portal_index_space_at(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p);

/** Find the space of a scene that holds a point, keeping the space it was in.
 *
 * Spaces may share a position: then only the space it was in tells them apart. A space that is
 * not Loaded is never entered this way, as its portals are shut.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @param current Space it was in, -1 for none
 * @return current when it holds the point or the space that holds it is not Loaded, else as
 * box_portal_index_space_at
 */
int32_t box_portal_index_space_kept(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p,
    int32_t current);

/** Find the space an entity names.
 *
 * @param index The index
 * @param space Entity with the VisSpace, 0 for the outdoors
 * @return Index of the space, 0 for the outdoors, -1 when the index has no such space
 */
int32_t box_portal_index_space(
    const box_portal_index_t *index,
    ecs_entity_t space);

/** Portals a walk along a segment passes at most (box_portal_index_space_walk) */
#define BOX_PORTAL_WALK_MAX (8)

/** Walk a point along a segment from a space: it changes space at each open portal of its space
 * it passes from its side, nearest first, and is never looked up by position, so it stays in its
 * space where that shares a position with another.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param from Start of the segment, in world space
 * @param to End of the segment, in world space
 * @param current Space at from, -1 for none
 * @return Space at to, current when it passed no portal
 */
int32_t box_portal_index_space_walk(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current);

/** Follow a point that moved from one position to another into its space: it changes space
 * where the segment passes an open portal of its space from its side (box_portal_index_space_walk),
 * and stays in its space while that holds it, else it is looked up (a teleport).
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param from Where the point was, in world space
 * @param to Where it is now, in world space
 * @param current Space it was in at from
 * @return Space it is in at to
 */
int32_t box_portal_index_space_follow(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current);

/** Find the portal of an entity.
 *
 * @param index The index
 * @param portal Entity with the VisPortal
 * @return Index of the portal, -1 when the index has none for it
 */
int32_t box_portal_index_portal(
    const box_portal_index_t *index,
    ecs_entity_t portal);

/** How far open a portal counts as shut, so nothing is seen through it */
#define BOX_PORTAL_SHUT (0.02f)

/** Find the space that holds a point.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Entity of the space, 0 for the outdoors
 */
ecs_entity_t box_portal_space_at(
    ecs_world_t *world,
    ecs_entity_t scene,
    const float *p);

/** Set the eye and the frustum planes of a camera from its matrices.
 *
 * @param camera Receives the eye and the planes
 * @param view_proj World to clip space, with 0 <= z <= w
 * @param eye World position of the eye
 */
void box_portal_camera_init(
    box_portal_camera_t *camera,
    mat4 view_proj,
    const float *eye);

/** Clip a convex polygon by planes.
 *
 * @param poly Corners of the polygon, in order
 * @param count Corners
 * @param planes Planes, inside where non negative
 * @param plane_count Planes
 * @param out Receives the corners of what is inside every plane, BOX_PORTAL_POLY_MAX at most
 * @return Corners written, 0 when nothing is left
 */
int32_t box_portal_clip(
    const vec3 *poly,
    int32_t count,
    const vec4 *planes,
    int32_t plane_count,
    vec3 *out);

/** Write the planes through an eye and the edges of a convex polygon, which bound what the eye
 * sees through the polygon. With more edges than planes the shortest edges get none, which
 * only widens what is seen.
 *
 * @param eye The eye
 * @param poly Corners of the polygon, in order
 * @param count Corners
 * @param out Receives the planes, inside where non negative
 * @param max Planes to write at most
 * @return Planes written
 */
int32_t box_portal_hull_planes(
    const float *eye,
    const vec3 *poly,
    int32_t count,
    vec4 *out,
    int32_t max);

/** Check whether a box reaches inside every plane.
 *
 * @param min Smallest corner
 * @param max Largest corner
 * @param planes Planes, inside where non negative
 * @param count Planes
 * @return false when the box is outside one of the planes
 */
bool box_portal_box_inside(
    const float *min,
    const float *max,
    const vec4 *planes,
    int32_t count);

/** Check whether every corner of a box is inside every plane.
 *
 * @param min Smallest corner
 * @param max Largest corner
 * @param planes Planes, inside where non negative
 * @param count Planes
 * @return Whether the planes hold the whole box
 */
bool box_portal_box_contained(
    const float *min,
    const float *max,
    const vec4 *planes,
    int32_t count);

/** Start an empty traversal result.
 *
 * @param vis The result
 */
void box_portal_vis_init(
    box_portal_vis_t *vis);

/** Free a traversal result.
 *
 * @param vis The result
 */
void box_portal_vis_fini(
    box_portal_vis_t *vis);

/** Copy a traversal result: its entries and counts, with nothing pending.
 *
 * @param dst Receives the copy, started with box_portal_vis_init
 * @param src The result to copy
 */
void box_portal_vis_copy(
    box_portal_vis_t *dst,
    const box_portal_vis_t *src);

/** Walk the spaces a camera sees: the space that holds its eye, then every space behind an open
 * portal that is in the frustum of the entry it is looked at from, with the frustum the portal
 * leaves of it.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param camera The eye and its frustum
 * @param vis Receives the entries, cleared first
 */
void box_portal_traverse(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const box_portal_camera_t *camera,
    box_portal_vis_t *vis);

/** The traversal a view keeps while it is frozen, as it was when it froze */
typedef struct box_portal_frozen_t {
    box_portal_camera_t camera; /**< The camera it looked from */
    box_portal_vis_t vis;   /**< What it saw, the portals open or shut as they were */
    ecs_entity_t mover;     /**< Mover that carries the space it froze in, 0 for none */
    mat4 frame;             /**< World transform of the mover when it froze */
    int32_t spaces;         /**< Spaces of the index it indexes */
    int32_t portals;        /**< Portals of the index it indexes */
} box_portal_frozen_t;

/** Get the traversal a view keeps while it is frozen.
 *
 * @param index The index, which holds the frozen traversals
 * @param view The view
 * @return The traversal, NULL when the view keeps none or the index changed what it indexes
 */
const box_portal_frozen_t* box_portal_frozen(
    const box_portal_index_t *index,
    ecs_entity_t view);

/** Keep a traversal for a view that froze: open or shut portals no longer change it.
 *
 * @param index The index, which holds the frozen traversals
 * @param view The view
 * @param camera The camera it looked from
 * @param vis What it saw, copied
 */
void box_portal_freeze(
    const box_portal_index_t *index,
    ecs_entity_t view,
    const box_portal_camera_t *camera,
    const box_portal_vis_t *vis);

/** Get a frozen traversal where the space it froze in is now: its camera and its planes moved
 * with the mover that carries that space since it froze, the traversal as it was when the space
 * does not move.
 *
 * @param index The index
 * @param frozen The traversal
 * @param camera Receives its camera
 * @param out Receives its entries, started with box_portal_vis_init
 */
void box_portal_frozen_placed(
    const box_portal_index_t *index,
    const box_portal_frozen_t *frozen,
    box_portal_camera_t *camera,
    box_portal_vis_t *out);

/** Drop the traversal a view keeps, when it is no longer frozen.
 *
 * @param index The index, which holds the frozen traversals
 * @param view The view
 */
void box_portal_thaw(
    const box_portal_index_t *index,
    ecs_entity_t view);

/** Free the frozen traversals of an index.
 *
 * @param index The index
 */
void box_portal_freeze_fini(
    box_portal_index_t *index);

/** Write the corners of an occluder as an eye sees it and the box around them.
 *
 * @param o The occluder
 * @param eye The eye, which an occluder with auto_orient_y turns to
 * @param normal Receives the normal it has for the eye
 * @param verts Receives the four corners
 * @param min Receives the smallest corner of the box around them
 * @param max Receives the largest corner of the box around them
 */
void box_portal_occluder_corners(
    const box_portal_occluder_t *o,
    const float *eye,
    float *normal,
    vec3 *verts,
    float *min,
    float *max);

/** Pack what a traversal saw for the cull pass.
 *
 * The block is a run of vec4, laid out as block.c describes, with indices relative to its
 * first vec4. It is the same for every owner code of the index.
 *
 * @param index The index
 * @param vis The traversal
 * @param origin Origin the planes are made relative to, NULL for world space
 * @param out Receives the block (vec4), appended
 * @param max vec4 the block may take at most
 * @return Whether a block was written: false for a truncated traversal, a scene without spaces
 * or a block that does not fit, all of which have to draw every instance
 */
bool box_portal_block_pack(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const double *origin,
    ecs_vec_t *out,
    int32_t max);

/** Check whether a traversal sees a box of an owner, in the space of the block, exactly as the cull pass does
 * (portal_visible of cull.wgsl): it is seen when it is inside the planes of an entry of one of
 * the spaces of the owner code.
 *
 * @param block The block box_portal_block_pack wrote
 * @param owner Owner code of the box (box_portal_owner_code), 0 for a box every view sees
 * @param min Smallest corner of the box
 * @param max Largest corner of the box
 * @return Whether an entry sees the box
 */
bool box_portal_block_sees(
    const vec4 *block,
    uint32_t owner,
    const float *min,
    const float *max);

/** Register InSpace.
 *
 * @param world The world
 */
void box_portal_owners_import(
    ecs_world_t *world);

/** Find the owner of an entity: the target of the InSpace of the entity or of its nearest
 * ancestor that has one, or its nearest ancestor (or itself) with VisSpace or VisPortal when that
 * comes first.
 *
 * @param world The world
 * @param e The entity
 * @return The space or portal entity, 0 for an entity the outdoors owns
 */
ecs_entity_t box_portal_owner(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the owner code of an owner, which the cull pass and box_portal_block_sees take: the index
 * of its space plus one, or for a portal that of its front space plus that of its back space
 * times BOX_PORTAL_OWNER_SECOND.
 *
 * @param index The index
 * @param owner The owner (box_portal_owner), 0 for the outdoors
 * @return The code, BOX_PORTAL_OWNER_OUTDOORS for the outdoors, 0 for an owner the index does
 *         not hold, which every view sees
 */
uint32_t box_portal_owner_code(
    const box_portal_index_t *index,
    ecs_entity_t owner);

/** Check whether one of the spaces of an owner code is seen.
 *
 * @param owner The owner code
 * @param seen Whether each space of the index is seen, the outdoors first
 * @param count Spaces of the index
 * @return Whether a space of the code is seen, true for the code 0
 */
bool box_portal_owner_seen(
    uint32_t owner,
    const bool *seen,
    int32_t count);

/** Check whether an owner code belongs to a space: the space owns it, a portal of the space owns
 * it, or the index does not hold its owner (the code 0).
 *
 * @param owner The owner code
 * @param space Index of the space, 0 for the outdoors
 * @return Whether the space holds what the code owns
 */
bool box_portal_owner_admits(
    uint32_t owner,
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
int32_t box_portal_space_carried(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e);

/** Set the space a traversal starts from for the eye of a camera: the space the camera carries
 * (box_portal_space_carried), pinned for a PortalFeedEye, which holds it wherever its eye stands.
 *
 * @param world The world
 * @param index The index
 * @param e The camera, 0 for none
 * @param camera Receives the space and whether it is pinned
 */
void box_portal_camera_space(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    box_portal_camera_t *camera);

/** Find the space an entity belongs to by its owner (box_portal_owner): the space that owns it,
 * or for a portal owner the side of the portal a point is on.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param p A point of the entity, in world space, that picks the side of a portal owner
 * @return Index of the space, -1 when no space or portal of the index owns it, so its space is
 * found from its position
 */
int32_t box_portal_space_owned(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    const float *p);

/** Write the owner codes of the spaces and portals of a freshly built index.
 *
 * @param index The index
 */
void box_portal_owners_index(
    box_portal_index_t *index);

/** Find the mover that carries an entity: the entity or its nearest ancestor that owns
 * DynamicTransform (not through the DynamicTransformSpread its descendants inherit).
 *
 * @param world The world
 * @param e The entity
 * @return The mover, 0 when nothing carries it
 */
ecs_entity_t box_portal_mover_of(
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
int32_t box_portal_mover_slot(
    const ecs_world_t *world,
    box_portal_index_t *index,
    ecs_entity_t e);

/** Keep the rest of what the movers of a freshly built index carry: copy the spaces, boxes,
 * portals and occluders into the rest arrays.
 *
 * @param index The index
 */
void box_portal_movers_rest(
    box_portal_index_t *index);

/** Place what the movers of an index carry where the movers are now: the spaces' height range
 * and box, the boxes, the portals and the occluders of every mover that moved since it was
 * last placed.
 *
 * @param world The world
 * @param index The index
 */
void box_portal_movers_place(
    const ecs_world_t *world,
    box_portal_index_t *index);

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
bool box_portal_mover_to_rest(
    const box_portal_index_t *index,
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
void box_portal_mover_rows(
    const box_portal_index_t *index,
    int32_t slot,
    vec4 *out);

/** Bring a world box into the frame of world to rest rows: its center by the rows, its extent
 * by their absolute values, so the box holds the turned world box.
 *
 * @param rows The three rows (box_portal_mover_rows)
 * @param center Center of the world box
 * @param extent Half its size
 * @param out_center Receives the center in the frame
 * @param out_extent Receives half the size in the frame
 */
void box_portal_rows_box(
    const vec4 *rows,
    const float *center,
    const float *extent,
    vec3 out_center,
    vec3 out_extent);

/** Register the system that gives every PortalActor the space that holds it as its owner.
 *
 * @param world The world
 */
void box_portal_actors_import(
    ecs_world_t *world);

/** Register the system that tells sensors whether an actor is near.
 *
 * @param world The world
 */
void box_portal_sensors_import(
    ecs_world_t *world);

/** Register the system that loads and unloads the content of spaces with a SpaceSource, and
 * keeps the SpaceStatus of their portals.
 *
 * @param world The world
 */
void box_portal_streams_import(
    ecs_world_t *world);

/** Note the spaces a view saw and the ones it wants loaded (box_portal_vis_t.wanted), for the
 * streams of the next frame. Call for the traversals of views, not of lights or captures.
 *
 * @param index The index
 * @param vis What the view saw
 */
void box_portal_index_seen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis);

/** Make the transform of a warp from end a to end b, from their axes and f64 centers. This is
 * the one place T is made: crossing and the feed camera use it, and so can a traversal that
 * looks through warps.
 *
 * @param a The end things enter
 * @param b The end they come out of
 * @param out Receives the transform
 */
void box_portal_warp_make(
    const box_portal_portal_t *a,
    const box_portal_portal_t *b,
    box_portal_warp_t *out);

/** Take a world point through a warp, in f64.
 *
 * @param warp The transform
 * @param p The point
 * @param out Receives the point at the other end, may be p
 */
void box_portal_warp_point(
    const box_portal_warp_t *warp,
    const double *p,
    double *out);

/** Turn a direction or a velocity through a warp.
 *
 * @param warp The transform
 * @param v The vector
 * @param out Receives the turned vector, may be v
 */
void box_portal_warp_vector(
    const box_portal_warp_t *warp,
    const float *v,
    float *out);

/** Get the turn of a warp about the vertical axis, which it adds to the yaw of what crosses.
 *
 * @param warp The transform
 * @return Radians
 */
float box_portal_warp_yaw(
    const box_portal_warp_t *warp);

/** Make the transforms of the warps of an index again from where their ends are now: at a build
 * and after a mover moved an end.
 *
 * @param world The world
 * @param index The index
 */
void box_portal_index_warps(
    const ecs_world_t *world,
    box_portal_index_t *index);

/** Find the warp a point passed from the front within its opening, moving from one position to
 * another in a space.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param space Space the point is in
 * @param from Where it was, in world space
 * @param to Where it is now, in world space
 * @return Index of the warp, -1 when it passed none open
 */
int32_t box_portal_index_warp_crossed(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t space,
    const float *from,
    const float *to);

/** Take an entity through a warp: its Position, Rotation (yaw), Velocity and the velocity of its
 * controller go through the transform of the warp, and its InSpace becomes the space the warp
 * leads to.
 *
 * shortcut: Position and Velocity are taken as world values, right for entities whose parents
 * do not turn (scene roots); a tilted warp turns only the yaw of Rotation, as a walker has no roll.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param portal Index of the warp it passed
 * @param at Its world position, receives where it is now
 */
void box_portal_warp_body(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    int32_t portal,
    float *at);

/** Find the first view that clears, in render order, of a surface without a texture: what the
 * window shows, not what a screen in the world shows.
 *
 * @param world The world
 * @return The view entity, 0 when there is none
 */
ecs_entity_t box_portal_window_view(
    ecs_world_t *world);

/** A camera whose (InSpace, space) is its space wherever its eye stands: the camera of a warp
 * feed, which stands behind the far end, outside the space it looks into */
extern ECS_TAG_DECLARE(PortalFeedEye);

/** Register the system that gives each end of a warp its feed, once a window view exists.
 *
 * A screen on the portal (warp_screen) shows, with MappingScreen, the texture of a Surface
 * (warp_feed) whose camera stands where the warp takes the camera of the window view, in the
 * space the warp leads to. The feed renders while its screen is seen and the warp is open.
 *
 * @param world The world
 */
void box_portal_feeds_import(
    ecs_world_t *world);

/** Register the system that gives each space without an outline the outline of its floor.
 *
 * @param world The world
 */
void box_portal_shapes_import(
    ecs_world_t *world);

/** Register the portal command that prints the portal options and the traversal of a view, and
 * its subcommands portal.cull, freeze, lines, spaces, occluders, tree and status.
 *
 * @param world The world
 */
void box_portal_commands_init(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#endif
