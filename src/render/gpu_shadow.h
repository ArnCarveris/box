/**
 * @file render/gpu_shadow.h
 * @brief Internals of the shadow maps and atlases of the webgpu backend, shared by gpu_shadow.c,
 * gpu_shadow_pipeline.c, gpu_shadow_atlas.c and gpu_shadow_capture.c.
 */

#ifndef BOX_RENDER_GPU_SHADOW_H
#define BOX_RENDER_GPU_SHADOW_H

#include "gpu.h"
#include "gpu_forward.h"

#ifdef BOX_RENDER_WGPU

/** Write the render origin into the uniforms of a cascade, tile or
 * octant of the shadow pass at BOX_GPU_SHADOW_ORIGIN (box_gpu_origin_split).
 *
 * @param origin Render origin
 * @param block The uniforms of the cascade
 */
void box_gpu_shadow_origin(
    const double origin[3],
    void *block);

/** Get a block of a set of shadow uniform blocks, which grows the bytes of the set to hold it
 * and zeroes the blocks it adds.
 *
 * @param blocks The set
 * @param index Index of the block
 * @return The BOX_GPU_CASCADE_STRIDE bytes of the block
 */
uint8_t* box_gpu_shadow_block(
    box_gpu_shadow_blocks_t *blocks,
    int32_t index);

/** Write the first blocks of a set to its buffer, unless they are the bytes written last. The
 * buffer grows by doubling from a number of blocks, which writes them again.
 *
 * @param gpu The backend
 * @param blocks The set
 * @param count Blocks to write, at most the blocks of the set
 * @param min Blocks of the first buffer
 * @return The bind group of the buffer
 */
WGPUBindGroup box_gpu_shadow_blocks_upload(
    box_gpu_t *gpu,
    box_gpu_shadow_blocks_t *blocks,
    int32_t count,
    int32_t min);

/** Release the buffer, group and bytes of a set of shadow uniform blocks.
 *
 * @param blocks The set
 */
void box_gpu_shadow_blocks_fini(
    box_gpu_shadow_blocks_t *blocks);

/** Make a shadow map hold a resolution and a number of cascades: created again with its array
 * view and the view of each layer when either differs, which drops what its layers held.
 *
 * @param gpu The backend
 * @param map The shadow map
 * @param resolution Edge of a layer in texels
 * @param cascades Layers
 * @return Whether the map was created again
 */
bool box_gpu_shadow_map_ensure(
    box_gpu_t *gpu,
    box_gpu_shadow_map_t *map,
    int32_t resolution,
    int32_t cascades);

/** Release a shadow atlas and its view.
 *
 * @param a The atlas
 */
void box_gpu_atlas_free(
    box_gpu_atlas_t *a);

/** Release the shadow pipelines made on first use of the cascades or the point light octants.
 *
 * @param gpu The backend
 * @param point Whether to release those of the point light octants
 */
void box_gpu_shadow_variants_release(
    box_gpu_t *gpu,
    bool point);

/** Get the shadow pipelines, created again when the shadow shader was recompiled; the previous
 * ones stay until all three new ones exist.
 *
 * @param gpu The backend
 * @return The plain pipeline, NULL while the shader has no module or the first ones are being
 * created; the alpha tested one is gpu->shadow_cutout, the one that clears a tile shadow_clear
 */
WGPURenderPipeline box_gpu_shadow_pipeline(
    box_gpu_t *gpu);

/** Get the pipelines of the octants of the point light tiles, created again when the variant
 * they need changed or its shader was recompiled.
 *
 * They come from the clip distances variant when the device has the feature, it is not forced
 * off and that variant compiled, else from the core variant, which discards.
 *
 * @param gpu The backend
 * @return The plain pipeline, NULL while no variant has a module or the first ones are being
 * created; the alpha tested one is gpu->shadow_point_cutout
 */
WGPURenderPipeline box_gpu_shadow_point_pipeline(
    box_gpu_t *gpu);

