/**
 * @file box/streaming.h
 * @brief Streaming: content that loads under an entity a budget of entities a frame, and
 * unloads when nothing wants it any more (docs/streaming.md).
 *
 * The content of an entity with a StreamingSource is created under a child of it named content.
 * The entity and what else is under it stays while the content is unloaded. Spaces are one user:
 * a space's SpaceSource and SpaceStatus (box/space.h) are its view of these components.
 */

#ifndef BOX_STREAMING_H
#define BOX_STREAMING_H

#include "types.h"

#ifdef BOX_STREAMING_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Where streamed content is in loading */
ECS_ENUM(StreamingState, {
    StreamingStateUnloaded,  /**< None of the content is in the world */
    StreamingStateLoading,   /**< The content is being created and its assets load */
    StreamingStateLoaded,    /**< The content is in the world */
    StreamingStateUnloading, /**< The content is being deleted */
    StreamingStateFailed     /**< The content could not be loaded */
});

/** How far the content of an entity with a StreamingSource is loaded, read only. It changes
 * with an OnSet: scripts that read it rerun.
 */
ECS_STRUCT(StreamingStatus, {
    StreamingState state;   /**< Where the content is in loading */
    float progress;         /**< Part of the content created and of its assets loaded, 0 to 1 */
});

/** What is asked of streamed content */
ECS_ENUM(StreamingRequest, {
    StreamingRequestAuto,   /**< Load while something wants it (box_streaming_want), unload
                             *   when nothing wanted it for unload_after */
    StreamingRequestLoad,   /**< Load it and keep it loaded */
    StreamingRequestUnload  /**< Unload it and keep it unloaded */
});

/** Content an entity streams: instances of the children of a prefab, created under a child
 * named content of the entity, a budget of entities per frame.
 *
 * @par A crate whose cargo loads when asked:
 * @code
 * prefab Cargo { box : Box { Position: {0, 1, 0} } }
 * crate {
 *   StreamingSource: {prefab: Cargo, request: Load}
 * }
 * @endcode
 */
ECS_STRUCT(StreamingSource, {
    ecs_entity_t prefab;    /**< Prefab whose children are the content */
    float unload_after;     /**< Seconds unwanted before it unloads, 0 for 10, negative for
                             *   never */
    int32_t budget;         /**< Entities created per frame, 0 for 64 */
    StreamingRequest request; /**< What is asked of it, Auto by default */
});

/** Called by the streaming system each frame, before it moves the content of every entity on
 * (to call box_streaming_want) or after (to read the new statuses).
 *
 * @param world The world
 * @param ctx What the user registered
 */
typedef void (*box_streaming_hook_t)(
    ecs_world_t *world,
    void *ctx);

/** Register a user of streaming: before runs each frame before the streaming system moves the
 * content on, after runs once it has. Either may be NULL. The ctx is not freed.
 *
 * @param world The world
 * @param before Called before
 * @param after Called after
 * @param ctx Passed to both
 */
void box_streaming_hook(
    ecs_world_t *world,
    box_streaming_hook_t before,
    box_streaming_hook_t after,
    void *ctx);

/** Want the content of an entity this frame: with the Auto request it loads, and its unload
 * time starts again. Call it from a before hook.
 *
 * @param world The world
 * @param e The entity with a StreamingSource
 */
void box_streaming_want(
    ecs_world_t *world,
    ecs_entity_t e);

/** Register the box.streaming module.
 *
 * @param world The world
 */
void BoxStreamingImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
