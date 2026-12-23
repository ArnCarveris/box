/**
 * @file render/shadows.h
 * @brief Shadow cascades and the shadow atlas of the lights (shadows.c, shadow_atlas.c) and the
 * light cookies (cookie.c).
 */

#ifndef BOX_RENDER_SHADOWS_H
#define BOX_RENDER_SHADOWS_H

#include "render.h"
#include "packet_light.h"
#include "portal_lights.h"

/** A cascade fitted to a slice of the view frustum */
typedef struct box_render_cascade_t {
    mat4 matrix;            /**< World to shadow clip space, reversed Z: 1 nearest the light */
    float ortho_height;         /**< Vertical span of the orthographic projection */
    float texel;            /**< World size of a texel of the cascade */
    float depth_range;      /**< World distance the depth of the cascade spans */
    int32_t center[2];      /**< Center of the cascade along the light space x and y axes in
                             *   texels, which a camera that moves shifts it by */
    float far_;             /**< Light space depth of the far plane, farthest from the light,
                             *   along the direction the light travels */
} box_render_cascade_t;

/** A light that asks for a tile of a shadow atlas */
typedef struct box_render_shadow_request_t {
    ecs_entity_t light;     /**< Entity of the light, which breaks ties */
    int32_t size;           /**< Tile edge it asks for, a power of two */
    float distance;         /**< Distance from the nearest camera to its range sphere, 0 inside */
    bool warped;            /**< Its light passes a warp and takes two tiles, both at its place */
} box_render_shadow_request_t;

/** A request as the allocation orders it */
typedef struct box_render_shadow_order_t {
    ecs_entity_t light;     /**< Entity of the light */
    float distance;         /**< Distance of the request */
    int32_t size;           /**< Tile edge asked for, then the edge allocated */
    int32_t index;          /**< Index of the request */
} box_render_shadow_order_t;

/** Where a light got its tile */
typedef struct box_render_shadow_place_t {
    int32_t size;           /**< Edge of the tile in texels, 0 for no tile */
    int32_t x;              /**< Left column of the tile in the atlas */
    int32_t y;              /**< Top row of the tile in the atlas */
} box_render_shadow_place_t;

/** A region a shadow caster covered or covers after a change: it moved, was added or removed,
 * changed mesh, scale or surface, started or stopped casting, or, alpha tested, changed what its
 * alpha test reads: alpha, cutoff, VertexReveal, UV transform or albedo image of its material */
typedef struct box_render_shadow_region_t {
    ecs_entity_t scene;     /**< Scene root of the caster, 0 for the default scene */
    float min[3];           /**< Minimum corner of its world bounds */
    float max[3];           /**< Maximum corner of its world bounds */
    bool dynamic;           /**< The caster is a dynamic caster (box_draws_dynamic_caster), or
                             *   the region is where its wind moves it, which the cascades
                             *   draw in every frame instead of caching */
    float reach[2];         /**< Calm reaches of the cascades that cache the change, from [0]
                             *   up to [1] (box_gpu_shadow_dynamic): from the wind reach of the
                             *   caster, or between its old and new one when that changed */
    int8_t change;          /**< 1 when the caster appeared in the region, -1 when it left it,
                             *   0 when it changed there */
    uint64_t caster;        /**< Hash of the shadow the caster casts in the region, 0 when no
                             *   other change cancels it (box_render_shadow_regions_cancel) */
} box_render_shadow_region_t;

/** Drop the pairs of regions where a caster left and an identical caster appeared, as when a
 * placed record becomes an entity: the shadow is the same.
 *
 * @param regions box_render_shadow_region_t, the regions of the changes of an extract
 */
void box_render_shadow_regions_cancel(
    ecs_vec_t *regions);

/** Get the regions the shadow casters of a world covered before and after their changes since
 * the light extract last took them, recorded on the main thread by the draw extract.
 *
 * The caller clears the vector once it tested the regions against the tiles.
 *
 * @param world The world
 * @return box_render_shadow_region_t, NULL without the draw extract or while it does not record
 * them (box_render_draws_shadow_record)
 */
ecs_vec_t* box_render_draws_shadow_regions(
    const ecs_world_t *world);

