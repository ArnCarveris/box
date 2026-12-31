/**
 * @file box/picking.h
 * @brief Picking: the pointer events of a frame go to the entities under the cursor.
 *
 * Every view casts a ray from its camera into its scene, the front view (highest View.order)
 * first, so screen UI, world UI and 3D shapes are picked the same way. Events go out through
 * flecs.script.input, and an element with an ActionTrigger drives an input Action.
 *
 * Rays go through the spatial index, so an entity under SpatialIgnore (box.spatial) is never
 * picked and does not block a pick, which reaches what is behind it (docs/spatial.md).
 */

#ifndef BOX_PICKING_H
#define BOX_PICKING_H

#include "types.h"
#include "input.h"

#ifdef BOX_PICKING_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Marks an entity that handles the pointer events reaching it.
 *
 * An event goes to the entity under the cursor and bubbles up to its first Interactive
 * ancestor (or itself), which handles it. Unhandled, it goes to the views rendered before.
 *
 * A press on one captures the pointer until that button is released: move, drag and release
 * events go to it outside its element, over another view or outside the window, mapped through
 * the view of the press. Nothing else is entered or left; deleting it ends the capture.
 */
extern ECS_TAG_DECLARE(Interactive);

/** Makes an element take the pointer events that hit it or its children, its LayoutBounds or
 * shape, so they do not pass to the views rendered before, such as the 3D scene under a HUD.
 *
 * An Interactive entity on the path of the hit still handles the event; otherwise the blocker
 * does, like an Interactive entity: it is the handler, a press on it captures the pointer, and
 * the event bubbles from the hit to it. Without it a hit nothing handles passes through.
 *
 * World actions do not see it either: a mouse button pressed over a blocker (or an element under
 * one) leaves its bindings up until it is pressed again, and the wheel over one is not counted
 * in Mouse.scroll. A press that started elsewhere keeps acting when the cursor moves over one.
 */
extern ECS_TAG_DECLARE(InputBlocker);

/** Event that box.picking emits on the entity that handles a click of the left mouse button:
 * the button went down on it and came up over it, as an ActionTriggerClick taps. C observers of
 * the event match it with the term Interactive, or InputBlocker for a handler without it. */
extern ECS_DECLARE(Clicked);

/** Added to a View entity, the pointer events at the cursor pass by its scene to the views
 * rendered before it, as if it was not there; nothing in its scene is hovered, pressed or clicked.
 *
 * The view still renders, and box.picking.pick and box_pick_cursor_ray still cast rays in it, as
 * an editor does that shows a scene in a viewport and selects what a click hits instead of letting
 * the scene handle the click.
 */
extern ECS_TAG_DECLARE(PointerIgnore);

/** Keeps an entity where the captured cursor hits its panel, the nearest Interactive or InputBlocker
 * ancestor, such as an arrow on a console screen in the 3D scene.
 *
 * While Mouse.captured and the pointer events go to the panel or a child of it, the x and y of its
 * Position follow the ray of the cursor through the camera as the frame draws it, and its z stays.
 * Else it is Disabled: a free cursor shows the place itself. Give it Ignore, so that it is not what
 * the pointer hits, and in a layout a parent with DirectionNone, so that the layout does not place
 * it.
 */
extern ECS_TAG_DECLARE(PointerFollow);

/** Added to the entity the pointer events go to while the cursor is over it.
 *
 * While a button holds a capture it stays on the captured entity, whatever is under the cursor. */
extern ECS_TAG_DECLARE(Hovered);

/** Added to the entity a press went to while a mouse button is held */
extern ECS_TAG_DECLARE(Pressed);

/** How the button of an ActionTrigger drives its action.
 *
 * A tap makes the action pressed in one frame and released in a later one. Taps queue, so N
 * clicks give N taps, also when they arrive in one frame.
 *
 * Scripts use the full constant names, such as ActionTrigger: {action: a, mode: ActionTriggerHold}.
 */
ECS_ENUM(ActionTriggerMode, {
    ActionTriggerClick, /**< Tap when the button comes up over the element it went down on */
    ActionTriggerPress, /**< Tap when the button goes down on the element */
    ActionTriggerHold   /**< Down from the press on the element until the button comes up */
});

