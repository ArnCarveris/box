/**
 * @file box/portal.h
 * @brief Components of a portal-room world: spaces, portals, occluders and sensors.
 *
 * A space is an extruded 2D outline, a portal a planar opening, open as far as its open state,
 * between the spaces on its two sides, an occluder a flat blocker and a sensor notices actors that
 * come near. A view draws only what its camera sees through open portals (CullSettings.portals).
 *
 * Positions are in the space of the entity's parent. The space outline, the portal and occluder
 * center and every normal are in that space too.
 */

#ifndef BOX_PORTAL_H
#define BOX_PORTAL_H

#include "types.h"
#include "space.h"

#ifdef BOX_PORTAL_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** What an opening is */
ECS_ENUM(PortalKind, {
    PortalKindDoor,   /**< Opening in a wall, a door */
    PortalKindWindow, /**< Opening in a wall, glazed */
    PortalKindHatch   /**< Opening in a floor or ceiling */
});

/** The way the cover of a partly open portal slid: the opening is clear on the other side */
ECS_ENUM(PortalSlide, {
    PortalSlideSide, /**< Along the width, toward its right */
    PortalSlideDown, /**< Along the height, down */
    PortalSlideUp    /**< Along the height, up */
});

/** A planar opening between two spaces, centered on the entity.
 *
 * The plane has the normal and extends size.x along the horizontal axis of the plane (for a
 * hatch, along x) and size.y along the other. The spaces on the two sides are front and back
 * when set, else found by probing along the normal. When one side holds no space it is the
 * outdoors. Spaces that share a position need front and back.
 *
 * @par A door in the hall's north wall:
 * @code
 * hall_corridor {
 *   Position: {0, 1.3, 10}
 *   VisPortal: {kind: Door, size: {2.4, 2.6}, normal: {0, 0, 1}}
 * }
 * @endcode
 */
ECS_STRUCT(VisPortal, {
    PortalKind kind;     /**< What the opening is */
    vec2 size;           /**< Width and height of the opening */
    vec3 normal;         /**< Normal of the plane, unit */
    bool glass;          /**< A pane fills the opening */
    vec4 glass_tint;     /**< Tint in x, y, z and opacity in w of the pane, 0 for the default
                          *   pane */
    float open;          /**< How far it is open, 0 shut to 1 open, 1 when not set: a door
                          *   writes it as it moves, scripts and game code may too */
    PortalSlide slide;   /**< Way its cover slid when it is partly open: light passes the part
                          *   it left clear */
    bool locked;         /**< A door cannot open it */
    bool pass_through;   /**< Actors walk through it without a door */
    bool double_side;    /**< It leads both ways whichever side the viewer is on */
    bool sky_only;       /**< It lets the sky through, not the space behind it */
    ecs_entity_t front;  /**< Space behind the normal, 0 to find it by probing */
    ecs_entity_t back;   /**< Space the normal points into, 0 to find it by probing */
    ecs_entity_t link;   /**< Portal at the other end of a warp, 0 for none: what passes its
                          *   front comes out of the front of the link, turned to face out of
                          *   it. Set on one end, the other links back. A warp leads from its
                          *   front only; back means nothing for it */
});

/** A flat blocker, centered on the entity, that hides what is behind it from the viewer.
 *
 * With auto_orient_y the plane turns about the vertical axis to face the viewer.
 */
ECS_STRUCT(VisOccluder, {
    vec2 size;           /**< Width and height */
    vec3 normal;         /**< Normal of the plane, unit */
    bool auto_orient_y;  /**< The plane turns about y to face the viewer */
});

/** Notices actors (PortalActor) of its scene that come near: near holds while one is within
 * radius of the entity. near changes with an OnSet, so a script that reads it runs again then.
 *
 * @par A door that opens for actors (the PortalDoor template adds the sensor itself):
 * @code
 * p_entry {
 *   Position: {0, 1.4, 0}
 *   VisPortal: {kind: Door, size: {2.2, 2.8}, normal: {0, 0, 1}}
 *   PortalDoor: {auto_open: true}
 * }
 * @endcode
 */
ECS_STRUCT(PortalSensor, {
    float radius;           /**< Distance at which it notices an actor, 0 for never */
    bool near;              /**< An actor is within the radius, read only */
});

/** What the camera of a view saw of the portal world of its scene in the last frame that was
 * extracted, set on the View entity of a view with CullSettings.portals. Read only.
 */
ECS_STRUCT(PortalStatus, {
    ecs_entity_t space;     /**< Space the traversal started in, 0 for the outdoors: the space
                             *   that holds the camera, or while frozen the one that held it
                             *   when it froze */
    ecs_entity_t current_space; /**< Space that holds the camera now, 0 for the outdoors: the
                             *   same as space unless frozen */
    int32_t spaces;         /**< Spaces the camera sees, the outdoors included */
    int32_t entries;        /**< Spaces as seen through a chain of portals: a space seen through
                             *   two portals counts twice */
    int32_t portals_tested; /**< Portals the traversal looked at */
    int32_t portals_passed; /**< Portals it looked through */
    int32_t portals_closed; /**< Portals that were shut */
    bool outdoors;          /**< The outdoors is seen */
    bool culling;           /**< The view culls by what was seen: false when the traversal ran
                             *   out of entries, so the view draws every space */
    bool frozen;            /**< The traversal is from where the camera was when
                             *   CullSettings.freeze_portals was set */
    bool truncated;         /**< The traversal ran out of entries */
});

/** Content a space streams: instances of the children of a prefab, created under a child
 * named content of the space, a budget of entities per frame (docs/portal.md).
 *
 * The space and what else is under it, such as its portals, floor and walls, is its shell and
 * stays while it is unloaded. A streamed space gives its shape and height, as its content is
 * not always there to derive them from.
 *
 * @par A room whose furniture streams in:
 * @code
 * prefab VaultContent { desk : Desk { Position: {20, 0, 5} } }
 * vault {
 *   VisSpace: {shape: [{15, 0}, {25, 0}, {25, 10}, {15, 10}], height: 3}
 *   SpaceSource: {prefab: VaultContent}
 * }
 * @endcode
 */
ECS_STRUCT(SpaceSource, {
    ecs_entity_t prefab;    /**< Prefab whose children are the content */
    float unload_after;     /**< Seconds unseen and without actors before it unloads, 0 for 10,
                             *   negative for never */
    int32_t budget;         /**< Entities created per frame, 0 for 64 */
    SpaceRequest request;   /**< What scripts ask of it, Auto by default */
});

/** Entries of PortalTree at most, the entries a traversal visits at most */
#define BOX_PORTAL_TREE_MAX (127)

/** A space as seen through a chain of portals, one entry of PortalTree */
ECS_STRUCT(PortalTreeEntry, {
    ecs_entity_t space;     /**< The space, 0 for the outdoors */
    ecs_entity_t via;       /**< Portal it was reached through, 0 for the space of the camera */
    int32_t depth;          /**< Portals between the camera and the space */
    bool sky_only;          /**< Only the sky is seen in it */
});

/** The portals the camera of a view looked through, set with PortalStatus on the View entity of
 * a view with CullSettings.portals when it changes. A parent comes before its children.
 * Read only.
 */
ECS_STRUCT(PortalTree, {
    int32_t count;          /**< Entries in use */
    PortalTreeEntry entries[127]; /**< The BOX_PORTAL_TREE_MAX entries, the first is the space of
                                   *   the camera */
});

/** Register the box.portal module.
 *
 * @param world The world
 */
void BoxPortalImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
