/**
 * @file portal/light.h
 * @brief Light through portals: the openings of the portals as light sees them, the lights of
 * the sectors behind the open portals of a sector, the sun through portals to the outdoors, and
 * whether a light reaches a seen sector at all.
 *
 * A sector is lit by its own lights and, through each open portal, by those of the sectors behind
 * it, up to BOX_PORTAL_LIGHT_DEPTH portals away; a sector gets the sun the same way through
 * portals out to the outdoors. Glass tints and dims what passes it.
 *
 * A warp is such a portal too: a lamp that reaches it shines out of its other end as a light of
 * its own there, taken through the warp (box_portal_light_warped), and so are the openings before
 * the warp. The sun of the place a warp leads to is such a light as well, far away
 * (box_portal_sun_warped).
 */

#ifndef BOX_PORTAL_LIGHT_H
#define BOX_PORTAL_LIGHT_H

#include "portal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Portals a light passes on its way into a sector at most */
#define BOX_PORTAL_LIGHT_DEPTH (2)

/** Lights, the sun included, that shine into a sector through its portals at most */
#define BOX_PORTAL_THROUGH_MAX (8)

/** Ends of warps a light shines out of at most */
#define BOX_PORTAL_LIGHT_WARPS (4)

/** Size of a light that sets how soft the edges of the openings it shines through are */
#define BOX_PORTAL_LIGHT_SIZE (0.1f)

/** Penumbra of the sun per unit of distance from an opening */
#define BOX_PORTAL_SUN_SOFT (0.01f)

/** Distance toward the sun at which the shader traces it as a point light */
#define BOX_PORTAL_SUN_FAR (1000.0f)

/** Range of the sun taken through a warp, so far that it hardly fades over the opening */
#define BOX_PORTAL_SUN_RANGE (10.0f * BOX_PORTAL_SUN_FAR)

/** Farthest a light is past an opening of its sector to be in the sector behind that: what a body
 * carries passes before or after it, and the body has its sector a frame late */
#define BOX_PORTAL_LIGHT_PAST (0.5f)

/** Distance from the eye at which an opening counts half in the ranking of the lights */
#define BOX_PORTAL_LIGHT_NEAR (15.0f)

/** Weight of the sun against a light of intensity 1 in the ranking of the lights */
#define BOX_PORTAL_SUN_WEIGHT (8.0f)

/** Pane of a glazed portal without a tint: color in x, y, z and opacity in w */
#define BOX_PORTAL_GLASS_DEFAULT ((vec4){0.62f, 0.7f, 0.78f, 0.18f})

/** The opening of a portal as light sees it, the part a door left open */
typedef struct box_portal_aperture_t {
    vec3 center;            /**< Center of the open part */
    vec3 right;             /**< Half its width along the width of the portal */
    vec3 up;                /**< Half its height along the height of the portal */
    vec3 normal;            /**< Unit normal of the portal */
    vec3 pass;              /**< Color it lets through: white, or what its pane passes */
    bool open;              /**< Light passes it */
} box_portal_aperture_t;

/** A light of a scene as the portals see it */
typedef struct box_portal_light_t {
    vec3 position;          /**< World position */
    float range;            /**< Distance at which it lights nothing */
    float intensity;        /**< Its brightest color channel times its intensity */
    int32_t sector;         /**< Index of the sector that holds it, 0 for the outdoors */
    int32_t via;            /**< For a light taken through a warp, whose sector stays the one that
                             *   holds the lamp: index plus one of the end it shines out of, else
                             *   0 */
    bool sun;               /**< It is the sun, taken through a warp */
} box_portal_light_t;

/** A light that shines into a sector through its portals */
typedef struct box_portal_through_t {
    int32_t light;          /**< Index of the light, -1 for the sun */
    float weight;           /**< How bright it is at the opening it comes in by, near the eye
                             *   counting more */
    vec3 pass;              /**< Color the openings let through together */
    int32_t count;          /**< Portals it passes */
    int32_t portals[BOX_PORTAL_LIGHT_DEPTH]; /**< Indices of the portals, the one into the sector
                             *   last */
    box_portal_aperture_t apertures[BOX_PORTAL_LIGHT_DEPTH]; /**< Their openings, those before a
                             *   warp taken through it */
} box_portal_through_t;

