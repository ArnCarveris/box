/**
 * @file render/render_test.h
 * @brief The hooks the test and bench projects read private render state with: the running
 * transitions of the resolver, the handles of the environment cubemaps and atmosphere LUTs and
 * the build counters of the terrain extract.
 */

#ifndef BOX_RENDER_TEST_H
#define BOX_RENDER_TEST_H

#include "render.h"
#include "packet_atmosphere.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"

/** Get the number of nodes with a running transition in the transition resolver, for tests
 * and the transition bench; call on the main thread after box_render_sync.
 *
 * @param world The world
 * @return Nodes the resolver evaluates per packet
 */
int32_t box_render_transition_test_active(
    ecs_world_t *world);

/** Get the handle of the cubemap of an environment source without creating it, for tests.
 *
 * @param world The world
 * @param e Entity with Environment
 * @return The handle, 0 when the backend has no cubemap of the entity
 */
uint32_t box_render_environment_find(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the handle of the atmosphere LUTs of a scene, for tests.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @return Handle of its BOX_RENDER_ATMOSPHERE, 0 when the scene has no valid Atmosphere
 */
uint32_t box_render_atmosphere_handle(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get how often the render extract built the heights of the tiles that draw and the grid of a
 * terrain with TerrainSampled, for tests: a frame that appends what was built before does not
 * count.
 *
 * @param world The world
 * @param heights Receives the builds of the heights
 * @param grids Receives the builds of the grids
 */
void box_render_terrain_counters(
    const ecs_world_t *world,
    int32_t *heights,
    int32_t *grids);

#endif
