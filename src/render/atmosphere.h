/**
 * @file render/atmosphere.h
 * @brief Sky of the views: the atmosphere extract (atmosphere.c), the star field (stars.c) and
 * the fog volumes (fog_volumes.c).
 */

#ifndef BOX_RENDER_ATMOSPHERE_H
#define BOX_RENDER_ATMOSPHERE_H

#include "render.h"
#include "packet_atmosphere.h"

/** Counters of the fog volume extract of a world */
typedef struct box_render_fog_stats_t {
    int32_t volumes;            /**< Fog volume records of every view */
    int32_t dropped;            /**< Fog volumes views saw beyond BOX_RENDER_FOG_VOLUMES_MAX */
} box_render_fog_stats_t;

/** State of the fog volume extract */
typedef struct box_render_fog_t box_render_fog_t;

/** Texels along each edge of the fog volume noise texture */
#define BOX_RENDER_FOG_NOISE_SIZE (BOX_FROXEL_NOISE_SIZE)

/** State of the star field extract */
typedef struct box_render_stars_t box_render_stars_t;

/** Radius in pixels below which a star is drawn as a point, its energy spread with a tent filter
 * over the at most two by two pixels nearest its center */
#define BOX_RENDER_STAR_MIN_RADIUS (0.5f)

/** A star of a star field as etc/shaders/star_field.wgsl generates it */
typedef struct box_render_star_t {
    float direction[3];     /**< Unit world direction toward the star */
    float relative;         /**< Relative brightness, u^falloff, 0 to 1 */
    float temperature;      /**< Temperature in kelvin */
    float radius;           /**< Radius of its disc in pixels, size * sqrt(relative) */
    float drawn;            /**< Radius of the disc it is drawn with, radius, or 0 for a point
                             *   when radius is below BOX_RENDER_STAR_MIN_RADIUS */
    float peak;             /**< Emission at the center of a disc of radius r, brightness * r^2
                             *   / (r^2 + 1/12): with its pixel ramp it keeps brightness * pi *
                             *   r^2; of a point, that energy in the pixel it is centered on */
    float color[3];         /**< Linear color, the brightest channel 1 */
} box_render_star_t;

/** Relative change of the color of the sun or moon, against its brightest channel, above
 * which the environment of an atmosphere is rendered again */
#define BOX_RENDER_ATMOS_ENV_COLOR (0.02f)

/** Smallest ramp of the coverage remap of a CloudLayer, which makes a softness of 0 a step at
 * the threshold, COOKIE_MIN_RAMP of the cookie remap */
#define BOX_RENDER_CLOUD_MIN_RAMP (1e-5f)

/** Fraction of the size of a CloudLayer its offset moves before the environment of its
 * Atmosphere is rendered again */
#define BOX_RENDER_CLOUD_ENV_MOVE (1.0f / 64.0f)

/** Make the draw extract follow PlanetAtmosphere: a mesh shape whose nearest PlanetAtmosphere
 * at or above it changes, by an added or removed PlanetAtmosphere or by a new parent, takes the
 * planet light slot of the new one in its batch key. Called by box.atmosphere.
 *
 * @param world The world
 */
void box_render_planet_observers(
    ecs_world_t *world);

/** Get the planet light slot the mesh shapes at or below a PlanetAtmosphere entity reference in
 * their shading, which the planet light of the entity in the packet carries.
 *
 * A slot is taken by the first mesh shape the draw extract keys under the entity in a scene
 * with Scene.planet_light, the lowest free one, and given back when the entity loses its
 * PlanetAtmosphere.
 *
 * @param world The world
 * @param planet The entity with the PlanetAtmosphere
 * @return The slot, 1 to BOX_RENDER_PLANET_LIGHT_MAX - 1, 0 for none
 */
uint32_t box_render_planet_light_slot(
    const ecs_world_t *world,
    ecs_entity_t planet);

/** Create the fog volume extract, which gives every lit view with LightSettings.fog_volumes the
 * FogVolumes of the scene of its camera that may be in its frustum and the FogVolumeUnbounded
 * ones, back to front, and its LightSettings.fog_distance.
 *
 * A view that sees more than BOX_RENDER_FOG_VOLUMES_MAX keeps the unbounded ones, then the
 * nearest, and warns once. Views without a view entity, unlit views and cameras without a depth
 * range get none.
 *
 * @param world The world
 */
void box_render_fog_init(
    ecs_world_t *world);

/** Read the counters of the fog volume extract of a world.
 *
 * @param world The world
 * @param stats Receives the counters, all zero without the extract
 */
void box_render_fog_stats(
    const ecs_world_t *world,
    box_render_fog_stats_t *stats);

