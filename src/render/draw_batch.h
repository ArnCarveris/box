/**
 * @file render/draw_batch.h
 * @brief The batches of the draw extract: their keys, slots and streams (batch.c), mesh records
 * (batch_mesh.c), bounds (batch_bounds.c) and bindings (batch_binding.c).
 */

#ifndef BOX_RENDER_DRAW_BATCH_H
#define BOX_RENDER_DRAW_BATCH_H

#include "draw.h"
#include "shadows.h"
#include "packet_material.h"

/** Check whether a batch has moving instances.
 *
 * @param b Draw batch
 * @return Whether the batch moves
 */
bool box_draws_moving(
    const box_draw_batch_t *b);

/** Get a batch by index.
 *
 * @param d The state
 * @param index The index
 * @return The batch
 */
box_draw_batch_t* box_draws_batch(
    box_render_draws_t *d,
    int32_t index);

/** Find a batch of a key with room for another slot, creating one when there is none.
 *
 * @param d The state
 * @param key The key
 * @return Index of the batch
 */
int32_t box_draws_batch_ensure(
    box_render_draws_t *d,
    const box_draw_key_t *key);

/** Add a slot to a batch.
 *
 * @param d The state
 * @param index Index of the batch
 * @param e The entity of the slot
 * @return The slot
 */
int32_t box_draws_slot_add(
    box_render_draws_t *d,
    int32_t index,
    ecs_entity_t e);

/** Add a slot for a glyph of a Text to a glyph batch.
 *
 * @param d The state
 * @param index Index of the batch
 * @param e The entity of the Text
 * @param glyph The glyph of the Text
 * @return The slot
 */
int32_t box_draws_glyph_add(
    box_render_draws_t *d,
    int32_t index,
    ecs_entity_t e,
    int32_t glyph);

/** Remove a slot from a batch, moving the last slot into it.
 *
 * @param world The world
 * @param d The state
 * @param index Index of the batch
 * @param slot The slot
 */
void box_draws_slot_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    int32_t index,
    int32_t slot);

/** Remember that streams of a slot changed. The streams the batch uploads every frame are left
 * out; a stream with as many changed slots as the batch has slots uploads every instance.
 *
 * @param b The batch
 * @param slot The slot
 * @param kinds box_draw_kind_t, the streams written
 */
void box_draws_slot_changed(
    box_draw_batch_t *b,
    int32_t slot,
    uint8_t kinds);

/** Get the streams a batch uploads every frame.
 *
 * @param b The batch
 * @return box_draw_kind_t: the transform for dynamic_transform, the shading for dynamic_material
 */
uint8_t box_draws_dynamic_kinds(
    const box_draw_batch_t *b);

/** Check whether the slots of a batch cast shadows into the shadow atlas tiles: opaque mesh
 * shapes without NoShadow, as the cull of the tiles keeps them.
 *
 * @param b The batch
 * @return Whether its instances are shadow casters
 */
bool box_draws_caster(
    const box_draw_batch_t *b);

/** Check whether the shadow of a caster batch may change in every frame, so the cascades draw
 * it in every frame instead of keeping it in their cache: it follows a skin, moves
 * (DynamicTransform or a mover) or fades with a DrawRange, as box_gpu_shadow_dynamic.
 *
 * A batch with a WindSway is not: each cascade compares its reach with its own calm reach.
 *
 * @param b The batch
 * @return Whether its instances are dynamic casters
 */
bool box_draws_dynamic_caster(
    const box_draw_batch_t *b);

/** Check whether the draw extract records the shadow regions of the changes of a batch: a
 * caster batch while it records them, a dynamic caster only while a scene keeps shadow tiles,
 * as the cascades draw those in every frame instead of keeping them.
 *
 * @param d The state
 * @param b The batch
 * @return Whether its changes record their regions
 */
bool box_draws_shadow_records(
    const box_render_draws_t *d,
    const box_draw_batch_t *b);

