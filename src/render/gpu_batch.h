/**
 * @file render/gpu_batch.h
 * @brief What the backend resolves once per packet for each batch of the packet.
 */

#ifndef BOX_RENDER_GPU_BATCH_H
#define BOX_RENDER_GPU_BATCH_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** The pipelines of a batch for one color format, found in the packet */
typedef struct box_gpu_batch_pipelines_t {
    WGPUTextureFormat format;       /**< Format of the color target of the forward pipelines */
    WGPURenderPipeline forward[2][2][2]; /**< Forward pipeline by Equal, mirrored and portal
                                     *   stencil test, NULL before the first request in the
                                     *   packet */
    WGPURenderPipeline prepass[2];  /**< Depth only prepass pipeline by portal stencil test,
                                     *   NULL before the first request in the packet */
} box_gpu_batch_pipelines_t;

/** A batch of the packet being rendered as the backend resolved it. The mesh, page and levels
 * are resolved once per packet after the instance pages were written; the hints and the
 * material group are kept by batch index across packets and checked before their use. */
typedef struct box_gpu_batch_t {
    box_gpu_mesh_t *mesh;           /**< Mesh of the batch, NULL when the backend has none */
    box_gpu_buffer_t *page;         /**< Transform stream of its instance page, NULL when the
                                     *   page is missing or not a storage buffer */
    uint32_t levels[BOX_LOD_LEVELS_MAX]; /**< Mesh handle of each level of detail, the level
                                     *   before for a level without a mesh */
    box_gpu_mesh_t *level_meshes[BOX_LOD_LEVELS_MAX]; /**< Mesh of each level */
    int32_t reduced;                /**< First level with another mesh than the batch, 0 for a
                                     *   batch without levels */
    bool data;                      /**< The mesh of a mesh shader batch has per vertex data */
    bool ready;                     /**< The backend has the mesh and the storage instance page,
                                     *   so the cull pass can draw it */
    box_gpu_batch_pipelines_t pipelines; /**< Its pipelines found in the packet */
    WGPUBindGroup material;         /**< Material group found by box_gpu_forward_group */
    uint64_t material_stamp;        /**< gpu->forward_stamp when it was found */
    uint32_t material_rendering;    /**< Target being rendered then, whose image no batch samples */
    box_gpu_blend_group_t *blend;   /**< Blend group the batch drew with last, checked against
                                     *   its key, NULL once any blend group is freed */
    box_gpu_layer_group_t *layers;  /**< Layers group the batch drew with last, the same */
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

/** Forget the blend groups (blend true) or the layers groups the batches drew with, after one
 * of them was freed.
 *
 * @param gpu The backend
 * @param blend Whether to forget the blend groups, else the layers groups
 */
void box_gpu_batches_forget(
    box_gpu_t *gpu,
    bool blend);

/** Get the levels of detail a batch draws with in a cull group of some levels.
 *
 * Only the opaque 3D batches every view draws have levels: a blended or per view draw keeps
 * the order of its slots, which the levels would not.
 *
 * @param r The record of the batch
 * @param levels Levels of the cull group
 * @return The levels, 0 when the group has none or no level of the batch has another mesh
 * than the batch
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
