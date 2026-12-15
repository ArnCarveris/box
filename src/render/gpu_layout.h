/**
 * @file render/gpu_layout.h
 * @brief Bind group layouts, pipeline layouts and the binds of the webgpu backend, which bind
 * every pipeline only the sampled textures its shader uses.
 *
 * A pipeline made with a box_gpu_layout_t gets a pipeline layout in which the reducible bind
 * group layouts only have the sampled textures its entry points use. Binding a group of a
 * reducible layout binds the subset of the group the pipeline of the encoder has.
 */

#ifndef BOX_RENDER_GPU_LAYOUT_H
#define BOX_RENDER_GPU_LAYOUT_H

#include "gpu_types.h"

#ifdef BOX_RENDER_WGPU

/** Most bind groups of a pipeline layout */
#define BOX_GPU_LAYOUT_GROUPS (4)

/** Most dynamic offsets of a bind group */
#define BOX_GPU_LAYOUT_OFFSETS (4)

/** The bind group layouts of pipelines whose pipeline layout follows from their shader, owned
 * by the backend (box_gpu_layout_get) */
struct box_gpu_layout_t {
    WGPUBindGroupLayout groups[BOX_GPU_LAYOUT_GROUPS]; /**< Layout of each group */
    int32_t count;                  /**< Groups */
};

/** Bindings of the bind groups an entry point of a shader uses */
typedef struct box_gpu_layout_use_t {
    uint64_t bindings[BOX_GPU_LAYOUT_GROUPS]; /**< Bit per binding of each group */
} box_gpu_layout_use_t;

/** The encoders the binds of the backend record into */
typedef enum box_gpu_bind_kind_t {
    BOX_GPU_BIND_RENDER,            /**< A render pass encoder */
    BOX_GPU_BIND_BUNDLE,            /**< A render bundle encoder */
    BOX_GPU_BIND_COMPUTE            /**< A compute pass encoder */
} box_gpu_bind_kind_t;

/** Create a bind group layout and remember its entries.
 *
 * @param gpu The backend
 * @param desc The layout
 * @return The layout
 */
WGPUBindGroupLayout box_gpu_bind_layout_create(
    box_gpu_t *gpu,
    const WGPUBindGroupLayoutDescriptor *desc);

/** Create a bind group layout whose groups pipelines with a box_gpu_layout_t bind only the
 * sampled textures their shader uses of.
 *
 * @param gpu The backend
 * @param desc The layout
 * @return The layout
 */
WGPUBindGroupLayout box_gpu_bind_layout_reducible(
    box_gpu_t *gpu,
    const WGPUBindGroupLayoutDescriptor *desc);

/** Create a pipeline layout, which asserts that no stage samples more than
 * BOX_GPU_SAMPLED_TEXTURES textures.
 *
 * @param gpu The backend
 * @param desc The layout
 * @return The layout
 */
WGPUPipelineLayout box_gpu_pipeline_layout_create(
    box_gpu_t *gpu,
    const WGPUPipelineLayoutDescriptor *desc);

/** Get the layouts of pipelines of bind group layouts, the same for the same bind group
 * layouts until the backend is released.
 *
 * @param gpu The backend
 * @param groups Layout of each group
 * @param count Groups
 * @return The layouts
 */
const box_gpu_layout_t* box_gpu_layout_get(
    box_gpu_t *gpu,
    const WGPUBindGroupLayout *groups,
    int32_t count);

/** Get the pipeline layout of a pipeline of layouts whose entry points use bindings, which has
 * only the used sampled textures of the reducible bind group layouts.
 *
 * @param gpu The backend
 * @param layout The layouts of the pipeline
 * @param use Bindings the entry points of the pipeline use, NULL when unknown
 * @return The pipeline layout, owned by the backend
 */
WGPUPipelineLayout box_gpu_layout_pipeline(
    box_gpu_t *gpu,
    const box_gpu_layout_t *layout,
    const box_gpu_layout_use_t *use);

/** Bind the subsets of groups of reducible layouts with a render or compute pipeline that was
 * created with a pipeline layout of box_gpu_layout_pipeline.
 *
 * @param gpu The backend
 * @param pipeline The pipeline
 * @param layout Its pipeline layout
 */
void box_gpu_layout_pipeline_add(
    box_gpu_t *gpu,
    const void *pipeline,
    WGPUPipelineLayout layout);

/** Forget a pipeline of box_gpu_layout_pipeline_add before it is released.
 *
 * @param gpu The backend
 * @param pipeline The pipeline
 */
void box_gpu_layout_pipeline_remove(
    box_gpu_t *gpu,
    const void *pipeline);

/** Remember the entries of a bind group of a reducible layout, so that it binds its subsets.
 *
 * @param gpu The backend
 * @param group The group
 * @param layout Its layout
 * @param entries Its entries
 * @param count Entries
 */
void box_gpu_layout_group_add(
    box_gpu_t *gpu,
    WGPUBindGroup group,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count);

/** Forget a bind group of box_gpu_layout_group_add and release its subsets, before the group is
 * released.
 *
 * @param gpu The backend
 * @param group The group
 */
void box_gpu_layout_group_remove(
    box_gpu_t *gpu,
    WGPUBindGroup group);

/** Create a bind group, which binds its subsets when its layout is reducible.
 *
 * @param gpu The backend
 * @param desc The group
 * @return The group, released with box_gpu_layout_group_release
 */
WGPUBindGroup box_gpu_layout_group_create(
    box_gpu_t *gpu,
    const WGPUBindGroupDescriptor *desc);

/** Release a bind group of box_gpu_layout_group_create and its subsets, and clear the handle.
 *
 * @param gpu The backend
 * @param group The group, NULL for none
 */
void box_gpu_layout_group_release(
    box_gpu_t *gpu,
    WGPUBindGroup *group);

/** Release the layouts, the subsets and what the backend remembers of them, after the
 * pipelines and the groups.
 *
 * @param gpu The backend
 */
void box_gpu_layout_fini(
    box_gpu_t *gpu);

/** Make the layouts of a backend the ones the binds of this thread look up, before it records
 * a packet on it, as backends of several worlds may render on one thread.
 *
 * @param gpu The backend
 */
void box_gpu_layout_use(
    box_gpu_t *gpu);

/** Forget the binds of an encoder that begins.
 *
 * @param encoder The encoder
 */
void box_gpu_bind_begin(
    const void *encoder);

/** Set the pipeline of an encoder, and bind the subsets its layout has of the groups bound.
 *
 * @param kind The kind of encoder
 * @param encoder The encoder
 * @param pipeline The pipeline
 */
void box_gpu_bind_pipeline(
    box_gpu_bind_kind_t kind,
    void *encoder,
    void *pipeline);

/** Bind a group to an encoder, or the subset of it the layout of the pipeline has.
 *
 * @param kind The kind of encoder
 * @param encoder The encoder
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets
 */
void box_gpu_bind_group(
    box_gpu_bind_kind_t kind,
    void *encoder,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    const uint32_t *offsets);

#endif

#endif
