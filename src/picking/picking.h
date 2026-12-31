/**
 * @file picking/picking.h
 * @brief Private state of box.picking: the queued events, the queries, the pick of a cursor and
 * the active action triggers.
 */

#ifndef BOX_PICKING_INTERNAL_H
#define BOX_PICKING_INTERNAL_H

#include <box.h>
#include "../input/input.h"
#include "../spatial/bvh.h"

/** Deepest render-to-texture nesting a pick follows */
#define BOX_PICK_DEPTH_MAX (4)

/** Most views of one surface a pick visits: the first ones in pick order, the views that render
 * last */
#define BOX_PICK_VIEW_MAX (64)

/** Most entities an event bubbles through */
#define BOX_PICK_CHAIN_MAX (256)

/** Private: an element rays pass through, so its parent is hit in its place by its own area.
 *
 * box.ui puts it on the parts it builds inside a TextEdit, which are not picked separately.
 */
extern ECS_TAG_DECLARE(PickThrough);

/** A surface a pick goes through */
typedef struct box_pick_surface_t {
    ecs_entity_t view_root; /**< Parent of its views, 0 for the views no surface claims */
    float width;            /**< Width in points */
    float height;           /**< Height in points */
} box_pick_surface_t;

/** What a pick at a cursor found */
typedef struct box_pick_t {
    ecs_entity_t cursor_view;   /**< View under the cursor for the current pick */
    ecs_entity_t target;   /**< Hit of the first view that handles events, 0 when none does */
    ecs_entity_t handler;  /**< Interactive entity on the path of target */
    ecs_entity_t view;     /**< View of target */
    vec3 point;            /**< Hit position of target in its scene */
    float distance;        /**< Distance of the hit of target along its ray */
    ecs_entity_t hit;      /**< Nearest entity of the front most view that hit one */
    ecs_entity_t hit_view; /**< View of hit */
    vec3 hit_point;        /**< Hit position of hit in its scene */
    float hit_distance;    /**< Distance of the hit of hit along its ray */
    box_pick_surface_t surface; /**< Surface of the view of target */
    vec2 surface_cursor;   /**< Cursor of the pick in points of surface */
} box_pick_t;

/** The ray of a cursor in one view, or a ray a module casts into a scene */
typedef struct box_pick_ray_t {
    ecs_entity_t scene;  /**< Scene of the camera of the view */
    vec3 origin;         /**< Point of the cursor on the near plane */
    vec3 dir;            /**< Unit direction into the scene */
    float max_distance;  /**< Distance to the far plane, 0 for none */
    bool ortho;          /**< The camera is orthographic: floating elements draw over the rest */
    ecs_entity_t ignore; /**< Entity whose subtree the ray passes through, 0 for none */
    ecs_entity_t from;   /**< Camera or actor the ray starts at: the ray starts in the sector it
                          *   carries (InSector), else in the sector that holds it, and hits only
                          *   what the sectors it passes portals into own; 0 to start at the
                          *   origin */
} box_pick_ray_t;

/** The sector a ray of a scene with sectors starts in (box_pick_sector_begin) */
typedef struct box_pick_sector_t {
    const struct box_portal_index_t *index; /**< Portal index of a perspective ray of a scene
                                             *   with sectors, else NULL */
    int32_t sector;          /**< Sector the ray starts in */
    vec3 start;              /**< Point the ray starts at, from which it walks through portals */
} box_pick_sector_t;

/** The entity a held button captured, whose events it keeps until the button is released */
typedef struct box_pick_capture_t {
    ecs_entity_t target;        /**< Entity the press went to, 0 when nothing is captured */
    ecs_entity_t handler;       /**< Interactive entity that handles its events */
    ecs_entity_t view;          /**< View the press happened in */
    box_pick_surface_t surface; /**< Surface of that view */
    vec2 offset;                /**< Cursor in surface points minus cursor in window points */
    vec2 start;                 /**< Window cursor of the press */
    vec3 point;                 /**< Position of the press in the scene of the view */
    uint32_t buttons;           /**< Button bits whose release ends the capture */
} box_pick_capture_t;

