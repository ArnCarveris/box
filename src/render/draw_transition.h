/**
 * @file render/draw_transition.h
 * @brief Transition targets of the draws: bounds (transition_bounds.c) and material records
 * (transition_material.c).
 */

#ifndef BOX_RENDER_DRAW_TRANSITION_H
#define BOX_RENDER_DRAW_TRANSITION_H

#include "draw.h"
#include "shadows.h"
#include "packet_transition.h"

/** Copy the material components of a record into the target material of a material
 * transition, with no node.
 *
 * @param out The target material
 * @param material Material components the record was encoded from
 * @param kind box_draw_transition_kind_t of the record
 */
void box_draws_transition_target(
    box_draw_transition_material_t *out,
    const box_draw_material_t *material,
    box_draw_transition_kind_t kind);

/** Encode a record from a material transition with the encoding of the game thread: a table
 * record with box_draws_material_pack, a 2D shading or glyph with box_draws_material, a mesh
 * shading with box_draws_mesh_shading, a shadow with box_draws_box_shadow_encode.
 *
 * Words that do not depend on a transitioned component (clip, rank, glyph atlas area, mesh
 * material slot, emissive.w of a polygon) are left as they are.
 *
 * Pure: reads no world, so the resolver calls it on the render thread.
 *
 * @param material The material, with the rendered values of its nodes
 * @param dst The record in the packet data, unaligned
 */
void box_draws_transition_encode(
    const box_draw_transition_material_t *material,
    void *dst);

/** Apply the Tint and Opacity of an entity after a chain of composed tints and opacities, as
 * box_draws_fade and box_draws_mesh_shading compose them.
 *
 * @param world The world
 * @param e The entity
 * @param tint The composed tints of the chain
 * @param alpha The product of the opacities of the chain
 */
void box_draws_transition_fade_own(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_tint_t *tint,
    float *alpha);

/** Get the value of a component in the target material of a material or shading record.
 *
 * @param material The material
 * @param component The component
 * @return The value, NULL for a component that is not a material component
 */
void* box_draws_transition_value(
    box_draw_transition_material_t *material,
    box_render_transition_component_t component);

/** Write the transform and the shading of a shadow from a box shadow record with the encoding
 * of the game thread (box_draws_box_shadow_patch), using the rendered Tint, Opacity and fade.
 *
 * The rendered Border is applied to the shape first, so the cutout radius and the cover alpha
 * follow it. Pure: the resolver calls it on the render thread.
 *
 * @param record The record, its material holding the rendered values
 * @param shadow The BoxShadow its node renders
 * @param world World matrix the shape renders at, relative to the render origin
 * @param origin The render origin of the packet
 * @param transform The box_render_transform_t of the shadow in the packet data, unaligned
 * @param shading The box_render_shading_t of the shadow in the packet data, unaligned
 */
void box_draws_transition_box_shadow(
    const box_draw_transition_box_shadow_t *record,
    const BoxShadow *shadow,
    mat4 world,
    const double *origin,
    void *transform,
    void *shading);

/** Send the fade record of a node of a Tint or Opacity transition: the composed Tint and
 * Opacity from its parent node, or of every ancestor without a parent node, and its target.
 *
 * @param world The world
 * @param p The packet
 * @param e The entity of the node
 * @param node The node id
 * @param parent The parent node, 0 for none
 * @param tint The composed tints of the chain from the parent node, NULL without one
 * @param alpha The product of the opacities of that chain, read with tint
 * @param leaving_tint The neutral Tint a removed Tint of the node animates to, NULL when it does
 * not leave
 * @param leaving_opacity The neutral Opacity a removed Opacity of the node animates to, NULL
 * when it does not leave
 */
void box_draws_transition_send_fade(
    const ecs_world_t *world,
    box_render_packet_t *p,
    ecs_entity_t e,
    uint32_t node,
    uint32_t parent,
    const box_draw_tint_t *tint,
    float alpha,
    const Tint *leaving_tint,
    const Opacity *leaving_opacity);

/** Make the range of a single matrix.
 *
 * @param m The matrix
 * @param out Receives the range
 */
void box_draws_range_point(
    mat4 m,
    box_draw_transition_range_t *out);

/** Get the range of the product of two matrices that lie in ranges, element by element in the
 * order of glm_mul, so the range of the product of two single matrices is their glm_mul.
 * A single matrix operand takes plain products, with the same result as the interval math.
 *
 * @param a The range of the left matrix
 * @param b The range of the right matrix
 * @param out Receives the range of a * b, which may be a or b
 */
void box_draws_range_mul(
    const box_draw_transition_range_t *a,
    const box_draw_transition_range_t *b,
    box_draw_transition_range_t *out);

/** Get the local matrix of the target pose of an entity, identity without a Position.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the matrix
 */
void box_draws_target_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out);

/** Get the target world matrix of the parent of a node without a parent node relative to an
 * origin: that of its nearest ancestor with a WorldTransform, identity for none.
 *
 * @param world The world
 * @param e The entity of the node
 * @param origin The origin, NULL for the origin of the world
 * @param out Receives the matrix
 * @return Whether an ancestor has a WorldTransform
 */
bool box_draws_parent_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    const double *origin,
    mat4 out);

/** Get the range of the world matrices of a node: the range of its parent node times its
 * chain, times the range of its local matrices.
 *
 * @param rel The target chain from the parent node, or the world matrix of the parent
 * @param up The range of the parent node, NULL without a parent node
 * @param lo The minimum of the position, rotation and scale
 * @param hi The maximum of the position, rotation and scale
 * @param out Receives the range
 */
void box_draws_range_pose(
    mat4 rel,
    const box_draw_transition_range_t *up,
    vec3 lo[3],
    vec3 hi[3],
    box_draw_transition_range_t *out);

/** Check whether the shape, the BoxShadow or a glyph of an entity has a slot in an alive shadow
 * caster batch. A BoxShadow is drawn blended and casts nothing today; it is checked so the range
 * of its node follows it, as box_transition_send_slots moves it with its shape.
 *
 * @param world The world
 * @param d The state of the batches
 * @param e The entity, alive
 * @return Whether it has
 */
bool box_draws_entity_casts(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e);

/** Get the world bounds of a slot of a caster batch at every matrix of a range times the
 * target chain of the slot (box_draws_shadow_bounds), or the whole scene without its mesh.
 *
 * @param world The world, whose mesh cache has the mesh of the batch
 * @param b The batch
 * @param slot The slot
 * @param range The range of the world matrices of the node that moves the slot
 * @param rel The target chain from the node down to the instance, with the instance matrix
 * @param out Receives the bounds
 */
void box_draws_range_region(
    const ecs_world_t *world,
    box_draw_batch_t *b,
    int32_t slot,
    const box_draw_transition_range_t *range,
    mat4 rel,
    box_render_shadow_region_t *out);

#endif