/** Record the indirect draws of the shadow casters the cull pass kept in a cascade or a tile.
 *
 * Every caster binds the shading stream of its page. Plain casters draw with the plain pipeline
 * and the material group of a batch without textures; alpha tested ones with the alpha tested
 * pipeline and the material group of their batch, whose albedo texture they sample.
 *
 * Alpha tested casters with a TextureBlend draw with a pipeline of box_gpu_shadow_variant and
 * the blend group of their batch, whose layers they blend. Parametric surfaces and casters with
 * a WindSway draw with the pipelines of box_gpu_shadow_variant, and wait for them.
 *
 * @param gpu The backend
 * @param pass The shadow pass of the cascade or the atlas
 * @param packet The packet
 * @param cv The cull view of the cascade or the tile
 * @param plain Pipeline of the plain casters
 * @param alpha Pipeline of the alpha tested casters, NULL to draw them with the plain one
 * @param point Whether the pass draws the octants of a point light tile
 * @param counted Whether the draws count in the shadow draws of the stats, false for the
 * probe captures
 * @return Whether every caster drew with its own pipeline, false when an alpha tested caster
 * with a TextureBlend drew with the plain one or a parametric surface did not draw while its
 * pipeline is being created
 */
bool box_gpu_shadow_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    WGPURenderPipeline plain,
    WGPURenderPipeline alpha,
    bool point,
    bool counted);

/** Create the layouts, sampler and empty shadow map of the shadow pass.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_init(
    box_gpu_t *gpu);

/** Release the pipeline, layouts, textures and buffers of the shadow pass.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_fini(
    box_gpu_t *gpu);

/** Start the cascades of the views of a target: forget the cascades of the views of the last
 * target and release the cascade stores of the views no packet rendered for
 * BOX_GPU_CASCADE_STORE_FRAMES frames.
 *
 * @param gpu The backend
 * @param frame Frame of the packet
 */
void box_gpu_shadow_begin(
    box_gpu_t *gpu,
    int64_t frame);

/** Fit the cascades of a view to its projection and write the shadow members of its uniforms.
 *
 * A view that keeps cascades between frames (box_render_view_shadows_t.reuse) fits only the
 * cascades that render in the packet: those of its render mask and those its cascade store does
 * not hold, every one when the store was (re)created, the projection changed or the shadow
 * shader did. The others keep the cascade they rendered with, so they are sampled with it.
 *
 * @param gpu The backend
 * @param v The view
 * @param proj Projection of the camera the view culls with (box_gpu_lens_t)
 * @param slot Slot of the view in the view buffer
 * @param frame Frame of the packet
 * @param live Mask of the cascades that render even when the view keeps them, those the grass
 * casts into (box_gpu_grass_cascades)
 * @param u The uniforms
 */
void box_gpu_shadow_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    mat4 proj,
    int32_t slot,
    int64_t frame,
    uint32_t live,
    box_gpu_view_uniforms_t *u);

/** Get the cascades of a view that render in the packet, after box_gpu_shadow_uniforms.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Mask of the cascades, bit i for cascade i, every bit for a slot it did not write
 */
uint32_t box_gpu_shadow_renders(
    box_gpu_t *gpu,
    int32_t slot);

/** Write the cascade matrices of the views of a target into the cascade buffer.
 *
 * @param gpu The backend
 * @param count Views of the target
 */
void box_gpu_shadow_upload(
    box_gpu_t *gpu,
    int32_t count);

/** Record the shadow passes of a view: its casters drawn into every cascade that renders in
 * the packet, the others keep their depth. A kept cascade the grass casts into is restored from
 * the copy of its casters the view's cascade store made when they last rendered, and only the
 * grass draws into it again.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet with the batches
 * @param index Index of the view in the packet
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_shadow_render(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot);

/** Record the passes that draw the grass blades the late compute pass of a view placed to cast
 * shadows (box_gpu_grass_record_late) into every cascade that renders in the packet or that
 * box_gpu_shadow_render restored, after it drew or restored its casters there. Nothing when its first compute pass placed them.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param index Index of the view in the packet
 * @param packet The packet
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_shadow_grass_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot);

/** Write the uniforms of one cascade of a shadow lookup.
 *
 * @param u The view uniforms
 * @param index The cascade
 * @param cascade The fitted cascade
 * @param depth_bias Depth offset of the comparison in texels
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @param resolution Edge of the cascade in texels
 */