/** A hit the narrow phase of a ray cast accepted */
typedef struct box_pick_candidate_t {
    ecs_entity_t entity; /**< The entity */
    float distance;      /**< Distance along the ray */
    bool ui;             /**< A UI element hit by its bounds, drawn over shapes it ties with */
    bool bare;           /**< A bare UI element, which only narrows the target of a hit */
    bool floating;       /**< A floating UI element in an orthographic view, over the rest */
} box_pick_candidate_t;

/** The triangle hierarchy of a unit mesh that picks test, which holds a reference to the mesh
 * so its handle keeps its content while the hierarchy exists */
typedef struct box_pick_mesh_t {
    box_bvh_t tree;  /**< Triangles of the unit mesh, the item of a leaf is a triangle index */
    uint32_t handle; /**< Mesh handle */
    int32_t idle;    /**< Frames in a row no shape used the mesh */
    bool building;   /**< A job builds the tree and reads the mesh */
    bool ready;      /**< The tree is built */
} box_pick_mesh_t;

/** Mouse buttons a trigger can use, KeyMouseLeft to KeyMouseRight */
#define BOX_PICK_BUTTONS (3)

/** The action a Hold trigger holds while its button is down */
typedef struct box_pick_hold_t {
    ecs_entity_t source; /**< Element of the trigger, 0 when the button holds nothing */
    ecs_entity_t action; /**< The action it holds */
} box_pick_hold_t;

typedef struct box_pick_state_t box_pick_state_t;

/** Follow the start of the events of a frame, before any of them is delivered.
 *
 * @param world The world
 * @param st The module state
 * @param ctx Context of the hook
 */
typedef void (*box_pick_begin_t)(
    ecs_world_t *world,
    box_pick_state_t *st,
    void *ctx);

/** Take a keyboard event in place of flecs.script.input, which the hook sends it to when the
 * scripts should see it.
 *
 * @param world The world
 * @param st The module state
 * @param emit The keyboard event
 * @param ctx Context of the hook
 */
typedef void (*box_pick_key_t)(
    ecs_world_t *world,
    box_pick_state_t *st,
    const box_input_emit_t *emit,
    void *ctx);

/** Follow a pointer event after it was delivered along the path of its pick.
 *
 * @param world The world
 * @param st The module state
 * @param src The event
 * @param pick The pick the event was delivered by
 * @param pressed The buttons that went down with the event
 * @param released The buttons that came up with the event
 * @param ctx Context of the hook
 */
typedef void (*box_pick_pointer_t)(
    ecs_world_t *world,
    box_pick_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick,
    uint32_t pressed,
    uint32_t released,
    void *ctx);

/** Take a wheel movement before the scripts waiting for one on the path of its pick.
 *
 * @param world The world
 * @param st The module state
 * @param src The wheel event, its delta is the wheel offset
 * @param pick The pick at the cursor of the event
 * @param ctx Context of the hook
 * @return Whether the hook took it, so no script sees it
 */
typedef bool (*box_pick_scroll_t)(
    ecs_world_t *world,
    box_pick_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick,
    void *ctx);

/** Decide which entity gets the flecs focus, the to_focus hook of flecs.script.input that
 * box.picking sets together with its to_local.
 *
 * @param world The world
 * @param st The module state
 * @param entity The entity flecs would focus, for a press its target, 0 for none
 * @param current The entity with the flecs focus, 0 for none
 * @param source What moves the focus
 * @param pick The pick of the press being delivered, NULL for other sources or a press that
 * box.picking does not send
 * @param ctx Context of the hook
 * @return The entity that gets the focus, current to keep it
 */
typedef ecs_entity_t (*box_pick_focus_t)(
    ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t entity,
    ecs_entity_t current,
    ecs_script_focus_source_t source,
    const box_pick_t *pick,
    void *ctx);

/** Follows the events the router delivers, which box.ui installs for the keyboard focus */
typedef struct box_pick_hook_t {
    box_pick_begin_t begin;     /**< Called before the events of a frame, NULL for none */
    box_pick_key_t key;         /**< Takes each keyboard event, NULL sends it to flecs */
    box_pick_pointer_t pointer; /**< Called after each pointer event, NULL for none */
    box_pick_scroll_t scroll;   /**< Takes each wheel movement first, NULL for none */
    box_pick_focus_t focus;     /**< Decides each focus change, NULL accepts what flecs asks */
    void *ctx;                  /**< Passed to the callbacks */
} box_pick_hook_t;