/** Compute the world bounds of a slot of a batch at every transform that lies, element by
 * element, between two transforms: those of its local bounds, from its surface record for a
 * surface instance or else from the mesh of the batch. Equal transforms give one transform.
 *
 * Each term of a row picks its corner coordinate apart from the others and rounded sums keep
 * their order, so the sums of the least and the largest terms are the bounds of the 8 corners,
 * bit for bit, with a quarter of the products.
 *
 * @param world The world, whose mesh cache has the mesh of the batch
 * @param b The batch
 * @param origin Render origin the bounds of world records are relative to
 * @param lo The minimum of each element of the transform
 * @param hi The maximum of each element of the transform
 * @param surface The surface of the slot, NULL for a batch without surfaces
 * @param out Receives the bounds relative to the render origin, with the scene of the batch
 * @return Whether the bounds are known, false when the mesh of the batch is missing or empty
 */
bool box_draws_shadow_bounds(
    const ecs_world_t *world,
    const box_draw_batch_t *b,
    const double *origin,
    const box_render_transform_t *lo,
    const box_render_transform_t *hi,
    const box_render_surface_t *surface,
    box_render_shadow_region_t *out);

/** Record the world bounds a caster slot of a batch has with a transform and a surface, while
 * the state records the regions of changed shadow casters; nothing for a batch of no caster.
 *
 * @param world The world, whose mesh cache has the mesh of the batch
 * @param d The state
 * @param b The batch
 * @param transform The transform of the slot
 * @param surface The surface of the slot
 * @param change 1 when the caster appears there, -1 when it leaves, 0 when it changes there
 */
void box_draws_shadow_region(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_batch_t *b,
    const box_render_transform_t *transform,
    const box_render_surface_t *surface,
    int32_t change);

/** Record the regions of the caster slots of the mover batches whose mover moved in this
 * extract, where the movers were and are, from the bounds of their groups.
 *
 * @param world The world
 * @param d The state
 */
void box_draws_shadow_movers(
    const ecs_world_t *world,
    box_render_draws_t *d);

/** Follow the Wind of this extract in the batches with a WindSway (box_draw_key_t.wind): compute
 * the reach of each wind batch (with pivots over the world box diameter of a slot), record caster
 * regions while it blows so their shadow tiles render again, and when their reach changed.
 *
 * @param world The world
 * @param d The state
 * @param p The packet, whose wind the batches sway in
 * @param cache The mesh cache
 */
void box_draws_wind(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_render_packet_t *p,
    box_mesh_cache_t *cache);

/** Get the transform of a slot.
 *
 * @param b The batch
 * @param slot The slot
 * @return The transform
 */
box_render_transform_t* box_draws_slot_transform(
    box_draw_batch_t *b,
    int32_t slot);

/** Get the shading of a slot of a 2D batch.
 *
 * @param b The batch
 * @param slot The slot
 * @return The shading
 */
box_render_shading_t* box_draws_slot_shading(
    box_draw_batch_t *b,
    int32_t slot);

/** Get the shading of a slot of a mesh batch.
 *
 * @param b The batch
 * @param slot The slot
 * @return The shading
 */
box_render_mesh_shading_t* box_draws_slot_mesh_shading(
    box_draw_batch_t *b,
    int32_t slot);

/** Get the instances a batch of a key holds before the key continues in another batch: the
 * chunk of the store of the key, at most the slots of its pages.
 *
 * @param d The state
 * @param key The key
 * @return The instances
 */
uint32_t box_draws_key_limit(
    box_render_draws_t *d,
    const box_draw_key_t *key);

/** Get the store of the instance pages of a batch.
 *
 * @param d The state
 * @param b The batch
 * @return The store of its layout
 */
box_draw_store_t* box_draws_batch_store(
    box_render_draws_t *d,
    const box_draw_batch_t *b);

/** Get the streams the instance pages of a batch have: the transform and the shading, the
 * surface stream for a mesh batch with a parametric surface and the frame stream for a batch of
 * a MappingFrame material.
 *
 * @param b The batch
 * @return box_draw_kind_t, a bit per stream of its pages
 */
uint8_t box_draws_batch_kinds(
    const box_draw_batch_t *b);

/** Get the surface of a slot.
 *
 * @param b The batch
 * @param slot The slot
 * @return The surface, NULL for a plain mesh or 2D batch, whose pages have no surface stream
 */
box_render_surface_t* box_draws_slot_surface(
    box_draw_batch_t *b,
    int32_t slot);