/** Set whether the draw extract of a world records the regions of changed shadow casters: while
 * a scene has a shadow atlas tile to keep or a view renders shadows, whose cascades keep their
 * static casters. A tile or a cascade that appears renders anyway.
 *
 * @param world The world
 * @param record Whether to record them
 * @param dynamic Whether to also record those of the dynamic casters, which only the tiles read
 */
void box_render_draws_shadow_record(
    const ecs_world_t *world,
    bool record,
    bool dynamic);

/** Get the offset a LightCookie moves its pattern by at a time: its offset plus its velocity
 * times the time, computed in double precision and wrapped to [0, size) on each axis.
 *
 * @param cookie The cookie, whose size is above 0
 * @param time Seconds the world has advanced in total
 * @param out Receives the two components in world units
 */
void box_render_cookie_offset(
    const LightCookie *cookie,
    double time,
    float *out);

/** Get the offset a LightCookie moves its pattern by at a time as box_render_cookie_offset
 * does, wrapped to [0, BOX_RENDER_CLOUD_WEATHER_TILES size) and kept in double precision.
 *
 * @param cookie The cookie
 * @param time Seconds the world has advanced in total
 * @param out Receives the two components in world units
 */
void box_render_cookie_drift(
    const LightCookie *cookie,
    double time,
    double *out);

/** Get the tile of a texture coordinate among the BOX_RENDER_CLOUD_WEATHER_TILES the weather
 * of clouds repeats over, the one its wrapped fraction lies in.
 *
 * @param coord The texture coordinate, in tiles
 * @param frac The coordinate wrapped to [0, 1) as the backend reads it
 * @return The tile, 0 to BOX_RENDER_CLOUD_WEATHER_TILES - 1
 */
uint32_t box_render_cloud_tile(
    double coord,
    float frac);

/** Resolve the LightCookie of the first directional light of a view for the backend.
 *
 * @param world The world
 * @param light The entity of the light
 * @param time Seconds the game has advanced in total, GameTime.time, in double precision
 * @param cloud_time Seconds the clouds have advanced in total, the effect time, which moves
 *                   the CloudLayer of a cookie with clouds as it moves in the sky
 * @param out Receives the cookie, texture 0 when the light has none or it has no effect: no
 *            texture, a texture without an image yet, a size at or below 0 or a strength of 0
 */
void box_render_cookie_resolve(
    const ecs_world_t *world,
    ecs_entity_t light,
    double time,
    double cloud_time,
    box_render_view_cookie_t *out);

/** Register the system that resolves the shadow settings of every view of the packet.
 *
 * Runs after the light extract, because a view only renders cascades when its scene has a
 * directional light and samples the spot light tiles the light extract allocated in the shadow
 * atlas of its scene.
 *
 * @param world The world
 */
void box_render_shadows_init(
    ecs_world_t *world);

/** Get the frames the cascades of a view take to all render again after the light direction
 * changed: one with a budget of 0 or of every cascade; else the first cascade renders in every
 * frame while the budget allows another and the rest of the budget goes to the others in turn.
 *
 * @param shadows The resolved shadows of the view
 * @return The frames, 0 for a view without cascades
 */
int32_t box_render_shadow_refresh_frames(
    const box_render_view_shadows_t *shadows);

/** Resolve shadow settings: every field is clamped to its valid range and an even
 * filter_size rounds up to the next odd one, other values apply as set.
 *
 * @param settings The settings of a view
 * @param out Receives the resolved settings
 */
void box_render_shadow_settings(
    const ShadowSettings *settings,
    ShadowSettings *out);

/** Split the view depths between near and distance into cascades.
 *
 * A split mixes the uniform split near + (distance - near) * i / n with the logarithmic split
 * near * (distance / near) ^ (i / n) by lambda: 0 is uniform, 1 logarithmic.
 *
 * @param near_ View depth the first cascade starts at
 * @param distance View depth the last cascade ends at
 * @param lambda Weight of the logarithmic split
 * @param cascades Number of cascades
 * @param out Receives the view depth each cascade ends at, the last one is distance
 */
void box_render_shadow_splits(
    float near_,
    float distance,
    float lambda,
    int32_t cascades,
    float *out);

