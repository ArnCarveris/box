/**
 * @file render/gpu_history.h
 * @brief Per view history images of the temporal passes of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_HISTORY_H
#define BOX_RENDER_GPU_HISTORY_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Consumer kind of the history of the first mip of a Bloom, keyed by its effect entity */
#define BOX_GPU_HISTORY_BLOOM (1)

/** Consumer kind of the injected froxel grid of the fog volumes of a view, one per view */
#define BOX_GPU_HISTORY_FOG_VOLUMES (2)

/** Packets a history pair is kept without being used before it is released */
#define BOX_GPU_HISTORY_IDLE (4)

/** What a temporal pass asks the history textures for: the key of a pair and its shape */
typedef struct box_gpu_history_desc_t {
    uint32_t target;                /**< Handle of the target */
    ecs_entity_t view;              /**< View entity */
    uint32_t consumer;              /**< Kind of consumer, BOX_GPU_HISTORY_* */
    ecs_entity_t entity;            /**< Entity of the consumer, 0 for one per view */
    WGPUTextureDimension dimension; /**< 2D or 3D */
    uint32_t width;                 /**< Width in texels */
    uint32_t height;                /**< Height in texels */
    uint32_t depth;                 /**< Depth of a 3D texture, 1 for 2D */
    WGPUTextureFormat format;       /**< Format */
    WGPUTextureUsage usage;         /**< Usage, 0 for TextureBinding with RenderAttachment in 2D
                                     *   and with StorageBinding in 3D */
} box_gpu_history_desc_t;

/** The textures of a history pair in a frame */
typedef struct box_gpu_history_t {
    WGPUTexture read_texture;       /**< Texture the last frame wrote */
    WGPUTextureView read;           /**< Its view, which the pass reads */
    WGPUTexture write_texture;      /**< Texture this frame writes */
    WGPUTextureView write;          /**< Its view, which the pass writes */
    bool valid;                     /**< read holds the previous frame of the view, of the same
                                     *   size and format, and the history of the view is valid */
} box_gpu_history_t;

/** A ping-pong pair of history textures of a temporal pass */
typedef struct box_gpu_history_pair_t {
    box_gpu_history_desc_t desc;    /**< Key and shape, with the usage resolved */
    WGPUTexture textures[2];        /**< The two textures */
    WGPUTextureView views[2];       /**< Their views */
    int64_t written[2];             /**< Packet frame whose image each texture holds, -1 none */
    int32_t write;                  /**< Texture the current frame writes */
    bool valid;                     /**< The read texture held the previous frame of the view */
    int64_t frame;                  /**< Packet frame the pair was last used in */
} box_gpu_history_pair_t;

/** The histories of the views of the targets and the history textures of the temporal passes */
typedef struct box_gpu_histories_t {
    ecs_vec_t views;                /**< box_render_history_t of the views of the targets */
    ecs_vec_t pairs;                /**< box_gpu_history_pair_t*, the history textures of the
                                     *   temporal passes */
} box_gpu_histories_t;

/** Create the lists of the view histories and the history textures.
 *
 * @param gpu The backend
 */
void box_gpu_history_init(
    box_gpu_t *gpu);

/** Release the history textures and forget the view histories, on fini and device loss.
 *
 * @param gpu The backend
 */
void box_gpu_history_fini(
    box_gpu_t *gpu);

/** Advance the history of a view in a target and write its temporal members of the View
 * uniforms: prev_view_proj and temporal.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @param proj Projection the view renders the target with
 * @param u The uniforms of the view, with view_proj
 */
void box_gpu_history_uniforms(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const mat4 proj,
    box_gpu_view_uniforms_t *u);

/** Get the ping-pong pair of a temporal pass for a frame, created on first use and created again
 * when its shape changes. The first use in a packet swaps the read and write textures; later
 * uses in the same packet get the same ones.
 *
 * The pass writes the whole write texture, or calls box_gpu_history_discard when it does not.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param desc The key and shape of the pair
 * @param out Receives the textures
 * @return Whether the pair exists, false for an empty size
 */
bool box_gpu_history_acquire(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_gpu_history_desc_t *desc,
    box_gpu_history_t *out);

/** Mark the write texture of a pair as not holding the frame, when its pass did not run, so
 * the next frame does not read it as valid.
 *
 * @param gpu The backend
 * @param desc The key of the pair
 */
void box_gpu_history_discard(
    box_gpu_t *gpu,
    const box_gpu_history_desc_t *desc);

/** Release the history pairs no pass used for BOX_GPU_HISTORY_IDLE packets and forget the
 * histories of the views that did not render in a packet.
 *
 * @param gpu The backend
 * @param packet The packet that rendered
 */
void box_gpu_history_sweep(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

#endif

#endif
