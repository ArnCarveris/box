/**
 * @file portal/portal.h
 * @brief The portal-room index, traversal and visibility block of box.portal, shared with box
 * modules.
 *
 * The index holds the sectors, portals and occluders of every scene in world space. A traversal
 * starts in the sector of the eye and reaches the other sectors, and the outdoors (sector 0), only
 * through open portals. The visibility block packs what it saw for the cull pass.
 */

#ifndef BOX_PORTAL_PRIVATE_H
#define BOX_PORTAL_PRIVATE_H

#include <box.h>
#include "../view/sector.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Entries a traversal visits at most; a traversal that needs more is truncated */
#define BOX_PORTAL_ENTRIES_MAX (127)

/** Portals a traversal looks through in a row at most */
#define BOX_PORTAL_DEPTH_MAX (12)

/** Warps an eye looks through in a row at most, each with a traversal of its own */
#define BOX_PORTAL_WARPS_MAX (2)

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

/** Entries of one sector in a visibility block at most; a sector seen through more is seen whole */
#define BOX_PORTAL_BLOCK_SECTOR_ENTRIES (4)

/** vec4 of a visibility block at most, the size the cull pass binds */
#define BOX_PORTAL_BLOCK_MAX (2048)

/** The transform of a warp, from one end to the other: T = end_b * flip * inverse(end_a), where
 * flip turns half a turn about the up axis of the opening, so what passes the front of a comes
 * out of the front of b facing out of it. A point p goes to to + rotation * (p - from), in f64.
 */
typedef struct box_portal_warp_t {
    mat3 rotation;          /**< Turn from the axes of end a to those of end b */
    dvec3 from;             /**< World center of end a */
    dvec3 to;               /**< World center of end b */
} box_portal_warp_t;

/** An opening of the index: a rectangle in world space between two sectors */
typedef struct box_portal_portal_t {
    ecs_entity_t entity;    /**< Entity with the Portal */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    vec3 verts[4];          /**< Corners, in order around the rectangle */
    vec3 center;            /**< Center */
    vec3 normal;            /**< Unit normal, from the front sector toward the back sector */
    vec3 right;             /**< Unit direction of its width */
    vec3 up;                /**< Unit direction of its height */
    float d;                /**< Plane offset: normal . p + d is 0 on the plane */
    float width;            /**< Width */
    float height;           /**< Height */
    vec3 min;               /**< Smallest corner of the box around it */
    vec3 max;               /**< Largest corner of the box around it */
    int32_t front;          /**< Sector behind the normal, 0 for the outdoors */
    int32_t back;           /**< Sector the normal points into, 0 for the outdoors */
    float open;             /**< How far it is open, 0 shut to 1 open */
    PortalSlide slide;      /**< Way its cover slid when it is partly open */
    AreaRect rect;          /**< Its rectangle when the index was built */
    PortalSides sides;      /**< Its sides when the index was built */
    ecs_entity_t other;     /**< Its PortalLink when the index was built */
    float cover;            /**< PortalCover.open, before a side that is not Loaded shuts it */
    float sound;            /**< PortalCover.sound */
    bool glazed;            /**< It has PortalGlass, which is shut for sound */
    bool pass_through;      /**< It does not narrow the frustum */
    bool sky_only;          /**< It lets the sky through, not what stands outdoors */
    int32_t mover;          /**< Slot of the mover that carries it, -1 when it does not move */
    dvec3 origin;           /**< Center in f64 world space */
    int32_t link;           /**< Portal at the other end of its warp, -1 when it is no warp. A
                             *   warp's back is the front of its link, the sector it leads to,
                             *   and no sector lists it in the links */
    box_portal_warp_t warp; /**< From it to its link, when it is a warp */
} box_portal_portal_t;

/** A flat blocker of the index */
typedef struct box_portal_occluder_t {
    ecs_entity_t entity;    /**< Entity with the Occluder */
    ecs_entity_t scene;     /**< Scene of the entity, 0 for the default scene */
    int32_t sector;         /**< Sector that owns it (box_portal_sector_owned), else the one that
                             *   holds its center, 0 for the outdoors */
    vec3 center;            /**< Center */
    vec3 normal;            /**< Unit normal */
    vec2 size;              /**< Width and height */
    bool face_viewer;       /**< It turns about y to face the eye */
    int32_t mover;          /**< Slot of the mover that carries it, -1 when it does not move */
} box_portal_occluder_t;

