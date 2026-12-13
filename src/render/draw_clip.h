/**
 * @file render/draw_clip.h
 * @brief Clip rectangles and slices of the 2D shapes of the draws (clip.c).
 */

#ifndef BOX_RENDER_DRAW_CLIP_H
#define BOX_RENDER_DRAW_CLIP_H

#include "draw.h"

/** Initialize the clip areas of the 2D draws.
 *
 * @param d The state
 */
void box_draws_clips_init(
    box_render_draws_t *d);

/** Release the clip areas of the 2D draws.
 *
 * @param d The state
 */
void box_draws_clips_fini(
    box_render_draws_t *d);

/** Get the clip index of the nearest ClipChildren ancestor of an entity, giving the ancestor
 * an index when it has none.
 *
 * The walk stops at a LayoutFloat that is not a clipped overlay; when that float has
 * hide_clipped, the entity takes the clip index of the float, which hides with its anchor.
 *
 * @param world The world
 * @param d The state
 * @param e The entity, whose own ClipChildren does not clip it
 * @return The clip index, 0 when no ancestor clips
 */
int32_t box_draws_clip_of(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Compute the clip record of an element again in the next send, when it has ClipChildren:
 * its transform, its bounds or its Border changed.
 *
 * @param d The state
 * @param e The element
 */
void box_draws_clip_stale(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Count an element that got ClipChildren.
 *
 * @param d The state
 */
void box_draws_clip_added(
    box_render_draws_t *d);

/** Free the clip index of an element that lost ClipChildren.
 *
 * @param d The state
 * @param e The element
 */
void box_draws_clip_removed(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Get the index of the slice record of a sliced 2D shape, giving it one when it has none, and
 * mark the record to be computed again in the next send.
 *
 * A slice record takes two consecutive records of the clip buffer, computed in a send with the
 * clips from the Shape2D, Image, ImageSlice and the size of the texture of the image of the
 * shape.
 *
 * @param d The state
 * @param e The shape, which changed
 * @return The index of the first of its two records
 */
int32_t box_draws_slice_of(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Free the slice record of a 2D shape that is removed or no longer sliced, if it has one.
 *
 * @param d The state
 * @param e The shape
 */
void box_draws_slice_release(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Compute the slice record of a sliced 2D shape: the nine parts of its Image, as fractions of
 * the element, or the plain Image while the texture has no size: no Texture and no Surface
 * that renders into it (box_surface_texture_size).
 *
 * @param world The world
 * @param e The shape
 * @param out Receives the record
 * @return Whether the shape is still sliced
 */
bool box_draws_slice_record(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_render_slice_t *out);

/** Get the index of the polygon record of a polygon, giving it one when it has none or when its
 * record no longer holds its edges, and mark it to be computed in the next send when it is new,
 * moved or its shape changed.
 *
 * The record takes BOX_RENDER_POLYGON_RECORDS(edges) consecutive records of the clip buffer,
 * which the edges of its Shape2D size; its index changes only when they no longer fit.
 *
 * @param world The world
 * @param d The state
 * @param e The shape, with a polygon Shape2D
 * @param changed Whether its shape may have changed, a write of its shading; a move alone
 * keeps the record
 * @return The index of the first clip record of its record
 */
int32_t box_draws_polygon_of(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    bool changed);

/** Free the polygon record of a 2D shape that is removed or no longer a polygon, if it has one.
 *
 * @param d The state
 * @param e The shape
 */
void box_draws_polygon_release(
    box_render_draws_t *d,
    ecs_entity_t e);

/** Write the areas of the clips into the clip buffer when one changed: added, removed, moved,
 * resized or reparented; and the slice records of the sliced 2D shapes and the polygon records
 * of the polygons that changed.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_clips_send(
    const ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Forget the clip buffer the backend had, so it is created and uploaded again.
 *
 * @param d The state
 */
void box_draws_clips_reset(
    box_render_draws_t *d);

/** Get a clip index for an entity from a map of a kind of record, giving it one when it has
 * none. A new index holds a zero record until the next send computes it.
 *
 * @param c The clips
 * @param map The map of the kind of record: c->index for ClipChildren, c->floats for a
 * hide_clipped float, c->planes for the anchor of a layer group
 * @param e The entity
 * @return The clip index
 */
int32_t box_draws_clip_index(
    box_draw_clips_t *c,
    ecs_map_t *map,
    ecs_entity_t e);

/** Free the clip index of an entity in a map of a kind of record.
 *
 * @param c The clips
 * @param map The map of the kind of record
 * @param e The entity
 */
void box_draws_clip_free(
    box_draw_clips_t *c,
    ecs_map_t *map,
    ecs_entity_t e);

/** Get the anchor of the layer group of a 2D shape or text: the topmost entity with a 2D shape
 * among the entity and its ancestors. The layers of a group are drawn on the plane of its
 * anchor where they lie in it (box_render_plane_t).
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @return The anchor, 0 when neither the entity nor an ancestor has a 2D shape
 */
ecs_entity_t box_draws_plane_anchor(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Get the index of the plane record of the layer group of an anchor, giving the anchor one
 * when it has none.
 *
 * @param d The state
 * @param anchor The anchor of the group
 * @return The clip index of the plane record
 */
int32_t box_draws_plane_of(
    box_render_draws_t *d,
    ecs_entity_t anchor);

/** Free the plane records of the anchors that no longer anchor a group.
 *
 * @param d The state
 * @param anchors The anchors the order has, a map of the anchor entities
 */
void box_draws_planes_keep(
    box_render_draws_t *d,
    const ecs_map_t *anchors);

/** Compute the plane record of an anchor from its world transform.
 *
 * @param world The world
 * @param anchor The anchor
 * @param out Receives the record, as a clip record of the clip buffer
 */
void box_draws_plane_record(
    const ecs_world_t *world,
    ecs_entity_t anchor,
    box_render_clip_t *out);

#endif
