/**
 * @file render/gpu_cull.h
 * @brief GPU culling and hierarchical depth of the webgpu backend.
 *
 * The cull pass tests the instances of a view and its shadow cascades against
 * their frusta, size and depth pyramid (gpu_hiz.c) and compacts the visible ones into indirect
 * draws.
 */

#ifndef BOX_RENDER_GPU_CULL_H
#define BOX_RENDER_GPU_CULL_H

#include "gpu.h"
#include "packet_light.h"

#ifdef BOX_RENDER_WGPU

/** Create the layouts of the cull pass and the layout that binds instance buffers.
 *
 * @param gpu The backend
 */
void box_gpu_cull_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffers of the cull pass.
 *
 * @param gpu The backend
 */
void box_gpu_cull_fini(
    box_gpu_t *gpu);

/** Create the bind group layouts of the instance pages.
 *
 * instance_layout binds the transform stream (0), mesh surface assets (1), shading stream (2),
 * surface stream (3), material table (4) and frame stream (5); transform_layout all but 2, 4
 * and 5. Only the transform stream is visible to compute.
 *
 * A plain mesh page and a 2D page have no surface stream and bind gpu->no_surfaces at 3; every
 * page but a frame page has no frame stream and binds gpu->no_frames at 5.
 *
 * @param gpu The backend
 */
void box_gpu_instance_layouts_init(
    box_gpu_t *gpu);

/** Release the bind group layouts of the instance pages.
 *
 * @param gpu The backend
 */
void box_gpu_instance_layouts_fini(
    box_gpu_t *gpu);

/** Get the bind group of an instance page for the draws of a mesh, made on first use.
 *
 * The draws of every mesh without surface assets share one group per page, so a pass sets it
 * once per page; a mesh with surface assets has a group of its own per page.
 *
 * The groups live with the transform stream of the page and are released when any stream of the
 * page is created again or destroyed, and every group when the material table is.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page, box_render_batch_t.instances
 * @param handle Handle of the mesh
 * @param m The mesh, NULL for a pass that reads no surface assets, such as the cull
 * @param shading Bind the shading stream too (instance_layout), else transform_layout
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
WGPUBindGroup box_gpu_instance_group(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    bool shading);

/** Get the bind group of an instance page with the surface assets of a mesh like
 * box_gpu_instance_group, from the transform stream of the page the batch resolved.
 *
 * @param gpu The backend
 * @param b The transform stream of the page (box_gpu_batch_t.page), NULL for none
 * @param page Handle of the transform stream of the page
 * @param handle Handle of the mesh
 * @param m The mesh, NULL for a pass that reads no surface assets
 * @param shading Bind the shading stream too (instance_layout), else transform_layout
 * @return The bind group, NULL without a page or when a stream of the page is missing or not a
 * storage buffer
 */
WGPUBindGroup box_gpu_page_group(
    box_gpu_t *gpu,
    box_gpu_buffer_t *b,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m,
    bool shading);

/** Get the bind group of an instance page without its frame stream
 * (material_instance_layout), for the wire draws of the batches with a WindSway, as
 * box_gpu_instance_group does.
 *
 * @param gpu The backend
 * @param page Handle of the transform stream of the page, box_render_batch_t.instances
 * @param handle Handle of the mesh
 * @param m The mesh
 * @return The bind group, NULL when a stream of the page is missing or not a storage buffer
 */
WGPUBindGroup box_gpu_instance_group_material(
    box_gpu_t *gpu,
    uint32_t page,
    uint32_t handle,
    const box_gpu_mesh_t *m);

/** Write the frustum planes of a clip space matrix, normalized and in world space.
 *
 * Clip space keeps -w <= x, y <= w and 0 <= z <= w; a plane without a direction, the far
 * plane of an infinite projection, becomes one that keeps everything.
 *
 * @param m World to clip space
 * @param out Receives the six planes
 */
void box_gpu_cull_planes(
    mat4 m,
    vec4 *out);

