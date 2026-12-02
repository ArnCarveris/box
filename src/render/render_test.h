/**
 * @file render/render_test.h
 * @brief The null backend and the probes the test and bench projects read the GPU backend with:
 * reads of its textures and buffers, the ZH3 conversions and the culling and history state.
 */

#ifndef BOX_RENDER_TEST_H
#define BOX_RENDER_TEST_H

#include "render.h"
#include "packet_atmosphere.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"

/** Copy the transmittance or the multi scattering LUT of an atmosphere into memory, waiting for
 * the copy.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ATMOSPHERE
 * @param lut BOX_RENDER_ATMOS_TRANSMITTANCE or BOX_RENDER_ATMOS_MULTI
 * @param out Receives the linear RGBA texels row by row, four floats each
 * @param count Floats out holds
 * @return Whether the LUTs exist, were built and the texels were copied
 */
bool box_render_gpu_read_atmosphere(
    ecs_world_t *world,
    uint32_t handle,
    box_render_atmos_pass_t lut,
    float *out,
    int32_t count);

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
    box_render_packet_t last;   /**< Copy of the last packet */
} box_render_null_t;

/* Test only access to the transition resolver.
 *
 * The in-progress value of a transition exists only on the render thread and only rendered
 * pixels show it: no public header, component, stat or shell command returns it. These exist so
 * that tests can check the values the resolver computes without a GPU, with the null backend.
 * Call them on the main thread after box_render_sync, while no packet is being rendered. */

/** Get the value the transition resolver computed for a component of an entity in the last
 * packet it resolved, for tests.
 *
 * @param world The world
 * @param entity The entity, which has Transition
 * @param component The component id, one that box_transition_supported accepts
 * @param out Receives the value in the layout of the component, the size of the component
 * @return Whether the entity has a node and the node has a value of the component
 */
bool box_render_transition_test_value(
    ecs_world_t *world,
    ecs_entity_t entity,
    ecs_entity_t component,
    void *out);

/** Get the node id the extract gave an entity, for tests.
 *
 * @param world The world
 * @param entity The entity
 * @return The node id, 0 when the entity has no node
 */
uint32_t box_render_transition_test_node(
    ecs_world_t *world,
    ecs_entity_t entity);

/** Get the number of nodes with a running transition in the transition resolver, for tests.
 *
 * @param world The world
 * @return Nodes the resolver evaluates per packet
 */
int32_t box_render_transition_test_active(
    ecs_world_t *world);

/** Copy mip 0 of one face of a reflection probe cubemap into memory, waiting for the copy.
 *
 * Texel (x, y) of the face, y down, follows the WebGPU cubemap convention. Only call this when
 * the main thread renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param texture Handle of the BOX_RENDER_REFLECTION
 * @param slot Cubemap slot
 * @param face Face, 0 to 5 for +x, -x, +y, -y, +z, -z
 * @param out Receives resolution squared linear RGBA texels, four floats each
 * @param count Floats out holds
 * @return Whether the texture exists and the texels were copied
 */
bool box_render_gpu_read_reflection(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    uint32_t face,
    float *out,
    int32_t count);

/** Copy the image of a planar reflection of a view into memory, waiting for the copy, for
 * tests. Texel (x, y), y down, lines up with the screen of the view.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer. A view rendered by several targets has one image per target;
 * the first one found is read.
 *
 * @param world The world
 * @param view The view entity
 * @param slot Slot of the plane in the view, 0 for the nearest
 * @param width Receives the width of the image, NULL for none
 * @param height Receives the height of the image, NULL for none
 * @param out Receives width times height linear RGBA texels, four floats each, NULL to only
 * check the image exists and get its size
 * @param count Floats out holds
 * @return Whether the image exists and, with out, its texels were copied
 */
bool box_render_gpu_read_planar(
    ecs_world_t *world,
    ecs_entity_t view,
    int32_t slot,
    int32_t *width,
    int32_t *height,
    float *out,
    int32_t count);

/** The window of a field of WaterRipples the backend last stepped */
typedef struct box_render_ripples_read_t {
    int32_t resolution;     /**< Cells per side */
    float cell;             /**< World units of a cell */
    float corner[2];        /**< World XZ of the corner of the window: cell x, z covers
                             *   corner + (x, z) * cell .. corner + (x + 1, z + 1) * cell */
    float height;           /**< World Y of the Water */
} box_render_ripples_read_t;

/** Copy the heights of the field of WaterRipples of a Water into memory, waiting for the copy,
 * in the order of its window: cell x, z of the window at out[z * resolution + x]. Only call this
 * when the main thread renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives resolution squared heights in world units, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its heights were copied
 */
bool box_render_gpu_read_ripples(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count);

/** Copy the foam of the field of WaterRipples of a Water into memory like
 * box_render_gpu_read_ripples copies its heights: cell x, z of the window at
 * out[z * resolution + x], 0..1.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives resolution squared foam values, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its foam was copied
 */
