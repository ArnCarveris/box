/**
 * @file box/portal.h
 * @brief Components of a portal-room world: sectors, portals, occluders and sensors.
 *
 * A sector is an extruded 2D outline, a portal a planar opening, open as far as its open state,
 * between the sectors on its two sides, an occluder a flat blocker and a sensor notices actors that
 * come near. A view draws only what its camera sees through open portals (CullSettings.portals).
 *
 * Positions are in the space of the entity's parent. The sector outline, the portal and occluder
 * center and every normal are in that sector too.
 */

#ifndef BOX_PORTAL_H
#define BOX_PORTAL_H

#include "types.h"
#include "scene.h"

#ifdef BOX_PORTAL_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** The way the cover of a partly open portal slid: the opening is clear on the other side */
ECS_ENUM(PortalSlide, {
    PortalSlideSide, /**< Along the width, toward its right */
    PortalSlideDown, /**< Along the height, down */
    PortalSlideUp    /**< Along the height, up */
});

/** Marks a planar opening between two sectors, whose rectangle is its AreaRect (scene.h).
 *
 * It always has an AreaRect, PortalSides, PortalLink and PortalCover. PortalGlass glazes it,
 * PortalPassThrough and PortalSkyOnly change what a view sees through it.
 *
 * @par A door in the hall's north wall:
 * @code
 * hall_corridor {
 *   Position: {0, 1.3, 10}
 *   Portal
 *   AreaRect: {size: {2.4, 2.6}, normal: {0, 0, 1}}
 * }
 * @endcode
 */
extern ECS_TAG_DECLARE(Portal);

/** The sectors on the two sides of a Portal. A side left 0 is found by probing along the normal;
 * when it holds no sector it is the outdoors. Sectors that share a position need both named.
 */
ECS_STRUCT(PortalSides, {
    ecs_entity_t front;     /**< Sector behind the normal, 0 to find it by probing */
    ecs_entity_t back;      /**< Sector the normal points into, 0 to find it by probing */
});

/** Makes a Portal one end of a warp: what passes its front comes out of the front of the portal it
 * links to, turned to face out of it. Set on one end, the other links back. A warp leads from its
 * front only; PortalSides.back means nothing for it.
 */
ECS_STRUCT(PortalLink, {
    ecs_entity_t portal;    /**< Portal at the other end, 0 for no warp */
});

/** What covers a Portal, such as the panel of a door, which writes it as it moves; scripts and
 * game code may too */
ECS_STRUCT(PortalCover, {
    float open;             /**< How far it is open, 0 shut to 1 open, default 1 */
    PortalSlide slide;      /**< Way it slid when it is partly open: light passes the part it left
                             *   clear */
    float sound;            /**< Share of the sound that passes it while it is shut, muffled, 0 for
                             *   none, the default, to 1 for all of it */
});

/** A pane that fills a Portal and colors the light through it. Sound passes it as it does a shut
 * PortalCover. */
ECS_STRUCT(PortalGlass, {
    vec4 tint;              /**< Tint in x, y, z and opacity in w, 0 for the default pane */
});

/** Marks a Portal that does not narrow what is seen through it, where a room goes on in the next */
extern ECS_TAG_DECLARE(PortalPassThrough);

/** Marks a Portal that lets the sky through, not what stands outdoors behind it */
extern ECS_TAG_DECLARE(PortalSkyOnly);

/** Marks a flat blocker that hides what is behind it from the viewer, whose rectangle is its
 * AreaRect (scene.h), which it always has */
extern ECS_TAG_DECLARE(Occluder);

/** Marks an Occluder whose plane turns about the vertical axis to face the viewer */
extern ECS_TAG_DECLARE(OccluderFaceViewer);

/** Notices actors (PortalActor) of its scene that come near: near holds while one is within
 * radius of the entity. near changes with an OnSet, so a script that reads it runs again then.
 *
 * @par A door that opens for actors (the PortalDoor template adds the sensor itself):
 * @code
 * p_entry {
 *   Position: {0, 1.4, 0}
 *   Portal
 *   AreaRect: {size: {2.2, 2.8}, normal: {0, 0, 1}}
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
    ecs_entity_t sector;    /**< Sector the traversal started in, 0 for the outdoors: the sector
                             *   that holds the camera, or while frozen the one that held it
                             *   when it froze */
    ecs_entity_t current_sector; /**< Sector that holds the camera now, 0 for the outdoors: the
                             *   same as sector unless frozen */
    int32_t sectors;        /**< Sectors the camera sees, the outdoors included */
    int32_t entries;        /**< Sectors as seen through a chain of portals: a sector seen through
                             *   two portals counts twice */
    int32_t portals_tested; /**< Portals the traversal looked at */
    int32_t portals_passed; /**< Portals it looked through */
    int32_t portals_closed; /**< Portals that were shut */
    bool outdoors;          /**< The outdoors is seen */
    bool culling;           /**< The view culls by what was seen: false when the traversal ran
                             *   out of entries, so the view draws every sector */
    bool frozen;            /**< The traversal is from where the camera was when
                             *   CullSettings.freeze_portals was set */
    bool truncated;         /**< The traversal ran out of entries */
});

/** Entries of PortalTree at most, the entries a traversal visits at most */
#define BOX_PORTAL_TREE_MAX (127)

/** A sector as seen through a chain of portals, one entry of PortalTree */
ECS_STRUCT(PortalTreeEntry, {
    ecs_entity_t sector;    /**< The sector, 0 for the outdoors */
    ecs_entity_t via;       /**< Portal it was reached through, 0 for the sector of the camera */
    int32_t depth;          /**< Portals between the camera and the sector */
    bool sky_only;          /**< Only the sky is seen in it */
});

/** The portals the camera of a view looked through, set with PortalStatus on the View entity of
 * a view with CullSettings.portals when it changes. A parent comes before its children.
 * Read only.
 */
ECS_STRUCT(PortalTree, {
    int32_t count;          /**< Entries in use */
    PortalTreeEntry entries[127]; /**< The BOX_PORTAL_TREE_MAX entries, the first is the sector of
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