/** Forget the cull views of the previous target, before the views of a target are written.
 *
 * Also maps the counter copies of earlier targets, which have been submitted by now, publishes
 * the ones that arrived and releases the histories and pyramids nothing used for a while.
 *
 * @param gpu The backend
 * @param packet The packet the target belongs to
 */
void box_gpu_cull_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Add the frustums of a view: the view itself and every cascade of its shadows that renders in
 * the packet (box_gpu_shadow_renders), a kept cascade culls nothing.
 *
 * With levels of detail (LodSettings) each frustum sorts what it keeps of a batch with levels
 * into the draws of its levels, picked by the distance from the camera of the view, so the
 * cascades draw the levels of the view.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param index Index of the view in the packet
 * @param slot Slot of the view in the view buffer
 * @param lens Camera the view culls with
 * @param u Uniforms of the view, with its cascade matrices
 */
void box_gpu_cull_add(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u);

/** Add the cull view of a planar reflection of a view, a group of its own: the 3D meshes of the
 * scene of the view and of the view itself that are not transmissive, but the shape of the plane.
 *
 * They are tested against the mirrored frustum and the smallest size of the view, not by occlusion.
 * The levels of detail of the view are picked by the distance from the mirrored camera.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param index Index of the view in the packet
 * @param slot Slot of the reflection in the view buffer, which identifies its cull view
 * @param view_proj World to clip space of the reflection, with its oblique near plane
 * @param camera World position of the mirrored camera
 * @param pixels Pixels per unit at w 1 of the reflection image
 * @param exclude_page Handle of the instance page of the shape of the plane, 0 for none
 * @param exclude_slot Slot of that shape in the page
 */
void box_gpu_cull_reflect_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    mat4 view_proj,
    const float *camera,
    float pixels,
    uint32_t exclude_page,
    uint32_t exclude_slot);

/** Add the tiles of a shadow atlas as cull groups of shadow casters of its scene, at most
 * BOX_GPU_CULL_GROUP_VIEWS frustums per group; octant o of tile i is cascade
 * BOX_GPU_ATLAS_FRUSTUM(i, o) of the slot, a spot light tile only having octant 0.
 *
 * A spot light tile culls by the frustum of its matrix, each octant of a point light tile by
 * the 6 planes of its part of the box around the sphere of its range
 * (box_render_shadow_octant_planes), as the multi view cull only tests planes.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene of the casters
 * @param slot Slot that identifies the cull views of the atlas
 * @param tiles The tiles, whose matrices give the frustums
 * @param renders Whether each tile renders, NULL for every tile; a tile that does not is left
 * out of the cull, so it has no cull view
 * @param count Tiles
 */
void box_gpu_cull_casters_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    int32_t slot,
    const box_render_shadow_tile_t *tiles,
    const bool *renders,
    int32_t count);

/** Count the bits of a mask.
 *
 * @param mask The mask
 * @return Its set bits
 */
uint32_t box_gpu_cull_bits(
    uint32_t mask);

/** Append a block of cull uniforms, padded to the dynamic offset alignment.
 *
 * @param c The cull state
 * @param data The uniforms
 * @param size Bytes of the uniforms
 * @return Byte offset of the block in the uniform buffer
 */
uint32_t box_gpu_cull_uniform(
    box_gpu_cull_t *c,
    const void *data,
    uint32_t size);

/** Write the uniforms, jobs and draw arguments of the cull views of a target.
 *
 * @param gpu The backend
 */
void box_gpu_cull_upload(
    box_gpu_t *gpu);

/** Forget the cull views, before the cull views of a batch of probe captures are added.
 *
 * @param gpu The backend
 */
void box_gpu_cull_reset(
    box_gpu_t *gpu);

/** Get the local bounds the cull jobs of a batch test its instances with: those of the batch
 * for parametric surfaces (bounded), whose mesh vertices are surface parameters, else those of
 * its mesh.
 *
 * @param gpu The backend
 * @param b The batch
 * @param center Receives the center
 * @param extent Receives the half size
 */
