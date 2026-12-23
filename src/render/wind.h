/**
 * @file render/wind.h
 * @brief Wind of the scenes (wind.c) and the grass it sways (grass.c).
 */

#ifndef BOX_RENDER_WIND_H
#define BOX_RENDER_WIND_H

#include "render.h"
#include "packet_material.h"
#include "packet_terrain.h"

/** Axis the phase of the flutter of a vertex runs along, WIND_FLUTTER_AXIS of wind.wgsl */
#define BOX_RENDER_WIND_FLUTTER_AXIS {3.1f, 1.7f, 2.3f}

/** Period the flutter offset wraps to: 20 pi, over which the three sines of the flutter, at 1,
 * 1.3 and 0.7 times its phase, repeat */
#define BOX_RENDER_WIND_FLUTTER_PERIOD (62.83185307179586)

/** Smallest Wind.gust_scale the engine uses */
#define BOX_RENDER_WIND_GUST_SCALE_MIN (0.01f)

/** Smallest WindSway.height and flutter_reach a record keeps */
#define BOX_RENDER_WIND_MIN (1e-3f)

/** Relative amplitude of the sway of a plant around its lean, along the wind */
#define BOX_RENDER_WIND_SWAY (0.1f)

/** Relative amplitude of the sway of a plant across the wind */
#define BOX_RENDER_WIND_CROSS (0.06f)

/** Relative amplitude of the turn of a branch of a WindSway with pivots about the wind axis */
#define BOX_RENDER_WIND_BRANCH_CROSS (0.3f)

/** Frequency of the sway in Hz in a calm, and the Hz it gains per world unit per second of wind
 * speed, up to BOX_RENDER_WIND_SWAY_MAX */
#define BOX_RENDER_WIND_SWAY_BASE (0.25)

/** Rate of the wind clock in a calm, relative to its rate at BOX_WIND_FULL_SPEED: the rate grows
 * linearly from it to 1 at full speed, so a breeze of 2 m/s runs at a third */
#define BOX_RENDER_WIND_CLOCK_CALM (1.0 / 6.0)

/** Resolve the values of a Wind: the direction normalized ({1, 0} when zero or not finite), the
 * speed 0 when negative or not finite, the gust clamped to 0..1, the gust scale at least
 * BOX_RENDER_WIND_GUST_SCALE_MIN.
 *
 * @param wind The Wind
 * @param out Receives the resolved values
 */
void box_render_wind_resolve(
    const Wind *wind,
    Wind *out);

/** Frequency of the sway of a resolved Wind in Hz, which grows with its speed.
 *
 * @param wind The resolved Wind
 * @return The frequency
 */
double box_render_wind_sway_frequency(
    const Wind *wind);

/** Rate of the wind clock of a resolved Wind, seconds of the clock per second: from
 * BOX_RENDER_WIND_CLOCK_CALM in a calm linearly to 1 at BOX_WIND_FULL_SPEED and above.
 *
 * @param wind The resolved Wind
 * @return The rate
 */
double box_render_wind_clock_rate(
    const Wind *wind);

/** Advance the status of a Wind by a delta in double precision: the gust offset by speed times
 * delta along the direction, wrapped to BOX_WIND_GUST_PERIOD times the gust scale, the sway phase
 * by its frequency times delta, wrapped to 0..1, and time by delta.
 *
 * A negative or not finite delta advances nothing.
 *
 * @param wind The Wind
 * @param delta Seconds to advance by
 * @param status The status, advanced in place
 */
void box_render_wind_advance(
    const Wind *wind,
    double delta,
    WindStatus *status);

/** Get the Wind of a world as the WindSway records pack it: the singleton Wind, resolved, with
 * the state of its WindStatus; a calm wind without one.
 *
 * The gust offset moves back by the render origin, the
 * sway phase by the wave across it along the wind, and the flutter offset is the origin along
 * the flutter axis, all wrapped in double precision, so the patterns hold across a shift.
 *
 * @param world The world
 * @param origin Render origin of the frame (box_render_packet_t.origin)
 * @param out Receives the wind
 */
void box_render_wind_frame(
    const ecs_world_t *world,
    const double origin[3],
    box_render_wind_t *out);

/** Pack the WindSway fields of a material record: the sway, and the flutter and branch phases
 * computed from the wind clock in double precision; all 0 without a sway. The wind of the frame
 * is not in the record: the shaders read it from record 0.
 *
 * @param out The record
 * @param sway The WindSway, NULL for none
 * @param clock The wind clock (WindStatus.clock) the phases are packed for
 * @param origin_y Y of the render origin, which a WindSway.base without local_base is made
 *     relative to
 */
void box_render_wind_pack(
    box_render_material_t *out,
    const WindSway *sway,
    double clock,
    double origin_y);

/** Largest world distance a WindSway moves a vertex in a wind, which its shape bounds grow by,
 * 0 when calm.
 *
 * The bend along and across the wind at the strongest gust and sway (the drop that keeps the length
 * is below it) plus 1.15 times the flutter, the longest flutter vector; with pivots plus twice the
 * chord of the largest turn of a branch over size, which a branch and its parent turn by.
 *
 * @param sway The WindSway
 * @param wind The wind of the frame
 * @param size Largest world distance of a vertex of a shape from a pivot of its branch, the
 *   diameter of its bounds; ignored without pivots
 * @return The distance
 */
