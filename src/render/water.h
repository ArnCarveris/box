/**
 * @file render/water.h
 * @brief Ripples (water_ripples.c) and wave spectra (water_spectrum.c) of the water surfaces.
 */

#ifndef BOX_RENDER_WATER_H
#define BOX_RENDER_WATER_H

#include "render.h"
#include "packet_water.h"

/** Repeats the projection of the render origin of a Water record wraps to in the shaders
 * (WATER_ORIGIN_PERIOD of material.wgsl): foam UVs scaled by Water.foam_scale and a rotated 1.63
 * (0.8, 0.6) stay whole repeats over this many for foam scales of a few binary decimals */
#define BOX_RENDER_WATER_ORIGIN_PERIOD (5000.0)

/** Register the system that steps the fields of WaterRipples on the main thread: the water
 * frame of each field, its window, its steps and its sources, appended to the packet for the
 * backend (gpu_ripples.c), after the views.
 *
 * @param world The world
 */
void box_render_water_ripples_init(
    ecs_world_t *world);

/** Get the cells per side of a field of WaterRipples: the nearest power of two (a tie rounds up)
 * in BOX_MATERIAL_RIPPLES_RESOLUTION_MIN..BOX_MATERIAL_RIPPLES_RESOLUTION_MAX.
 *
 * @param resolution WaterRipples.resolution
 * @return The cells per side
 */
int32_t box_render_ripples_resolution(
    int32_t resolution);

/** Get the origin of the window of a field centered on a point of the water frame, by whole
 * cells: the cell of the point minus half the resolution.
 *
 * @param x X of the point in the water frame
 * @param z Z of the point in the water frame
 * @param cell World units of a cell
 * @param resolution Cells per side
 * @param out Receives the cell of the corner of the window, X and Z
 */
void box_render_ripples_window(
    double x,
    double z,
    double cell,
    int32_t resolution,
    int64_t *out);

/** Get the velocity of a RippleSource relative to the water it moves through.
 *
 * @param velocity World velocity of the source, X and Z
 * @param flow WaterFlow of the Water, NULL for still water
 * @param out Receives the velocity relative to the water, X and Z
 * @return The speed relative to the water, 0 below BOX_RENDER_RIPPLE_SPEED_MIN
 */
float box_render_ripples_relative(
    const float *velocity,
    const WaterFlow *flow,
    float *out);

/** Get the weight of the rectangle of a flowing Water at a point, the C twin of flow_weight of
 * water_ripples.wgsl: 0 outside it, rising smoothly (smoothstep) over fade inside each of its
 * edges to 1, the product of the two axes.
 *
 * @param flow The rectangle
 * @param fade Distance inside an edge over which the weight rises, in the units of the rectangle;
 * 0 or less for a weight of 1 inside
 * @param point The point, X and Z
 * @return The weight, 0..1
 */
float box_render_ripples_flow_weight(
    const box_render_ripple_flow_t *flow,
    float fade,
    const float *point);

/** Get the velocity of the water at a point of a field of WaterRipples, the C twin of the flow
 * pass of water_ripples.wgsl.
 *
 * It is the frame velocity plus the weighted average of the rectangle velocities relative to it
 * (box_render_ripples_flow_weight), exactly the frame velocity where no rectangle covers the point
 * or every covering one flows with the frame.
 *
 * @param flows The rectangles
 * @param count Rectangles
 * @param fade Distance inside an edge over which a weight rises, in the units of the rectangles
 * @param frame Velocity of the water frame (the WaterFlow of the Water of the field), X and Z
 * @param point The point, X and Z
 * @param out Receives the velocity, world units per second, X and Z
 * @return The sum of the weights of the rectangles at the point, 0 where none covers it
 */
float box_render_ripples_flow_at(
    const box_render_ripple_flow_t *flows,
    int32_t count,
    float fade,
    const float *frame,
    const float *point,
    float *out);

/** Get the wave terms of a step of a field of WaterRipples: the wave speed clamped to
 * BOX_RENDER_RIPPLE_COURANT and the damping as a factor keep of the velocity per step, (1 -
 * damping) to the power of the step, so the energy of h + keep (h - h_prev) shrinks by keep.
 *
 * @param ripples The component
 * @param cell World units of a cell
 * @param courant2 Receives (c dt / dx)^2
 * @param keep Receives the factor of the vertical velocity a step keeps
 * @return The wave speed the field moves with, world units per second
 */
float box_render_ripples_wave(
    const WaterRipples *ripples,
    float cell,
    float *courant2,
    float *keep);