/** The portals of one sector in the links of the index */
typedef struct box_portal_links_t {
    int32_t first;          /**< First of its portals in the links of the index */
    int32_t count;          /**< Portals on its sides */
} box_portal_links_t;

/** Two sectors of a scene that stand at one position: they share half of the smaller one, and
 * no portal joins them when it is that much smaller than the other */
typedef struct box_portal_shared_t {
    int32_t a;              /**< Index of the first sector */
    int32_t b;              /**< Index of the second sector, above that of the first */
} box_portal_shared_t;

/** The portals and occluders of a world, in world space, between the sectors of its sector index */
typedef struct box_portal_index_t {
    box_sector_index_t *sector; /**< The sector index, set by box_portal_index */
    ecs_vec_t portals;      /**< box_portal_portal_t */
    ecs_vec_t skipped;      /**< box_portal_portal_t, the portals with the same sector on both
                             *   sides, such as dormant warp ends: no openings, only the owners
                             *   of what stands in them, for their front */
    ecs_vec_t links;        /**< int32_t, the portals of each sector */
    ecs_vec_t sector_links; /**< box_portal_links_t, by sector index: its portals in links */
    ecs_vec_t warps;        /**< int32_t, the portals that are ends of warps, in order */
    ecs_vec_t shared;       /**< box_portal_shared_t, the sectors that share a position, by the
                             *   rest of their mover */
    ecs_vec_t placed;       /**< bool per sector, whether the place of the outdoors of its scene
                             *   holds it (box_portal_place) */
    ecs_vec_t occluders;    /**< box_portal_occluder_t */
    ecs_vec_t rest_portals; /**< box_portal_portal_t, the portals at the rest of their movers */
    ecs_vec_t rest_occluders; /**< box_portal_occluder_t, the occluders at the rest of their
                               *   movers */
    ecs_map_t frames;       /**< Entities whose world transform placed a portal or an occluder;
                             *   the index is rebuilt when one of them moves */
    ecs_query_t *portal_query;   /**< Entities with Portal */
    ecs_query_t *occluder_query; /**< Entities with Occluder */
    ecs_map_t frozen;       /**< box_portal_frozen_t of the views that keep a frozen traversal,
                             *   keyed by the view entity */
    ecs_map_t seen;         /**< Sector entities a view saw, or saw a portal into, since the
                             *   streams last looked; kept across builds */
    int32_t sector_builds;  /**< builds of the sector index when it was built */
    int32_t sector_placements; /**< placements of the sector index when its movers last placed
                               *   it */
    int32_t sector_statuses; /**< statuses of the sector index when its portals last opened */
    bool dirty;             /**< A component or a transform changed since it was built */
    int32_t builds;         /**< Times it was built */
} box_portal_index_t;

/** Get the portals of a sector.
 *
 * @param index The index
 * @param sector Index of the sector
 * @return Its first portal in the links of the index and their count
 */
box_portal_links_t box_portal_sector_links(
    const box_portal_index_t *index,
    int32_t sector);

/** Find the sectors that share a position, for box_portal_place, and those the place of the
 * outdoors holds.
 *
 * Sectors on different movers never do, as they only pass each other.
 *
 * @param index The index, built, receives them
 */
void box_portal_places_index(
    box_portal_index_t *index);

/** Find the place of a sector: the sectors a mirror, a reflection probe or a light bake in it may
 * show, which are taken by position and not through portals.
 *
 * It holds the sector, then those its portals lead to, the nearest first, then the outdoors and
 * every other sector, but none that shares its position with one it holds already.
 *
 * An apart sector (SectorApart) is in no place but its own, which holds only what plain portals
 * lead to. Warps lead nowhere here, and an opening counts whether it is open or shut.
 *
 * @param index The index
 * @param scene Scene of the sector, 0 for the default scene
 * @param sector Index of the sector, 0 for the outdoors
 * @param out Receives per sector of the index whether the place holds it, true for the sectors of
 *        other scenes
 * @return 0 when the place holds every sector, else a hash of those it does not hold
 */
