/**
 * @file render/lights.h
 * @brief Private state of the light extract, shared by lights.c and the light transitions of
 * lights_transition.c.
 */

#ifndef BOX_RENDER_LIGHTS_H
#define BOX_RENDER_LIGHTS_H

#include "bake.h"
#include "transitions.h"
#include "packet_light.h"
#include "packet_transition.h"
#include "../atmosphere/atmosphere.h"
#include "portal_lights.h"

/** Counters of the light extract of a world */
typedef struct box_render_lights_stats_t {
    int32_t scenes;             /**< Scenes that have lights */
    int32_t lights;             /**< Lights that light something, of every scene */
    int32_t culled;             /**< Point and spot lights no view of their scene sees */
    int64_t upload_bytes;       /**< Bytes the last extract uploaded into light buffers */
    int32_t shadow_tiles;       /**< Shadow atlas tiles of every scene */
    int32_t shadow_dropped;     /**< Shadow casting lights a view sees that got no tile */
} box_render_lights_stats_t;

/** Smallest range a light record of a transition writes, as a range of 0 is a directional
 * light */
#define BOX_LIGHTS_MIN_RANGE (0.001f)

/** Distance below which a point or spot light gets no brighter (LIGHT_MIN_DISTANCE of
 * attenuation.wgsl) */
#define BOX_LIGHTS_MIN_DISTANCE (0.01f)

/** Linear value of every display encoded channel value */
extern float box_lights_srgb[256];

/** The lists of lights of a scene, by the modes they hold */
typedef enum box_light_list_kind_t {
    BOX_LIGHTS_VIEW,        /**< Lights of the views: every light, or without the Baked ones */
    BOX_LIGHTS_CAPTURE,     /**< Mixed and Baked lights, of captures over a black ambient */
    BOX_LIGHTS_MIXED,       /**< Mixed lights, of captures over a previous pass */
    BOX_LIGHTS_BAKED,       /**< Baked lights, whose direct light the projection adds */
    BOX_LIGHTS_LISTS        /**< Number of lists */
} box_light_list_kind_t;

/** A list of lights of a scene and what its light buffer holds on the backend */
typedef struct box_light_list_t {
    uint32_t buffer;        /**< Handle of the light buffer, 0 before it is created */
    uint32_t capacity;      /**< Lights the light buffer holds, 0 when the backend lacks it */
    uint32_t directional;   /**< Directional lights at the start of lights */
    int32_t warped;         /**< Lights at the end of lights that were taken through a warp, which
                             *   no view counts: its sectors name those that shine into them */
    ecs_vec_t lights;       /**< box_render_light_t of this frame */
    ecs_vec_t entities;     /**< ecs_entity_t, the entity of each light of this frame */
    ecs_vec_t modes;        /**< uint8_t, the LightBakeMode of each light of this frame */
    ecs_vec_t sent;         /**< box_render_light_t the light buffer holds */
} box_light_list_t;

/** A light of an atmosphere: its sun or its moon */
typedef struct box_light_atmos_light_t {
    bool found;             /**< The light was collected in this frame */
    float direction[3];     /**< Normalized direction toward the light */
    float color[3];         /**< Color of the light before the transmittance */
    float transmittance[3]; /**< Transmittance from the ground altitude toward the light */
    float fade;             /**< Fade of its disk at the horizon */
    float attenuated[3];    /**< Color times the transmittance and the fade, for the moon also
                             *   its illumination */
} box_light_atmos_light_t;

/** The Atmosphere of a scene in this frame */
typedef struct box_light_atmos_t {
    ecs_entity_t entity;    /**< Entity with the Atmosphere, 0 when the scene has none */
    const char *error;      /**< Why its values are invalid, NULL when they are valid */
    Atmosphere value;       /**< Its values */
    box_atmos_medium_t medium; /**< Its medium, set when it is valid */
    box_light_atmos_light_t sun; /**< The sun */
    box_light_atmos_light_t moon; /**< The moon */
    float moon_illumination; /**< Lit fraction of the moon, 0 without a sun or a moon */
} box_light_atmos_t;

/** A directional light of a scene in this frame, as its entity sets it */
typedef struct box_light_sun_t {
    ecs_entity_t entity;    /**< The light entity */
    box_render_light_t light; /**< The light before any attenuation */
} box_light_sun_t;

