/**
 * @file render/render_test.h
 * @brief The null backend and the hooks the test and bench projects read private render state
 * with: the running transitions of the resolver, the handles of the environment cubemaps and
 * atmosphere LUTs and the build counters of the terrain extract.
 */

#ifndef BOX_RENDER_TEST_H
#define BOX_RENDER_TEST_H

#include "render.h"
#include "packet_atmosphere.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"

/** Backend that renders nothing and records what it received, installed by tests */
typedef struct box_render_null_t {
    int32_t inits;              /**< Calls to init */
    int32_t finis;              /**< Calls to fini */
    int32_t packets;            /**< Packets received */
    int32_t gaps;               /**< Packets whose frame did not follow the previous one */
    int32_t wrong_thread;       /**< Calls on another thread than the one that ran init */
    ecs_os_thread_id_t thread;  /**< Thread that ran init */
    int64_t frame;              /**< Frame of the last packet */
    double time;                /**< Time of the last packet */
    float delta;                /**< Delta of the last packet */
    int64_t batches;            /**< Batches received in total */
    int64_t uploads;            /**< Uploads received in total */
    int64_t copies;             /**< Copies between buffers received in total */
    int64_t copy_bytes;         /**< Bytes those copies move in total */
    int64_t kept;               /**< Buffer creates received in total that keep the contents of
                                 *   the buffer they replace (BOX_RENDER_BUFFER_KEEP) */
    int64_t resources;          /**< Resource changes received in total */
    int64_t bytes;              /**< Upload bytes received in total */
    int64_t targets;            /**< Targets received in total */
    int64_t transitions;        /**< Transition records received in total */
    int64_t texture_graphs;     /**< Texture graph creates received in total */
    int64_t texture_graph_destroys; /**< Texture graph destroys received in total */
    int64_t texture_node_kinds; /**< Texture node kind creates received in total */
    ecs_map_t graphs;           /**< Texture handle to a copy of the description of the last
                                 *   graph created for it and not destroyed, see
                                 *   box_render_null_texture_graph */
    ecs_map_t node_kinds;       /**< Node kind id to a copy of its last description */
    ecs_map_t bindings;         /**< Binding handle to a copy of its last description, see
                                 *   box_render_null_binding */
    box_render_packet_t last;   /**< Copy of the last packet */
} box_render_null_t;

/** Get the number of nodes with a running transition in the transition resolver, for tests
 * and the transition bench; call on the main thread after box_render_sync.
 *
 * @param world The world
 * @return Nodes the resolver evaluates per packet
 */
int32_t box_render_transition_test_active(
    ecs_world_t *world);

/** Get the last texture graph a null backend received for a texture handle, for tests; call
 * after box_render_sync.
 *
 * @param null The null backend
 * @param handle The texture handle
 * @return The description followed by its nodes and parameters, NULL when it has none
 */
const box_render_texture_graph_t* box_render_null_texture_graph(
    const box_render_null_t *null,
    uint32_t handle);

/** Get the last description of a node kind a null backend received, for tests; call after
 * box_render_sync.
 *
 * @param null The null backend
 * @param id The id of the kind
 * @return The description followed by its function name and source, NULL when it has none
 */
const box_render_texture_node_kind_t* box_render_null_texture_node_kind(
    const box_render_null_t *null,
    uint32_t id);

/** Get the last description of a binding a null backend received, for tests; call after
 * box_render_sync.
 *
 * @param null The null backend
 * @param handle The handle of the binding
 * @return The description, NULL when it has none
 */
const box_render_binding_t* box_render_null_binding(
    const box_render_null_t *null,
    uint32_t handle);

/** Create a null backend.
 *
 * @return The backend state, freed by box_render_null_free
 */
box_render_null_t* box_render_null_new(void);

/** Free a null backend.
 *
 * @param ctx The backend state
 */
void box_render_null_free(
    void *ctx);

/** Get the backend interface of a null backend that the caller keeps ownership of.
 *
 * @param null The backend state
 * @return The backend interface, with a NULL free
 */
box_render_backend_t box_render_null_backend(
    box_render_null_t *null);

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
