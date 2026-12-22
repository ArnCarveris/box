/**
 * @file streaming/worker.h
 * @brief Prototype: streamed files evaluated in a world of their own on a thread, whose entities
 * are then copied into the main world a time budget a frame.
 *
 * It is off unless BOX_STREAM_WORKER is set to file=context;context: a source whose file ends
 * with file goes through the worker world, which loads the context files, those the scene
 * includes for it, when the app starts. BOX_STREAM_WORKER_MS is the budget of a frame.
 */

#ifndef BOX_STREAMING_WORKER_H
#define BOX_STREAMING_WORKER_H

#include <box.h>

/** The worker world and the content it builds or that is copied from it, one at a time */
typedef struct box_streaming_worker_t box_streaming_worker_t;

/** Evaluate a script under a new entity.
 *
 * @param world The world
 * @param parent Parent the entity moves under, 0 to leave it at the root
 * @param name Name of the script, for errors
 * @param text The script
 * @param prefab Whether the entity is a prefab
 * @return The entity, 0 when the script has errors
 */
ecs_entity_t box_streaming_script_run(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name,
    const char *text,
    bool prefab);

/** Create the worker world when BOX_STREAM_WORKER asks for it, and start loading its context.
 *
 * @param world The main world
 * @return The worker, NULL when it is off
 */
box_streaming_worker_t* box_streaming_worker_new(
    ecs_world_t *world);

/** Wait for the thread and free the worker and its world.
 *
 * @param worker The worker, NULL is ignored
 */
void box_streaming_worker_free(
    box_streaming_worker_t *worker);

/** Ask for the content of a file, when it is one the worker builds and nothing else is asked.
 * It takes over the build of the same file whose content was deleted meanwhile.
 *
 * @param world The main world
 * @param worker The worker, NULL for none
 * @param file The file
 * @param content Entity of the main world its entities are copied under
 * @return Whether the worker builds it
 */
bool box_streaming_worker_load(
    const ecs_world_t *world,
    box_streaming_worker_t *worker,
    const char *file,
    ecs_entity_t content);

/** Check whether content is what the worker builds or copies.
 *
 * @param worker The worker, NULL for none
 * @param content The content entity
 * @return Whether it is
 */
bool box_streaming_worker_has(
    const box_streaming_worker_t *worker,
    ecs_entity_t content);

/** Move the worker on, once a frame: start its thread, copy within the budget, clean up. Content
 * that was deleted meanwhile is dropped.
 *
 * @param world The main world
 * @param worker The worker, NULL is ignored
 */
void box_streaming_worker_step(
    ecs_world_t *world,
    box_streaming_worker_t *worker);

/** Get how far the content the worker has is copied.
 *
 * @param worker The worker
 * @param failed Set to whether it could not be built
 * @return Part of its entities copied, 1 once every one is
 */
float box_streaming_worker_progress(
    const box_streaming_worker_t *worker,
    bool *failed);

/** Let go of the content the worker has, once it is copied or failed.
 *
 * @param worker The worker
 */
void box_streaming_worker_done(
    box_streaming_worker_t *worker);

#endif