/** Generate the texels of the fog volume noise texture, the same on every call and platform.
 *
 * Four octaves of value noise that tile over the texture, of 2, 4, 8 and 16 lattice cells across
 * with the amplitudes 1, 1/2, 1/4 and 1/8, from an integer hash of a fixed seed.
 *
 * They are remapped as tools/noise_texture.py does, piecewise linearly from the 1st percentile
 * to 0, the median to 0.5 and the 99th percentile to 1, clamped: half of the texels are below
 * 0.5 and the texels fill 0..255, with 1% clipped to either end.
 *
 * @param out Receives BOX_RENDER_FOG_NOISE_SIZE^3 texels, x fastest, then y, then z
 */
void box_render_fog_noise(
    uint8_t *out);

/** Downsample a level of the fog volume noise texture to the next level of its mip chain, each
 * texel the rounded mean of the 2x2x2 texels it covers. The edge is even, so no texel averages
 * across the edge where the texture repeats and the chain tiles like the texture.
 *
 * @param src The texels of the level, size^3, x fastest, then y, then z
 * @param size Texels along each edge of the level, even
 * @param dst Receives the (size / 2)^3 texels of the next level, may be src
 */
void box_render_fog_noise_mip(
    const uint8_t *src,
    int32_t size,
    uint8_t *dst);

/** Resolve LightSettings.fog_distance: 0 is BOX_FROXEL_DISTANCE_DEFAULT, else at least
 * BOX_FROXEL_DISTANCE_MIN.
 *
 * @param distance LightSettings.fog_distance
 * @return World units the froxel grid of the view reaches beyond its near plane
 */
float box_render_fog_distance(
    float distance);

/** Get the size of the froxel grid of the fog volumes of a view of a render size: one cell per
 * tile of max(BOX_FROXEL_TILE_MIN, ceil(edge / BOX_FROXEL_CELLS_MAX)) pixels, edge the larger
 * of width and height, so the grid has at most BOX_FROXEL_CELLS_MAX cells along it.
 *
 * @param width Render width in pixels
 * @param height Render height in pixels
 * @param out Receives the cells across, the cells down and the tile edge in pixels
 */
void box_render_froxel_grid(
    int32_t width,
    int32_t height,
    int32_t *out);

/** Get the view depth at a share of the depth of a froxel grid, froxel_depth of froxel.wgsl:
 * exponential from the near plane for a perspective camera (BOX_FROXEL_EXPONENT), linear for an
 * orthographic one.
 *
 * @param share Share of the depth of the grid, 0 at the near plane and 1 at its far end
 * @param near_ View depth of the near plane
 * @param far_ View depth of the far end of the grid, near_ plus the fog distance
 * @param ortho Whether the camera is orthographic
 * @return The view depth
 */
float box_render_froxel_depth(
    float share,
    float near_,
    float far_,
    bool ortho);

/** Get the share of the depth of a froxel grid of a view depth, the inverse of
 * box_render_froxel_depth, clamped to 0..1; froxel_share of froxel.wgsl.
 *
 * @param depth The view depth
 * @param near_ View depth of the near plane
 * @param far_ View depth of the far end of the grid
 * @param ortho Whether the camera is orthographic
 * @return The share
 */
float box_render_froxel_share(
    float depth,
    float near_,
    float far_,
    bool ortho);

/** Get the offset the wind of a FogVolume moves its noise by at a time: its wind times the time
 * on each axis, computed in double precision and wrapped to [0, BOX_RENDER_FOG_NOISE_PERIOD
 * times its noise_scale), the distance over which both noise samples of the shader repeat.
 *
 * @param fog The FogVolume
 * @param time Seconds the world has advanced in total
 * @param out Receives the three components in world units
 */
void box_render_fog_offset(
    const FogVolume *fog,
    double time,
    float *out);

/** Create the star field extract, which gives every lit view with a perspective camera with a
 * depth range the StarFields of the scene of its camera, by entity id. A StarField with count 0
 * is left out. Views without a view entity and captures get none.
 *
 * @param world The world
 */
void box_render_stars_init(
    ecs_world_t *world);

/** Write the record of a StarField: its values clamped to their ranges and the unit axes of the
 * rotation of a world transform, the identity without one.
 *
 * @param field The StarField
 * @param transform World transform of the entity, NULL for none
 * @param entity The entity
 * @param out Receives the record
 */
void box_render_star_record(
    const StarField *field,
    const WorldTransform *transform,
    ecs_entity_t entity,
    box_render_star_field_t *out);

/** Hash a 32 bit integer, the hash of etc/shaders/star_field.wgsl.
 *
 * @param x The integer
 * @return The hash
 */