void box_gpu_batch_bounds(
    const box_gpu_t *gpu,
    const box_render_batch_t *b,
    float *center,
    float *extent);

/** Get the first slot a cull job of a batch reads: the first instance of a range, or for a
 * listed batch the index in a slot list its slots are appended to.
 *
 * @param list The uint32_t slot list of a listed batch
 * @param packet The packet
 * @param b The batch
 * @param count Slots of the job
 * @return The first slot or list index
 */
uint32_t box_gpu_batch_slots(
    ecs_vec_t *list,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    uint32_t count);

/** Add the cull view of the cascade of the sun of probe captures, slot 0 cascade 0.
 *
 * It draws the shadow casters among the batches of the scene with bake set that the frustum
 * of the cascade contains.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene Scene of the captures
 * @param view_proj World to clip space of the cascade
 */
void box_gpu_cull_capture_cascade_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene,
    mat4 view_proj);

/** Check whether a probe capture draws a batch.
 *
 * @param gpu The backend
 * @param b The batch
 * @param scene Scene of the captures
 * @param cascade Cascade of the cull view, -1 for a face
 * @return Whether the batch has opaque static meshes of the scene the captures draw, and for
 * the cascade casts shadows, and the backend has its mesh and storage instance buffer
 */
bool box_gpu_cull_capture_draws(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    ecs_entity_t scene,
    int32_t cascade);

/** Record the dispatches of every cull view in one compute pass.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @return Whether the pass was recorded
 */
bool box_gpu_cull_record_all(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder);

/** Record the cull dispatches of a view and its cascades that run before the view draws.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot);

/** Check whether a view culls by occlusion and draws in two phases.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Whether the view has a late phase
 */
bool box_gpu_cull_occludes(
    box_gpu_t *gpu,
    int32_t slot);

/** Record the late phase of a view: its pyramid built from the depth of the early draw, then
 * the dispatches that test what the early draw left out against it, which a mesh draw with a
 * history gets in its late arguments and appended to its early ones.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param depth The depth the early draw wrote
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_cull_record_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    int32_t slot);

/** Copy the counters of the views of a target for the status of their culling.
 *
 * @param gpu The backend
 * @param encoder The encoder of the target, after its views
 * @param packet The packet
 */
void box_gpu_cull_finish(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet);

/** List the draw arguments of the transmissive draws of the views that report their counts,
 * which a copy of the counters then also reads back.
 *
 * @param c The cull state
 * @param packet The packet
 * @param r The copy whose lists it fills, NULL to only count
 * @return The transmissive draws listed
 */
int32_t box_gpu_cull_glass_list(
    const box_gpu_cull_t *c,
    const box_render_packet_t *packet,
    box_gpu_cull_readback_t *r);

/** Count the transmissive instances the cull pass of each view of a mapped copy kept and keep
 * them as the last counts of the view, unless it has counts of a newer frame.
 *
 * @param c The cull state
 * @param r The copy, mapped
 * @param args The draw arguments read back
 */
void box_gpu_cull_glass_publish(
    box_gpu_cull_t *c,
    const box_gpu_cull_readback_t *r,
    const uint32_t *args);

/** Check whether the cull pass of a view kept none of its transmissive instances: the last
 * counts read back are of a frame at most BOX_GPU_CULL_GLASS_FRAMES ago, of as many transmissive
 * instances as the view tests now, and none of them was visible.
 *
 * A view whose counts are not known draws them: its first frames, after it got or lost some, or
 * when the GPU is far behind. So a transmissive surface coming into view shows as late as the
 * counts take to arrive, and a view that never shows one takes no snapshot.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param slot Slot of the view in the view buffer
 * @return Whether the view has transmissive draws and none of their instances is visible
 */
bool box_gpu_cull_glass_hidden(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t slot);

