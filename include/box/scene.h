/**
 * @file box/scene.h
 * @brief Scenes, and the sectors of a scene (box.view, docs/view.md and docs/sectors.md).
 *
 * A Scene is what a view draws: its shapes, its lights and the features of its shaders. A sector
 * (Sector) is a part of a scene that owns what stands in it: an extruded 2D outline, drawn with
 * the scene around it, through the portals that connect sectors (box/portal.h).
 *
 * What an entity belongs to is its (InSector, sector), so sectors that share a position stay apart.
 * How far a sector is loaded is its StreamingStatus (box/streaming.h).
 *
 * Positions are in the space of the entity's parent, and so is the outline of a sector.
 */

#ifndef BOX_SCENE_H
#define BOX_SCENE_H

#include "types.h"

#ifdef BOX_SCENE_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Material features of the terrain shader of a scene, which always draws the tiles of a
 * Terrain (box/terrain.h), all false by default for the smallest shader. A tile that needs a
 * feature that is off draws as if it did not have it. */
ECS_STRUCT(TerrainShaderFeatures, {
    bool texture_blend;     /**< Biome materials, else the tiles draw with their PbrTextures */
    bool triplanar;         /**< A TextureMapping blend above 0, else the hard projection */
    bool texture_layers;    /**< TextureLayers, else the tiles draw as without them */
    bool draw_range;        /**< The dither of a DrawRange, else the tiles do not fade */
});

/** Component added to scene root.
 * A view renders only the scene of its camera, lit by the lights of that scene.
 *
 * An entity belongs to its nearest ancestor with Scene (itself included), so scenes nest;
 * entities outside any Scene belong to the default scene, whose features the singleton holds.
 * A sector (Sector) is no Scene: what is in it belongs to the scene around it.
 *
 * Its members are the lighting features of every mesh shader of the scene (its MeshShaders,
 * box/material.h) and the features of its terrain shader, all false by default. A shape that
 * needs a feature that is off draws as if it did not have it.
 */
ECS_STRUCT(Scene, {
    bool baked;             /**< Probe volume irradiance with the visibility of the probes, for
                             *   the views with LightSettings.baked */
    bool reflections;       /**< Reflection probes, normalized by the probe volume with baked, for
                             *   the views with LightSettings.reflections */
    bool punctual_shadows;  /**< Shadows of the spot and point lights with a tile in the shadow
                             *   atlas, for the views with ShadowSettings.enabled */
    bool cookies;           /**< The LightCookie of the first directional light */
    bool environment;       /**< The prefiltered cubemap and SH ambient of the environment of a
                             *   view (LightSettings.environment), else the hemisphere ambient */
    bool aerial_perspective; /**< Aerial perspective of the Atmosphere on the 3D meshes, for the
                             *   views with LightSettings.atmosphere */
    bool planet_light;      /**< The sun of a PlanetAtmosphere attenuated by its transmittance on
                             *   the meshes at or below its entity, else they are lit as
                             *   without it */
    TerrainShaderFeatures terrain; /**< Material features of the terrain shader */
});

/** Surfaces of a sector, each the entity of a material prefab, 0 for the default */
ECS_STRUCT(SectorMaterials, {
    ecs_entity_t floor;    /**< Floor */
    ecs_entity_t wall;     /**< Inner side of the walls */
    ecs_entity_t ceiling;  /**< Ceiling */
    ecs_entity_t exterior; /**< Outer side of the walls, where the sector has an outside */
    ecs_entity_t roof;     /**< Roof above the ceiling */
});

/** A room: the outline in the sector's own frame, extruded from its origin up by height.
 *
 * Portals connect sectors; every portal with a sector on one side only opens to the outdoors.
 *
 * @par A room with a door to the outside:
 * @code
 * hall {
 *   Sector: {shape: [{-6, 0}, {6, 0}, {6, 10}, {-6, 10}], height: 5,
 *     ambient: {0.018, 0.018, 0.022}, hub: {0, 1.8, 5}}
 * }
 * @endcode
 *
 * A sector may have a LightSettings of its own (view.h): it replaces View.lighting in every view
 * whose eye is in the sector and that culls by portals, a warp's feed included. It is meant for a
 * world apart (apart) with another sky than the scene's: an environment for a background, no
 * atmosphere, and the lights of a Scene of its own (LightSettings.scene). It chooses for a whole
 * view, so a sector seen from another through a plain portal is lit as the eye's sector asks.
 */