/** Makes a mouse button on an element drive an input Action; adding it makes it Interactive.
 *
 * It acts on the events its entity handles as the first Interactive (or InputBlocker) entity on
 * the path of the target, in every view and for the mouse.* commands; disabled entities and
 * prefabs never trigger. Deleting the element or trigger, input.reset and focus loss end a Hold.
 *
 * The action is down while any trigger, Binding or action.down holds it, changes in the frame
 * after the pointer event (picking runs after ActionUpdate) and reports its cursor. A mouse
 * Binding of the button still sees the press unless an InputBlocker is on the path.
 */
ECS_STRUCT(ActionTrigger, {
    ecs_entity_t action;    /**< Action it drives; 0, deleted or not an Action does nothing */
    ActionTriggerMode mode; /**< How the button drives the action, Click by default */
    Key button;             /**< Mouse button, KeyMouseLeft by default; KeyNone does nothing */
});

/** The shape of the pointer cursor over an element, such as Cursor: {shape: CursorPointer}.
 *
 * The shape is that of the first entity with a Cursor on the bubbling path of PickStatus.target,
 * from it up to its handler; that is the captured entity wherever the cursor is, until the frame
 * after the release that ends the capture, like Hovered. PickStatus.shape reports it.
 *
 * Without a Cursor on the path, and over nothing that handles pointer events, the default shows.
 * box.input tells the platform when the shape changes: a glfw standard cursor natively, the CSS
 * cursor of the canvas in the browser. A captured cursor stays hidden until the capture ends.
 */
ECS_STRUCT(Cursor, {
    PointerCursor shape; /**< Shape over the element, CursorDefault by default */
});

/** Limits how far from the camera an element and everything under it can be picked, such as a
 * console screen in the 3D scene that is used within arm's reach: PickRange: {distance: 3}.
 *
 * A hit further along the ray than distance is no hit, so the ray goes on to what is behind it
 * and the element gets no events from there. The nearest PickRange on the path from the hit up
 * to the root counts; 0 or less sets no limit.
 */
ECS_STRUCT(PickRange, {
    float distance;       /**< Greatest distance of a hit from the near plane of the camera */
});

/** What the cursor picked, a singleton written by the engine and read only for applications */
ECS_STRUCT(PickStatus, {
    ecs_entity_t target;  /**< Entity the pointer events go to, 0 for box.input.screen */
    ecs_entity_t handler; /**< Interactive or InputBlocker entity that handles them, or 0 */
    ecs_entity_t view;    /**< View whose ray found target */
    ecs_entity_t pressed; /**< Target of the press while a button is held, 0 otherwise */
    ecs_entity_t hit;     /**< Nearest entity in the front most view that hit one, 0 for none */
    ecs_entity_t hit_view; /**< View whose ray found hit */
    vec3 point;           /**< Hit position of hit in its scene */
    float distance;       /**< Distance of point from the near plane of the view */
    vec2 cursor;          /**< Cursor in window points the pick was made at, the middle of the
                           *   window while Mouse.captured */
    ecs_entity_t captured; /**< Entity that captured the pointer with a press, 0 for none */
    vec2 drag;            /**< Cursor movement since the press while captured, else 0 */
    PointerCursor shape;  /**< Shape of the pointer cursor, from the Cursor on the path of target */
});

/** What a ray through a point of a view hits, the result of the script function
 * box.picking.pick(view, x, y).
 *
 * The point is in points of the surface the view renders to, origin at the top left, also for
 * a surface that renders into a texture. The ray stops at nothing but the scene of the view: it
 * ignores InputBlockers and the other views of the surface.
 */
ECS_STRUCT(PickHit, {
    bool valid;          /**< Whether the view has a ray through the point */
    ecs_entity_t entity; /**< Nearest entity the ray hits, 0 for none */
    vec3 point;          /**< Where the ray hits entity, in the scene of the view */
    float distance;      /**< Distance of point along the ray */
    vec3 origin;         /**< Point on the near plane of the camera the ray starts at */
    vec3 dir;            /**< Unit direction of the ray into the scene */
    ecs_entity_t area;   /**< pcg.Area of the instance placed on the GPU the ray hits first,
                          *   before entity, by the bounds of its meshes, 0 for none */
    uint64_t record;     /**< Id of that instance, which box.world.pcg.promote makes an
                          *   entity, 0 for none */
});

