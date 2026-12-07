/**
 * @file box/portal.h
 * @brief Components of a portal-room world: areas, portals, occluders and sensors.
 *
 * An area is an extruded 2D outline, a portal a planar opening, open as far as its open state,
 * between the areas on its two sides, an occluder a flat blocker and a sensor notices actors that
 * come near. A view draws only what its camera sees through open portals (CullSettings.portals).
 *
 * Positions are in the space of the entity's parent. The area outline, the portal and occluder
 * center and every normal are in that space too.
 */

#ifndef BOX_PORTAL_H
#define BOX_PORTAL_H

#include "types.h"

#ifdef BOX_PORTAL_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Surfaces of an area, each the entity of a material prefab, 0 for the default */
ECS_STRUCT(VisAreaMaterials, {
    ecs_entity_t floor;    /**< Floor */
    ecs_entity_t wall;     /**< Inner side of the walls */
    ecs_entity_t ceiling;  /**< Ceiling */
    ecs_entity_t exterior; /**< Outer side of the walls, where the area has an outside */
    ecs_entity_t roof;     /**< Roof above the ceiling */
});

/** A room: the outline in the area's own space, extruded from its origin up by height.
 *
 * Portals connect areas; every portal with an area on one side only opens to the outdoors.
 *
 * @par A room with a door to the outside:
 * @code
 * hall {
 *   VisArea: {shape: [{-6, 0}, {6, 0}, {6, 10}, {-6, 10}], height: 5,
 *     ambient: {0.018, 0.018, 0.022}, hub: {0, 1.8, 5}}
 * }
 * @endcode
 */
ECS_STRUCT(VisArea, {
    ecs_vec(vec2) shape;        /**< Outline corners in x and z, in either winding; left empty,
                                 *   the outline of the floor quads among its children */
    float height;               /**< Distance from the floor to the ceiling; left 0, the
                                 *   highest top of the upright quads among its descendants */
    vec3 ambient;               /**< Ambient light of the area, linear */
    float sun;                  /**< Unshadowed sun on top of the sun through portals, for
                                 *   roofless areas, default 0 */
    vec4 fog;                   /**< Fog color in x, y, z and density in w, density 0 for none */
    vec3 hub;                   /**< Point of the area that routes between areas */
    bool no_terrain;            /**< The terrain does not cut into the area */
    bool no_nav;                /**< Routes do not pass through the area */
});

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

/** A planar opening between two areas, centered on the entity.
 *
 * The plane has the normal and extends size.x along the horizontal axis of the plane (for a
 * hatch, along x) and size.y along the other. The areas on the two sides are found by probing
 * along the normal. When one side holds no area it is the outdoors.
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
    bool sky_only;       /**< It lets the sky through, not the area behind it */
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

/** An entity sensors notice when it comes near, a camera or a character. The area that holds
 * its position owns it: its (InArea, area) follows it from area to area.
 */
extern ECS_TAG_DECLARE(PortalActor);

/** Relationship to the area that owns an entity: (InArea, area), the target an entity with
 * VisArea, or an entity with VisPortal for what stands in an opening, such as its frame, which
 * both areas of the opening then own.
 *
 * An entity is owned by the target of its own InArea or of its nearest ChildOf ancestor that
 * has one; an entity under a VisArea or a VisPortal without one closer is owned by that area or
 * portal, so the panels of a door belong to both its areas. A view that culls by portals draws an owned shape
 * only when it sees its area through a portal and lights an owned light only then; an unowned
 * shape or light is outdoors.
 *
 * @par A desk of the hall, and the frame of the door between hall and corridor:
 * @code
 * desk : Desk { Position: {3.5, 0, 2.5}; (InArea, hall) }
 * hall_corridor_frame { Position: {0, 2.6, 10}; Box: {2.6, 0.2, 0.3}; (InArea, hall_corridor) }
 * @endcode
 */
extern ECS_TAG_DECLARE(InArea);

/** What the camera of a view saw of the portal world of its scene in the last frame that was
 * extracted, set on the View entity of a view with CullSettings.portals. Read only.
 */
ECS_STRUCT(PortalStatus, {
    ecs_entity_t area;      /**< Area the traversal started in, 0 for the outdoors: the area
                             *   that holds the camera, or while frozen the one that held it
                             *   when it froze */
    ecs_entity_t current_area; /**< Area that holds the camera now, 0 for the outdoors: the
                             *   same as area unless frozen */
    int32_t areas;          /**< Areas the camera sees, the outdoors included */
    int32_t entries;        /**< Areas as seen through a chain of portals: an area seen through
                             *   two portals counts twice */
    int32_t portals_tested; /**< Portals the traversal looked at */
    int32_t portals_passed; /**< Portals it looked through */
    int32_t portals_closed; /**< Portals that were shut */
    bool outdoors;          /**< The outdoors is seen */
    bool culling;           /**< The view culls by what was seen: false when the traversal ran
                             *   out of entries, so the view draws every area */
    bool frozen;            /**< The traversal is from where the camera was when
                             *   CullSettings.freeze_portals was set */
    bool truncated;         /**< The traversal ran out of entries */
});

/** Entries of PortalTree at most, the entries a traversal visits at most */
#define BOX_PORTAL_TREE_MAX (127)

/** An area as seen through a chain of portals, one entry of PortalTree */
ECS_STRUCT(PortalTreeEntry, {
    ecs_entity_t area;      /**< The area, 0 for the outdoors */
    ecs_entity_t via;       /**< Portal it was reached through, 0 for the area of the camera */
    int32_t depth;          /**< Portals between the camera and the area */
    bool sky_only;          /**< Only the sky is seen in it */
});

/** The portals the camera of a view looked through, set with PortalStatus on the View entity of
 * a view with CullSettings.portals when it changes. A parent comes before its children.
 * Read only.
 */
ECS_STRUCT(PortalTree, {
    int32_t count;          /**< Entries in use */
    PortalTreeEntry entries[127]; /**< The BOX_PORTAL_TREE_MAX entries, the first is the area of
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
