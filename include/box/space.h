/**
 * @file box/space.h
 * @brief Components of spaces: rooms that own what stands in them, and how far each is loaded.
 *
 * A space is an extruded 2D outline. What an entity belongs to is its (InSpace, space), so
 * spaces that share a position stay apart. Portals (box/portal.h) connect spaces; this module
 * does not know about them.
 *
 * Positions are in the space of the entity's parent. The space outline is in that space too.
 */

#ifndef BOX_SPACE_H
#define BOX_SPACE_H

#include "types.h"

#ifdef BOX_SPACE_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Surfaces of a space, each the entity of a material prefab, 0 for the default */
ECS_STRUCT(VisSpaceMaterials, {
    ecs_entity_t floor;    /**< Floor */
    ecs_entity_t wall;     /**< Inner side of the walls */
    ecs_entity_t ceiling;  /**< Ceiling */
    ecs_entity_t exterior; /**< Outer side of the walls, where the space has an outside */
    ecs_entity_t roof;     /**< Roof above the ceiling */
});

/** A room: the outline in the space's own frame, extruded from its origin up by height.
 *
 * Portals connect spaces; every portal with a space on one side only opens to the outdoors.
 *
 * @par A room with a door to the outside:
 * @code
 * hall {
 *   VisSpace: {shape: [{-6, 0}, {6, 0}, {6, 10}, {-6, 10}], height: 5,
 *     ambient: {0.018, 0.018, 0.022}, hub: {0, 1.8, 5}}
 * }
 * @endcode
 */
ECS_STRUCT(VisSpace, {
    ecs_vec(vec2) shape;        /**< Outline corners in x and z, in either winding; left empty,
                                 *   the outline of the floor quads among its children */
    float height;               /**< Distance from the floor to the ceiling; left 0, the
                                 *   highest top of the upright quads among its descendants */
    vec3 ambient;               /**< Ambient light of the space, linear */
    float sun;                  /**< Unshadowed sun on top of the sun through portals, for
                                 *   roofless spaces, default 0 */
    vec4 fog;                   /**< Fog color in x, y, z and density in w, density 0 for none */
    vec3 hub;                   /**< Point of the space that routes between spaces */
    bool no_terrain;            /**< Marks a space the terrain does not reach; the engine does
                                 *   not read it: a Terrain belongs to the outdoors, or to the
                                 *   space its InSpace names, for collision and picking alike */
    bool no_nav;                /**< Routes do not pass through the space */
    bool apart;                 /**< A world apart, open to the sky: entered and left only
                                 *   through its portals and warps, never found where it stands
                                 *   (box_space_at), so it may share its position with the
                                 *   outdoors; the sky shows over it and gives it the scene's
                                 *   ambient, its sun (sun) is unshadowed and what it owns casts
                                 *   no sun shadow */
});

/** An entity sensors notice when it comes near, a camera or a character. The space it is in
 * owns it: its (InSpace, space) is found from its position when it appears, kept while that
 * space holds it, and changes where it passes an open portal of the space, so spaces that share
 * a position stay apart. An actor that appears with an (InSpace, space) keeps that space while
 * the space holds it.
 */
extern ECS_TAG_DECLARE(PortalActor);

/** Relationship to the space that owns an entity: (InSpace, space), the target an entity with
 * VisSpace, or an entity with VisPortal for what stands in an opening, such as its frame, which
 * both spaces of the opening then own.
 *
 * An entity is owned by the target of its own InSpace or of its nearest ChildOf ancestor that
 * has one; an entity under a VisSpace or a VisPortal without one closer is owned by that space or
 * portal, so the panels of a door belong to both its spaces. A view that culls by portals draws an owned shape
 * only when it sees its space through a portal and lights an owned light only then; an unowned
 * shape or light is outdoors.
 *
 * @par A desk of the hall, and the frame of the door between hall and corridor:
 * @code
 * desk : Desk { Position: {3.5, 0, 2.5}; (InSpace, hall) }
 * hall_corridor_frame { Position: {0, 2.6, 10}; Box: {2.6, 0.2, 0.3}; (InSpace, hall_corridor) }
 * @endcode
 */
extern ECS_TAG_DECLARE(InSpace);