bool box_render_gpu_read_ripple_foam(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count);

/** Copy the water velocity of the WaterRipples field of a Water into memory as the flow pass
 * last wrote it, like box_render_gpu_read_ripples copies its heights: two floats per cell, the
 * world velocity X and Z of cell x, z at out[(z * resolution + x) * 2] in units per second.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives twice resolution squared floats, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its velocity was copied
 */
bool box_render_gpu_read_ripple_flow(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count);

/** Copy a cascade of the spectrum of the WaterSpectrum owned by an entity into memory, waiting
 * for the copy, as the backend last evolved it. Only call this when the main thread renders,
 * after box_render_sync, as box_render_gpu_read_buffer.
 *
 * Four floats per texel of its largest mip: the slope along X and Z, the height and the slope
 * squared of texel x, z at out[(z * resolution + x) * 4]. Texel x, z covers the world XZ
 * (x, z) * size / resolution - offset of the tile of the cascade.
 *
 * @param world The world
 * @param water The entity that owns the WaterSpectrum
 * @param cascade The cascade
 * @param resolution Receives the texels per side, NULL for none
 * @param out Receives four times resolution squared floats, NULL to only get the resolution
 * @param count Floats out holds
 * @return Whether the spectrum and the cascade exist and, with out, it was copied
 */
bool box_render_gpu_read_spectrum(
    ecs_world_t *world,
    ecs_entity_t water,
    int32_t cascade,
    int32_t *resolution,
    float *out,
    int32_t count);

/** Copy the L2 SH irradiance of a reflection probe cubemap slot into memory, waiting for the
 * copy.
 *
 * The coefficients E_lm = A_l * L_lm of the capture are in the basis and order of mesh.wgsl, as
 * the probes of a volume; a slot gets them with its prefiltered mips. Only call this when the
 * main thread renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param texture Handle of the BOX_RENDER_REFLECTION
 * @param slot Cubemap slot
 * @param out Receives the linear rgb coefficients, w unused
 * @return Whether the texture exists and the coefficients were copied
 */
bool box_render_gpu_read_reflection_sh(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    float out[BOX_RENDER_SH_COEFFICIENTS][4]);

/** Axis of a ZH3 probe: the normalized luminance (0.2126, 0.7152, 0.0722) of its band 1
 * coefficients E1..E3 in Sloan's order (y, z, x), +z when its length is below
 * BOX_RENDER_ZH3_AXIS_EPSILON, as zh3_axis() of etc/shaders/include/sh.wgsl.
 *
 * @param band1 E1, E2 and E3, linear rgb: 3 rows
 * @param out Receives the axis
 */
void box_render_zh3_axis(
    const float band1[][4],
    float out[3]);

/** Pack L2 SH irradiance into ZH3: bands 0 and 1 as they are, and per channel the projection
 * z = sum_m E_2m y_m of band 2 onto y_m = sqrt(4 pi / 5) Y_2m(axis).
 *
 * @param sh The L2 coefficients, linear rgb, w unused
 * @param out Receives the ZH3 probe
 */
void box_render_sh_to_zh3(
    const float sh[BOX_RENDER_SH_COEFFICIENTS][4],
    float out[BOX_RENDER_ZH3_VECTORS][4]);

/** Expand a ZH3 probe into L2 SH irradiance: bands 0 and 1 as stored, band 2 as z y_m along
 * the axis of band 1.
 *
 * @param zh3 The ZH3 probe
 * @param out Receives the L2 coefficients, w 0
 */
void box_render_zh3_to_sh(
    const float zh3[BOX_RENDER_ZH3_VECTORS][4],
    float out[BOX_RENDER_SH_COEFFICIENTS][4]);

/** Copy the L2 SH irradiance of a probe of a probe buffer of a volume into memory, waiting for
 * the copy: the ZH3 the probe is stored as, expanded by box_render_zh3_to_sh. Only call this
 * when the main thread renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param volume Handle of the BOX_RENDER_VOLUME
 * @param buffer Probe buffer, 0 or 1
 * @param probe Index of the probe
 * @param out Receives the linear rgb coefficients, w unused
 * @return Whether the volume has the probe and the coefficients were copied
 */
bool box_render_gpu_read_volume_sh(
    ecs_world_t *world,
    uint32_t volume,
    uint32_t buffer,
    uint32_t probe,
    float out[BOX_RENDER_SH_COEFFICIENTS][4]);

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

/** Build the depth pyramid of the GPU backend from a depth image and read back its levels,
 * for tests. Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync and a cull pass with occlusion, which makes the pyramid shaders.
 *
 * The first level is the largest powers of two not larger than the image, each next level
 * half the one before down to one texel, as the pyramid of a view of that render size.
 *
 * @param world The world
 * @param width Width of the image
 * @param height Height of the image
 * @param depth The width * height depths, row by row
 * @param out Receives the levels one after the other, each row by row
 * @param capacity Texels out holds
 * @return The levels, 0 without the GPU backend or the pyramid shaders
 */