/** Create the layouts, pipelines layouts and empty bindings of the depth pyramid.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_init(
    box_gpu_t *gpu);

/** Release the pyramids, histories, pipelines and layouts of the occlusion culling.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_fini(
    box_gpu_t *gpu);

/** Request the pyramid pipelines from the module of the cull shader.
 *
 * @param gpu The backend
 * @param module The cull shader
 * @param next Receives the first and reduce pipelines, NULL while one is created
 * @param current Receives the fields they replace
 */
void box_gpu_hiz_pipelines(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    WGPUComputePipeline *next,
    WGPUComputePipeline **current);

/** Get the pyramid of a render size, created on first use.
 *
 * @param gpu The backend
 * @param width Render width in pixels
 * @param height Render height in pixels
 * @return The pyramid
 */
box_gpu_hiz_t* box_gpu_hiz_get(
    box_gpu_t *gpu,
    int32_t width,
    int32_t height);

/** Get the pyramid a frozen view culls by: one of its own, built in the frame that captured its
 * camera and kept since, as the depth of later frames is that of another camera.
 *
 * @param gpu The backend
 * @param v The frozen view
 * @param frame Frame of the packet
 * @param width Render width in pixels
 * @param height Render height in pixels
 * @return The pyramid, NULL when the frame that captured the camera did not build it
 */
box_gpu_hiz_t* box_gpu_hiz_frozen(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int64_t frame,
    int32_t width,
    int32_t height);

/** Get the history of a view in a target, created on first use.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @return The history
 */
box_gpu_cull_history_t* box_gpu_hiz_history(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

/** Give every instance page a view draws opaque batches from a range of its history.
 *
 * When the ranges do not fit, the history starts over in a larger buffer, as if the view drew
 * every instance the previous frame.
 *
 * @param gpu The backend
 * @param h The history
 * @param packet The packet
 * @param index Index of the view in the packet
 */
void box_gpu_hiz_ranges(
    box_gpu_t *gpu,
    box_gpu_cull_history_t *h,
    const box_render_packet_t *packet,
    int32_t index);

/** Get the history words of an instance page: the history page that holds them and the first
 * word in it.
 *
 * @param h The history
 * @param buffer Handle of the instance page
 * @param offset Receives the first word, UINT32_MAX when the buffer has no range
 * @param page Receives the page, 0 when the buffer has no range
 */
void box_gpu_hiz_words_of(
    const box_gpu_cull_history_t *h,
    uint32_t buffer,
    uint32_t *offset,
    uint32_t *page);

/** Get the bind group of a history page and a pyramid, created again when either changed.
 *
 * @param gpu The backend
 * @param h The history
 * @param hiz The pyramid
 * @param page The page of the history, the first one when it has none
 * @return The bind group
 */
WGPUBindGroup box_gpu_hiz_group(
    box_gpu_t *gpu,
    box_gpu_cull_history_t *h,
    box_gpu_hiz_t *hiz,
    uint32_t page);

/** Record the reduction of a depth texture into every level of a pyramid.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param hiz The pyramid
 * @param depth The depth texture
 */
void box_gpu_hiz_build(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_hiz_t *hiz,
    WGPUTextureView depth);

/** Release the pyramids that no cull pass used for a while.
 *
 * @param gpu The backend
 */
void box_gpu_hiz_purge(
    box_gpu_t *gpu);

/** Release the history of a view when no cull pass used it for a while.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release it whether or not it was used
 */
void box_gpu_hiz_history_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

/** Get the cull view of a view or of one of its cascades.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @param cascade Cascade, -1 for the view itself
 * @return The cull view, NULL when the view does not draw
 */
const box_gpu_cull_view_t* box_gpu_cull_view(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade);

/** Record the indirect draw of a batch of a cull view.
 *
 * Binds the mesh, the instance page at group unless it is bound there already, the visible
 * slots of the draw and draws with the arguments the cull pass wrote. A draw with levels of
 * detail records an indirect draw per level instead, each with the mesh of its level.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param draw The draw
 * @param group Bind group index the instance page is bound at
 * @param late Draw what the late phase kept instead of the early or only phase
 * @param shading Bind the shading stream of the page too, for a pipeline with instance_layout
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether the draw was recorded
 */
bool box_gpu_cull_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    bool late,
    bool shading,
    WGPUBindGroup *bound);