/** A shadow casting spot or point light of the view list of a scene in this frame */
typedef struct box_light_caster_t {
    ecs_entity_t entity;    /**< The light entity */
    int32_t index;          /**< Index of the light in the view list */
    int32_t resolution;     /**< SpotLight.shadow_resolution or PointLight.shadow_resolution */
    float range;            /**< Range of the tile: that of the light, or while it transitions
                             *   the largest range it renders, so the tile does not change
                             *   in every frame of the transition */
    float outer;            /**< Outer half angle in degrees of a spot light, the largest one
                             *   it renders while it transitions */
    bool point;             /**< A point light, whose tile is octahedral unless via is set */
    uint32_t via;           /**< Of the light (box_render_light_t) */
} box_light_caster_t;

/** A tile the shadow atlas of a scene holds, as it last rendered or kept it */
typedef struct box_light_tile_t {
    ecs_entity_t light;     /**< Entity of the light */
    int32_t resolution;     /**< Its shadow_resolution */
    bool point;             /**< A point light tile */
    uint32_t via;           /**< Of the light (box_render_light_t) */
    box_render_shadow_record_t record; /**< Its record, which holds the projection and place */
} box_light_tile_t;

/** The shadow atlas of a scene and what the backend holds of it */
typedef struct box_light_atlas_t {
    ShadowAtlas settings;   /**< ShadowAtlas of the scene this frame, resolved */
    bool found;             /**< The scene has a ShadowAtlas this frame */
    uint32_t handle;        /**< Handle of the atlas and its tile buffer, 0 while it has none */
    int32_t resolution;     /**< Edge the backend has the atlas at, 0 when it lacks it */
    float min_texels;       /**< ShadowAtlas.min_caster_texels the tiles rendered with */
    bool buffer;            /**< The backend has the tile buffer */
    ecs_vec_t records;      /**< box_render_shadow_record_t of this frame */
    ecs_vec_t tiles;        /**< box_render_shadow_tile_t of this frame, as records, then
                             *   the ones beyond the warps */
    ecs_vec_t sent;         /**< box_render_shadow_record_t the tile buffer holds */
    ecs_vec_t known;        /**< box_light_tile_t, the tiles of the last frame, which the atlas
                             *   holds */
} box_light_atlas_t;

/** The TimeOfDay of a scene in this frame */
typedef struct box_light_tod_t {
    ecs_entity_t entity;    /**< Entity with the TimeOfDay, 0 when the scene has none */
    ecs_entity_t sun;       /**< TimeOfDay.sun, 0 for the first directional light */
    ecs_entity_t moon;      /**< TimeOfDay.moon, 0 for none */
    bool sun_found;         /**< The sun was collected in this frame */
    bool moon_found;        /**< The moon was collected in this frame */
} box_light_tod_t;

/** The lights of one scene, or of an apart sector of it that has a sun or a sky of its own
 * (box_sector_place): its directional lights, Atmosphere and TimeOfDay are only here, everything
 * else is that of the scene */
typedef struct box_light_scene_t {
    ecs_entity_t scene;     /**< Scene root, 0 for the default scene, or the apart sector */
    ecs_entity_t root;      /**< Scene root of the apart sector, else scene */
    dvec3 origin;           /**< Render origin of the frame the light positions are relative to */
    bool has_lights;        /**< The scene has a light entity, even one that lights nothing */
    bool has_ambient;       /**< The scene has an AmbientLight */
    bool baking;            /**< The scene has LightBake, so bake modes apply */
    bool split;             /**< Baking with a light that is not Mixed: the capture, mixed and
                             *   baked lists are kept, else the captures use the view list */
    bool atmos_unlit;       /**< A scene without light entities with a valid atmosphere: its
                             *   views get its empty view list rather than the default sun */
    box_light_atmos_t atmos; /**< The atmosphere of the scene */
    box_light_tod_t tod;    /**< The time of day of the scene */
    float sky[3];           /**< Linear ambient light from above, summed */
    float ground[3];        /**< Linear ambient light from below, summed */
    box_light_list_t lists[BOX_LIGHTS_LISTS]; /**< The lists, by box_light_list_kind_t */
    ecs_vec_t casters;      /**< box_light_caster_t, the shadow casting spot and point lights
                             *   of this frame */
    ecs_vec_t suns;         /**< box_light_sun_t, the directional lights of this frame */
    box_light_atlas_t atlas; /**< The shadow atlas of the scene */
} box_light_scene_t;