int32_t box_render_gpu_hiz_levels(
    ecs_world_t *world,
    int32_t width,
    int32_t height,
    const float *depth,
    float *out,
    int32_t capacity);

/** Get the bytes of a buffer the GPU backend of a world created for a handle.
 *
 * Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the buffer
 * @return The bytes, 0 when the backend has no buffer for the handle or is not the GPU backend
 */
uint64_t box_render_gpu_buffer_size(
    ecs_world_t *world,
    uint32_t handle);

/** A grass blade the GPU backend placed, read back for tests */
typedef struct box_render_grass_blade_t {
    float position[3];          /**< Local world position of its base in the packet that
                                 *   placed it */
    float yaw;                  /**< Angle of its facing around the vertical in radians */
    float height;               /**< Height in meters, shrunk where it fades out */
    float width;                /**< Width at its base in meters, widened with distance and
                                 *   to about a pixel */
    float tint[3];              /**< Factor of its color from the variation over the world */
    float stiffness;            /**< How stiffly it resists the wind, 0 to 1, in sixteenths */
    float phase;                /**< Phase of the swing of its clump in the wind, 0 to 1, in
                                 *   sixteenths */
    int32_t level;              /**< Level of detail it is drawn with */
} box_render_grass_blade_t;

/** Read back the blades of a Grass as the last view that placed them left them, waiting for the
 * copy, for tests. Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param grass The Grass entity
 * @param out Receives box_render_grass_blade_t, the blades of level 0 first
 * @return Whether the backend placed blades of the Grass and they were read
 */
bool box_render_gpu_grass_blades(
    ecs_world_t *world,
    ecs_entity_t grass,
    ecs_vec_t *out);

/** Run a compute shader that reads a terrain with TerrainSampled (terrain_sample.wgsl) and copy
 * what it wrote into memory, waiting for the copy, for tests. Only call this when the main thread
 * renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * The shader file is preprocessed like the engine shaders; its entry point main gets the terrain
 * bindings of the last packet at group 0, its input as read only storage at group 1 binding 0
 * and its output as read write storage at group 1 binding 1.
 *
 * @param world The world
 * @param terrain The terrain entity, with TerrainSampled
 * @param path The WGSL file
 * @param in The input, NULL when in_size is 0
 * @param in_size Bytes of the input, a multiple of 4, 0 for an empty buffer
 * @param out Receives the output
 * @param out_size Bytes of the output, a multiple of 4
 * @param groups Workgroups dispatched along x
 * @return Whether the last packet sampled the terrain and the output was copied
 */
bool box_render_gpu_terrain_compute(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const char *path,
    const void *in,
    uint32_t in_size,
    void *out,
    uint32_t out_size,
    uint32_t groups);

/** Read back what one frustum of the cull pass of a view kept in the last target the GPU
 * backend rendered: the view itself or one of its cascades.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_cull_stats.
 *
 * @param world The world
 * @param view Entity with the View
 * @param cascade Cascade, -1 for the view itself
 * @param out Receives the counts in tested and visible
 * @return Whether the last rendered target culled the frustum
 */
bool box_render_gpu_cull_frustum(
    ecs_world_t *world,
    ecs_entity_t view,
    int32_t cascade,
    box_render_cull_stats_t *out);

/** A history texture pair of the GPU backend, for tests */
typedef struct box_render_gpu_history_pair_t {
    uint32_t target;            /**< Handle of the target */
    ecs_entity_t view;          /**< View entity */
    uint32_t consumer;          /**< Consumer kind, BOX_GPU_HISTORY_* */
    ecs_entity_t entity;        /**< Entity of the consumer, such as the Bloom effect */
    uint32_t width;             /**< Width of the textures */
    uint32_t height;            /**< Height of the textures */
    uint32_t depth;             /**< Depth of 3D textures, 1 for 2D */
    uint32_t format;            /**< WGPUTextureFormat of the textures */
    const void *read;           /**< Texture view read in the last frame it was used */
    const void *write;          /**< Texture view written in that frame */
    bool valid;                 /**< The read view held the frame before */
    int64_t frame;              /**< Packet frame it was last used in */
} box_render_gpu_history_pair_t;

/** Get the history texture pairs of the GPU backend, for tests. Only call this after
 * box_render_sync, while the render thread is idle.
 *
 * @param world The world
 * @param out Receives the pairs, NULL to only count them
 * @param capacity Pairs out holds
 * @return The pairs of the backend, 0 without the GPU backend
 */
int32_t box_render_gpu_history_pairs(
    ecs_world_t *world,
    box_render_gpu_history_pair_t *out,
    int32_t capacity);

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
