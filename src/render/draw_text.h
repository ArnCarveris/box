/**
 * @file render/draw_text.h
 * @brief Text and 2D shape records of the draws (text_draw.c, shape2d.c).
 */

#ifndef BOX_RENDER_DRAW_TEXT_H
#define BOX_RENDER_DRAW_TEXT_H

#include "draw.h"
#include "packet_material.h"

/** Get the material components the glyphs of a Text are written from.
 *
 * @param world The world
 * @param e The entity
 * @param tint Receives the tints of the ancestors that out points at
 * @param out Receives the material
 */
void box_draws_text_material(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_tint_t *tint,
    box_draw_material_t *out);

/** Get the material a glyph in a colored span is written from: the color of the span and its
 * alpha times the opacity of the text.
 *
 * @param material Material components of the text
 * @param color Display encoded color of the span
 * @param out Receives the material, pointing at rgb and opacity
 * @param rgb Receives the color of the span
 * @param opacity Receives the opacity of the glyph
 */
void box_draws_glyph_span_material(
    const box_draw_material_t *material,
    const rgba *color,
    box_draw_material_t *out,
    Rgb *rgb,
    Opacity *opacity);

/** Write the shape of a 2D shape into its instance data, over the 3D surface constants.
 *
 * Material holds the corner radius, border width and border color of a rectangle or the end
 * points of a line, emissive w the aspect of a rectangle or the negated width of a line.
 *
 * A sliced rectangle holds its slice index in uv.x. A polygon holds its border as a rectangle
 * does, in local units, and the index of its polygon record in emissive w.
 *
 * @param out The shading
 * @param material Material components of the entity, with its Shape2D
 * @param border Linear border color mixed toward the tints, NULL for the color of the Border
 */
void box_draws_shape2d(
    box_render_shading_t *out,
    const box_draw_material_t *material,
    const float *border);

/** Register the glyph batches of the texts: their slots, quad mesh and observers.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_text_init(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Bring the glyphs of a changed Text into their batches and write their instances.
 *
 * Glyphs that keep their slots record the streams of the change; new slots write every stream.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param kinds box_draw_kind_t, the streams the change writes
 */
void box_draws_text_update(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    uint8_t kinds);

/** Remove every glyph slot of a Text.
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 */
void box_draws_text_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Write the instances of the texts that change every frame without a notification: the glyph
 * transforms of a DynamicTransform text and the glyph shading of a DynamicMaterial one, into the
 * streams their batches upload every frame.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_text_dynamic(
    ecs_world_t *world,
    box_render_draws_t *d);

#endif
