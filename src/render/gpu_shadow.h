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

#endif

#endif
