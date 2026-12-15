/**
 * @file transition_test.h
 * @brief Helpers the transition suites share: a world that renders into the null backend,
 * stepped with a fixed delta, and the reads of the slots the backend got in the last packet.
 */

#ifndef TRANSITION_TEST_H
#define TRANSITION_TEST_H

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>
#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "draw_store.h"
#include "transitions.h"
#include "packet_transition.h"

/** Get the node id the extract gave an entity.
 *
 * @param world The world
 * @param entity The entity
 * @return The node id, 0 when the entity has no node
 */
static inline uint32_t box_render_transition_test_node(
    ecs_world_t *world,
    ecs_entity_t entity)
{
    return box_render_transitions_node(box_render_transitions_get(world), entity);
}

/** Get the value the transition resolver computed for a component of an entity in the last
 * packet it resolved; call on the main thread after box_render_sync.
 *
 * @param world The world
 * @param entity The entity, which has Transition
 * @param component The component id, one that box_transition_supported accepts
 * @param out Receives the value in the layout of the component, the size of the component
 * @return Whether the entity has a node and the node has a value of the component
 */
static inline bool box_render_transition_test_value(
    ecs_world_t *world,
    ecs_entity_t entity,
    ecs_entity_t component,
    void *out)
{
    box_render_transition_component_t c;
    uint32_t node = box_render_transition_test_node(world, entity);

    return node && box_render_transition_component(
        box_render_transitions_get(world), component, &c) &&
        box_render_transition_table_value(box_render_transition_table_get(world), node, c, out);
}

/** Seconds every frame advances the world, a power of two so the clock is exact */
#define TR_DELTA (0.25f)

/** Create a world that renders into the null backend.
 *
 * @param null Receives the backend
 * @return The world
 */
static inline ecs_world_t* tr_world(
    box_render_null_t **null)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);

    return world;
}

/** Delete a world and its null backend.
 *
 * @param world The world
 * @param null The backend
 */
static inline void tr_fini(
    ecs_world_t *world,
    box_render_null_t *null)
{
    ecs_fini(world);
    box_render_null_free(null);
}

/** Run one frame and wait until the render thread resolved its packet.
 *
 * @param world The world
 */
static inline void tr_frame(
    ecs_world_t *world)
{
    ecs_progress(world, TR_DELTA);
    box_render_sync(world);
}

/** Create a world that renders into the null backend with a view, so the batches are sent.
 *
 * @param null Receives the backend
 * @return The world
 */
static inline ecs_world_t* tr_scene(
    box_render_null_t **null)
{
    ecs_world_t *world = tr_world(null);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 20});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});

    return world;
}

/** Read the rendered Rgb of an entity.
 *
 * @param world The world
 * @param e The entity
 * @return The value the resolver computed for the last packet
 */
static inline Rgb tr_rgb(
    ecs_world_t *world,
    ecs_entity_t e)
{
    Rgb result = {0};
    box_render_sync(world);
    test_assert(box_render_transition_test_value(world, e, ecs_id(Rgb), &result));

    return result;
}

/** Unpack the unorm16x4 color of a 2D shading, as unpack2x16unorm does.
 *
 * @param out Four floats receiving r, g, b, a
 * @param packed The two words of the packed color
 */
static inline void tr_color_unpack(
    float *out,
    const uint32_t *packed)
{
    int32_t i;
    for (i = 0; i < 4; i ++) {
        out[i] = (float)((packed[i / 2] >> (16 * (i % 2))) & 0xFFFFu) / 65535.0f;
    }
}

/** Count the records of an op in the last packet.
 *
 * @param null The backend
 * @param op The op
 * @return The records
 */
static inline int32_t tr_records(
    const box_render_null_t *null,
    box_render_transition_op_t op)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&null->last.transitions); i ++) {
        const box_render_transition_record_t *r = ecs_vec_get_t(
            &null->last.transitions, box_render_transition_record_t, i);
        result += r->op == op;
    }

    return result;
}

/** Count the records of an op in the last packet, once the render thread resolved it.
 *
 * @param world The world
 * @param null The backend
 * @param op The op
 * @return The records
 */
static inline int32_t tr_ops(
    ecs_world_t *world,
    const box_render_null_t *null,
    box_render_transition_op_t op)
{
    box_render_sync(world);

    return tr_records(null, op);
}

/** Create a box shape.
 *
 * @param world The world
 * @param parent ChildOf parent, 0 for none
 * @param x Its x position
 * @return The shape
 */
static inline ecs_entity_t tr_shape(
    ecs_world_t *world,
    ecs_entity_t parent,
    float x)
{
    ecs_entity_t e = parent ? ecs_new_w_pair(world, EcsChildOf, parent) : ecs_new(world);
    ecs_set(world, e, Position, {x, 0, 0});
    ecs_set(world, e, Box, {1, 2, 3});
    ecs_set(world, e, Rgb, {200, 100, 50});

    return e;
}

/** Get the batch of the shape of an entity.
 *
 * @param world The world
 * @param e The entity
 * @return The batch
 */
static inline box_draw_batch_t* tr_batch(
    ecs_world_t *world,
    ecs_entity_t e)
{
    box_render_draws_t *d = box_draws_state(world);
    const DrawSlot *ds = ecs_get(world, e, DrawSlot);
    test_assert(d != NULL);
    test_assert(ds != NULL);
    test_assert(ds->batch >= 0);

    return box_draws_batch(d, ds->batch);
}

