/**
 * @file world/world.h
 * @brief Functions shared by the sources of box.world.
 */

#ifndef BOX_WORLD_PRIVATE_H
#define BOX_WORLD_PRIVATE_H

#include <box.h>

/** Check whether an entity is a root in world space: no ancestor has a WorldTransform, so its
 * Position is its world position.
 *
 * @param world The world
 * @param e The entity
 * @return Whether the entity is a root
 */
bool box_world_is_root(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the world position of an entity as of now: the Position of a root, which the
 * transforms of this frame did not compute yet, else the translation of its world transform.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the position
 * @return Whether the entity has a place in the world
 */
bool box_world_position(
    const ecs_world_t *world,
    ecs_entity_t e,
    dvec3 out);

/** Get the position a frozen view (ViewFreeze) captured of a camera.
 *
 * @param world The world
 * @param camera The camera
 * @param out Receives the position
 * @return Whether a view froze the camera
 */
bool box_world_frozen(
    const ecs_world_t *world,
    ecs_entity_t camera,
    dvec3 out);

/** Register the hooks of ChunkGrid, which the module registers, its gate and the system
 * that streams its cells.
 *
 * @param world The world
 */
void box_world_chunk_import(
    ecs_world_t *world);

/** Register the hooks of Scatter, which the module registers, and the system that places
 * its instances. Registered after ChunkGrid, so cells created in a frame scatter in it.
 *
 * @param world The world
 */
void box_world_scatter_import(
    ecs_world_t *world);

/** Register the hooks of PathPlace, which the module registers, the PathPlaced tag and the
 * system that places its instances.
 *
 * @param world The world
 */
void box_world_path_place_import(
    ecs_world_t *world);

/** Register the system that writes the shapes of the TexFootprint nodes with a filter.
 *
 * @param world The world
 */
void box_world_footprints_import(
    ecs_world_t *world);

/** Get how much the stream of the ChunkGrids did so far, for tests: nothing in a frame in
 * which no focus moved, no grid, template or scene changed and no grid has work left.
 *
 * @param world The world
 * @param updates Receives the grids the stream looked at, may be NULL
 * @param scans Receives the scans of the cells of a grid, may be NULL
 */
void box_chunk_grid_work(
    const ecs_world_t *world,
    int64_t *updates,
    int64_t *scans);

/** Get the Scatters the scatter system looked at so far, for tests: those added, set or
 * enabled since its last run and those that wait for their ground.
 *
 * @param world The world
 * @return Number of scatters it compared with their last evaluation
 */
int64_t box_scatter_visits(
    const ecs_world_t *world);

#endif
