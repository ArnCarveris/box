/**
 * @file render/draw_water.h
 * @brief Water waves and caustics of the draws (water_waves.c, water_caustics.c).
 */

#ifndef BOX_RENDER_DRAW_WATER_H
#define BOX_RENDER_DRAW_WATER_H

#include "draw.h"
#include "packet_water.h"

/** Resolve a WaterWave to what it travels with: its normalized direction (+X for a zero or
 * non finite one), its wave number k = 2 pi / wavelength and its angular frequency, speed times
 * k, or sqrt(g k) without a speed (deep water dispersion, g BOX_MATERIAL_WATER_GRAVITY).
 *
 * @param wave The wave
 * @param direction Receives the direction, NULL to skip
 * @param k Receives the wave number, 0 for a disabled wave, NULL to skip
 * @param omega Receives the angular frequency, 0 for a disabled wave, NULL to skip
 * @return Whether the wave is enabled: a positive finite wavelength
 */
bool box_draws_water_wave_resolve(
    const WaterWave *wave,
    float *direction,
    double *k,
    double *omega);

/** Get the rate a wave's phase grows with: k times the WaterFlow velocity along its direction
 * plus its angular frequency, radians per second, 0 for a disabled wave.
 *
 * @param wave The wave
 * @param flow The velocity of the surface, NULL for still water
 * @return The rate
 */
double box_draws_water_wave_rate(
    const WaterWave *wave,
    const WaterFlow *flow);

/** Advance the phases of the waves of a WaterWaves by a time step in double precision, at the
 * rates of box_draws_water_wave_rate, wrapped to 0..2 pi.
 *
 * @param phases The phases of the BOX_MATERIAL_WATER_WAVES waves
 * @param waves The waves
 * @param flow The velocity of the surface, NULL for still water
 * @param dt Seconds, a step that is not finite or negative does nothing
 */
void box_draws_water_waves_step(
    double *phases,
    const WaterWaves *waves,
    const WaterFlow *flow,
    double dt);

/** Pack a WaterWaves with its phases into a set of the wave table: the directions normalized,
 * the phases as f32 below 2 pi, the steepness clamped to 0..1 and a disabled wave zero.
 *
 * @param out The set
 * @param waves The waves
 * @param phases The phases of the BOX_MATERIAL_WATER_WAVES waves
 */
void box_draws_water_waves_pack(
    box_render_water_waves_t *out,
    const WaterWaves *waves,
    const double *phases);

/** Get the set of the wave table of an owner of the material table, 0 for none.
 *
 * @param m The table
 * @param owner The owner
 * @return The set
 */
uint32_t box_draws_water_waves_find(
    const box_draw_materials_t *m,
    ecs_entity_t owner);

/** Get the set of the wave table of an owner whose Water has WaterWaves, or hand it a free one
 * whose phases start as if integrated from time 0 to the time of the table. 0 when the table is
 * full, logged once.
 *
 * @param m The table
 * @param owner The owner
 * @param waves Its waves
 * @param flow Its WaterFlow, NULL for none
 * @return The set
 */
uint32_t box_draws_water_waves_set(
    box_draw_materials_t *m,
    ecs_entity_t owner,
    const WaterWaves *waves,
    const WaterFlow *flow);

/** Integrate the phases of every set of the wave table to the time of the table with the
 * WaterWaves and WaterFlow of its owner, and free the sets whose owner is gone, no longer owns
 * a slot or lost its Water, WaterWaves or the water MeshShader of its scene.
 *
 * @param world The world
 * @param m The table
 */
void box_draws_water_waves_advance(
    const ecs_world_t *world,
    box_draw_materials_t *m);

/** Create the buffer of the wave table if needed and upload the sets that changed.
 *
 * @param m The table
 * @param p The packet
 */
void box_draws_water_waves_upload(
    box_draw_materials_t *m,
    box_render_packet_t *p);

/** Free the wave table.
 *
 * @param m The table
 */
void box_draws_water_waves_fini(
    box_draw_materials_t *m);

/** Get the cells per world unit of a WaterCaustics: 1 over its scale, which is at least
 * BOX_RENDER_CAUSTICS_MIN; 1 over the default scale for a scale that is not finite.
 *
 * @param caustics The caustics
 * @return The frequency
 */
float box_draws_water_caustics_frequency(
    const WaterCaustics *caustics);

