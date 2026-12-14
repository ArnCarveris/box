/**
 * @file render/gpu_bundle.h
 * @brief Draw captures: the draws a pass records each frame, kept as render bundles that the
 * frames which record the same commands execute instead of recording them again.
 *
 * Between box_gpu_capture_begin and box_gpu_capture_end the counted wrappers of the render pass
 * keep its commands (box_gpu_capture_cmd_t) instead of recording them.
 *
 * The end looks up a bundle of the same commands for the key of the capture, records one when
 * there is none and executes it, so a pass whose draws did not change records no draws.
 */

#ifndef BOX_RENDER_GPU_BUNDLE_H
#define BOX_RENDER_GPU_BUNDLE_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Captures of the depth prepasses of a view */
#define BOX_GPU_DRAW_CAPTURE_PREPASS (1)

/** Captures of the opaque meshes of a forward pass of a view */
#define BOX_GPU_DRAW_CAPTURE_FORWARD (2)

/** Captures of the receivers depth of a view */
#define BOX_GPU_DRAW_CAPTURE_RECEIVERS (3)

/** Captures of the casters of a shadow cascade or atlas tile */
#define BOX_GPU_DRAW_CAPTURE_SHADOW (4)

/** Key of a capture from its kind, the slot of its view, its phase or cascade and the format
 * of its color attachment */
#define BOX_GPU_DRAW_CAPTURE(kind, slot, phase, format) \
    (((uint64_t)(kind) << 56) | ((uint64_t)(uint16_t)(slot) << 40) | \
    ((uint64_t)(uint16_t)(phase) << 24) | ((uint64_t)(format) & 0xFFFFFFu))

/** What the bundles of a capture are made for: the key that tells its bundles from those of
 * other passes and the formats of the attachments of its pass */
typedef struct box_gpu_capture_desc_t {
    uint64_t key;                   /**< Pass, view slot and phase of the capture */
    WGPUTextureFormat color;        /**< Format of the color attachment, Undefined for none */
    WGPUTextureFormat depth;        /**< Format of the depth attachment, Undefined for none */
} box_gpu_capture_desc_t;

/** Create the bundles of a backend.
 *
 * @param gpu The backend
 */
void box_gpu_bundles_init(
    box_gpu_t *gpu);

/** Release the bundles of a backend and the objects they hold.
 *
 * @param gpu The backend
 */
void box_gpu_bundles_fini(
    box_gpu_t *gpu);

/** Release the bundles no capture executed in the last frames, once per frame.
 *
 * @param gpu The backend
 */
void box_gpu_bundles_frame(
    box_gpu_t *gpu);

/** Begin capturing the commands of a render pass. The bind groups the pass has bound are the
 * first commands, as a bundle starts with none.
 *
 * @param gpu The backend
 * @param pass The render pass
 * @param desc Key and formats of the capture
 */
void box_gpu_capture_begin(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_capture_desc_t *desc);

/** End the capture and execute the bundle of its commands. Executing a bundle clears the
 * pipeline, bind groups and buffers of the pass, which the caller binds again for the draws it
 * records after.
 *
 * @param gpu The backend
 * @return Whether the capture drew and executed a bundle, false for a capture without draws,
 * which leaves the pass as it was
 */
bool box_gpu_capture_end(
    box_gpu_t *gpu);

#endif

#endif
