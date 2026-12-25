/**
 * @file render/gpu_particle.h
 * @brief Particle simulation, culling and draws of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_PARTICLE_H
#define BOX_RENDER_GPU_PARTICLE_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Create the layouts and placeholders of the particle passes, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_particles_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffers of the particle passes.
 *
 * @param gpu The backend
 */
void box_gpu_particles_fini(
    box_gpu_t *gpu);

/** Record the integrate and spawn dispatches of the particle pools of a packet, one of each
 * over every pool, after its scatters and before its targets, and keep the draws of the pools
 * for its views.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_particles_simulate(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Check whether a pool of the scene of a view fades in front of the depth of the view, so the
 * view draws its particles in a pass that reads the depth instead of writing it.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether a soft pool has particles in the scene of the view
 */
bool box_gpu_particles_soft(
    const box_gpu_t *gpu,
    const box_render_view_t *v);

/** Forget the particle culls of the previous target, before the views of a target are written.
 *
 * @param gpu The backend
 */
void box_gpu_particles_cull_begin(
    box_gpu_t *gpu);

/** Mark the texels of the receiver masks of a view that its lit particles in its frustum cover,
 * after its particle cull was recorded.
 *
 * @param gpu The backend
 * @param pass The compute pass
 * @param slot Slot of the view in the view buffer
 * @param uniforms The receiver uniforms
 * @param offset Offset of those of the view
 * @param masks The receiver masks
 * @param masks_size Bytes of the masks
 */
void box_gpu_particles_receivers(
    box_gpu_t *gpu,
    WGPUComputePassEncoder pass,
    int32_t slot,
    WGPUBuffer uniforms,
    uint32_t offset,
    WGPUBuffer masks,
    uint64_t masks_size);

/** Add the cull of the particles of the scene of a view, or of a planar reflection of one, by
 * the camera it culls with. A view without CullSettings.enabled keeps every particle.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param place The sectors the reflection shows, NULL for a view
 * @param slot Slot of the view or the reflection in the view buffer
 * @param view_proj World to clip space of the camera it culls with
 * @param pixels Pixels of a world unit at a clip space w of 1, or of an orthographic camera
 */
void box_gpu_particles_cull_add(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_render_place_t *place,
    int32_t slot,
    mat4 view_proj,
    float pixels);

/** Upload the particle culls of a target, after they were added.
 *
 * @param gpu The backend
 */
void box_gpu_particles_cull_upload(
    box_gpu_t *gpu);

/** Record the cull of the particles of a view or of a planar reflection, before its draws.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param slot Slot of the view or the reflection in the view buffer
 */
void box_gpu_particles_cull_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    int32_t slot);

/** Check whether the cull of a view kept a pool of ParticleAppearance overlay, which draws after
 * its 2D shapes.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return Whether the view draws overlay particles
 */
bool box_gpu_particles_overlay(
    const box_gpu_t *gpu,
    int32_t slot);

/** Draw visible particles of a layer in the forward pass, once per blend and sprite. Draw alpha
 * emitters back to front before additive emitters. Replace the pipeline, bind groups 1 and 2 and
 * vertex buffer 0.
 *
 * @param gpu The backend
 * @param t The target that renders the view
 * @param pass The render pass of the view, with the bind group of the view at 0
 * @param format The format of the color target
 * @param v The view
 * @param slot Slot of the view or of its planar reflection in the view buffer
 * @param depth The depth of the view, read only in the pass, NULL when it is written
 * @param overlay Draw the pools of ParticleAppearance overlay, which come after the 2D shapes,
 * else the others
 * @return Whether a pool was drawn
 */
bool box_gpu_particles_draw(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    int32_t slot,
    WGPUTextureView depth,
    bool overlay);

#endif

#endif
