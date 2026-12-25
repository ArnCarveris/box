/**
 * @file render/portal_lights.h
 * @brief Lighting of portal-room scenes in the light extract: the sector of every point and spot
 * light, the lights no view can see through portals, and the shading block of every view.
 *
 * Each frame every perspective view of a scene with sectors walks the sectors its camera sees
 * (box_portal_traverse). A light in a sector no view sees, which cannot shine into a seen sector
 * through open portals either, is culled.
 */

#ifndef BOX_RENDER_PORTAL_LIGHTS_H
#define BOX_RENDER_PORTAL_LIGHTS_H

#include "render.h"
#include "packet_light.h"
#include "../portal/shading.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Aspect ratio of the traversal frustum of a view, wide enough for any surface */
#define BOX_RENDER_PORTAL_LIGHTS_ASPECT (4.0f)

/** What one view of the packet sees of the sectors of its scene */
typedef struct box_render_portal_view_t {
    ecs_entity_t scene;     /**< Scene of its camera */
    bool walked;            /**< Its traversal ran and saw every sector it reaches */
    box_portal_camera_t camera; /**< The camera of its traversal */
    box_portal_vis_t vis;   /**< What its camera saw */
    bool *seen;             /**< Per sector of the index, whether it is seen, NULL when not
                             *   walked */
    int32_t seen_count;     /**< Sectors seen has room for */
} box_render_portal_view_t;

/** The opening a light taken through a warp shines out of, relative to the render origin */
typedef struct box_render_portal_opening_t {
    vec3 center;            /**< Center */
    vec3 right;             /**< Half its width along its width */
    vec3 up;                /**< Half its height along its height */
    mat4 warp;              /**< Takes a point of the lamp's side to this one */
} box_render_portal_opening_t;

/** Lighting of the portal-room scenes in one frame */
typedef struct box_render_portal_lights_t {
    const box_portal_index_t *index; /**< The index, NULL when the world has no sectors */
    ecs_vec_t views;        /**< box_render_portal_view_t, one per view of the packet */
    ecs_vec_t apertures;    /**< box_portal_aperture_t, the openings of the portals */
    ecs_vec_t lights;       /**< box_portal_light_t, scratch of the shading blocks */
    dvec3 origin;           /**< Render origin of the packet, which its lights and cameras are
                             *   relative to while the index is in world space */
} box_render_portal_lights_t;

/** Create the state.
 *
 * @return The state
 */
box_render_portal_lights_t* box_render_portal_lights_new(void);

/** Free the state.
 *
 * @param s The state, may be NULL
 */
void box_render_portal_lights_free(
    box_render_portal_lights_t *s);

/** Walk the sectors every view of the packet sees and find the openings of the portals.
 *
 * @param world The world
 * @param s The state
 * @param p The packet, with the views of the frame
 */
void box_render_portal_lights_begin(
    ecs_world_t *world,
    box_render_portal_lights_t *s,
    const box_render_packet_t *p);

/** Check whether a point or spot light lights a sector a view sees. A light a sector or a portal
 * owns (InSector) lights while the view sees one of its sectors or what it reaches from them
 * through up to BOX_PORTAL_LIGHT_DEPTH open portals; any other light is an outdoor light, which
 * lights the outdoors and what it reaches the same way from there.
 *
 * @param s The state
 * @param view Index of the view in the packet
 * @param scene Scene of the light
 * @param center Position of the light, relative to the render origin
 * @param range Range of the light in world units
 * @param owner Sector or portal that owns the light (box_sector_owner), 0 for the outdoors
 * @return Whether it may light what the view sees: true when the view walked no sectors of the
 * scene of the light
 */
bool box_render_portal_lights_seen(
    const box_render_portal_lights_t *s,
    int32_t view,
    ecs_entity_t scene,
    const float *center,
    float range,
    ecs_entity_t owner);

/** Take a point or spot light through the warps it reaches (box_portal_light_warped) from the
 * sectors that own it.
 *
 * @param s The state
 * @param scene Scene of the light
 * @param center Position of the light, relative to the render origin
 * @param range Range of the light in world units
 * @param owner Sector or portal that owns the light (box_sector_owner), 0 for the outdoors
 * @param out Receives the lights behind the ends it shines out of, BOX_PORTAL_LIGHT_WARPS at most
 * @return Lights written
 */
int32_t box_render_portal_lights_warped(
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    const float *center,
    float range,
    ecs_entity_t owner,
    box_portal_light_t *out);

/** Check whether a light taken through a warp lights a sector a view sees.
 *
 * @param s The state
 * @param view Index of the view in the packet
 * @param scene Scene of the light
 * @param light The light (box_render_portal_lights_warped)
 * @param center Receives its position relative to the render origin
 * @return Whether it may light what the view sees: true when the view walked no sectors of the
 * scene of the light
 */
bool box_render_portal_lights_warped_seen(
    const box_render_portal_lights_t *s,
    int32_t view,
    ecs_entity_t scene,
    const box_portal_light_t *light,
    float *center);