ECS_STRUCT(Sector, {
    ecs_vec(vec2) shape;        /**< Outline corners in x and z, in either winding; left empty,
                                 *   the outline of the floor quads among its children */
    float height;               /**< Distance from the floor to the ceiling; left 0, the
                                 *   highest top of the upright quads among its descendants */
    vec3 ambient;               /**< Ambient light of the sector, linear */
    float sun;                  /**< Unshadowed sun on top of the sun through portals, for
                                 *   roofless sectors, default 0 */
    vec4 fog;                   /**< Fog color in x, y, z and density in w, density 0 for none */
    vec3 hub;                   /**< Point of the sector that routes between sectors */
    bool no_terrain;            /**< Marks a sector the terrain does not reach; the engine does
                                 *   not read it: a Terrain belongs to the outdoors, or to the
                                 *   sector its InSector names, for collision and picking alike */
    bool no_nav;                /**< Routes do not pass through the sector */
    bool apart;                 /**< A world apart, open to the sky: entered and left only
                                 *   through its portals and warps, never found where it stands
                                 *   (box_view_sector_at), so it may share its position with the
                                 *   outdoors; the sky shows over it and gives it the scene's
                                 *   ambient, its sun (sun) is unshadowed and what it owns casts
                                 *   no sun shadow */
});

/** An entity sensors notice when it comes near, a camera or a character. The sector it is in
 * owns it: its (InSector, sector) is found from its position when it appears, kept while that
 * sector holds it, and changes where it passes an open portal of the sector, so sectors that share
 * a position stay apart. An actor that appears with an (InSector, sector) keeps that sector while
 * the sector holds it.
 */
extern ECS_TAG_DECLARE(PortalActor);

/** Relationship to the sector that owns an entity: (InSector, sector), the target an entity with
 * Sector, or an entity with VisPortal for what stands in an opening, such as its frame, which
 * both sectors of the opening then own.
 *
 * An entity is owned by the target of its own InSector or of its nearest ChildOf ancestor that
 * has one; an entity under a Sector or a VisPortal without one closer is owned by that sector or
 * portal, so the panels of a door belong to both its sectors. A view that culls by portals draws an
 * owned shape only when it sees its sector through a portal and lights an owned light only then; an
 * unowned shape or light is outdoors.
 *
 * @par A desk of the hall, and the frame of the door between hall and corridor:
 * @code
 * desk : Desk { Position: {3.5, 0, 2.5}; (InSector, hall) }
 * hall_corridor_frame { Position: {0, 2.6, 10}; Box: {2.6, 0.2, 0.3}; (InSector, hall_corridor) }
 * @endcode
 */
extern ECS_TAG_DECLARE(InSector);

/** Marks an entity that owns what is under it unless something closer has an InSector: the
 * owner walk stops at it. Every Sector has it; a module whose component owns what stands in
 * it adds it with an (EcsWith, SectorOwner) on that component, as box.portal does for VisPortal.
 */
extern ECS_TAG_DECLARE(SectorOwner);

/** Get the scene an entity belongs to from the cached scene membership query.
 *
 * @param world The world
 * @param e The entity
 * @return The entity when it has Scene, else its nearest ancestor with Scene, 0 for the
 * default scene
 */
ecs_entity_t box_view_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the scene of an entity of a query result with an optional Scene(self|up) term.
 *
 * @param it The iterator
 * @param field Index of the Scene field
 * @param row Row of the entity in the result
 * @return The entity when it has Scene, else the source of the field, 0 for the default scene
 */
ecs_entity_t box_view_scene_field(
    const ecs_iter_t *it,
    int8_t field,
    int32_t row);

/** Find the sector an entity belongs to: the sector that owns it (InSector), as views, collision
 * and picking see it (docs/sectors.md).
 *
 * An actor's own (InSector, sector) is where it stands. An entity in an opening, which both of its
 * sectors own, gives the sector in front of the opening; box_view_sector_admits tells whether
 * either side owns it.
 *
 * An entity nothing owns is outdoors, wherever it stands: for the sector that holds a point, see
 * box_view_sector_at.
 *
 * @param world The world
 * @param e The entity
 * @return Entity of the sector, 0 for the outdoors
 */
ecs_entity_t box_view_sector_of(
    ecs_world_t *world,
    ecs_entity_t e);

/** Check whether an entity belongs to a sector: the test that keeps sectors apart. A system that
 * finds candidates by position (a query, a BVH, a ray) calls it on each one to treat only what
 * belongs to the sector it works in, as collision and picking do, without knowing about portals.
 *
 * It admits what the sector owns, what stands in an opening of the sector, and an entity whose
 * owner the index does not know yet.
 *
 * @param world The world
 * @param sector Entity of the sector, 0 for the outdoors
 * @param e The entity
 * @return Whether the entity belongs to the sector; true in a world without sectors
 */
bool box_view_sector_admits(
    ecs_world_t *world,
    ecs_entity_t sector,
    ecs_entity_t e);

/** Find the sector that holds a point.
 *
 * Sectors may share a position: this gives the lowest of them. What an entity belongs to is
 * box_view_sector_of.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Entity of the sector, 0 for the outdoors
 */
ecs_entity_t box_view_sector_at(
    ecs_world_t *world,
    ecs_entity_t scene,
    const float *p);


#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