/** Find the batches of 2D shapes no view of the frame draws, as none sees the sectors that own
 * them. Shadows, reflections and captures draw no 2D shapes. Runs after the views were extracted.
 *
 * box_draws_send sends such a batch only once a view sees it, and whole then: its old run may be
 * handed out again meanwhile.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_sight(
    ecs_world_t *world,
    box_render_draws_t *d,
    const box_render_packet_t *p);

/** Send the batches of the frame: meshes, instance pages, uploads and scatters.
 *
 * The texture entities of a batch resolve to the handles of the images the backend has.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_send(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Send the outlines of the views of the packet (ViewOutline), after the batches: the mesh
 * instances each view outlines, with the record of their batch (box_render_view_outline_t).
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 */
void box_draws_send_outlines(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p);

/** Compute the local bounds of the slots of a batch with parametric surfaces: the union of the
 * bounds of each surface, and of the mesh for a slot without one. A plain mesh batch keeps no
 * surfaces, so it is not bounded and draws with the bounds of its mesh.
 *
 * @param b The batch
 * @param cache The mesh cache
 */
void box_draws_bounds(
    box_draw_batch_t *b,
    box_mesh_cache_t *cache);

/** Compute the local box of a ready batch for this send (box_draw_batch_t.local), from the
 * bounds of its parametric surfaces or, once, of its mesh, and mark its world bounds dirty when
 * it changed.
 *
 * @param b The batch
 * @param cache The mesh cache
 */
void box_draws_batch_local(
    box_draw_batch_t *b,
    box_mesh_cache_t *cache);

/** Compute the world bounds of a batch: the box around the world box the cull pass computes for
 * each slot (bounds of cull.wgsl) from the local bounds it tests, and the largest radius of such
 * a box. Both are padded, so rounding never makes them smaller than what the GPU computes.
 *
 * A batch without DynamicTransform recomputes them only when a slot, its transform, surface or
 * local bounds changed; a dynamic batch every frame from the transforms box_draws_dynamic wrote, a
 * mover batch every frame from the bounds of its groups (box_draws_groups) placed by its movers.
 *
 * @param d The state
 * @param b The batch, ready
 * @param cache The mesh cache
 * @param wanted Whether a view of the packet culls batches by their bounds
 */
void box_draws_world_bounds(
    const box_render_draws_t *d,
    box_draw_batch_t *b,
    box_mesh_cache_t *cache,
    bool wanted);

/** Compute the bounds of a blended instance in the image plane of a view, which tell the
 * transmissive draws of the view whose footprints can overlap (box_render_batch_t.screen).
 *
 * The corners of the world box of the instance project to x and y over -z of view space for a
 * perspective camera, to x and y for an orthographic one, which any projection keeps disjoint.
 *
 * An instance without mesh bounds, a Water shape and one that reaches behind the camera get none.
 *
 * @param d The state, during a send
 * @param b The batch, ready
 * @param v The view
 * @param slot The slot of the instance
 * @param out Receives minimum x and y, then maximum x and y
 * @return Whether the instance has bounds
 */
bool box_draws_screen_bounds(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    const box_render_view_t *v,
    int32_t slot,
    float *out);

/** Get the view depth of the farthest point of the world box of an instance.
 *
 * shortcut: a blended shape below a Water sorts after it and draws over it, sort such pairs by the
 * side of the water plane when a scene looks down at glass under water.
 *
 * @param d The state, during a send
 * @param b The batch of the instance, with local bounds
 * @param v The view
 * @param t The world transform of the instance
 * @return The view space z, smaller is farther. For a Water the eye is lower than, which draws
 * after all it is in front of, box_render_view_t.window_depth outdoors and 0 in a sector
 */
float box_draws_far_depth(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    const box_render_view_t *v,
    const box_render_transform_t *t);

/** A planet whose blended instances may be layers around its ground, and the local bounds of
 * the instances of a batch (box_draws_layer_of) */
typedef struct box_draw_layer_t {
    vec3 center;            /**< World position of the PlanetAtmosphere */
    float ground;           /**< Radius of the ground sphere, PlanetAtmosphere.radius */
    float top;              /**< Radius of the top sphere of the atmosphere */
    vec3 local_center;      /**< Center of the local bounds of the instances */
    vec3 local_extent;      /**< Half size of the local bounds of the instances */
} box_draw_layer_t;

/** Get the planet of a blended batch inside a PlanetAtmosphere (key.atmosphere), for
 * box_draws_layer.
 *
 * @param d The state, during a send
 * @param b The batch, ready
 * @param out Receives the planet and the local bounds of the instances
 * @return Whether the batch has a valid PlanetAtmosphere and bounds
 */