/** Get the foam terms of a step of a field of WaterRipples, negative or not finite ones 0:
 * foam_spread, the share of the difference to its neighbours a cell takes per step (at most
 * BOX_RENDER_RIPPLE_FOAM_SPREAD_MAX), foam_decay kept per step, crest_foam per step per slope.
 *
 * @param ripples The component
 * @param cell World units of a cell
 * @param spread Receives the share taken from the neighbours per step
 * @param keep Receives the factor of the foam kept per step
 * @param crest Receives the foam formed per step per unit of slope
 */
void box_render_ripples_foam(
    const WaterRipples *ripples,
    float cell,
    float *spread,
    float *keep,
    float *crest);

/** Get the world velocity of a RippleSource the last ripple extract computed from the change of
 * its world position, for tests.
 *
 * @param world The world
 * @param source The entity with RippleSource
 * @param out Receives the velocity, X, Y and Z
 * @return Whether the extract knows the entity
 */
bool box_render_ripples_velocity(
    const ecs_world_t *world,
    ecs_entity_t source,
    float *out);

/** Register the system that appends the spectra of WaterSpectrum on the main thread: the
 * parameters of the spectrum of each scene, the time wrapped to its period and its water frame,
 * appended to the packet for the backend (gpu_spectrum.c), after the views.
 *
 * @param world The world
 */
void box_render_water_spectrum_init(
    ecs_world_t *world);

/** Get the texels per side of a cascade of a WaterSpectrum: the nearest power of two (a tie
 * rounds up) in BOX_MATERIAL_SPECTRUM_RESOLUTION_MIN..BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX.
 *
 * @param resolution WaterSpectrum.resolution
 * @return The texels per side
 */
int32_t box_render_spectrum_resolution(
    int32_t resolution);

/** Get the cascades of a WaterSpectrum, clamped to 1..BOX_RENDER_SPECTRUM_CASCADES.
 *
 * @param cascades WaterSpectrum.cascades
 * @return The cascades
 */
int32_t box_render_spectrum_cascades(
    int32_t cascades);

/** Fill the parameters of the initial spectrum of a record from a WaterSpectrum: the validated
 * resolution, cascades, tiles, cuts, wind, directionality, amplitude, seed and detail. The
 * entities, revision, time, offset and height scale are left alone.
 *
 * @param spectrum The component
 * @param out The record
 */
void box_render_spectrum_params(
    const WaterSpectrum *spectrum,
    box_render_water_spectrum_t *out);

/** Check whether two records have the same initial spectrum, so the backend keeps it.
 *
 * @param a The first record
 * @param b The second record
 * @return Whether their resolution, cascades, tiles, cuts, wind, directionality, amplitude and
 * seed are the same
 */
bool box_render_spectrum_same(
    const box_render_water_spectrum_t *a,
    const box_render_water_spectrum_t *b);

/** Get the angular frequency of a wave of a WaterSpectrum: the deep water dispersion
 * sqrt(g k) rounded down to a multiple of 2 pi / BOX_RENDER_SPECTRUM_PERIOD, as evolved
 * computes it in water_spectrum.wgsl.
 *
 * @param k Wave number, radians per world unit
 * @return Radians per second
 */
double box_render_spectrum_omega(
    double k);

/** Get the directional wave spectrum of a record at a wave vector, the C twin of spectrum_density
 * of water_spectrum.wgsl: height variance per wave vector area (JONSWAP of a fully developed sea,
 * spread by directionality, damped below BOX_RENDER_SPECTRUM_SHORTEST, times amplitude squared).
 *
 * @param s The record
 * @param kx Wave vector X, radians per world unit
 * @param kz Wave vector Z, radians per world unit
 * @return The density, 0 for the zero wave vector or no wind
 */
double box_render_spectrum_density(
    const box_render_water_spectrum_t *s,
    double kx,
    double kz);

/** Get the expected variance of the height, or of the slope along X plus that along Z, of a
 * cascade of a record: the sum of the density over the wave vectors of its grid between its
 * cuts, times the area of a cell of the grid (times k^2 for the slopes).
 *
 * @param s The record
 * @param cascade The cascade
 * @param slope Whether to get the slope variance instead of the height variance
 * @return The variance, 0 for a cascade the record lacks
 */
double box_render_spectrum_variance(
    const box_render_water_spectrum_t *s,
    int32_t cascade,
    bool slope);

/** Get the revision of the spectrum of a WaterSpectrum the last extract appended, for tests.
 *
 * @param world The world
 * @param water The entity that owns the WaterSpectrum
 * @param out Receives the revision
 * @return Whether the extract knows the spectrum
 */
bool box_render_spectrum_revision(
    const ecs_world_t *world,
    ecs_entity_t water,
    uint32_t *out);

#endif
