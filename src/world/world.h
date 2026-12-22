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

/** Register the system that lowers the Scatters of the templates of ChunkGrids to a pcg.Area
 * per grid. Registered before ChunkGrid, so a grid whose template holds only Scatters makes no
 * cells.
 *
 * @param world The world
 */
void box_world_scatter_grid_import(
    ecs_world_t *world);

/** Check whether the Scatter of a cell of a ChunkGrid places through the pcg.Area of its grid,
 * which lowered the Scatters of its template, and so places nothing itself.
 *
 * @param world The world
 * @param e The scatter entity
 * @return Whether its grid places for it
 */
bool box_scatter_grid_owns(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Check whether an id is Scatter or a component the engine keeps next to it.
 *
 * @param id The id
 * @return Whether it is
 */
bool box_scatter_component(
    ecs_id_t id);

/** Check whether a ChunkGrid makes no cells: its template holds only Scatters, which its
 * pcg.Area places.
 *
 * @param world The world
 * @param grid The grid entity
 * @return Whether it makes no cells
 */
bool box_scatter_grid_holds(
    const ecs_world_t *world,
    ecs_entity_t grid);

/** Lower a Scatter to a production of a pcg.Rule: a pcg.Scatter and pcg.When on prod that emit
 * the rule place, whose child gets the pcg.Place of the instances.
 *
 * @param world The world
 * @param prod The production entity
 * @param place The rule of the instances
 * @param config The scatter
 * @param items Prefab of each item in place of those of config, NULL for those
 * @param range Range of the pcg.Scatter, 0 for none
 * @param kind pcg.Kind tag added to the instances, 0 for none
 * @param avoid pcg.Kind tags the instances keep avoid_radius from
 * @param avoid_count Number of tags in avoid
 */
void box_scatter_lower_prod(
    ecs_world_t *world,
    ecs_entity_t prod,
    ecs_entity_t place,
    const Scatter *config,
    const ecs_entity_t *items,
    float range,
    ecs_entity_t kind,
    const ecs_entity_t *avoid,
    int32_t avoid_count);

/** Set the template of a ChunkGrid with the props of a cell on an entity, as on a cell.
 *
 * @param world The world
 * @param e The entity
 * @param config The grid
 * @param cell The cell
 * @param level The level
 */
void box_chunk_instance(
    ecs_world_t *world,
    ecs_entity_t e,
    const ChunkGrid *config,
    const int32_t cell[3],
    int32_t level);

/** Make the stream of the ChunkGrids look at every grid in its next run.
 *
 * @param world The world
 */
void box_chunk_stream_touch(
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