float box_render_wind_reach(
    const WindSway *sway,
    const box_render_wind_t *wind,
    float size);

/** Largest angle in radians a branch of a WindSway with pivots turns about its pivot: its
 * branch along and BOX_RENDER_WIND_BRANCH_CROSS of it across the wind, at most pi; 0 without
 * pivots or branch.
 *
 * @param sway The WindSway
 * @return The angle
 */
float box_render_wind_turn(
    const WindSway *sway);

/** Register the system that advances the WindStatus of the Wind and the observer that adds it,
 * called by the import of box.atmosphere.
 *
 * @param world The world
 */
void box_render_wind_import(
    ecs_world_t *world);

/** Fill the far field of a Grass, which the tiles of its terrain shade beyond its blades: it fades
 * in from the end of level 0, where the blades thin out, to BOX_RENDER_GRASS_FAR_FULL of the
 * distance where they end, covering the share of the ground its blades cover from above.
 *
 * @param g The Grass of the packet
 * @param wind The Wind of the frame, which the far field waves in
 * @param out Receives the far field
 */
void box_render_grass_far(
    const box_render_grass_t *g,
    const box_render_wind_t *wind,
    box_render_grass_far_t *out);

/** Pack the Wind of the frame as the blades of a Grass and the far field of its terrain read
 * it (GrassWind of grass_wind.wgsl).
 *
 * @param wind The Wind of the frame
 * @param field Receives the direction the wind blows toward and the offset of its gust field
 * @param strength Receives the speed, the gust, 1 over the gust scale and the phase of the sway
 * @param time Receives the phase of the swing and the flutter of the blades, the wind clock
 *     times BOX_RENDER_GRASS_WIND_RATE wrapped to 0..1, then 0
 */
void box_render_grass_wind(
    const box_render_wind_t *wind,
    float field[4],
    float strength[4],
    float time[4]);

/** Get the cascades of the directional light of a view a Grass casts into: those that start
 * within its shadow distance, none when the view renders no shadows or the Grass casts none.
 * Grass is of the outdoors, so it casts under no sun of an apart sector (shadows.apart).
 *
 * @param g The Grass of the packet
 * @param s The shadows of the view
 * @return Mask of the cascades, bit i for cascade i
 */
uint32_t box_render_grass_cascades(
    const box_render_grass_t *g,
    const box_render_view_shadows_t *s);

/** Get the distance from the camera at which the blades of a Grass that cast shadows start to
 * shrink away, so their shadows end without an edge: BOX_RENDER_GRASS_SHADOW_FADE of its shadow
 * distance.
 *
 * @param g The Grass of the packet
 * @return The distance, 0 for a Grass that casts no shadows
 */
float box_render_grass_shadow_fade(
    const box_render_grass_t *g);

/** Get the distance from the camera at which the shadow casting blades of a Grass thin out: the
 * nearer of where they shrink away (box_render_grass_shadow_fade) and where the view blades thin
 * out. Beyond it fewer, wider blades cast, whose shadows cover about as much ground.
 *
 * @param g The Grass of the packet
 * @return The distance, 0 for a Grass that casts no shadows
 */
float box_render_grass_shadow_thin(
    const box_render_grass_t *g);

/** Get how far along the light the shadow of a blade of a Grass reaches:
 * BOX_RENDER_GRASS_SHADOW_SLACK times where the shadow of its tallest blade meets the ground,
 * longer the lower the light, at most its shadow distance.
 *
 * The pass that places the blades that cast keeps those whose shadow within that reach falls into
 * the view.
 *
 * @param g The Grass of the packet
 * @param direction Normalized direction toward the light
 * @return The reach, 0 for a Grass that casts no shadows
 */
float box_render_grass_shadow_reach(
    const box_render_grass_t *g,
    const float direction[3]);

/** Find the far field the tiles of a terrain draw with: of the first Grass of the packet on the
 * sampled Terrain whose tiles draw with a grid mesh.
 *
 * @param p The packet
 * @param mesh Handle of the grid mesh of the tiles, 0 for none
 * @param out Receives the far field, all zero when no Grass grows on the terrain
 * @param shares Receives the share of the density of the Grass on each slice of the palette of
 *        the terrain, 0 where its density does not follow the materials
 * @return Whether a Grass grows on the terrain
 */
bool box_render_grass_far_of(
    const box_render_packet_t *p,
    uint32_t mesh,
    box_render_grass_far_t *out,
    float shares[BOX_RENDER_GRASS_SLICES]);

/** Fill the far fields of the first BOX_RENDER_GRASS_FAR_MAX Grasses of the packet that grow on
 * the terrain of the grid mesh of its tiles, and the share of each of them on each slice of the
 * palette, so each far field covers the ground as densely as its blades grow.
 *
 * @param p The packet
 * @param mesh Handle of the grid mesh of the tiles, 0 for none
 * @param out Receives the far field of each Grass, all zero past the last
 * @param shares Receives per slice the share of each Grass as unorm8, Grass k in byte k, 0 where
 *        the density of a Grass does not follow the materials
 * @return Whether a Grass grows on the terrain
 */
bool box_render_grass_fars_of(
    const box_render_packet_t *p,
    uint32_t mesh,
    box_render_grass_far_t out[BOX_RENDER_GRASS_FAR_MAX],
    uint32_t shares[BOX_RENDER_GRASS_SLICES]);

#endif