/** Private state of the module, kept on the heap behind the PickingState singleton */
struct box_pick_state_t {
    ecs_query_t *views;     /**< Entities with a View */
    ecs_query_t *surfaces;  /**< Entities with a Surface */
    ecs_vec_t emits;        /**< box_input_emit_t the router queued this frame */
    ecs_vec_t candidates;   /**< box_pick_candidate_t of the ray being cast */
    box_waiters_t waiters;  /**< Tasks of on.scroll */
    ecs_vec_t roots;        /**< ecs_entity_t, view roots of the surfaces, reused by each pick */
    ecs_map_t meshes;       /**< Mesh handle to the box_pick_mesh_t of a mesh with many triangles */
    ecs_entity_t screen;    /**< Target of the events no view handles */
    ecs_entity_t hovered;   /**< Entity that carries Hovered */
    ecs_entity_t pressed;   /**< Entity that carries Pressed */
    vec3 point;             /**< Where the last pick hit hovered, in its scene */
    box_pick_capture_t capture; /**< The capture of the held button */
    ecs_entity_t last;      /**< Target the last pointer event went to, 0 for the screen */
    vec2 cursor;            /**< Cursor of the last pointer event */
    uint32_t buttons;       /**< Buttons held at the last pointer event */
    bool has_cursor;        /**< A pointer event arrived, so the cursor is known */
    ecs_entity_t clicks[BOX_PICK_BUTTONS]; /**< Click trigger a press of a button went to */
    ecs_entity_t press;     /**< Handler the press of the left button went to, 0 for none */
    box_pick_hold_t holds[BOX_PICK_BUTTONS]; /**< Hold trigger of each button */
    box_pick_hook_t hook;   /**< Follows the delivered events */
    const box_pick_t *sending; /**< Pick of the event being delivered, NULL between events */
    EcsScriptMouseEvent event; /**< Pointer event being delivered, else the last one delivered,
                                *   its id is the one flecs gave it once it was delivered */
    bool has_event;         /**< A pointer event was delivered, so event is set */
};

/** Singleton that owns the state of the module */
typedef struct PickingState {
    box_pick_state_t *state; /**< The state */
} PickingState;

extern ECS_COMPONENT_DECLARE(PickingState);

/** Find the surface the window cursor is on: Input.surface, the surface with the input focus,
 * else the first surface without a texture.
 *
 * Its size is the window size of Input once known, else the size the surface requests, else
 * the default surface size.
 *
 * @param world The world
 * @param st The module state
 * @param out Receives the surface
 */
void box_pick_input_surface(
    const ecs_world_t *world,
    box_pick_state_t *st,
    box_pick_surface_t *out);

/** Pick the entities under a cursor in window points.
 *
 * @param world The world
 * @param st The module state
 * @param cursor Cursor in points of the window, origin at the top left
 * @param out Receives what the pick found
 */
void box_pick_at(
    ecs_world_t *world,
    box_pick_state_t *st,
    const vec2 cursor,
    box_pick_t *out);

/** Where a ray hits the triangle of a plain mesh, in the frame of its mesh */
typedef struct box_pick_mesh_hit_t {
    vec3 position;  /**< The position times the ShapeMesh scale */
    vec3 normal;    /**< The normal of the unit mesh, interpolated */
    bool plain;     /**< The hit is on a triangle that a projected TextureMapping maps: of a
                     *   mesh without a parametric surface, or of a BeveledPrism */
    int32_t region; /**< The region of the hit triangle of a parametric surface, from the
                     *   position.z of its first vertex: 0 and 1 the walls of a Sweep, 8 and 9
                     *   its caps */
} box_pick_mesh_hit_t;

/** Get the world transform of an entity as a matrix (pick.c).
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the transform, the identity without one
 */
void box_pick_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out);