/** A list of a scene without the lights of the sectors a place does not show, which light the
 * captures of the probes of that place */
typedef struct box_light_placed_t {
    ecs_entity_t scene;     /**< Scene of the list (box_light_scene_t.scene) */
    box_light_list_kind_t kind; /**< The list it was taken from */
    uint32_t key;           /**< Key of the place (box_render_place_t.key) */
    bool sun;               /**< It holds the directional lights of the list */
    bool used;              /**< Captures asked for it since the last light extract */
    box_light_list_t list;  /**< The lights */
} box_light_placed_t;

/** A view that point and spot lights of its scene are culled against */
typedef struct box_light_cull_view_t {
    ecs_entity_t scene;     /**< Scene whose lights the view shades with */
    box_render_frustum_t frustum; /**< Frustum of the view */
    vec3 eye;               /**< Position of its camera */
    float pixels;           /**< Pixels per world unit at a distance of 1 for a perspective
                             *   camera, 0 to cull by the frustum only */
    bool rendered;          /**< The view renders this frame: the view of a texture surface
                             *   whose schedule skips keeps no light on */
} box_light_cull_view_t;

/** Main thread state of the light extract */
typedef struct box_render_lights_t {
    dvec3 origin;           /**< Render origin of the frame (box_render_origin) */
    ecs_query_t *directional;   /**< Entities with DirectionalLight */
    ecs_query_t *point;         /**< Entities with PointLight */
    ecs_query_t *spot;          /**< Entities with SpotLight */
    ecs_query_t *ambient;       /**< Entities with AmbientLight */
    ecs_query_t *bakes;         /**< Entities with LightBake */
    ecs_query_t *atlases;       /**< Entities with ShadowAtlas */
    ecs_query_t *atmospheres;   /**< Entities with Atmosphere, NULL without box.atmosphere */
    ecs_query_t *times;         /**< Entities with TimeOfDay, NULL without box.atmosphere */
    box_render_transitions_t *transitions; /**< State of the transition extract, which lists
                                 *   the lights that transition, NULL without it */
    ecs_vec_t scenes;           /**< box_light_scene_t */
    ecs_vec_t placed;           /**< box_light_placed_t, the lights of captures in sectors */
    ecs_map_t lookup;           /**< Scene root or apart sector plus one to the index of its
                                 *   scene plus one */
    box_render_handles_t buffers; /**< Light buffer handles */
    box_render_handles_t atlas_handles; /**< Shadow atlas handles */
    ecs_vec_t requests;         /**< box_render_shadow_request_t, scratch of the allocation */
    ecs_vec_t beyond;           /**< box_render_shadow_tile_t, scratch: tiles beyond the warps */
    ecs_vec_t places;           /**< box_render_shadow_place_t, scratch of the allocation */
    ecs_vec_t order;            /**< box_render_shadow_order_t, scratch of the allocation */
    ecs_vec_t candidates;       /**< int32_t, scratch: the spot of each request */
    ecs_vec_t views;            /**< int32_t, scratch: the views that sample an atlas */
    ecs_vec_t *regions;         /**< box_render_shadow_region_t the shadow casters changed since
                                 *   the last extract, NULL without the draw extract */
    bool uncached;              /**< Every tile renders every frame, see box_render_shadow_cache */
    bool default_sent;          /**< The backend has the buffer of the default sun */
    int32_t generation;         /**< Generation of the packets the state was sent with */
    ecs_vec_t cull_views;       /**< box_light_cull_view_t, the views of this frame */
    box_render_portal_lights_t *portals; /**< What the views see of the sectors of portal-room
                                 *   scenes, which culls and shades their lights */
    bool cull;                  /**< Lights are culled in this frame: no reflection probe or
                                 *   planar reflection renders the lights of a scene beyond its
                                 *   views */
    box_render_lights_stats_t stats; /**< Counters of the last extract */
} box_render_lights_t;

/** Find the views the point and spot lights are culled against in this frame, from the views of
 * the packet, and whether lights are culled at all.
 *
 * @param world The world
 * @param l The state
 * @param p The packet, with the views of the frame
 */
