/**
 * @file render/render.h
 * @brief Render packets, the backend interface and the packet ring of the box.render sources.
 *
 * Main thread modules append to the packet of the frame during the RenderExtract phase; the
 * backend reads a submitted packet on the render thread, or on the main thread in a browser.
 */

#ifndef BOX_RENDER_INTERNAL_H
#define BOX_RENDER_INTERNAL_H

#include <box.h>

#include "render_packet.h"
#include "render_backend.h"
#include "packet_transition.h"
#include "../../etc/shaders/include/froxel.h"

/** Register the observers and the system that keep the shapes of the world in batches.
 *
 * Shapes are instanced in batches keyed by scene, mesh, pipeline and whether their transform
 * and their material are dynamic, which persist between frames.
 *
 * A mesh instance page holds a transform, a shading and a surface stream, a 2D page no surface
 * stream. The transforms of DynamicTransform shapes and the shading of DynamicMaterial shapes
 * upload every frame; the other streams upload the slots that changed through the scatter pass.
 *
 * @param world The world
 */
void box_render_draws_init(
    ecs_world_t *world);

/** What a change appended to a packet counts for before box_render_redraw_push changed it */
typedef struct box_render_redraw_scope_t {
    box_render_redraw_mode_t mode;  /**< The mode */
    ecs_entity_t scene;             /**< The scene of BOX_RENDER_REDRAW_SCENE */
} box_render_redraw_scope_t;

/** Register the phase system that decides which targets that redraw on change draw their views
 * in a frame (redraw.c).
 *
 * @param world The world
 */
void box_render_redraw_init(
    ecs_world_t *world);

/** Count a change appended to a packet for the scenes of its redraw mode: every scene, the scene
 * of the mode, or none.
 *
 * @param p The packet
 */
void box_render_redraw_changed(
    box_render_packet_t *p);

/** Tell that the content of a scene changed in the frame of a packet, so the views of the scene
 * that redraw on change draw.
 *
 * @param p The packet
 * @param scene The scene, 0 for the default scene
 */
void box_render_redraw_scene(
    box_render_packet_t *p,
    ecs_entity_t scene);

/** Tell that content of a scene moves with time in the frame of a packet, so the views of the
 * scene that redraw on change draw.
 *
 * @param p The packet
 * @param scene The scene, 0 for the default scene
 */
void box_render_redraw_live(
    box_render_packet_t *p,
    ecs_entity_t scene);

/** Set what the changes appended to a packet next count for.
 *
 * @param p The packet
 * @param mode Every scene, one scene or none
 * @param scene The scene of BOX_RENDER_REDRAW_SCENE
 * @return What they counted for before, for box_render_redraw_pop
 */
box_render_redraw_scope_t box_render_redraw_push(
    box_render_packet_t *p,
    box_render_redraw_mode_t mode,
    ecs_entity_t scene);

/** Restore what the changes appended to a packet count for.
 *
 * @param p The packet
 * @param scope What box_render_redraw_push returned
 */
void box_render_redraw_pop(
    box_render_packet_t *p,
    box_render_redraw_scope_t scope);

/** Hash bytes eight at a time, for the comparisons of the redraw.
 *
 * @param hash The running hash, BOX_HASH_SEED to start
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash
 */
uint64_t box_render_redraw_hash(
    uint64_t hash,
    const void *data,
    ecs_size_t size);

/** Get the inner edge of the ClipChildren border. Inset LayoutBounds or Rect by Border.width and
 * reduce Border.radius by that width. A Polygon2D without LayoutBounds uses its own outline,
 * outside this area.
 *
 * Reads the target Border on the game thread: while a Border transition runs, the clipped
 * children keep the target width and corner radius, not the ones the border renders with.
 *
 * @param world The world
 * @param e The element
 * @param half Receives half the width and half the height of the area, 0 when it has neither
 * @return The corner radius, clamped to half the smaller side
 */
float box_render_clip_area(
    const ecs_world_t *world,
    ecs_entity_t e,
    float half[2]);

