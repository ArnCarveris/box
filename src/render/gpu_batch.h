/**
 * @file render/gpu_batch.h
 * @brief What the backend resolves once per packet for each batch of the packet.
 */

#ifndef BOX_RENDER_GPU_BATCH_H
#define BOX_RENDER_GPU_BATCH_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

#define BOX_GPU_LOD_PROJECTED (-1)

/** The pipelines of a batch for one color format, found in the packet */
typedef struct box_gpu_batch_pipelines_t {
    WGPUTextureFormat format;       /**< Format of the color target of the forward pipelines */
    WGPURenderPipeline forward[2][2][2]; /**< Forward pipeline by Equal, mirrored and portal
                                     *   stencil test, NULL before the first request in the
                                     *   packet */
    WGPURenderPipeline prepass[3];  /**< Depth only prepass pipeline by BOX_GPU_PREPASS_* test,
                                     *   NULL before the first request in the packet */
    WGPURenderPipeline pooled[2][2]; /**< Forward pipeline of pooled draws by Equal and portal
                                     *   stencil test, NULL before the first request in the
                                     *   packet */
    WGPURenderPipeline prepass_pooled[3]; /**< Prepass pipeline of pooled draws by
                                     *   BOX_GPU_PREPASS_* test, NULL before the first request in
                                     *   the packet */
} box_gpu_batch_pipelines_t;

/** A batch of the packet being rendered as the backend resolved it. The mesh, page and levels
 * are resolved once per packet after the instance pages were written, the binding on first use
 * after the resources of the packet were applied. */
typedef struct box_gpu_batch_t {
    box_gpu_mesh_t *geometry;   /**< Geometry used to draw the batch */
    box_gpu_mesh_t *mesh;           /**< Mesh of the batch, NULL when the backend has none */
    box_gpu_buffer_t *page;         /**< Transform stream of its instance page, NULL when the
                                     *   page is missing or not a storage buffer */
    uint32_t levels[BOX_LOD_LEVELS_MAX]; /**< Mesh handle of each level of detail, the level
                                     *   before for a level without a mesh */
    box_gpu_mesh_t *level_meshes[BOX_LOD_LEVELS_MAX]; /**< Mesh of each level */
    float lod_pixels;           /**< Projected size threshold for detail selection */
    int32_t reduced;                /**< First level with another mesh than the batch, 0 for a
                                     *   batch without levels */
    int32_t distinct;               /**< Levels up to the last with another mesh than the level
                                     *   before, 0 for a batch without levels */
    bool data;                      /**< The mesh of a mesh shader batch has per vertex data */
    bool ready;                     /**< The backend has the mesh and the storage instance page,
                                     *   so the cull pass can draw it */
    box_gpu_batch_pipelines_t pipelines; /**< Its pipelines found in the packet */
    box_gpu_binding_t *binding;     /**< Its binding (box_render_batch_t.binding), NULL until
                                     *   box_gpu_batch_binding first finds it in the packet */
    bool classified;                /**< A read back of the cull told whether a view with a
                                     *   history drew the batch at its index */
    int64_t seen;                   /**< Cull pass (box_gpu_cull_t.stamp) of the last read back
                                     *   that saw it drawn */
    int64_t read;                   /**< Frame of the newest read back that classified it */
    bool kept;                      /**< The newest read back saw it drawn */
    int64_t woke;                   /**< Cull pass its draws last stopped being dormant */
    int64_t slept;                  /**< Cull pass its draws last turned dormant, 0 for never */
    const void *resolved[4];        /**< Draw resolves (box_gpu_draw_resolve_t) that found its
                                     *   pipeline, which a draw run may skip for it from then on
                                     *   while its pool draws it */
} box_gpu_batch_t;

/** The resolved batches of the packet being rendered */
typedef struct box_gpu_batches_t {
    ecs_vec_t records;              /**< box_gpu_batch_t by batch index, kept across packets */
    ecs_vec_t pages;                /**< box_gpu_batch_page_t, the distinct storage instance
                                     *   pages of the 3D meshes every view draws, by scene */
    const box_render_batch_t *first; /**< First batch of the packet, NULL outside a packet */
    int32_t count;                  /**< Batches of the packet */
    bool resolved;                  /**< The meshes and pages of the packet are resolved */
    int64_t mark;                   /**< Resolves done, marks the pages listed by the last */
} box_gpu_batches_t;

/** A storage instance page that 3D meshes of a scene every view draws read */
typedef struct box_gpu_batch_page_t {
    ecs_entity_t scene;             /**< Scene of the batches */
    uint32_t handle;                /**< Handle of the transform stream of the page */
    uint32_t words;                 /**< Instances of the page */
} box_gpu_batch_page_t;

/** Bind the records to the batches of a packet at its start, before anything of the packet asks
 * for a material group, and forget the pipelines found in the packet before.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_batches_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Resolve the mesh, levels of detail and instance page of every batch of the packet, once the
 * resources, uploads, scatters and composes of the packet are done.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_batches_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Unbind the records from the packet at its end.
 *
 * @param gpu The backend
 */
void box_gpu_batches_end(
    box_gpu_t *gpu);

/** Get the record of a batch of the packet being rendered.
 *
 * @param gpu The backend
 * @param b The batch
 * @return The record, NULL for a batch outside the packet, such as one made on the stack
 */
box_gpu_batch_t* box_gpu_batch_get(
    const box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Get the record of a batch of the packet being rendered once its mesh and page are resolved.
 *
 * @param gpu The backend
 * @param b The batch
 * @return The record, NULL before box_gpu_batches_resolve or for a batch outside the packet
 */
box_gpu_batch_t* box_gpu_batch_resolved(
    const box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Get the record of a batch by its index in the packet being rendered, once resolved.
 *
 * @param gpu The backend
 * @param index Index of the batch
 * @return The record
 */
box_gpu_batch_t* box_gpu_batch_at(
    box_gpu_t *gpu,
    int32_t index);

/** Get the binding of a batch, found once per packet for a batch of the packet being rendered.
 * Only valid after the resources of the packet were applied.
 *
 * @param gpu The backend
 * @param b The batch
 * @return The binding, that of the batches that bind no textures for binding 0
 */
box_gpu_binding_t* box_gpu_batch_binding(
    box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Get the levels of detail a batch draws with in a cull group of some levels.
 *
 * Only the opaque 3D batches every view draws have levels: a blended or per view draw keeps
 * the order of its slots, which the levels would not.
 *
 * @param r The record of the batch
 * @param levels Levels of the cull group
 * @return The levels, up to the last with its own mesh, 0 when the group has none or no level
 * of the batch has another mesh than the batch
 */
int32_t box_gpu_batch_levels(
    const box_gpu_batch_t *r,
    int32_t levels);

/** Release the records.
 *
 * @param gpu The backend
 */
void box_gpu_batches_fini(
    box_gpu_t *gpu);

#endif

#endif