/** Take a light of a list through the warps it reaches. Each light it gives lights only what its
 * rays reach through the opening it shines out of.
 *
 * @param s The state
 * @param scene Scene of the lights
 * @param light The light, its sector tagged (box_render_portal_lights_tag)
 * @param out Receives the lights, BOX_PORTAL_LIGHT_WARPS at most
 * @return Lights written
 */
int32_t box_render_portal_lights_warp(
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    const box_render_light_t *light,
    box_render_light_t *out);

/** Get the opening a light taken through a warp shines out of.
 *
 * @param s The state
 * @param via The via of the light
 * @param out Receives the opening
 */
void box_render_portal_lights_opening(
    const box_render_portal_lights_t *s,
    uint32_t via,
    box_render_portal_opening_t *out);

/** Get the portals to look for warps in, none without an index or its openings.
 *
 * @param s The state
 * @return Portals of the index
 */
int32_t box_render_portal_lights_warps(
    const box_render_portal_lights_t *s);

/** Find the place whose sun may shine into a portal that is an end of a warp: the apart sector in
 * front of it, unless its SectorLight.sun is 0, else the outdoors.
 *
 * @param world The world
 * @param s The state
 * @param scene Scene of the portal
 * @param portal Index of the portal
 * @param place Receives the apart sector, 0 for the outdoors
 * @return Whether it is an end of a warp of the scene and a sun may shine into it
 */
bool box_render_portal_lights_place(
    ecs_world_t *world,
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    int32_t portal,
    ecs_entity_t *place);

/** Take the sun of the place in front of an end of a warp through it, when a view sees a sector it
 * then lights.
 *
 * shortcut: a cookie, such as that of clouds, stays behind, sample it along the ray of the place
 * when cloud shadows have to pass a warp.
 *
 * @param s The state
 * @param scene Scene of the portal
 * @param portal Index of the end
 * @param sun The sun, a directional light
 * @param out Receives the light
 * @return Whether it lights what a view sees
 */
bool box_render_portal_lights_sun(
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    int32_t portal,
    const box_render_light_t *sun,
    box_render_light_t *out);

/** Write the sectors a shadowed light lights into the sunlit flags of a packet for its shadow
 * tile, whose casters of other sectors the tile skips: its own sector and those behind the open
 * portals it shines through (box_portal_light_lit), or for the tile beyond a warp those it lights
 * from the end it shines out of. A light of no sector leaves the tile without flags.
 *
 * @param s The state
 * @param scene Scene of the light
 * @param light The light, its sector tagged (box_render_portal_lights_tag)
 * @param p The packet
 * @param tile The tile of the light in the packet
 */
void box_render_portal_lights_lit(
    box_render_portal_lights_t *s,
    ecs_entity_t scene,
    const box_render_light_t *light,
    box_render_packet_t *p,
    box_render_shadow_tile_t *tile);

/** Write the sector of every point and spot light of a list into the light (box_render_light_t
 * sector), 0 for a scene without sectors: the sector that owns the light (box_portal_sector_owned),
 * else the one that holds it (box_portal_light_sector).
 *
 * @param world The world
 * @param s The state
 * @param scene Scene of the lights
 * @param lights box_render_light_t, the lights of the scene
 * @param entities ecs_entity_t, the entity of each light
 */
void box_render_portal_lights_tag(
    const ecs_world_t *world,
    const box_render_portal_lights_t *s,
    ecs_entity_t scene,
    ecs_vec_t *lights,
    const ecs_vec_t *entities);

/** Pack the shading block of a view into the sectors of the packet and point the view at it.
 *
 * @param world The world
 * @param s The state
 * @param p The packet
 * @param view Index of the view in the packet
 * @param lights box_render_light_t, the lights the view is lit with, in the order of its light
 * buffer, NULL for none
 * @param sun Unit direction toward the first directional light, NULL for none
 */
void box_render_portal_lights_view(
    ecs_world_t *world,
    box_render_portal_lights_t *s,
    box_render_packet_t *p,
    int32_t view,
    const ecs_vec_t *lights,
    const float *sun);

/** Find the sector a mirror, a reflection probe or another thing that shows its surroundings is
 * in: the one that owns it, else the one that holds it, as for a light.
 *
 * @param world The world
 * @param scene Its scene
 * @param e The entity, 0 for a point of the scene
 * @param at World position
 * @return Index of the sector, 0 for the outdoors, -1 when the scene has no sectors
 */
int32_t box_render_place_sector(
    ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t e,
    const float *at);

/** Write the sectors that show from a sector into the flags of a packet (box_portal_place).
 *
 * @param world The world
 * @param p The packet
 * @param scene The scene
 * @param sector Index of the sector, -1 for none
 * @param out Receives the place, without flags when it shows every sector
 */
void box_render_place(
    ecs_world_t *world,
    box_render_packet_t *p,
    ecs_entity_t scene,
    int32_t sector,
    box_render_place_t *out);

/** Check whether a place shows a sector.
 *
 * @param p The packet
 * @param place The place
 * @param sector Index of the sector, below 0 for none
 * @return Whether it does, true for no sector
 */
bool box_render_place_shows(
    const box_render_packet_t *p,
    const box_render_place_t *place,
    int32_t sector);

#ifdef __cplusplus
}
#endif

#endif