/** Check whether a world position is inside the clip areas of the ClipChildren ancestors of an
 * entity, in the local XY plane of each, as the 2D shader clips it; an empty area contains none.
 *
 * The ancestors of a floating element (LayoutFloat without clip) do not clip it, and nothing
 * inside a float that hides (box_render_float_hidden) contains the position.
 *
 * @param world The world
 * @param e The entity, whose own ClipChildren does not clip it
 * @param point The world position
 * @return Whether no ancestor clips the position away
 */
bool box_render_clip_contains(
    const ecs_world_t *world,
    ecs_entity_t e,
    const float point[3]);

/** Check whether a floating element hides while its anchor is clipped out (LayoutFloat with
 * hide_clipped and without clip).
 *
 * The anchor is clipped out when its ClipChildren ancestors, scroll views included, clip all of
 * it away (box_render_clip_hides without skipping scrolls), or it is inside a hiding float.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it is such a float and its anchor is clipped out
 */
bool box_render_float_hidden(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Check whether the ClipChildren ancestors of an entity clip all of it away.
 *
 * Its bounds (its LayoutBounds, else its Rect, else its origin) have no part of positive size
 * inside the area of one of them. A clip with an empty area hides everything below it.
 *
 * A clip that scrolls (LayoutScroll) is skipped so Tab can scroll its content into view, and the
 * ancestors of a LayoutFloat that is not a clipped overlay do not clip it. Everything inside a
 * float that hides (box_render_float_hidden) is hidden.
 *
 * @param world The world
 * @param e The entity
 * @return Whether no part of it is drawn
 */
bool box_render_clip_hides(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Set the instances one batch holds before its shapes continue in another, for tests.
 *
 * A batch is one run of slots of an instance page, so the default of each store is its chunk,
 * the slots that keep every buffer of its pages within the 128 MiB storage binding every WebGPU
 * device supports.
 *
 * The size applies to every store, capped by the slots its layout allows (128 MiB over its
 * largest stride); shapes added after a change follow it.
 *
 * @param world The world
 * @param instances Instances per batch, at least 1
 */
void box_render_draws_chunk(
    ecs_world_t *world,
    int32_t instances);

/** Set the slots of an instance page, for tests.
 *
 * The default of each store is its chunk, 128 MiB over its largest stride, the storage binding
 * every WebGPU device supports; the size applies to every store, capped by the slots its layout
 * allows.
 *
 * A batch never spans pages, so a key also continues in another batch once a batch holds this
 * many shapes. Pages created after the change hold at most this many slots.
 *
 * @param world The world
 * @param slots Slots per page, at least 1
 */
void box_render_draws_page(
    ecs_world_t *world,
    int32_t slots);

/** Give every view with a tree on in BvhDebug the boxes of those trees of the spatial index of
 * the scene of its camera, after the boxes of the views before it.
 *
 * @param world The world
 * @param p The packet
 */
void box_render_debug_bvh(
    const ecs_world_t *world,
    box_render_packet_t *p);

#define BOX_RENDER_WIND_SWAY_RATE (0.05)
#define BOX_RENDER_WIND_SWAY_MAX (1.5)

/** Size of a cell of the grid the render origin and the instances are placed on, in meters */
#define BOX_RENDER_ORIGIN_CELL (1024.0)

/** Get the origin the renderer draws relative to in this frame (render/origin.c): a multiple of
 * BOX_RENDER_ORIGIN_CELL near the first focus (box_world_focus), moved to the nearest cell when the
 * focus is over a cell away on an axis, updated by the first call of a frame. 0 in the first cell.
 *
 * The GPU data of a frame is relative to it. The world space patterns of the shaders sample
 * the relative position plus this origin, which the CPU splits per use in double precision and
 * wraps to the period of each pattern.
 *
 * @param world The world
 * @param out Receives X, Y and Z
 */
void box_render_origin(
    const ecs_world_t *world,
    double out[3]);

/** Place a world record at a world position: its cell, the corner of the cell nearest to the
 * position, and its translation relative to that corner, marking it a world record. The rows of
 * the axes are kept.
 *
 * @param out The record
 * @param position World position of the record
 */
void box_render_transform_place(
    box_render_transform_t *out,
    const dvec3 position);

/** Write the world record of a world transform with an instance scale.
 *
 * @param out The record
 * @param t The world transform
 * @param scale Scale of the axes, NULL for none
 */
void box_render_transform_world(
    box_render_transform_t *out,
    const WorldTransform *t,
    const vec3 scale);

/** Get the world position of the translation of a record: its cell plus its translation for a
 * world record, its translation for another one.
 *
 * @param t The record
 * @param out Receives the position
 */
void box_render_transform_position(
    const box_render_transform_t *t,
    dvec3 out);

/** Get the translation of a record relative to an origin: that of a world record minus the
 * origin, subtracted in f64, that of another record as it is.
 *
 * @param t The record
 * @param origin The origin, NULL for the origin of the world
 * @param out Receives the translation
 */
void box_render_transform_offset(
    const box_render_transform_t *t,
    const double *origin,
    vec3 out);

/** Get the matrix of a record relative to an origin: the translation of a world record minus
 * the origin, the matrix of another record as it is.
 *
 * @param t The record
 * @param origin The origin, NULL for the origin of the world
 * @param out Receives the matrix
 */
void box_render_transform_mat4(
    const box_render_transform_t *t,
    const double *origin,
    mat4 out);

/** Write the world record of a matrix relative to an origin.
 *
 * @param out The record
 * @param m The matrix, its last row 0 0 0 1
 * @param origin The origin the matrix is relative to, NULL for the origin of the world
 */
void box_render_transform_from_mat4(
    box_render_transform_t *out,
    const mat4 m,
    const double *origin);

/** Register the singleton of the render origin.
 *
 * @param world The world
 */
void box_render_origin_import(
    ecs_world_t *world);

/** Get the offset a MappingWorld projection (and a MappingFrame one without a frame) adds to the
 * projected local position of a fragment for the absolute position.
 *
 * The origin over the size times the TextureTransform scale, as mapping_object of material.wgsl
 * makes it, (x * su, y * sv, z * su, x * sv), each wrapped to [0, 1). 0 at an origin of 0.
 *
 * @param origin The render origin
 * @param size TextureMapping.size, 1 when it is not above 0 and finite
 * @param scale_u TextureTransform.scale_x
 * @param scale_v TextureTransform.scale_y
 * @param out Receives the four components
 */
void box_render_origin_mapping(
    const double origin[3],
    float size,
    float scale_u,
    float scale_v,
    float out[4]);

/** Get the whole repeats that box_render_origin_mapping wraps away, modulo a period, for a
 * pattern that repeats over that many repeats of the texture: the four components in eight
 * bits each, the first in the lowest.
 *
 * @param origin The render origin
 * @param size TextureMapping.size, 1 when it is not above 0 and finite
 * @param scale_u TextureTransform.scale_x
 * @param scale_v TextureTransform.scale_y
 * @param period Repeats of the pattern, 1 to 256
 * @return The packed whole repeats
 */
uint32_t box_render_origin_repeats(
    const double origin[3],
    float size,
    float scale_u,
    float scale_v,
    int32_t period);

/** Fill the frustum of a view from the camera it culls with, once its camera, its view matrix
 * and its frozen camera are set.
 *
 * A camera that follows the aspect of its surface gets a wide aspect of 4, an orthographic one
 * sized by its surface only its near and far planes, so a shape the view may see is never left
 * out.
 *
 * @param v The view
 */
void box_render_view_frustum(
    box_render_view_t *v);

/** Check whether a sphere or a box may be in a frustum: whether it is on the inner side of
 * every plane, by the radius of the sphere or the extent of the box along the normal.
 *
 * @param f The frustum
 * @param center World center of the shape
 * @param radius Radius of the sphere, used without axes
 * @param axes Unit axes of the box, NULL for a sphere
 * @param extent Half size of the box along its axes, used with axes
 * @return Whether the shape is not entirely outside a plane of the frustum
 */
bool box_render_frustum_sees(
    const box_render_frustum_t *f,
    const float *center,
    float radius,
    const float axes[][4],
    const float *extent);

/** Check whether a sphere may reach into the frustum of a view (box_render_view_frustum).
 *
 * @param v The view
 * @param center World center of the sphere
 * @param radius Radius of the sphere
 * @return Whether the sphere is not entirely outside a plane of the frustum
 */
bool box_render_view_sees(
    const box_render_view_t *v,
    const float *center,
    float radius);

/** Register the system that moves the batches of GPU placement of the pcg.Area entities into the
 * packet and hands the results the backend read back to the areas (pcg.c).
 *
 * @param world The world
 */
void box_render_pcg_init(
    ecs_world_t *world);

/** Register the system that appends the heights of the terrain tiles that draw to the packet,
 * which the backend copies into the surface assets of their grid mesh (gpu_draw.c).
 *
 * @param world The world
 */
void box_render_terrain_init(
    ecs_world_t *world);

/** Get the instance of the shape of an entity in the instance pages.
 *
 * @param world The world
 * @param e The entity
 * @param page Receives the handle of the transform stream of its page
 * @param slot Receives its slot in the page
 * @return Whether the entity is drawn in a batch
 */
bool box_render_draws_instance(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t *page,
    uint32_t *slot);

/** What the placed batches of GPU placement hold: the slots of the records that draw without
 * entities */
typedef struct box_render_placed_stats_t {
    int32_t batches;        /**< Placed batches with slots */
    int32_t slots;          /**< Slots of the placed batches */
    int32_t casters;        /**< Placed batches whose instances cast shadows */
    int32_t leveled;        /**< Placed batches with a mesh for a coarser level of detail */
    int32_t ranged;         /**< Placed batches with the far end of a DrawRange */
    int32_t blended;        /**< Placed batches that blend */
    int32_t tinted;         /**< Slots of the placed batches with a tint */
    int32_t cards;          /**< Slots of the placed batches of the cards of impostors */
} box_render_placed_stats_t;

/** Get what the placed batches of GPU placement hold.
 *
 * @param world The world
 * @param out Receives the counts
 * @return Whether the world has the draw extract
 */
bool box_render_draws_placed(
    const ecs_world_t *world,
    box_render_placed_stats_t *out);

/** Get the transform of the instance of the shape of an entity as its instance page holds it.
 *
 * @param world The world
 * @param e The entity
 * @param rows Receives the three rows of its model matrix (box_render_transform_t)
 * @return Whether the entity is drawn in a batch
 */
bool box_render_draws_instance_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    vec4 *rows);

/** Resolve the levels of detail of a view: levels is clamped to BOX_LOD_LEVELS_MAX, a single
 * level is none (levels 0), distances[0] and negative or non-finite distances are 0, each is at
 * least the one before it and the distances past the levels are 0.
 *
 * @param settings The settings of a view
 * @param out Receives the resolved settings
 */
void box_render_lod_settings(
    const LodSettings *settings,
    LodSettings *out);

/** Initialize the vectors of a packet.
 *
 * @param p The packet
 */
void box_render_packet_init(
    box_render_packet_t *p);

/** Free the storage of a packet.
 *
 * @param p The packet
 */
void box_render_packet_fini(
    box_render_packet_t *p);

/** Empty a packet and keep its storage, except a data block above BOX_RENDER_DATA_KEEP that
 * the frames used little of for BOX_RENDER_DATA_TRIM_RESETS resets in a row, which shrinks to
 * the largest of those frames.
 *
 * @param p The packet
 */
void box_render_packet_reset(
    box_render_packet_t *p);

/** Copy the contents of a packet into another one, reusing its storage.
 *
 * @param dst The destination packet
 * @param src The source packet
 */
void box_render_packet_copy(
    box_render_packet_t *dst,
    const box_render_packet_t *src);

/** Append a zeroed element to a vector of a packet.
 *
 * @param p The packet
 * @param vec The vector, one of box_render_packet_t.vecs
 * @param size Size of an element, which must be the size of the elements of the vector
 * @return The zeroed element, valid until the next append to the vector
 */
void* box_render_packet_append(
    box_render_packet_t *p,
    ecs_vec_t *vec,
    ecs_size_t size);

/** Append a zeroed element of type T to the vector member of a packet */
#define box_render_packet_append_t(p, member, T)\
    ((T*)box_render_packet_append(p, &(p)->member, ECS_SIZEOF(T)))

/** Append a transition record to a packet.
 *
 * @param p The packet
 * @param op What the record does
 * @param node The node id
 * @return The record, zeroed but for op and node
 */
box_render_transition_record_t* box_render_packet_transition(
    box_render_packet_t *p,
    box_render_transition_op_t op,
    uint32_t node);

/** Get the packet of the current frame, acquiring it on first use in the frame.
 *
 * Only call this from the main thread during the RenderExtract phase. It waits when every
 * packet is in flight.
 *
 * @param world The world
 * @return The packet
 */
box_render_packet_t* box_render_packet(
    ecs_world_t *world);

/** Get the BOX_RENDER_FEATURE_* features of a scene: the lighting features of its Scene and the
 * features of every MeshShader it has (render/variants.h).
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene, whose features are the Scene singleton
 * @return The features
 */
uint32_t box_render_scene_features(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get the BOX_RENDER_FEATURE_* features of the terrain shader of a scene: its lighting and
 * planet light features and the texture_blend, triplanar and texture_layers of Scene.terrain.
 *
 * @param world The world
 * @param scene The scene root, 0 for the default scene, whose features are the Scene singleton
 * @return The features
 */
uint32_t box_render_terrain_features(
    const ecs_world_t *world,
    ecs_entity_t scene);

/** Get the variant of an engine shader preprocessed with a set of defines. Its handle is made
 * on first use; its Shader under the builtin scope of box.shader, which sends it to the backend,
 * is created by box_shader_variants_flush.
 *
 * @param world The world
 * @param terrain Whether the variant is of the terrain shader, else of the mesh shader
 * @param file Name of its WGSL file in etc/shaders, without the extension
 * @param defines Its macros, comma separated, NULL for none
 * @return The shader handle, 0 without the box.shader module or when the handles ran out
 */
uint32_t box_shader_variant(
    const ecs_world_t *world,
    bool terrain,
    const char *file,
    const char *defines);

/** Create the Shader entities of the variants box_shader_variant made handles for. The
 * box.shader module calls it at the start of every frame.
 *
 * @param world The world, not in readonly mode
 */
void box_shader_variants_flush(
    ecs_world_t *world);

/** A pool of backend handles of one kind: released handles are taken again before new ones */
typedef struct box_render_handles_t {
    ecs_vec_t free;         /**< uint32_t, released handles */
    uint32_t next;          /**< Handle given out next while none is released */
} box_render_handles_t;

/** Initialize a pool of handles.
 *
 * @param h The pool
 * @param first First handle it gives out
 */
void box_render_handles_init(
    box_render_handles_t *h,
    uint32_t first);

/** Free the storage of a pool of handles.
 *
 * @param h The pool
 */
void box_render_handles_fini(
    box_render_handles_t *h);

/** Take a handle from a pool, a released one first.
 *
 * @param h The pool
 * @return The handle
 */
uint32_t box_render_handles_take(
    box_render_handles_t *h);

/** Give a handle back to its pool.
 *
 * @param h The pool
 * @param handle The handle, no longer used
 */
void box_render_handles_release(
    box_render_handles_t *h,
    uint32_t handle);

/** Initialize a view of a packet with the settings of its View, or with the defaults of a view
 * without one: culling by frustum and size, the features of its scene and no debug drawing.
 *
 * The camera, its transforms and the target are left zero for the caller.
 *
 * @param world The world
 * @param v The view, all of which is overwritten
 * @param e The entity with the View, 0 for none
 * @param view The View of e, NULL for none
 * @param scene The scene the view draws
 */
void box_render_view_init(
    const ecs_world_t *world,
    box_render_view_t *v,
    ecs_entity_t e,
    const View *view,
    ecs_entity_t scene);

/** Light a view with a LightSettings: write its light settings, with their scene resolved, and
 * the features they leave on.
 *
 * @param world The world
 * @param v The view, whose scene is set
 * @param lighting The settings
 */
void box_render_view_light(
    const ecs_world_t *world,
    box_render_view_t *v,
    const LightSettings *lighting);

/** Append a batch to a packet.
 *
 * @param p The packet
 * @return The batch, zeroed but for a view of -1
 */
box_render_batch_t* box_render_packet_batch(
    box_render_packet_t *p);

/** Record the engine shaders a batch of a packet runs: its pipeline, its layers module with
 * texture layers, the cluster, shadow and cull shaders with a mesh shader, the cull shader for 2D
 * shapes and the transmission blur when it is transmissive.
 *
 * @param p The packet
 * @param b The batch, filled
 */
void box_render_packet_batch_use(
    box_render_packet_t *p,
    const box_render_batch_t *b);

/** Record the engine shaders a view of a packet runs by its debug settings: the debug shaders
 * it enables.
 *
 * @param p The packet
 * @param v The view, filled
 */
void box_render_packet_view_use(
    box_render_packet_t *p,
    const box_render_view_t *v);

/** Append a target to a packet.
 *
 * @param p The packet
 * @param handle Handle of the target
 * @param capture PNG file the frame of the target is written to, NULL for none
 * @return The target, with a zero clear color
 */
box_render_target_t* box_render_packet_target(
    box_render_packet_t *p,
    uint32_t handle,
    const char *capture);

/** Append an upload to a packet.
 *
 * @param p The packet
 * @param buffer Handle of the destination buffer
 * @param offset Byte offset in the destination buffer
 * @param size Bytes to write
 * @return Where the caller writes the bytes, valid until the next append to the packet
 */
void* box_render_packet_upload(
    box_render_packet_t *p,
    uint32_t buffer,
    uint32_t offset,
    uint32_t size);

/** Append a scatter to a packet.
 *
 * @param p The packet
 * @return The zeroed scatter
 */
box_render_scatter_t* box_render_packet_scatter(
    box_render_packet_t *p);

/** Append a placement of a mover page to a packet.
 *
 * @param p The packet
 * @return The zeroed placement
 */
box_render_compose_t* box_render_packet_compose(
    box_render_packet_t *p);

/** Append a resource change to a packet.
 *
 * @param p The packet
 * @param kind Kind of object
 * @param op What happens to it
 * @param handle Handle of the object
 * @param size Bytes of the description, 0 for none
 * @return Where the caller writes the description, valid until the next append, or NULL
 */
void* box_render_packet_resource(
    box_render_packet_t *p,
    box_render_resource_kind_t kind,
    box_render_resource_op_t op,
    uint32_t handle,
    uint32_t size);

/** Reserve an aligned block of bytes in the data of a packet.
 *
 * The block moves when more data is reserved; keep the offset, not the pointer.
 *
 * @param p The packet
 * @param size Bytes to reserve
 * @param offset_out Receives the data offset of the block
 * @return The block, NULL when size is 0
 */
void* box_render_packet_reserve(
    box_render_packet_t *p,
    uint32_t size,
    uint32_t *offset_out);

/** Get the bytes an upload or a resource change points to.
 *
 * @param p The packet
 * @param offset The data offset of the upload or the resource change
 * @return The bytes
 */
const void* box_render_packet_data(
    const box_render_packet_t *p,
    uint32_t offset);

/** Replace the backend, after the packets in flight rendered with the current one.
 *
 * The current backend runs its fini and is freed; the new one runs init before its first
 * packet. Renderer modules call this when they are imported.
 *
 * @param world The world
 * @param backend The backend, copied
 */
void box_render_set_backend(
    ecs_world_t *world,
    const box_render_backend_t *backend);

/** Hold or release the packets on their way to the backend.
 *
 * A held ring still accepts packets until all of them are in flight. Shutting down renders
 * the packets in flight even while they are held.
 *
 * @param world The world
 * @param paused Whether the backend stops receiving packets
 */
void box_render_pause(
    ecs_world_t *world,
    bool paused);

/** Wait until the backend rendered every submitted packet, also while the ring is held, and
 * flushed it, so every capture of those packets is written and the GPU time of their texture
 * graph evaluations is read, and bring RenderStatus up to date.
 *
 * @param world The world
 */
void box_render_sync(
    ecs_world_t *world);

/** Create a packet ring with an empty backend that drops every packet.
 *
 * @return The ring, freed by box_render_ring_free
 */
box_render_ring_t* box_render_ring_new(void);

/** Stop the consumer after it rendered every packet in flight and free the ring.
 *
 * @param ring The ring
 */
void box_render_ring_free(
    box_render_ring_t *ring);

/** Change the settings of a ring, applied before the next packet is acquired.
 *
 * @param ring The ring
 * @param settings The settings
 */
void box_render_ring_configure(
    box_render_ring_t *ring,
    const RenderSettings *settings);

/** Take the next free packet, waiting while every packet is in flight.
 *
 * @param ring The ring
 * @return The empty packet
 */
box_render_packet_t* box_render_ring_acquire(
    box_render_ring_t *ring);

/** Get the packet that was acquired and not yet submitted.
 *
 * @param ring The ring
 * @return The packet, or NULL when none is acquired
 */
box_render_packet_t* box_render_ring_current(
    box_render_ring_t *ring);

/** Hand the acquired packet to the consumer, or render it when the main thread renders.
 *
 * @param ring The ring
 */
void box_render_ring_submit(
    box_render_ring_t *ring);

/** Replace the backend of a ring.
 *
 * @param ring The ring
 * @param backend The backend, copied
 */
void box_render_ring_set_backend(
    box_render_ring_t *ring,
    const box_render_backend_t *backend);

/** Get the backend of a ring.
 *
 * @param ring The ring
 * @return The backend
 */
const box_render_backend_t* box_render_ring_backend(
    const box_render_ring_t *ring);

/** Check whether a ring still has the empty backend it was created with.
 *
 * @param ring The ring
 * @return Whether no backend was set
 */
bool box_render_ring_is_default(
    const box_render_ring_t *ring);

/** Hold or release the packets of a ring.
 *
 * @param ring The ring
 * @param paused Whether the consumer stops taking packets
 */
void box_render_ring_pause(
    box_render_ring_t *ring,
    bool paused);

/** Wait until every submitted packet of a ring was rendered.
 *
 * @param ring The ring
 */
void box_render_ring_sync(
    box_render_ring_t *ring);

/** Read how many packets a ring handed to the main thread and how many the consumer finished.
 *
 * @param ring The ring
 * @param acquired Receives the packets handed out
 * @param released Receives the packets finished
 */
void box_render_ring_fence(
    box_render_ring_t *ring,
    int64_t *acquired,
    int64_t *released);

/** Read the counters of a ring.
 *
 * @param ring The ring
 * @param status The counters
 */
void box_render_ring_status(
    box_render_ring_t *ring,
    RenderStatus *status);

/** Read the seconds the consumer of a ring rendered and, within that, waited on the GPU: for
 * the window image, for the oldest frame in flight and for reads of GPU results.
 *
 * @param ring The ring
 * @param busy Receives the seconds rendering that were not a wait on the GPU
 * @param wait Receives the seconds waiting on the GPU
 */
void box_render_ring_load(
    box_render_ring_t *ring,
    double *busy,
    double *wait);

/** Read the seconds the renderer of a world rendered and waited on the GPU, as
 * box_render_ring_load does for its ring.
 *
 * @param world The world
 * @param busy Receives the seconds rendering that were not a wait on the GPU, 0 without a ring
 * @param wait Receives the seconds waiting on the GPU, 0 without a ring
 * @return Whether the world has a ring
 */
bool box_render_load(
    const ecs_world_t *world,
    double *busy,
    double *wait);

#endif