void box_gpu_shadow_cascade_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t index,
    const box_render_cascade_t *cascade,
    float depth_bias,
    float normal_offset,
    int32_t resolution);

/** Write the uniforms of the filter and the cascade choice of a shadow lookup.
 *
 * @param u The view uniforms
 * @param cascades The cascades, 0 without shadows
 * @param filter_size Width of the tent filter in texels, odd
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @param blend Blend band at the edge of a cascade in half extents
 * @param resolution Edge of a cascade in texels
 */
void box_gpu_shadow_filter_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t cascades,
    int32_t filter_size,
    float normal_offset,
    float blend,
    int32_t resolution);

/** Get the texels a position stays away from the edge of the cascade it is looked up in: the
 * reach of the tent filter beyond the position, plus the normal offset.
 *
 * @param filter_size Width of the tent filter in texels, odd
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @return The margin in texels
 */
float box_gpu_shadow_margin(
    int32_t filter_size,
    float normal_offset);

/** Fit the cascade of the probe captures around the bounding sphere of static bounds.
 *
 * @param min Minimum corner of the bounds
 * @param max Maximum corner of the bounds
 * @param direction Direction toward the light
 * @param out Receives the cascade
 */
void box_gpu_shadow_capture_fit(
    const float *min,
    const float *max,
    const float *direction,
    box_render_cascade_t *out);

/** Render the casters of the cull view of the capture cascade into the capture shadow map.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param packet The packet
 * @param slot Slot of the cull view, whose cascade 0 holds the casters
 * @param cascade The cascade
 * @return The array view the captures sample, the empty map without a shadow pipeline
 */
WGPUTextureView box_gpu_shadow_capture(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t slot,
    const box_render_cascade_t *cascade);

/** Request the shadow pipelines of the cascades, created on first use, so that a capture that
 * renders the casters can wait for them (box_gpu_pipelines_building), with those the casters of
 * the packet with a TextureBlend or a parametric surface draw with.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_shadow_request(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the shadow map a view samples.
 *
 * @param gpu The backend
 * @param v The view
 * @return The array view of the shadow map: of its cascade store for a view that keeps
 * cascades, else the shared one, the empty one for a view without shadows
 */
WGPUTextureView box_gpu_shadow_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Create, recreate or release the shadow atlas of a scene from a BOX_RENDER_SHADOW_ATLAS
 * resource.
 *
 * @param gpu The backend
 * @param op What happens to the atlas
 * @param handle Handle of the atlas
 * @param desc Its resolution, NULL for a release
 */
void box_gpu_atlas_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_shadow_atlas_desc_t *desc);

/** Render the tiles of the shadow atlases of a packet, after its probe captures and before its
 * targets, so every forward pass of the packet samples them.
 *
 * The tiles that render (flagged, or all of an atlas that cannot keep them) are culled in one
 * cull pass; the tiles of an atlas then draw in one render pass with a viewport per tile, which
 * clears the atlas when all render, else loads it and clears each tile; none when none renders.
 *
 * A point light tile draws every caster draw once per octant, 8 draws, the octant in the dynamic
 * offset of the shadow uniforms, clipped to it with clip distances or by a discard.
 *
 * While the cull pipelines don't exist yet (still compiling) the casters aren't culled and draw
 * nothing: the tiles that render are then left empty and the atlas doesn't keep them, so they
 * render again once the cull pipelines exist.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_atlas_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the shadow atlas and the tile records a view samples.
 *
 * @param gpu The backend
 * @param v The view
 * @param tiles Receives the tile buffer, NULL when the view samples none
 * @return The atlas, NULL when the view has no spot shadows or the backend lacks the atlas or
 *         its tile buffer
 */
const box_gpu_atlas_t* box_gpu_atlas_of(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBuffer *tiles);

/** Write the spot shadow members of the uniforms of a view: its tile records and filter, zero
 * when it samples no atlas.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_atlas_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

#endif

#endif