void box_lights_cull_views(
    ecs_world_t *world,
    box_render_lights_t *l,
    const box_render_packet_t *p);

/** Check whether no view of a scene can see what a point or spot light lights: its range sphere
 * is outside the frustum of every view of the scene, or smaller than BOX_LIGHTS_CULL_PIXELS. A
 * scene without views or that bakes keeps its lights.
 *
 * @param l The state
 * @param s The scene of the light
 * @param transform World transform of the light
 * @param range Range of the light before the scale of its transform
 * @param owner Sector or portal that owns the light (box_sector_owner), 0 for the outdoors
 * @return Whether the light is culled
 */
bool box_lights_culled(
    box_render_lights_t *l,
    const box_light_scene_t *s,
    const WorldTransform *transform,
    float range,
    ecs_entity_t owner);

/** Find the lights of a scene, adding an entry when it has none.
 *
 * @param l The state
 * @param scene The scene root
 * @return The scene, valid until the next entry is added
 */
box_light_scene_t* box_lights_ensure(
    box_render_lights_t *l,
    ecs_entity_t scene);

/** Write the linear color of a light, scaled by its intensity: the irradiance it gives a
 * surface facing it, which a Lambert surface reflects as albedo / pi times that.
 *
 * @param rgb Color of the light, NULL for white
 * @param intensity Irradiance scale
 * @param out Receives the color
 */
void box_lights_color(
    const Rgb *rgb,
    float intensity,
    float *out);

/** Write the cone falloff of a spot light.
 *
 * @param inner Full intensity half angle in degrees
 * @param outer Zero intensity half angle in degrees
 * @param out The light, receives spot_scale and spot_offset
 */
void box_lights_cone(
    float inner,
    float outer,
    box_render_light_t *out);

/** Prepare the empty shadow atlas state of a scene.
 *
 * @param s The scene
 */
void box_lights_atlas_init(
    box_light_scene_t *s);

/** Free the shadow atlas state of a scene; its atlas is released by the caller.
 *
 * @param s The scene
 */
void box_lights_atlas_fini(
    box_light_scene_t *s);

/** Destroy the shadow atlas of a scene and its tile buffer when it has them.
 *
 * @param l The state
 * @param s The scene
 * @param p The packet, receives the destroys
 */
void box_lights_atlas_release(
    box_render_lights_t *l,
    box_light_scene_t *s,
    box_render_packet_t *p);

/** Allocate the shadow tiles of every scene and send its atlas, before the light buffers are
 * sent, since the lights hold the index of their tile records.
 *
 * Takes the regions of the shadow casters that changed since the last extract and has the
 * draw extract record them while a scene has a tile the atlas keeps.
 *
 * @param world The world
 * @param l The state
 * @param p The packet
 */
void box_lights_shadows(
    ecs_world_t *world,
    box_render_lights_t *l,
    box_render_packet_t *p);

/** Find the lights of a scene.
 *
 * @param l The state
 * @param scene The scene root
 * @return Index of the scene, -1 when it has no entry
 */
int32_t box_lights_find(
    box_render_lights_t *l,
    ecs_entity_t scene);

/** Add a point or spot light to its scene, with its tile when it casts shadows. A light that
 * transitions is added while its target lights nothing, as it renders on its way.
 *
 * @param s The scene
 * @param e The light entity
 * @param transform Its world transform
 * @param rgb Its color, NULL for white
 * @param point The light when it is a point light, else NULL
 * @param spot The light when it is a spot light, else NULL
 * @param lt Its transition in this frame, NULL for none
 */
void box_lights_punctual(
    box_light_scene_t *s,
    ecs_entity_t e,
    const WorldTransform *transform,
    const Rgb *rgb,
    const PointLight *point,
    const SpotLight *spot,
    const box_render_light_transition_t *lt);

/** Check whether a light of a list transitions in this frame.
 *
 * @param l The state
 * @param s The list
 * @return Whether the transition extract lists one of its lights
 */
bool box_lights_list_transitions(
    const box_render_lights_t *l,
    const box_light_list_t *s);

/** Send a light record for every light of a light buffer upload that transitions.
 *
 * @param l The state
 * @param s The list
 * @param p The packet
 * @param data Packet data offset of the upload
 */
