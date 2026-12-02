/**
 * @file render/gpu_terrain.h
 * @brief Terrain masks, bakes and sampled terrains of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TERRAIN_H
#define BOX_RENDER_GPU_TERRAIN_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Copy the heights of the terrain tiles of a packet into the surface assets of their grid
 * meshes (box_render_terrain_height_t): the assets of a mesh grow to hold its highest slot, and
 * a slot is copied when the image of its texture changed since it was copied there.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_heights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Bake the material of the terrain tiles of a packet that changed into the bake atlases of
 * their grid meshes (box_render_terrain_bake_t), once per packet, with the view group of the
 * first view that draws their scene.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_terrain_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot);

/** Release the bake atlas of a terrain grid mesh.
 *
 * @param m The mesh
 */
void box_gpu_terrain_bake_free(
    box_gpu_mesh_t *m);

/** Create the bind group layout of the sampled terrains (terrain_sample.wgsl).
 *
 * @param gpu The backend
 */
void box_gpu_terrain_init(
    box_gpu_t *gpu);

/** Release the bindings of the sampled terrains and their layout, and the layouts, buffers and
 * placeholder of the terrain bakes.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_fini(
    box_gpu_t *gpu);

/** Get the bake atlas a terrain blend binds and its layout in the BlendUniforms: the view of
 * the bake atlas of the grid mesh of the blend, else an empty one.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @param layout Receives texels of a bake | cells across << 16, 0 without an atlas
 * @param version Receives the version of the atlas, 0 without one
 * @return The view
 */
WGPUTextureView box_gpu_terrain_bake_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend,
    uint32_t *layout,
    uint32_t *version);
/** Write the bindings of the terrains with TerrainSampled of a packet
 * (box_render_terrain_sample_t), after box_gpu_terrain_heights copied their heights: the params
 * and the cells when they changed, a cell whose slot holds no heights yet as no tile, and the bind
 * group again when the surface assets or the mask atlas of the grid mesh were made again. The
 * bindings of the terrains the packet does not sample are released.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_samples(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the bind group of a sampled terrain, for the passes whose compute or vertex stages read it
 * with terrain_sample.wgsl at the group of terrain_sample_layout.
 *
 * @param gpu The backend
 * @param terrain The terrain entity, 0 for no terrain: zero params and an empty grid
 * @return The group, valid until the next packet, NULL when the last packet did not sample it
 */
WGPUBindGroup box_gpu_terrain_sample_group(
    box_gpu_t *gpu,
    ecs_entity_t terrain);

#endif

#endif