/** Intersect a ray with the triangles of the mesh of a shape (pick.c).
 *
 * @param world The world
 * @param st The module state
 * @param e The entity with a ShapeMesh
 * @param ray Ray to test against the mesh
 * @param t Receives the distance of the nearest hit
 * @param uv Receives the texture coordinate of the mesh at the hit
 * @param point Receives the position and normal of the hit, NULL for none
 * @return Whether the ray hits a triangle
 */
bool box_pick_mesh(
    const ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t e,
    const box_pick_ray_t *ray,
    float *t,
    vec2 uv,
    box_pick_mesh_hit_t *point);

/** Cast a ray into its scene and describe what it hits first.
 *
 * @param world The world
 * @param st The module state
 * @param ray The ray
 * @param out Receives the hit, valid set
 */
void box_pick_hit(
    const ecs_world_t *world,
    box_pick_state_t *st,
    const box_pick_ray_t *ray,
    PickHit *out);

/** Find the sector a perspective ray of a scene with sectors starts in: the sector its camera or
 * actor (from) carries, else the one that holds where it starts.
 *
 * @param world The world
 * @param ray The ray
 * @param out Receives the sector, without an index for a ray of a scene without sectors or an
 * orthographic ray
 */
void box_pick_sector_begin(
    const ecs_world_t *world,
    const box_pick_ray_t *ray,
    box_pick_sector_t *out);

/** Check whether a ray reaches an entity it hits in the sector it is in there: the sector it
 * starts in, or one it passed a portal into on its way to the hit.
 *
 * @param world The world
 * @param sector The sector the ray starts in (box_pick_sector_begin)
 * @param ray The ray
 * @param e The entity
 * @param t Distance of the hit along the ray
 * @return Whether the sector holds what the entity belongs to, true without sectors
 */
bool box_pick_sector_admits(
    const ecs_world_t *world,
    const box_pick_sector_t *sector,
    const box_pick_ray_t *ray,
    ecs_entity_t e,
    float t);

/** Check whether an entity is an entity or one of its descendants.
 *
 * @param world The world
 * @param e The entity
 * @param root The entity it may be under
 * @return Whether e is root or under it
 */
bool box_pick_under(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t root);

/** Pick the entities under a cursor like box_pick_at, except that while a button holds a
 * capture the target, handler and view are the captured ones wherever the cursor is.
 *
 * @param world The world
 * @param st The module state
 * @param cursor Cursor in points of the window, origin at the top left
 * @param out Receives what the pick found
 */
void box_pick_resolve(
    ecs_world_t *world,
    box_pick_state_t *st,
    const vec2 cursor,
    box_pick_t *out);

/** Collect the views of the surface the window cursor is on (see box_pick_at), the last
 * rendered first.
 *
 * @param world The world
 * @param st The module state
 * @param out Receives the views, BOX_PICK_VIEW_MAX entries
 * @return Number of views
 */
int32_t box_pick_input_views(
    ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t *out);

/** Build the ray of the window cursor in a view of the surface the cursor is on (see
 * box_pick_at), the same ray the picks of that cursor cast, whatever they hit.
 *
 * @param world The world
 * @param st The module state
 * @param view The view
 * @param origin Receives the point of the cursor on the near plane, unchanged on false
 * @param dir Receives the unit direction into the scene, unchanged on false
 * @return false when no cursor is known, the cursor is off the surface, the view is not one of
 * its views or has no camera
 */
bool box_pick_cursor_ray(
    const ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t view,
    vec3 origin,
    vec3 dir);

/** Cast the ray through a point of a view into its scene.
 *
 * @param world The world
 * @param st The module state
 * @param view The view
 * @param point The point in points of the surface of the view, origin at the top left
 * @param ignore Entity to skip when picking
 * @param out Receives the ray and what it hits
 */
void box_pick_view_at(
    const ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t view,
    const vec2 point,
    ecs_entity_t ignore,
    PickHit *out);

/** Project a point of the scene of a view to its surface.
 *
 * @param world The world
 * @param st The module state
 * @param view The view
 * @param point The point in the scene of the view
 * @param out Receives where the point is on the surface, not valid when the view has no
 * camera or the point is behind a perspective camera
 */
void box_pick_view_project(
    const ecs_world_t *world,
    box_pick_state_t *st,
    ecs_entity_t view,
    const vec3 point,
    ScreenPoint *out);