void box_lights_send_transitions(
    const box_render_lights_t *l,
    const box_light_list_t *s,
    box_render_packet_t *p,
    uint32_t data);

/** Collect the point and spot lights that render their way out after an on_remove: their
 * entity no longer has the light, the transition extract keeps its neutral value.
 *
 * @param world The world
 * @param l The state
 */
void box_lights_collect_leaving(
    ecs_world_t *world,
    box_render_lights_t *l);

/** Prepare an empty list of lights.
 *
 * @param list The list
 */
void box_lights_list_init(
    box_light_list_t *list);

/** Free a list of lights; its light buffer is released by the caller.
 *
 * @param list The list
 */
void box_lights_list_fini(
    box_light_list_t *list);

/** Empty a list of lights for a new frame, keeping its light buffer.
 *
 * @param list The list
 */
void box_lights_list_clear(
    box_light_list_t *list);

/** Append a light to a list.
 *
 * @param list The list
 * @param e The light entity
 * @param mode The bake mode of the light
 * @param light The light, directional when its range is 0
 */
void box_lights_append(
    box_light_list_t *list,
    ecs_entity_t e,
    LightBakeMode mode,
    const box_render_light_t *light);

/** Send the light buffer of a list when the backend lacks it or it changed, with a handle of
 * the light buffers of the state.
 *
 * @param l The state
 * @param s The list
 * @param p The packet
 */
void box_lights_send_list(
    box_render_lights_t *l,
    box_light_list_t *s,
    box_render_packet_t *p);

/** Destroy the light buffer of a list when it has one.
 *
 * @param l The state
 * @param list The list
 * @param p The packet, receives the destroy of the light buffer
 */
void box_lights_release(
    box_render_lights_t *l,
    box_light_list_t *list,
    box_render_packet_t *p);

/** Point view lights at the light buffer of a list: its handle, its lights and the first
 * directional light as the sun.
 *
 * @param list The list
 * @param out Receives the lights, the ambient left as it is
 */
void box_lights_list_view(
    const box_light_list_t *list,
    box_render_view_lights_t *out);

/** Register the system that sends the lights of every scene and the lights of every view.
 *
 * Lights are collected per scene into a light buffer that is uploaded when it changed; every
 * view of the packet gets the buffer and the ambient light of the scene of its camera, and a
 * lit view with LightSettings.fog_volumes the FogVolumes of that scene in its frustum.
 *
 * @param world The world
 */
void box_render_lights_init(
    ecs_world_t *world);

/** Read the counters of the light extract of a world.
 *
 * @param world The world
 * @param stats Receives the counters
 */
void box_render_lights_stats(
    const ecs_world_t *world,
    box_render_lights_stats_t *stats);

/** Write a light of a light buffer again from the values a transition renders, as the light
 * extract does: its color from Rgb and intensity times the record scale, the range of a point or
 * spot light, the cone of a spot light. Position, direction and shadow tile stay; resolver only.
 *
 * @param target The target of the light record
 * @param values The rendered intensity, range, inner and outer angle
 * @param rgb The rendered Rgb, white when the target has none
 * @param light The light, patched
 */
void box_render_lights_patch(
    const box_render_transition_light_t *target,
    const float *values,
    const Rgb *rgb,
    box_render_light_t *light);

/** Get the diffuse light of a room on a level surface that faces up: the ambient light of its
 * sector and its point and spot lights, without their shadows, as a Lambert surface of color 1
 * reflects them. Lights that shine in through a portal are left out.
 *
 * @param world The world, after its light extract
 * @param scene Scene whose lights light it
 * @param index The sector index
 * @param sector Index of the sector of the room, above 0
 * @param point Point of the surface, relative to the render origin
 * @param out Receives the light
 */
void box_render_lights_up(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const box_sector_index_t *index,
    int32_t sector,
    const float *point,
    vec3 out);

/** Get the state of the light extract of a world, valid as long as the world.
 *
 * @param world The world
 * @return The state, NULL without the light extract
 */
const void* box_render_lights_state(
    const ecs_world_t *world);

/** Make the light extract attenuate the sun and moon of the scenes with an Atmosphere and
 * write their AtmosphereStatus, called by the import of box.atmosphere.
 *
 * @param world The world
 */
