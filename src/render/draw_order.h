/**
 * @file render/draw_order.h
 * @brief Draw order of the 2D shapes and glyphs (order.c) and the walk of the changed subtrees that
 * composes the fade of their shapes (draw_walk.c).
 */

#ifndef BOX_RENDER_DRAW_ORDER_H
#define BOX_RENDER_DRAW_ORDER_H

#include "draw.h"

/** Mark every entity of the changed subtrees, the roots included, once per subtree a walk does
 * not cover.
 *
 * The walk carries the Opacity and Tint of the ancestors down, so each shape gets its fade
 * (BOX_DRAW_FADE in DrawSlot.changed) without walking up the hierarchy again.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_walk(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Compose the Opacity and the Tint of an ancestor after those of the nearer ancestors.
 *
 * @param opacity Its Opacity, NULL for none
 * @param t Its Tint, NULL for none
 * @param fade The product of the Opacity of the nearer ancestors, receives it with this one
 * @param tint The tints of the nearer ancestors, receives them with this one
 */
void box_draws_fade_step(
    const Opacity *opacity,
    const Tint *t,
    float *fade,
    box_draw_tint_t *tint);

/** Multiply the Opacity and compose the Tint of the ancestors, through ChildOf and Parent.
 *
 * @param world The world
 * @param e The entity
 * @param tint Receives the composed tints of the ancestors, keep 1 and add 0 without any
 * @return The product of the opacities, 1 when no ancestor has an Opacity
 */
float box_draws_fade(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_tint_t *tint);

/** Initialize the draw order of the 2D slots.
 *
 * @param d The state
 */
void box_draws_order_init(
    box_render_draws_t *d);

/** Release the draw order of the 2D slots.
 *
 * @param d The state
 */
void box_draws_order_fini(
    box_render_draws_t *d);

/** Remember that a 2D slot was added or removed, so the runs are made again.
 *
 * A slot of an entity the order does not have yet makes the order again.
 *
 * @param d The state
 * @param e The entity of the slot, 0 for a removed slot
 */
void box_draws_order_slot(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Bring the draw order of the 2D slots up to date.
 *
 * 2D shapes and glyphs draw in hierarchy order, not by view depth: parents before children,
 * siblings by Position z, then OrderedChildren order or entity id, a shape before its glyphs. New
 * entities, hierarchy, z or child order changes make the order again, moved slots only the runs.
 *
 * Making the runs ranks the shapes and glyphs of every tree (box_draw_order_t) along the order
 * into their shading (ids[1]) with box_draws_rank_next. The 2D shader lifts the depth of each by
 * its rank over the coplanar elements of its tree drawn before it, at any angle in perspective.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_order_update(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Make the draw order again when the Position z of an entity it was made from changed.
 *
 * @param world The world
 * @param d The state
 * @param e The entity whose Position was set or removed
 */
void box_draws_order_position(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Add the runs of the draw order to the packet, pointing at the ordered records of their
 * batches.
 *
 * @param p The packet
 * @param d The state
 */
void box_draws_send_ordered(
    box_render_packet_t *p,
    box_render_draws_t *d);

#endif