uint32_t box_portal_place(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    bool *out);

/** Check whether the place of a sector holds an entity, by its owner (box_sector_owner): whether
 * something in the sector and the entity stand in the world together. Only a sector that shares the
 * position of one the place holds, and an apart sector, keep what they own out of it.
 *
 * @param world The world
 * @param scene Scene of the sector, 0 for the default scene
 * @param sector Index of the sector, below 0 for no sector, which holds everything
 * @param e The entity
 * @return Whether the place holds it, true without a sector and for an owner the index does not
 *         know
 */
bool box_portal_place_admits(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t sector,
    ecs_entity_t e);

/** Distance to an opening within which a path is heard from beyond it, more so the nearer it is, so
 * that nothing jumps as a listener passes the opening */
#define BOX_PORTAL_PATH_BLEND (2.0f)

/** Detour a sound takes round a cover that halves it. One that lets the share s through is worth
 * this times 1 / s - 1 */
#define BOX_PORTAL_PATH_SHUT (10.0f)

/** The best way to a portal from where paths start */
typedef struct box_portal_step_t {
    float distance;         /**< Length to the center of the portal */
    float cost;             /**< The length and what its covers add, the least of all ways */
    float open;             /**< How far the cover that is shut the most on it is open, that of the
                             *   portal included, 0 to 1 */
    float pass;             /**< Share of the sound that passes the covers on it, 0 to 1 */
    int32_t first;          /**< First portal on it, the portal itself in the sector it starts in,
                             *   -1 when nothing leads to the portal */
    int32_t second;         /**< Portal after the first one, -1 for none */
    int32_t sector;         /**< Sector it comes to the portal through */
} box_portal_step_t;

/** The best ways from a point through the portals of its scene */
typedef struct box_portal_paths_t {
    ecs_entity_t scene;     /**< The scene, 0 for the default scene */
    int32_t sector;         /**< Sector they start in, 0 for the outdoors */
    vec3 from;              /**< Where they start, in world space */
    ecs_vec_t steps;        /**< box_portal_step_t of each portal of the index */
} box_portal_paths_t;

/** The way to a point as it is heard where it starts */
typedef struct box_portal_heard_t {
    vec3 at;                /**< Where it comes from: the center of its first opening, or the point
                             *   itself in the same sector, on this side of a warp */
    float distance;         /**< Its length */
    float open;             /**< How far the cover that is shut the most on it is open, 0 to 1 */
    float pass;             /**< Share of the sound that passes the covers on it, 0 to 1 */
} box_portal_heard_t;

/** Find the best ways from a point through the portals and warps of its scene: the shortest, but
 * round a cover that shuts sound out where an open way leads there too.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param sector Index of the sector the point is in, 0 for the outdoors
 * @param from The point, in world space
 * @param out Receives them, its steps initialized before the first call
 */
void box_portal_paths_find(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    const float *from,
    box_portal_paths_t *out);

/** Get the best way to a point.
 *
 * Within BOX_PORTAL_PATH_BLEND of its first opening it comes from between the center of that and
 * the next one, or the point, as the listener is about to hear it from there.
 *
 * @param index The index the paths were found in
 * @param paths The ways
 * @param sector Index of the sector the point is in, 0 for the outdoors
 * @param to The point, in world space
 * @param out Receives the way
 * @return Whether one leads to the point
 */
bool box_portal_paths_to(
    const box_portal_index_t *index,
    const box_portal_paths_t *paths,
    int32_t sector,
    const float *to,
    box_portal_heard_t *out);

/** Singleton through which the functions below find the index of a world */
typedef struct PortalIndex {
    box_portal_index_t *index; /**< The index */
} PortalIndex;

extern ECS_COMPONENT_DECLARE(PortalIndex);