uint32_t box_render_star_hash(
    uint32_t x);

/** Get the display encoded blackbody color of a temperature, the fit of Tanner Helland that the
 * planet scene uses: the brightest channel is 255.
 *
 * @param kelvin The temperature, clamped to 1000..40000
 * @param out Receives r, g and b from 0 to 255
 */
void box_render_star_blackbody(
    float kelvin,
    float *out);

/** Generate a star of a star field as the shader does.
 *
 * @param field The record of the star field
 * @param index Index of the star, 0 to count - 1
 * @param out Receives the star
 */
void box_render_star_sample(
    const box_render_star_field_t *field,
    uint32_t index,
    box_render_star_t *out);

/** Register the system that keeps the transmittance and multi scattering LUTs of every scene
 * with a valid Atmosphere, a BOX_RENDER_ATMOSPHERE per scene.
 *
 * Runs before the light extract, which writes the lut_version of each build into the
 * AtmosphereStatus. The LUTs are built again only when the medium changes: radii, scale
 * heights, coefficients, tint and ground albedo, not the sun, the colors or the cameras.
 *
 * @param world The world
 */
void box_render_atmosphere_init(
    ecs_world_t *world);

/** Register the system that gives every view of a scene with atmosphere LUTs its sky view and
 * aerial perspective inputs, after the light extract found the sun of the scene.
 *
 * @param world The world
 */
void box_render_atmosphere_views_init(
    ecs_world_t *world);

/** Register the system that makes the entity with the Atmosphere of every scene with LUTs an
 * environment source, which renders its sky into the cubemap of its valid Environment as a
 * BOX_RENDER_ATMOSPHERE_ENVIRONMENT.
 *
 * It renders when the cubemap is empty, the medium changed, the sun or moon moved more than
 * Atmosphere.ibl_update_angle or a channel of their color changed by more than
 * BOX_RENDER_ATMOS_ENV_COLOR, and never otherwise. Runs after the light extract.
 *
 * @param world The world
 */
void box_render_atmosphere_environment_init(
    ecs_world_t *world);

/** Make the atmosphere extract follow the Atmosphere components, called by the import of
 * box.atmosphere.
 *
 * @param world The world
 */
void box_render_atmosphere_import(
    ecs_world_t *world);

/** Get the lut_version an atmosphere has after the extract of this frame.
 *
 * @param world The world
 * @param scene The scene of the atmosphere
 * @param entity The entity with the Atmosphere
 * @param current Its lut_version so far
 * @return The version of the last build of the LUTs of the scene when they were built from the
 *         entity, else current
 */
int32_t box_render_atmosphere_version(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t entity,
    int32_t current);

/** Get the handle of the atmosphere LUTs of a scene.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @return Handle of its BOX_RENDER_ATMOSPHERE, 0 when the scene has no valid Atmosphere
 */
uint32_t box_render_atmosphere_handle(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get where the transmittance LUT holds a radius and a direction, as atmosphere.wgsl maps them.
 *
 * @param bottom Radius of the ground in km
 * @param top Radius of the top of the atmosphere in km
 * @param r Radius of the start of the ray in km
 * @param mu Cosine of the angle between the ray and the up direction
 * @param uv Receives the texture coordinates, 0 to 1, v 0 at the first row
 */
void box_render_atmos_transmittance_uv(
    float bottom,
    float top,
    float r,
    float mu,
    float *uv);

/** Get the coverage of a CloudLayer from a texture value, as atmosphere.wgsl remaps it:
 * saturate((t - threshold) / (2 * softness) + 0.5), with a ramp of at least
 * BOX_RENDER_CLOUD_MIN_RAMP.
 *
 * @param t The texture value
 * @param threshold Value at which the coverage is one half
 * @param softness Half the range of values the coverage ramps over
 * @return The coverage, 0 to 1
 */
float box_render_cloud_coverage(
    float t,
    float threshold,
    float softness);

/** Get the opacity of a CloudLayer from its coverage: saturate(coverage * density).
 *
 * @param coverage The coverage
 * @param density The density
 * @return The opacity, 0 to 1
 */
float box_render_cloud_alpha(
    float coverage,
    float density);

/** Check whether the offset of a CloudLayer moved far enough since the last render of the
 * environment of its Atmosphere to render it again: by more than BOX_RENDER_CLOUD_ENV_MOVE of
 * its size, the shortest way around the wrap of the offsets to [0, size).
 *
 * @param was Offset along X and Z at the last render
 * @param now Offset along X and Z now
 * @param size World units the texture repeats over
 * @return Whether it moved far enough, false for a size at or below 0
 */
bool box_render_cloud_moved(
    const float *was,
    const float *now,
    float size);

#endif