/** Marks an entity that owns what is under it unless something closer has an InSpace: the
 * owner walk stops at it. Every VisSpace has it; a module whose component owns what stands in
 * it adds it with an (EcsWith, SpaceOwner) on that component, as box.portal does for VisPortal.
 */
extern ECS_TAG_DECLARE(SpaceOwner);

/** Where the content of a space is in loading it */
ECS_ENUM(SpaceState, {
    SpaceStateUnloaded,  /**< Only its shell is in the world */
    SpaceStateLoading,   /**< Its content is being created and its assets load */
    SpaceStateLoaded,    /**< Its content is in the world */
    SpaceStateUnloading, /**< Its content is being deleted */
    SpaceStateFailed     /**< Its content could not be loaded: SpaceSource names no prefab */
});

/** How far a space is loaded, set on every VisSpace and VisPortal, read only.
 *
 * A space without a SpaceSource is Loaded. On a portal it is the status of its least loaded
 * side, so a door reads this[SpaceStatus]. It changes with an OnSet: scripts that read it rerun.
 *
 * A portal with a side that is not Loaded is shut: views do not look through it, an actor that
 * walks past it keeps its space until the space behind loads, and light does not cross it.
 */
ECS_STRUCT(SpaceStatus, {
    SpaceState state;       /**< Where the content is in loading */
    float progress;         /**< Part of the content created and of its assets loaded, 0 to 1 */
});

/** What a script asks of a streamed space */
ECS_ENUM(SpaceRequest, {
    SpaceRequestAuto,   /**< Load when a view sees a portal into it, a PortalSensor of one of
                         *   its portals is near or a PortalActor stands in it; unload when
                         *   unseen and empty for unload_after */
    SpaceRequestLoad,   /**< Load it and keep it loaded */
    SpaceRequestUnload  /**< Unload it and keep it unloaded */
});

/** Content a space streams: instances of the children of a prefab, created under a child
 * named content of the space, a budget of entities per frame (docs/portal.md). It is the
 * space's view of a StreamingSource (box/streaming.h), which box.portal keeps in step with it.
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
    char *file;             /**< Or a .flecs file whose top-level entities are the content,
                             *   when prefab is 0 (box/streaming.h) */
    float unload_after;     /**< Seconds unseen and without actors before it unloads, 0 for 10,
                             *   negative for never */
    int32_t budget;         /**< Entities created per frame, 0 for 64 */
    SpaceRequest request;   /**< What scripts ask of it, Auto by default */
});

/** Find the space an entity belongs to: the space that owns it (InSpace), as views, collision
 * and picking see it (docs/space.md).
 *
 * An actor's own (InSpace, space) is where it stands. An entity in an opening, which both of its
 * spaces own, gives the space in front of the opening; box_space_admits tells whether either
 * side owns it.
 *
 * An entity nothing owns is outdoors, wherever it stands: for the space that holds a point, see
 * box_space_at.
 *
 * @param world The world
 * @param e The entity
 * @return Entity of the space, 0 for the outdoors
 */
ecs_entity_t box_space_of(
    ecs_world_t *world,
    ecs_entity_t e);

/** Check whether an entity belongs to a space: the test that keeps spaces apart. A system that
 * finds candidates by position (a query, a BVH, a ray) calls it on each one to treat only what
 * belongs to the space it works in, as collision and picking do, without knowing about portals.
 *
 * It admits what the space owns, what stands in an opening of the space, and an entity whose
 * owner the index does not know yet.
 *
 * @param world The world
 * @param space Entity of the space, 0 for the outdoors
 * @param e The entity
 * @return Whether the entity belongs to the space; true in a world without spaces
 */
bool box_space_admits(
    ecs_world_t *world,
    ecs_entity_t space,
    ecs_entity_t e);

/** Find the space that holds a point.
 *
 * Spaces may share a position: this gives the lowest of them. What an entity belongs to is
 * box_space_of.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Entity of the space, 0 for the outdoors
 */
ecs_entity_t box_space_at(
    ecs_world_t *world,
    ecs_entity_t scene,
    const float *p);

/** Register the box.space module.
 *
 * @param world The world
 */
void BoxSpaceImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
