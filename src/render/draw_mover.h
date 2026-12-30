/**
 * @file render/draw_mover.h
 * @brief Mover trees of the draws and the shadow slots of their casters (movers.c), and the
 * animation state of skinned instances (skin.c).
 */

#ifndef BOX_RENDER_DRAW_MOVER_H
#define BOX_RENDER_DRAW_MOVER_H

#include "draw.h"

/** Record the world bounds a caster slot of a batch has now, as box_draws_shadow_region with
 * the world transform of the slot (box_draws_slot_world).
 *
 * @param world The world, whose mesh cache has the mesh of the batch
 * @param d The state
 * @param b The batch
 * @param slot The slot
 * @param change 1 when the slot appears, -1 when it goes, 0 when it changes in place
 */
void box_draws_shadow_slot(
    const ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    int32_t change);

/** Write the frame record of a slot of a frame batch from the texture frame of its shape.
 *
 * A mover batch slot whose record moves with its mover (MappingObject, or MappingFrame without a
 * frame that inverts) keeps it relative to the mover, placed with BOX_RENDER_MOVER_FRAME.
 *
 * A MappingFrame record is fixed while its frame moves with the same mover, and is written every
 * frame otherwise (box_draw_frame_src_t.live).
 *
 * @param world The world
 * @param d The state
 * @param e The entity
 * @param b The batch
 * @param slot The slot
 * @param model The model matrix of the shape (box_draws_transform)
 * @param lookup Look the texture frame and the mapping mode up again, for a change that may
 * change the key; a transform keeps them
 */
void box_draws_frame_write(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    box_draw_batch_t *b,
    int32_t slot,
    const box_render_transform_t *model,
    bool lookup);

/** Follow the local transforms under movers, which move shapes in the frame of their mover: a
 * Position, Rotation or Scale of a dynamic entity, the WorldTransform the application writes for
 * a dynamic ManualTransform entity, and the movers that come and go.
 *
 * @param world The world
 */
void box_draws_mover_observers(
    ecs_world_t *world);

/** Write the frame records of the slots of the mover batches that are written every frame:
 * MappingFrame shapes whose texture frame does not move with their mover.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_live_frames(
    const ecs_world_t *world,
    box_render_draws_t *d);

/** Place the slots of every mover page with the movers: one compose per page that holds slots,
 * after the mover table, sent when a mover moved or the table changed.
 *
 * @param p The packet
 * @param d The state
 */
void box_draws_composes(
    box_render_packet_t *p,
    box_render_draws_t *d);

/** Check whether the shapes of a table of the dynamic transform query move with a mover, so their
 * transforms upload only on change: 3D shapes that inherit DynamicTransform through
 * DynamicTransformSpread, that no transform transition moves and that own no PlanarReflection.
 *
 * @param world The world
 * @param table The table
 * @param flat The shapes are 2D shapes
 * @param spread The pair of DynamicTransformSpread
 * @return Whether the shapes of the table are in mover batches
 */
bool box_draws_mover_table(
    const ecs_world_t *world,
    const ecs_table_t *table,
    bool flat,
    ecs_id_t spread);

/** Create the mover table of the state, which reads the mover registry of a world.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_movers_init(
    ecs_world_t *world,
    box_render_draws_t *d);

/** Free the mover table of the state.
 *
 * @param d The state
 */
void box_draws_movers_fini(
    box_render_draws_t *d);

/** Forget the mover table the backend has, after the backend changed.
 *
 * @param d The state
 */
void box_draws_movers_reset(
    box_render_draws_t *d);

/** Get the index of a mover in the mover registry, adding it to the table, and count a slot
 * that moves with it.
 *
 * @param world The world
 * @param d The state
 * @param mover The mover, 0 for the identity
 * @return The index, 0 for the identity
 */
uint32_t box_draws_mover_ref(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t mover);

/** Uncount a slot that moved with a mover, dropping the reference of the table to the mover
 * with its last slot.
 *
 * @param d The state
 * @param index The index of the mover, 0 for the identity
 */
void box_draws_mover_unref(
    box_render_draws_t *d,
    uint32_t index);

/** Get a mover of the table.
 *
 * @param d The state
 * @param index The index of the mover, 0 for the identity
 * @return The mover
 */
box_draw_mover_t* box_draws_mover(
    const box_render_draws_t *d,
    uint32_t index);

/** Place the movers of the table that the mover registry moved at their world transform. A
 * mover whose uniform world scale changed writes its subtree again, whose frame records divide
 * by the scale of their frame.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_movers_send(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Compose two transforms: the transform of a mover times a transform relative to it.
 *
 * @param out The world transform, not one of the inputs
 * @param pose The transform of the mover
 * @param local The transform relative to the mover
 */
void box_draws_compose(
    box_render_transform_t *out,
    const box_render_transform_t *pose,
    const box_render_transform_t *local);

/** Write the transform of a shape relative to its mover: the inverse of the world transform of
 * the mover times the model matrix of the shape, in double precision.
 *
 * @param out The transform relative to the mover
 * @param mover World transform of the mover, NULL for the identity
 * @param model The model matrix of the shape (box_draws_transform)
 */
void box_draws_relative(
    box_render_transform_t *out,
    const WorldTransform *mover,
    const box_render_transform_t *model);

/** Get the world transform of a slot: its transform, or for a mover batch its transform
 * composed with its mover.
 *
 * @param d The state
 * @param b The batch
 * @param slot The slot
 * @param tmp Storage for a composed transform
 * @return The world transform, the slot transform or tmp
 */
const box_render_transform_t* box_draws_slot_world(
    const box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    box_render_transform_t *tmp);

/** Get the record of the mover stream of a slot of a mover batch.
 *
 * @param b The batch
 * @param slot The slot
 * @return The record, NULL for a batch that is not a mover batch
 */
uint32_t* box_draws_slot_mover(
    box_draw_batch_t *b,
    int32_t slot);

/** Seconds the high part of the clock of the Skin instances counts in */
#define BOX_RENDER_SKIN_CLOCK (1024.0)

/** Clip a Skin instance fades from when it has a SkinPose instead (SKIN_POSED of skin.wgsl) */
#define BOX_RENDER_SKIN_POSED (-2.0f)

/** Split a time into the two floats the clips of the Skin instances play by: the whole
 * multiples of BOX_RENDER_SKIN_CLOCK and the seconds past them, so the difference of two times
 * stays exact enough after hours.
 *
 * @param time The game time or the time of the world in seconds
 * @param out Receives the multiples and the seconds past them
 */
void box_render_skin_clock(
    double time,
    float out[2]);

/** Write the animation state of an instance of a Skin into its surface record: the clip of
 * its Animator, how it plays from the game time of the frame on, or the time of the world
 * with UnscaledTime, and the clip it fades from (skin.wgsl).
 *
 * @param world The world
 * @param e The entity
 * @param out The surface record, with the surface of its shape
 */
void box_draws_skin(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_render_surface_t *out);

/** Set the bake flags of a key, so captures tell static shapes (bake: opaque, not moving, in a
 * scene whose root has LightBake or ReflectionBake) and opaque shapes a mover carries (carried,
 * for sector grids) apart.
 *
 * @param world The world
 * @param e The entity
 * @param allowed Whether the shape can bake at all, false for 2D shapes
 * @param key The key, its scene and blend computed
 */
void box_draws_key_bake(
    ecs_world_t *world,
    ecs_entity_t e,
    bool allowed,
    box_draw_key_t *key);

#endif