void box_render_lights_atmosphere(
    ecs_world_t *world);

/** Get the sun of the valid atmosphere of a scene as the light extract of this frame found it.
 *
 * @param state The state of the light extract, see box_render_lights_state
 * @param scene The scene, 0 for the default scene
 * @param direction Receives the normalized direction toward the sun
 * @param color Receives its linear color times intensity, before the transmittance
 * @return Whether the scene has a valid atmosphere and a sun
 */
bool box_render_lights_atmos_sun(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color);

/** Get the sun of a PlanetAtmosphere as the light extract of this frame found it: a
 * DirectionalLight of a scene with its top of atmosphere values, which no atmosphere attenuated.
 *
 * @param state The state of the light extract, see box_render_lights_state
 * @param scene The scene, 0 for the default scene
 * @param light The DirectionalLight entity, 0 for the first one of the scene
 * @param direction Receives the normalized direction toward the light
 * @param color Receives its linear color times intensity
 * @return Whether the scene has the light
 */
bool box_render_lights_planet_sun(
    const void *state,
    ecs_entity_t scene,
    ecs_entity_t light,
    float *direction,
    float *color);

/** Get the moon of the valid atmosphere of a scene as the light extract of this frame found it.
 *
 * @param state The state of the light extract, see box_render_lights_state
 * @param scene The scene, 0 for the default scene
 * @param direction Receives the normalized direction toward the moon
 * @param color Receives its linear color times intensity, before the transmittance
 * @param illumination Receives its lit fraction, 0 without a sun
 * @return Whether the scene has a valid atmosphere and a moon
 */
bool box_render_lights_atmos_moon(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color,
    float *illumination);

/** Get the main light of the valid atmosphere of a scene as the light extract of this frame
 * attenuated it: the sun or the moon, whichever is brighter after the transmittance and the
 * horizon fade, the sun by day and the moon by night.
 *
 * @param state The state of the light extract, see box_render_lights_state
 * @param scene The scene, 0 for the default scene
 * @param direction Receives the normalized direction toward the light
 * @param color Receives its linear color times intensity, times the transmittance and
 * the horizon fade, and for the moon its illumination
 * @param fade Receives the fade of its disk at the horizon
 * @param moon Receives whether the light is the moon
 * @return Whether the scene has a valid atmosphere with a sun or a moon
 */
bool box_render_lights_atmos_main(
    const void *state,
    ecs_entity_t scene,
    float *direction,
    float *color,
    float *fade,
    bool *moon);

/** Make the light extract attenuate the sun and moon of the scenes with a TimeOfDay and no
 * Atmosphere by the fallback of the time of day, called by the import of box.atmosphere.
 *
 * @param world The world
 */
void box_render_lights_time_of_day(
    ecs_world_t *world);

/** Make the light extract of a world render every shadow atlas tile every frame instead of only
 * the tiles that changed, for tests that compare both. Applies from the next extract.
 *
 * @param world The world
 * @param enabled Whether tiles that did not change are kept
 * @return Whether the world has the light extract
 */
bool box_render_shadow_cache(
    ecs_world_t *world,
    bool enabled);

/** Get the shadow atlas of a scene as the light extract of this frame left it.
 *
 * @param state The state of the light extract, see box_render_lights_state
 * @param scene The scene, 0 for the default scene
 * @param handle Receives the handle of the atlas and its tile buffer, 0 for none
 * @return Tile records of the atlas, 0 when the scene has none
 */
uint32_t box_render_lights_atlas(
    const void *state,
    ecs_entity_t scene,
    uint32_t *handle);

/** Get the transition of a light in this frame.
 *
 * Returns at once in a frame without a light transition, so lights of a world that does not
 * transition them cost a compare.
 *
 * @param s The state of the transition extract, NULL for none
 * @param entity The light entity
 * @return The transition, NULL for none
 */
const box_render_light_transition_t* box_render_transitions_light(
    const box_render_transitions_t *s,
    ecs_entity_t entity);

/** Get every light transition of this frame.
 *
 * @param s The state of the transition extract, NULL for none
 * @param out Receives the transitions
 * @return Their number
 */
int32_t box_render_transitions_lights(
    const box_render_transitions_t *s,
    const box_render_light_transition_t **out);

#endif