/** Where a point of the scene of a view is on its surface, the result of the script function
 * box.picking.project(view, point). The inverse of box.picking.pick, which gives the ray
 * through a point of the surface.
 */
ECS_STRUCT(ScreenPoint, {
    bool valid;  /**< Whether the view has a camera and the point is in front of it */
    float x;     /**< Points from the left of the surface, outside 0 to its width when the point
                  *   is outside the view */
    float y;     /**< Points from the top of the surface */
    float depth; /**< Distance of the point in front of the camera along its view direction */
});

/** Where a ray meets a plane, the result of the script function
 * box.picking.ray_plane(origin, dir, point, normal).
 */
ECS_STRUCT(RayPlaneHit, {
    bool valid;     /**< Whether the ray meets the plane in front of its origin */
    vec3 point;     /**< Where it meets the plane */
    float distance; /**< Distance of point along the ray */
});

/** The ground below a point of a scene, the result of the script function
 * box.picking.ground(entity, point) and of box_pick_ground.
 */
ECS_STRUCT(GroundHit, {
    bool valid;          /**< Whether there is ground below the point */
    bool known;          /**< Whether every terrain of the scene is resident at the point; where
                          *   one is not, the terrain is asked for it and a later call knows */
    ecs_entity_t entity; /**< The shape or the terrain the ground is of */
    vec3 point;          /**< Where the ground is */
    vec3 normal;         /**< Unit normal of the ground */
});

/** Get the world space ray through the cursor in a view, the ray picking casts in it.
 *
 * It follows only the camera of the view and the cursor of its surface (PickStatus.cursor), not
 * what the pick hit, InputBlockers or the views drawn over it, so an application can meet it
 * with its own geometry, such as the ground under the buildings of a scene or under a HUD.
 *
 * A view covers its whole surface, with a perspective or orthographic camera. Picking runs in
 * PreUpdate, so the systems of later phases get the ray of the cursor of the frame.
 *
 * @param world The world
 * @param view The view, an entity with View
 * @param origin Receives the point of the cursor on the near plane of the camera in world space,
 * unchanged when the function returns false
 * @param dir Receives the unit direction of the ray into the scene, unchanged on false
 * @return false when the view has no camera, its surface is not the one the cursor is on (see
 * Input.surface) or renders into a texture, no pointer event has arrived yet, or the cursor is
 * outside the view
 */
bool box_view_cursor_ray(
    const ecs_world_t *world,
    ecs_entity_t view,
    vec3 origin,
    vec3 dir);

/** Find what a ray hits in a scene as picking finds it: shapes by their triangles, UI elements
 * by their area, disabled entities and the subtree of ignore passed through. In a scene with
 * sectors the ray starts in the sector ignore carries (InSector), else in the one that holds it,
 * and hits only what the sectors it passes portals into own.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param origin Origin of the ray in world space
 * @param dir Direction of the ray, need not be normalized
 * @param max_distance Longest distance that counts, 0 for no limit
 * @param ignore Entity whose subtree the ray passes through, such as the body of a player, 0
 * for none
 * @param out Receives the hit; valid is false when the ray has no direction
 * @return Whether the ray hit an entity
 */
bool box_pick_ray(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 origin,
    const vec3 dir,
    float max_distance,
    ecs_entity_t ignore,
    PickHit *out);

/** Find the ground below a point of a scene: the highest of the surface of every Terrain of the
 * scene at the x and z of the point, and of the first shape a ray straight down from the point
 * hits, as picking finds it, passing through the subtree of ignore.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param point The point in world space
 * @param ignore Entity whose subtree the ray passes through, such as the entity placed on the
 * ground, 0 for none
 * @param out Receives the ground
 * @return Whether there is ground below the point
 */
bool box_pick_ground(
    ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 point,
    ecs_entity_t ignore,
    GroundHit *out);

/** Register the box.picking module.
 *
 * Also registers the async script function flecs.script.on.scroll(target), which resolves
 * with an EcsScriptMouseEvent whose delta is the wheel offset when the wheel moves over the
 * target, along the same path as the other pointer events.
 *
 * @param world The world
 */
void BoxPickingImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