/** What a pass bound for the draws of a cull view, so that a draw binds what changed */
typedef struct box_gpu_draw_state_t {
    uint32_t material_group;        /**< Bind group index of the material group */
    uint32_t instance_group;        /**< Bind group index of the instance page */
    bool late;                      /**< Draw what the late phase kept */
    WGPURenderPipeline pipeline;    /**< Pipeline bound last, NULL for none */
    WGPUBindGroup material;         /**< Material group bound last, NULL for none */
    uint32_t kind;                  /**< Dynamic offset the material group was bound with */
    WGPUBindGroup instances;        /**< Instance group bound last, NULL for none */
} box_gpu_draw_state_t;

/** The pipeline and material group a draw binds */
typedef struct box_gpu_draw_bind_t {
    WGPURenderPipeline pipeline;    /**< The pipeline, NULL to leave the draw out */
    WGPUBindGroup material;         /**< The material group */
    uint32_t kind;                  /**< Dynamic offset of the material group */
} box_gpu_draw_bind_t;

/** Get what a draw of a box_gpu_draw_run binds.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch of the draw
 * @param ctx The context of the run
 * @param out Receives what the draw binds
 * @return Whether the run draws the batch
 */
typedef bool (*box_gpu_draw_resolve_t)(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out);

/** Forget what a pass bound, after something else was drawn in it.
 *
 * @param state The state
 */
void box_gpu_draw_state_reset(
    box_gpu_draw_state_t *state);

/** Bind the pipeline and material group of a draw where they changed and record its indirect
 * draw (box_gpu_cull_draw).
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param state What the pass bound, updated
 * @param draw The draw
 * @param bind What the draw binds
 * @return Whether the draw was recorded
 */
bool box_gpu_draw_bound(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_draw_state_t *state,
    const box_gpu_cull_draw_t *draw,
    const box_gpu_draw_bind_t *bind);

/** Record the draws of a cull view that a resolve function keeps, in order.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param cv The cull view, NULL for none
 * @param state What the pass bound, updated
 * @param resolve Picks the draws and what they bind
 * @param ctx Context passed to resolve
 * @return Draws recorded
 */
int32_t box_gpu_draw_run(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    box_gpu_draw_state_t *state,
    box_gpu_draw_resolve_t resolve,
    void *ctx);

/** Record the wire draw of a batch of a cull view (debug_wire.wgsl): the indirect draw of
 * box_gpu_cull_draw with its arguments unchanged, the shared sequence 0, 1, 2, ... as the index
 * buffer and the visible slots at vertex slot 0; the shader loads index and vertex itself.
 *
 * firstIndex, baseVertex and firstInstance are 0 (gpu_cull_group.c), so vertex_index runs 0 to
 * index_count - 1. Binds the depth only instance group at group, the caller the mesh group. Every
 * kept instance draws with the batch mesh at level 0, also for a draw with levels of detail.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param packet The packet
 * @param draw The draw
 * @param group Bind group index the instance page is bound at
 * @param late Draw what the late phase kept instead of the early or only phase
 * @param sequence Index buffer of the sequence, at least index_count of the mesh long
 * @param shading Bind the shading stream and material table of the page too, for the wire
 * pipeline of the batches with a WindSway (material_instance_layout)
 * @param bound Instance bind group bound last in the pass, NULL for none, updated
 * @return Whether the draw was recorded
 */
bool box_gpu_cull_draw_wire(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_draw_t *draw,
    uint32_t group,
    bool late,
    WGPUBuffer sequence,
    bool shading,
    WGPUBindGroup *bound);

#endif

#endif