/** Phase of the animation of WaterCaustics at a time: speed times time over
 * BOX_RENDER_CAUSTICS_LOOP wrapped to [0, 1) in double precision, 0 when not finite.
 *
 * @param speed WaterCaustics.speed, cells per second
 * @param time Total render time
 * @return The phase
 */
float box_draws_water_caustics_phase(
    float speed,
    double time);

/** Advance the water frame of WaterCaustics by a time step in double precision: the WaterFlow
 * velocity times the frequency of the caustics times the step, wrapped to
 * 0..BOX_RENDER_CAUSTICS_PERIOD cells, 0 when not finite.
 *
 * @param frame The X and Z offset of the frame in cells
 * @param caustics The caustics
 * @param flow The velocity of the surface, NULL for still water
 * @param dt Seconds, a step that is not finite or negative does nothing
 */
void box_draws_water_caustics_step(
    double *frame,
    const WaterCaustics *caustics,
    const WaterFlow *flow,
    double dt);

/** Check whether the record of a Water with WaterCaustics changes every frame: it has a
 * WaterFlow or a speed other than 0, and a strength above 0.
 *
 * @param caustics The caustics, NULL for none
 * @param flow The WaterFlow, NULL for none
 * @return Whether it moves
 */
bool box_draws_water_caustics_moves(
    const WaterCaustics *caustics,
    const WaterFlow *flow);

/** Get the water frame of the WaterCaustics of an owner at the time of the table. An owner with a
 * WaterFlow keeps its frame in the table, created as if integrated from time 0; still water has
 * the frame 0.
 *
 * @param m The table
 * @param owner The owner
 * @param caustics Its caustics
 * @param flow Its WaterFlow, NULL for none
 * @param out The X and Z offset of the frame in cells
 */
void box_draws_water_caustics_frame(
    box_draw_materials_t *m,
    ecs_entity_t owner,
    const WaterCaustics *caustics,
    const WaterFlow *flow,
    float *out);

/** Pack a WaterCaustics into the caustics words of a Water record, which hold the Fresnel of a
 * record without Water: its strength when positive and finite, the inverse of its scale and its
 * depth (at least BOX_RENDER_CAUSTICS_MIN), its water frame and its phase at the time.
 *
 * Without one or without a strength the words are 0, which draws as without one.
 *
 * @param out The record
 * @param caustics The component, NULL for none
 * @param flow The WaterFlow of the Water its frame moves with, NULL for none
 * @param frame Offset of its water frame in cells, wrapped
 * @param origin Render origin, which the frame moves back by
 * @param time Total render time the phase is computed at
 */
void box_draws_water_caustics_pack(
    box_render_material_t *out,
    const WaterCaustics *caustics,
    const WaterFlow *flow,
    const float *frame,
    const double *origin,
    double time);

/** Get the water frame of the WaterCaustics of an owner at a time without changing the table,
 * where the shader has moved its record to by then.
 *
 * @param m The table
 * @param owner The owner
 * @param caustics Its caustics
 * @param flow Its WaterFlow, NULL for none
 * @param time Total render time
 * @param out The X and Z offset of the frame in cells
 */
void box_draws_water_caustics_at(
    const box_draw_materials_t *m,
    ecs_entity_t owner,
    const WaterCaustics *caustics,
    const WaterFlow *flow,
    double time,
    float *out);

/** Get the water frame of the WaterCaustics of an owner the table holds without changing it.
 *
 * @param m The table
 * @param owner The owner
 * @param out The X and Z offset of the frame in cells, 0 for an owner without one
 * @return Whether the table holds a frame of the owner
 */
bool box_draws_water_caustics_find(
    const box_draw_materials_t *m,
    ecs_entity_t owner,
    float *out);

/** Forget the water frames of the WaterCaustics whose owner is gone, no longer owns a slot or
 * lost its Water, WaterCaustics, WaterFlow or the water MeshShader of its scene. The frames are
 * moved on when their record is packed (box_draws_water_caustics_frame) and by the shader between.
 *
 * @param world The world
 * @param m The table
 */
void box_draws_water_caustics_advance(
    const ecs_world_t *world,
    box_draw_materials_t *m);

/** Free the water frames of the WaterCaustics.
 *
 * @param m The table
 */
void box_draws_water_caustics_fini(
    box_draw_materials_t *m);

#endif