/** Read a slot of a stream of a batch from the run upload of the last packet: the upload of
 * the store handle of the stream at the first slot of the batch, which the resolver patched.
 * A batch that is not dynamic for the stream has no run upload, and out is left as it is.
 *
 * @param world The world
 * @param null The backend
 * @param b The batch
 * @param slot The slot
 * @param stream BOX_RENDER_STREAM_TRANSFORM, which is dynamic for a dynamic_transform batch,
 *        or BOX_RENDER_STREAM_SHADING, which is dynamic for a dynamic_material batch
 * @param stride Bytes of a slot of the stream
 * @param out Receives the stride bytes of the slot
 * @return Whether the slot was in a run upload of the last packet
 */
static inline bool tr_slot_rendered(
    ecs_world_t *world,
    const box_render_null_t *null,
    box_draw_batch_t *b,
    int32_t slot,
    int32_t stream,
    uint32_t stride,
    void *out)
{
    box_render_draws_t *d = box_draws_state(world);
    bool dynamic = stream == BOX_RENDER_STREAM_TRANSFORM
        ? b->key.dynamic_transform : b->key.dynamic_material;
    bool result = false;
    int32_t i;
    box_render_sync(world);
    if (!dynamic) {
        goto done;
    }

    uint32_t handle = box_draws_store_handle(box_draws_batch_store(d, b), b->page, stream);
    uint32_t offset = b->first * stride;
    for (i = 0; i < ecs_vec_count(&null->last.uploads) && !result; i ++) {
        const box_render_upload_t *u = ecs_vec_get_t(
            &null->last.uploads, box_render_upload_t, i);
        if (u->buffer == handle && u->offset == offset) {
            ecs_os_memcpy(out, box_render_packet_data(&null->last,
                u->data + (uint32_t)slot * stride), (ecs_size_t)stride);
            result = true;
        }
    }

    test_assert(result);
done:
    return result;
}

/** Read a transform slot of a batch as the backend got it in the last packet: the patched
 * bytes of the run upload of a dynamic_transform batch, else the static slot the game thread
 * keeps, which the backend has.
 *
 * @param world The world
 * @param null The backend
 * @param b The batch
 * @param slot The slot
 * @param out Receives the transform
 * @return Whether the slot was in a run upload of the last packet
 */
static inline bool tr_transform_slot(
    ecs_world_t *world,
    const box_render_null_t *null,
    box_draw_batch_t *b,
    int32_t slot,
    box_render_transform_t *out)
{
    box_render_sync(world);
    *out = *box_draws_slot_transform(b, slot);

    return tr_slot_rendered(world, null, b, slot, BOX_RENDER_STREAM_TRANSFORM,
        (uint32_t)sizeof(box_render_transform_t), out);
}

/** Read the transform of the shape of an entity as the backend got it in the last packet.
 *
 * @param world The world
 * @param null The backend
 * @param e The entity
 * @param out Receives the transform
 * @return Whether the slot was in a run upload of the last packet
 */
static inline bool tr_rendered(
    ecs_world_t *world,
    const box_render_null_t *null,
    ecs_entity_t e,
    box_render_transform_t *out)
{
    return tr_transform_slot(world, null, tr_batch(world, e),
        ecs_get(world, e, DrawSlot)->slot, out);
}

/** Compute the transform of the target of a shape, from its WorldTransform.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the transform
 */
static inline void tr_target(
    ecs_world_t *world,
    ecs_entity_t e,
    box_render_transform_t *out)
{
    box_draws_transform(out, ecs_get(world, e, WorldTransform), ecs_get(world, e, ShapeMesh));
}

/** Check that the shape of an entity is back in a static batch and its slot holds its target,
 * byte for byte.
 *
 * @param world The world
 * @param null The backend
 * @param e The entity
 */
static inline void tr_test_static(
    ecs_world_t *world,
    const box_render_null_t *null,
    ecs_entity_t e)
{
    box_render_transform_t rendered, expected;
    test_assert(!tr_rendered(world, null, e, &rendered));
    test_assert(!ecs_has_id(world, e, TransitionTransform));
    tr_target(world, e, &expected);
    test_assert(!ecs_os_memcmp_t(&rendered, &expected, box_render_transform_t));
}


/** Run frames with the fixed delta and wait until the render thread resolved the last packet.
 *
 * @param world The world
 * @param count Frames to run
 */
static inline void tr_frames(
    ecs_world_t *world,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_progress(world, TR_DELTA);
    }

    box_render_sync(world);
}

/** Read the rendered Position of an entity.
 *
 * @param world The world
 * @param e The entity
 * @return The value the resolver computed for the last packet
 */
static inline Position tr_position(
    ecs_world_t *world,
    ecs_entity_t e)
{
    Position result = {0};
    box_render_sync(world);
    test_assert(box_render_transition_test_value(world, e, ecs_id(Position), &result));

    return result;
}

/** Create an entity at the origin with a transition of its Position.
 *
 * @param world The world
 * @param spec The transition of Position
 * @return The entity
 */
static inline ecs_entity_t tr_entity(
    ecs_world_t *world,
    const TransitionSpec *spec)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, Position, {0, 0, 0});
    box_transition_set(world, result, ecs_id(Position), spec);

    return result;
}

#endif