bool box_draws_layer_of(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_draw_layer_t *out);

/** Check whether an instance is a layer around the ground of a planet, such as clouds: the sphere
 * inscribed in its world bounds holds the ground sphere and lies within the top sphere. Such layers
 * draw before the atmosphere shells, which haze them; other blended instances draw after.
 *
 * @param l The planet and the local bounds of the instance
 * @param t The transform of the instance
 * @return Whether it is
 */
bool box_draws_layer(
    const box_draw_layer_t *l,
    const box_render_transform_t *t);

/** Release every batch and the GPU state of the batches.
 *
 * @param d The state
 */
void box_draws_batches_fini(
    box_render_draws_t *d);

/** Send a mesh to the backend unless it has it, taking a cache reference to it.
 *
 * @param p The packet
 * @param d The state
 * @param cache The mesh cache
 * @param handle The mesh handle
 * @return Whether the backend has the mesh
 */
bool box_draws_mesh_send(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache,
    uint32_t handle);

/** Send the edge adjacency of the meshes of the mesh batches of a packet that a view with a
 * wireframe draws, once per mesh the backend has, for the wire draws of the view. Nothing is
 * built while no view of the packet has a wireframe.
 *
 * @param p The packet, with its views and batches
 * @param d The state
 * @param cache The mesh cache
 */
void box_draws_edges_send(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache);

/** Get the levels of detail the views of a packet draw with.
 *
 * @param p The packet
 * @return The most levels of a view (box_render_view_t.lod), 0 when no view has levels
 */
int32_t box_draws_lod_levels(
    const box_render_packet_t *p);

#define BOX_LOD_BATCH_MIN (16)

/** Accumulate the triangle workload of dense variants by shape type.
 *
 * @param d Draw extraction state
 * @param cache Mesh cache
 * @param b Draw batch
 */
void box_draws_lod_collect(
    box_render_draws_t *d,
    const box_mesh_cache_t *cache,
    const box_draw_batch_t *b);

/** Find the meshes of the levels of detail of an opaque 3D batch (box_draw_batch_t.lods) and
 * send them to the backend, which holds them as it holds the mesh of the batch.
 *
 * The levels are generated by the mesh cache on their first request, so a packet without
 * views with levels generates none. A level the backend cannot have draws the level before.
 *
 * @param p The packet
 * @param d The state
 * @param cache The mesh cache
 * @param b The batch, whose lods are cleared when it is not ready, blended or not 3D
 * @param levels Levels the views of the packet draw with, 0 for none
 */
void box_draws_lods(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache,
    box_draw_batch_t *b,
    int32_t levels);

/** Destroy the meshes no shape uses any more, the levels of detail with the last shape of
 * their mesh, and drop the hold of the renderer on them, looking only when a reference to a
 * mesh was dropped or the renderer received a mesh since it last looked.
 *
 * @param p The packet
 * @param d The state
 * @param cache The mesh cache
 */
void box_draws_meshes_release(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache);

/** Reuse or create the binding for the textures, foam, wrap, TextureBlend and TextureLayers. Update
 * texture_blend and texture_layers and send new or changed bindings to the backend. Leave the
 * record unbound if it uses none.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param out Its record, with its textures, foam, water and wrap
 */
void box_draws_batch_binding(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    box_render_batch_t *out);

/** Pack the binding a batch holds for this extract, as box_draws_batch_binding does, for a batch
 * whose record did not change.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 */
void box_draws_binding_touch(
    box_render_packet_t *p,
    box_render_draws_t *d,
    const box_draw_batch_t *b);

/** Let go of the binding of a batch, destroying it when no other batch holds it.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 */
void box_draws_binding_release(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b);

/** Send the bindings the batches hold again, to a new backend.
 *
 * @param d The state
 */
void box_draws_bindings_reset(
    box_render_draws_t *d);

/** Free the bindings.
 *
 * @param d The state
 */
void box_draws_bindings_fini(
    box_render_draws_t *d);

/** Forget what an earlier backend received, so meshes and buffers are sent again.
 *
 * @param d The state
 * @param cache The mesh cache
 */
void box_draws_reset_backend(
    box_render_draws_t *d,
    box_mesh_cache_t *cache);

#endif