/** Check whether one element is drawn after another in the hierarchy order of 2D drawing.
 *
 * Floating elements and their descendants draw after the others. Parents draw before their
 * children, siblings by Position z, then clipped overlays (LayoutFloat.clip) after the others,
 * then OrderedChildren order or id.
 *
 * @param world The world
 * @param a The first element
 * @param b The second element
 * @return Whether a is drawn after b
 */
bool box_pick_drawn_after(
    const ecs_world_t *world,
    ecs_entity_t a,
    ecs_entity_t b);

/** Find the entity that handles the events of a hit: the first Interactive entity from it up,
 * else the first InputBlocker, which keeps them from passing to the views rendered before.
 *
 * @param world The world
 * @param e The hit, alive
 * @return The handler, 0 when there is none
 */
ecs_entity_t box_pick_handler(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Install the hook that follows the delivered events, replacing the previous one.
 *
 * @param world The world
 * @param hook The hook, NULL to remove it
 */
void box_pick_hook_set(
    ecs_world_t *world,
    const box_pick_hook_t *hook);

/** Drop the triangle hierarchies of meshes no shape has used for a while.
 *
 * @param world The world
 * @param st The module state
 */
void box_pick_meshes_prune(
    ecs_world_t *world,
    box_pick_state_t *st);

/** Free every triangle hierarchy without releasing its mesh, when the world goes away.
 *
 * @param st The module state
 */
void box_pick_meshes_fini(
    box_pick_state_t *st);

/** Create the queries the picks use.
 *
 * @param world The world
 * @param st The module state
 */
void box_pick_queries_init(
    ecs_world_t *world,
    box_pick_state_t *st);

/** Feed the ActionTriggers of a pointer event to box.input after it was delivered: a press
 * starts the trigger of the handler of its pick, a release ends a hold anywhere and ends a click
 * while the cursor is still over the element of the press.
 *
 * @param world The world
 * @param st The module state
 * @param src The event
 * @param pick The pick the event was delivered by
 * @param pressed The buttons that went down with the event
 * @param released The buttons that came up with the event
 */
void box_pick_triggers(
    ecs_world_t *world,
    box_pick_state_t *st,
    const EcsScriptMouseEvent *src,
    const box_pick_t *pick,
    uint32_t pressed,
    uint32_t released);

/** Drive the triggers from a pointer event that flecs.script.input delivered to an entity
 * without box.picking, as the press, release and click commands of the shell do.
 *
 * The event goes to the Interactive entity on the path of its target, and a release counts over
 * that target in place of a pick at the cursor.
 *
 * @param world The world
 * @param evt The event, as flecs delivered it
 * @param pressed The buttons that went down with the event
 * @param released The buttons that came up with the event
 */
void box_pick_triggers_direct(
    ecs_world_t *world,
    const EcsScriptMouseEvent *evt,
    uint32_t pressed,
    uint32_t released);

/** Release the holds of triggers that were disabled, changed or lost their action.
 *
 * @param world The world
 * @param st The module state
 */
void box_pick_triggers_check(
    ecs_world_t *world,
    box_pick_state_t *st);

/** Register ActionTrigger with its hooks.
 *
 * @param world The world
 * @param st The module state
 */
void box_pick_triggers_import(
    ecs_world_t *world,
    box_pick_state_t *st);

/** Send the pointer and keyboard events the router queued this frame, then pick again under a
 * still cursor so hover follows what moved.
 *
 * @param it Iterator of the system, which has no terms
 */
void BoxPickingUpdate(
    ecs_iter_t *it);

/** Override the press, release and click commands of flecs with commands that also drive the
 * ActionTrigger of the entity they send the events to, with their parameters, result and brief.
 *
 * @param world The world
 */
void box_picking_commands_init(
    ecs_world_t *world);

/** Check whether a hit is within the PickRange of its entity, the nearest one on the path from
 * the entity up to its root (picking/range.c).
 *
 * @param world The world
 * @param e The entity that was hit
 * @param t Distance of the hit along the ray
 * @return Whether no PickRange limits the hit or it is within the distance
 */
bool box_pick_in_range(
    const ecs_world_t *world,
    ecs_entity_t e,
    float t);

#endif