/** Get the opening of every portal of an index as light sees it.
 *
 * A shut portal passes nothing. A partly open portal passes light through the part its cover
 * left clear (PortalCover), and a glazed one the color of its pane.
 *
 * @param world The world, which holds the PortalGlass of each portal
 * @param index The index
 * @param out Receives one box_portal_aperture_t per portal of the index, cleared first
 */
void box_portal_apertures(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_vec_t *out);

/** Find the sector of a light: the sector that holds it, else one just below it, for a lamp in
 * the ceiling.
 *
 * @param index The index
 * @param scene The scene, 0 for the default scene
 * @param p World position of the light
 * @return Index of the sector, 0 for the outdoors
 */
int32_t box_portal_light_sector(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p);

/** Find the sector a light is in that its sector owns: the one behind an open portal it is just
 * past, as a lamp on a body that goes through a doorway, else its own.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param sector Index of the sector that owns the light
 * @param p World position of the light
 * @return Index of the sector it lights from
 */
int32_t box_portal_light_carried(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t sector,
    const float *p);

/** Find the lights that shine into a sector through its open portals, and the sun through
 * portals to the outdoors, brightest first.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param sector Index of the sector
 * @param lights The lights of its scene, with those taken through its warps
 * @param light_count Lights
 * @param sun Unit direction toward the sun, NULL for no sun
 * @param eye World position of the eye, near which the openings count more
 * @param out Receives the lights
 * @param max Lights to write at most
 * @return Lights written
 */
int32_t box_portal_through(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t sector,
    const box_portal_light_t *lights,
    int32_t light_count,
    const float *sun,
    const float *eye,
    box_portal_through_t *out,
    int32_t max);

/** Take a light through the open warps it reaches within its range, from its own sector or through
 * one open portal of it: a light behind the other end of each.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param light The light
 * @param out Receives the lights, their via set
 * @param max Lights to write at most
 * @return Lights written
 */
int32_t box_portal_light_warped(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    box_portal_light_t *out,
    int32_t max);

/** Take the sun that shines in a place into an open end of a warp there: a light far away behind
 * the other end, in the direction of the sun from the opening.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param warp Index of the end the sun shines into
 * @param sector The sector the sun shines in, 0 for the outdoors: that of the end, or one an open
 * portal of which leads to it
 * @param sun Unit direction toward the sun there
 * @param out Receives the light
 * @return Whether the sun shines into it
 */
bool box_portal_sun_warped(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t warp,
    int32_t sector,
    const float *sun,
    box_portal_light_t *out);

/** Get the opening of a warp where light comes out: that of the end which is open less, at this
 * end.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param portal Index of the end the light comes out of
 * @return The opening, not open when either end is shut
 */
box_portal_aperture_t box_portal_light_opening(
    const box_portal_index_t *index,
    const box_portal_aperture_t *apertures,
    int32_t portal);

/** Get the transform that took a light through a warp.
 *
 * @param index The index
 * @param via The via of the light
 * @return The transform
 */
const box_portal_warp_t* box_portal_light_warp(
    const box_portal_index_t *index,
    int32_t via);

/** Check whether a light lights a sector that is seen: its own, or one it shines into through
 * up to BOX_PORTAL_LIGHT_DEPTH open portals within its range.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param light The light
 * @param seen Per sector of the index, whether it is seen
 * @return Whether it lights a seen sector
 */
bool box_portal_light_reaches(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    const bool *seen);

/** Mark the sectors a light lights: its own and those it shines into through up to
 * BOX_PORTAL_LIGHT_DEPTH open portals within its range. Its shadow takes casters of those sectors
 * only.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param light The light
 * @param lit Receives per sector of the index whether the light lights it; every sector for a
 * light without a sector of the index
 */
void box_portal_light_lit(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    bool *lit);

/** Check whether a light a sector or a portal owns lights a sector that is seen: one of its
 * sectors, or one it shines into from them through up to BOX_PORTAL_LIGHT_DEPTH open portals
 * within its range. Its own sector may be out of view, behind the eye, while its light still
 * falls through a doorway onto what the eye sees.
 *
 * @param index The index
 * @param apertures The openings of its portals (box_portal_apertures)
 * @param light The light, whose sector is not used
 * @param owner Code of the sectors that own it (box_sector_owner_code)
 * @param seen Per sector of the index, whether it is seen
 * @return Whether it lights a seen sector: true for an owner the index does not know
 */
bool box_portal_light_owner_reaches(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    uint32_t owner,
    const bool *seen);

#ifdef __cplusplus
}
#endif

#endif