/** The eye and the frustum a traversal starts with */
typedef struct box_portal_camera_t {
    vec3 eye;               /**< World position of the eye */
    int32_t sector;         /**< Sector the eye is in, kept while it holds the eye; -1 to find
                             *   it from the eye */
    bool pinned;            /**< The eye is in sector wherever it stands, as beyond a warp */
    int32_t warps;          /**< Warps it may still look through in a row, 0 to note none */
    vec4 planes[6];         /**< World space planes of the frustum, inside where non negative;
                             *   the last two bound the depth */
} box_portal_camera_t;

/** A sector as seen through a chain of portals */
typedef struct box_portal_entry_t {
    int32_t sector;         /**< Index of the sector, 0 for the outdoors */
    int32_t parent;         /**< Entry it was reached from, -1 for the sector of the eye */
    int32_t via;            /**< Portal it was reached through, -1 for the sector of the eye */
    int32_t depth;          /**< Portals between the eye and the sector */
    bool from_front;        /**< The portal was crossed from its front sector */
    bool sky_only;          /**< Only the sky is seen in it: nothing is looked on through */
    bool whole;             /**< It has the frustum of the camera: the sector of the eye and what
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
    int32_t root;           /**< Index of the sector that holds the eye, 0 for the outdoors */
    ecs_vec_t entries;      /**< box_portal_entry_t, parents before their children */
    ecs_vec_t pending;      /**< box_portal_entry_t still to visit, empty after a traversal */
    int32_t tested;         /**< Portals it looked at */
    int32_t passed;         /**< Portals it looked through */
    int32_t closed;         /**< Portals that were closed */
    int32_t occluded;       /**< Portals an occluder hid */
    bool sky;               /**< The outdoors or an apart sector is seen: the sky shows */
    bool truncated;         /**< It ran out of entries: sectors it did not reach may be seen */
    ecs_vec_t wanted;       /**< int32_t, sectors that are not Loaded behind portals that face
                             *   the eye within the frustum, open or not */
    ecs_vec_t warps;        /**< box_portal_entry_t, what is seen of the open warps, each
                             *   once, on this side of them, when the camera asks: no entry is
                             *   behind one, it has a traversal of its own
                             *   (box_portal_traverse_warp) */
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

/** Portals a walk along a segment passes at most (box_portal_index_sector_walk) */
#define BOX_PORTAL_WALK_MAX (8)

/** Walk a point along a segment from a sector: it changes sector at each open portal of its sector
 * it passes from its side, nearest first, and is never looked up by position, so it stays in its
 * sector where that shares a position with another.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param from Start of the segment, in world space
 * @param to End of the segment, in world space
 * @param current Sector at from, -1 for none
 * @return Sector at to, current when it passed no portal
 */
int32_t box_portal_index_sector_walk(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current);

/** Follow a point that moved from one position to another into its sector: it changes sector
 * where the segment passes an open portal of its sector from its side
 * (box_portal_index_sector_walk), and stays in its sector while that holds it, else it is looked up
 * (a teleport).
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param from Where the point was, in world space
 * @param to Where it is now, in world space
 * @param current Sector it was in at from
 * @return Sector it is in at to
 */
int32_t box_portal_index_sector_follow(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current);

/** Find the portal of an entity.
 *
 * @param index The index
 * @param portal Entity with the Portal
 * @return Index of the portal, -1 when the index has none for it
 */
int32_t box_portal_index_portal(
    const box_portal_index_t *index,
    ecs_entity_t portal);

/** How far open a portal counts as shut, so nothing is seen through it */
#define BOX_PORTAL_SHUT (0.02f)

/** Vertical part of the normal above which a portal or an occluder counts as level, such as a
 * hatch */
#define BOX_PORTAL_LEVEL (0.9f)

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

/** Walk the sectors a camera sees: the sector that holds its eye, then every sector behind an open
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

/** Walk the sectors a camera sees through a warp it noted, from its eye and planes taken through
 * the warp. The far end counts as the portal the first sector was reached through, so what lies
 * behind it is not seen.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param camera The eye and its frustum on this side
 * @param warp The warp, one of the warps of the traversal of camera
 * @param far Receives the eye and its frustum on the other side, may not be camera
 * @param vis Receives the entries, cleared first, may not be the traversal that noted warp
 * @return Whether the portal still is a warp; when not, vis has no entries
 */
bool box_portal_traverse_warp(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const box_portal_camera_t *camera,
    const box_portal_entry_t *warp,
    box_portal_camera_t *far,
    box_portal_vis_t *vis);

/** The traversal a view keeps while it is frozen, as it was when it froze */
typedef struct box_portal_frozen_t {
    box_portal_camera_t camera; /**< The camera it looked from */
    box_portal_vis_t vis;   /**< What it saw, the portals open or shut as they were */
    ecs_entity_t mover;     /**< Mover that carries the sector it froze in, 0 for none */
    mat4 frame;             /**< World transform of the mover when it froze */
    int32_t sectors;        /**< Sectors of the index it indexes */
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

/** Get a frozen traversal where the sector it froze in is now: its camera and its planes moved
 * with the mover that carries that sector since it froze, the traversal as it was when the sector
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
 * @param eye The eye, which an occluder with face_viewer turns to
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
 * @return Whether a block was written: false for a truncated traversal, a scene without sectors
 * or a block that does not fit, all of which have to draw every instance
 */
bool box_portal_block_pack(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const double *origin,
    ecs_vec_t *out,
    int32_t max);

/** Check whether a traversal sees a box of an owner, in the sector of the block, exactly as the
 * cull pass does (portal_visible of cull.wgsl): it is seen when it is inside the planes of an entry
 * of one of the sectors of the owner code.
 *
 * @param block The block box_portal_block_pack wrote
 * @param owner Owner code of the box (box_sector_owner_code), 0 for a box every view sees
 * @param min Smallest corner of the box
 * @param max Largest corner of the box
 * @return Whether an entry sees the box
 */
bool box_portal_block_sees(
    const vec4 *block,
    uint32_t owner,
    const float *min,
    const float *max);

/** Register InSector.
 *
 * @param world The world
 */

/** Check whether one of the sectors of an owner code is seen.
 *
 * @param owner The owner code
 * @param seen Whether each sector of the index is seen, the outdoors first
 * @param count Sectors of the index
 * @return Whether a sector of the code is seen, true for the code 0
 */
bool box_portal_owner_seen(
    uint32_t owner,
    const bool *seen,
    int32_t count);

/** Set the sector a traversal starts from for the eye of a camera: the sector the camera carries
 * (box_sector_carried). The eye of one that is outdoors stays there in the volume of a sector.
 *
 * @param world The world
 * @param index The index
 * @param e The camera, 0 for none
 * @param camera Receives the sector
 */
void box_portal_camera_sector(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    box_portal_camera_t *camera);

/** Find the sector an entity belongs to by its owner (box_sector_owner): the sector that owns it,
 * or for a portal owner the side of the portal a point is on.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param p A point of the entity, in world space, that picks the side of a portal owner
 * @return Index of the sector, -1 when no sector or portal of the index owns it, so its sector is
 * found from its position
 */
int32_t box_portal_sector_owned(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    const float *p);

/** Find the sector an entity is in, such as an interactor or a listener: the one it or an ancestor
 * carries or is owned by, the outdoors for an actor (PortalActor) without one, else the one that
 * holds a point.
 *
 * @param world The world
 * @param index The index
 * @param scene Scene of the entity, 0 for the default scene
 * @param e The entity
 * @param p Its position, in world space
 * @return Index of the sector, 0 for the outdoors, -1 when the scene has no sectors
 */
int32_t box_portal_sector_standing(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t scene,
    ecs_entity_t e,
    const float *p);

/** Get the scope of what stands with an entity: the sector that owns it (box_sector_owner), for the
 * queries of the spatial index (spatial/spatial.h).
 *
 * @param world The world
 * @param scene Scene of the entity, 0 for the default scene
 * @param e The entity
 * @return The scope, that of no sector when the scene has none
 */
box_sector_scope_t box_portal_scope_of(
    ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t e);

/** Write the owner codes of the sectors and portals of a freshly built index: those of the
 * sectors again (box_sector_owners_index), then the pair code of each portal, the front's code for
 * a warp end and for a portal with the same sector on both sides.
 *
 * @param index The index
 */
void box_portal_owners_index(
    box_portal_index_t *index);

/** Bring a portal along with its mover.
 *
 * @param m The transform to apply, such as from the rest to where the mover is
 * @param r The portal
 * @param p The portal, receives its corners, axes, plane and box
 */
void box_portal_mover_portal(
    mat4 m,
    const box_portal_portal_t *r,
    box_portal_portal_t *p);

/** Keep the rest of the portals and occluders movers of a freshly built index carry.
 *
 * @param index The index
 */
void box_portal_movers_rest(
    box_portal_index_t *index);

/** Place the portals and occluders movers carry where the movers of the sector index are now,
 * and the warps again.
 *
 * @param world The world
 * @param index The index
 */
void box_portal_movers_place(
    ecs_world_t *world,
    box_portal_index_t *index);

/** Register the system that gives every PortalActor the sector that holds it as its owner.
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

/** Register sectors as a user of box.streaming: the sectors with a StreamingSource stream, and
 * their portals get the StreamingStatus of their least loaded side.
 *
 * @param world The world
 */
void box_portal_streams_import(
    ecs_world_t *world);

/** Note the sectors a view saw and the ones it wants loaded (box_portal_vis_t.wanted), for the
 * streams of the next frame. Call for the traversals of views, not of lights or captures.
 *
 * @param index The index
 * @param vis What the view saw
 */
void box_portal_index_seen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis);

/** Make the transform of a warp from end a to end b, from their axes and f64 centers. This is
 * the one place T is made: crossing, the traversal and light use it.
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
 * another in a sector.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param sector Sector the point is in
 * @param from Where it was, in world space
 * @param to Where it is now, in world space
 * @return Index of the warp, -1 when it passed none open
 */
int32_t box_portal_index_warp_crossed(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    const float *from,
    const float *to);

/** Find the open warp from one sector to another that is nearest to a point.
 *
 * @param index The index
 * @param from Sector the warp leads out of
 * @param to Sector it leads to
 * @param at The point, in world space
 * @return The end in from, NULL when no open warp leads there
 */
const box_portal_portal_t* box_portal_index_warp_between(
    const box_portal_index_t *index,
    int32_t from,
    int32_t to,
    const vec3 at);

/** Take an entity through a warp: its Position, Rotation (yaw), Velocity and the velocity of its
 * controller go through the transform of the warp, and its InSector becomes the sector the warp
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

/** Get the plane a view through a warp cuts at: the far end, keeping the sector the warp leads to.
 *
 * @param far The far end of the warp
 * @param eye World position of the eye of the view
 * @param out Receives the plane, normal . p + offset non negative in that sector
 * @return Whether the eye stands on the other side of the far end, as it does when the viewer
 * stands in front of the near end; when not, the plane would cut away what the view shows
 */
bool box_portal_warp_clip(
    const box_portal_portal_t *far,
    const dvec3 eye,
    double out[4]);

/** Get the sector on the other side of the open portal an actor stands in, which sees it too. A
 * warp is no such portal: its other side is elsewhere.
 *
 * @param world The world
 * @param index The index
 * @param e The actor
 * @param sector Index of the sector it is in, 0 for the outdoors
 * @return Index of the other sector, -1 when it stands in no open portal of its sector
 */
int32_t box_portal_actor_across(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    int32_t sector);

/** Get how far the bodies that pass a portal stick out of it: the actors (PortalActor) of its
 * front sector that stand in its opening. A view through a warp cuts that much later where it
 * sees them.
 *
 * @param world The world
 * @param index The index
 * @param p The portal
 * @param box Receives the smallest and the largest corner of the box around them, in world space
 * @return The largest distance past its plane, 0 when nothing stands in it
 */
float box_portal_actors_spill(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    vec3 box[2]);

/** Register the system that gives each sector without an outline the outline of its floor.
 *
 * @param world The world
 */
void box_portal_shapes_import(
    ecs_world_t *world);

/** Register the portal command that prints the portal options and the traversal of a view, and
 * its subcommands portal.cull, freeze, lines, sectors, occluders, tree and status.
 *
 * @param world The world
 */
void box_portal_commands_init(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#endif