/** Group compatible shadow projections.
 *
 * @param proj Cascade projection matrices
 * @param s Shadow state of the view
 * @param first Receives the starting index of each group
 * @return Number of groups
 */
int32_t box_render_shadow_groups(
    mat4 proj,
    const box_render_view_shadows_t *s,
    int32_t *first);

/** Fit a cascade around the bounding sphere of a slice of the view frustum.
 *
 * The sphere only depends on the projection and the slice depths, so its size is the same in
 * every frame; its center is snapped to whole texels in light space, so a moving camera does
 * not make the shadow edges shimmer.
 *
 * The depth range reaches back toward the light by distance, which keeps the casters between
 * the light and the slice.
 *
 * @param camera World transform of the camera
 * @param proj Projection of the view
 * @param near_ View depth the slice starts at
 * @param far_ View depth the slice ends at
 * @param direction Direction toward the light
 * @param resolution Edge of the cascade in texels
 * @param distance Distance the casters may be in front of the slice toward the light
 * @param out Receives the cascade
 */
void box_render_shadow_cascade(
    mat4 camera,
    mat4 proj,
    float near_,
    float far_,
    const float *direction,
    int32_t resolution,
    float distance,
    box_render_cascade_t *out);

/** Resolve the settings of a shadow atlas: resolution rounds down to a power of two within
 * BOX_RENDER_SHADOW_ATLAS_MIN and BOX_RENDER_SHADOW_ATLAS_MAX, min_tile to a power of two
 * within 1 and the resolution.
 *
 * @param in The settings of a scene, NULL for the defaults
 * @param out Receives the resolved settings
 */
void box_render_shadow_atlas_settings(
    const ShadowAtlas *in,
    ShadowAtlas *out);

/** Get the tile edge a light asks for: its shadow_resolution rounded down to a power of two
 * within the min_tile and the resolution of an atlas.
 *
 * @param resolution SpotLight.shadow_resolution
 * @param atlas Resolved settings of the atlas
 * @return The edge in texels
 */
int32_t box_render_shadow_request_size(
    int32_t resolution,
    const ShadowAtlas *atlas);

/** Allocate the tiles of the lights of a shadow atlas.
 *
 * Lights are taken nearest first, then larger request, then lower entity; at most
 * BOX_RENDER_SHADOW_TILES of them, a warped one counted twice, and BOX_RENDER_SHADOW_WARPED of
 * those. Each gets the largest power of two up to its request that fits in the area still free, at
 * least min_tile, else no tile.
 *
 * Tiles are then placed by size (largest first), then entity, in quadtree (Morton) order, which
 * fits whenever their area does and depends only on the set of lights and their sizes.
 *
 * @param requests The lights, in any order
 * @param count Number of lights
 * @param atlas Resolved settings of the atlas
 * @param out Receives where each light got its tile, in the order of requests
 * @param dropped Receives the lights that got no tile, NULL for none
 * @param scratch box_render_shadow_order_t, reused between calls, NULL to allocate one
 * @return Tiles allocated
 */
int32_t box_render_shadow_allocate(
    const box_render_shadow_request_t *requests,
    int32_t count,
    const ShadowAtlas *atlas,
    box_render_shadow_place_t *out,
    int32_t *dropped,
    ecs_vec_t *scratch);

/** Write the tile record of a spot light: the reversed Z perspective along its axis from
 * near max(0.005 range, 0.001) to far max(range, 2 near), over its outer angle widened by the
 * reach of the widest shadow filter, at most BOX_RENDER_SHADOW_SPOT_ANGLE_MAX.
 *
 * @param position World position of the light
 * @param direction Normalized direction it shines in
 * @param range Range of the light
 * @param outer Outer half angle in degrees
 * @param place The tile, with a size
 * @param resolution Edge of the atlas in texels
 * @param out Receives the record
 */
void box_render_shadow_spot(
    const float *position,
    const float *direction,
    float range,
    float outer,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out);

/** Write the tile record of a light that shines through an opening: the reversed Z perspective
 * square to the opening, just around it, whatever the light is.
 *
 * @param position World position of the light
 * @param opening The opening, before the light
 * @param range Range of the light
 * @param place The tile, with a size
 * @param resolution Edge of the atlas in texels
 * @param out Receives the record
 * @return Distance of the opening along the axis of the tile, 0 without a record when the light is
 * too close to its plane
 */
float box_render_shadow_opening(
    const float *position,
    const box_render_portal_opening_t *opening,
    float range,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out);

/** Set the side of a warp whose casters a tile of its record holds: its matrix and its split.
 *
 * Its depth goes from 1 at its near to 0 at its far plane, one of which is the opening. Within its
 * part of the depth, split by the viewport, that is the depth of the record, as both go by the
 * reciprocal of the distance.
 *
 * @param record The record (box_render_shadow_opening)
 * @param distance Distance of the opening along its axis
 * @param opening The opening, whose warp takes the casters of the lamp's side to its light
 * @param side The side, not BOX_RENDER_SHADOW_WHOLE
 * @param tile The tile, updated
 */
void box_render_shadow_side(
    const box_render_shadow_record_t *record,
    float distance,
    const box_render_portal_opening_t *opening,
    box_render_shadow_side_t side,
    box_render_shadow_tile_t *tile);

/** Get the near plane of the shadow tile of a spot or a point light.
 *
 * @param range Range of the light
 * @return max(BOX_RENDER_SHADOW_NEAR_FRACTION range, BOX_RENDER_SHADOW_NEAR_MIN)
 */
float box_render_shadow_near(
    float range);

/** Get the far plane of the shadow tile of a spot or a point light.
 *
 * @param range Range of the light
 * @return max(range, 2 near)
 */
float box_render_shadow_far(
    float range);

/** Write the tile record of a point light: the octahedral projection of the sphere around it,
 * from near to far of its range (box_render_shadow_near, box_render_shadow_far). The world size
 * of a texel per unit of distance along an octant axis is 2 sqrt(6) over the edge of the tile.
 *
 * @param position World position of the light
 * @param range Range of the light
 * @param place The tile, with a size
 * @param resolution Edge of the atlas in texels
 * @param out Receives the record
 */
void box_render_shadow_point(
    const float *position,
    float range,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out);

/** Write the 6 world planes of the box around the sphere a point light tile culls its casters
 * by, inside where non negative, normalized.
 *
 * @param tile The tile, octahedral
 * @param out Receives the planes
 */
void box_render_shadow_point_planes(
    const box_render_shadow_tile_t *tile,
    vec4 *out);

/** Write the 6 world planes of the box of one octant of a point light tile: the part of the box
 * of box_render_shadow_point_planes on the side of the light the octant faces, bit 0 of the
 * octant negating x, bit 1 y and bit 2 z, inside where non negative, normalized.
 *
 * @param tile The tile, octahedral
 * @param octant The octant, 0 to 7
 * @param out Receives the planes
 */
void box_render_shadow_octant_planes(
    const box_render_shadow_tile_t *tile,
    int32_t octant,
    vec4 *out);

/** Get the world bounds of what a shadow atlas tile holds: the box around the sphere of the far
 * plane of a point light tile, or for a spot light tile the box around its frustum (the cone
 * through its corners) within that sphere.
 *
 * @param tile The tile
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 */
void box_render_shadow_tile_bounds(
    const box_render_shadow_tile_t *tile,
    float *min,
    float *max);

/** Check whether a box may reach into what a shadow atlas tile holds: the sphere of the far
 * plane of a point light tile, the bounds of the frustum of a spot light tile.
 *
 * @param tile The tile
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @return Whether a caster in the box may change the tile
 */
bool box_render_shadow_tile_touches(
    const box_render_shadow_tile_t *tile,
    const float *min,
    const float *max);

/** Render the tiles of an atlas that a shadow caster changed within: those a region of their
 * scene reaches into (box_render_shadow_tile_touches).
 *
 * @param tiles The tiles, whose render flag is set for the touched ones
 * @param count Tiles
 * @param scene Scene of the atlas
 * @param regions The regions of every scene
 * @param region_count Regions
 */
void box_render_shadow_touched(
    box_render_shadow_tile_t *tiles,
    int32_t count,
    ecs_entity_t scene,
    const box_render_shadow_region_t *regions,
    int32_t region_count);

#endif
