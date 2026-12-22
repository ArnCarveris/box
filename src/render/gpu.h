/**
 * @file render/gpu.h
 * @brief State of the webgpu backend shared by its device, target and capture sources.
 *
 * Everything declared here is only used on the thread that renders the packets.
 */

#ifndef BOX_RENDER_GPU_H
#define BOX_RENDER_GPU_H

#define BOX_GPU_PROFILE_SLOTS (8)

#include "gpu_types.h"
#include "gpu_api.h"
#include "packet_probe.h"

#ifdef BOX_RENDER_WGPU

/** Release a webgpu object when it exists and clear the handle.
 *
 * @param obj The object
 * @param release The release function of its type
 */
#define BOX_GPU_RELEASE(obj, release) \
    do { \
        if (obj) { \
            release(obj); \
            (obj) = NULL; \
        } \
    } while (0)

/** Release a texture and its view when they exist.
 *
 * @param texture The texture
 * @param view The view
 */
void box_gpu_texture_release(
    WGPUTexture *texture,
    WGPUTextureView *view);

/** Get a bind group kept in a slot, made again when the layout or one of the entries differs
 * from the ones the slot holds. The slot references the layout and the bound objects.
 *
 * @param gpu The backend
 * @param slot The slot
 * @param layout Layout of the group
 * @param entries Entries of the group
 * @param count Entries
 * @return The group, owned by the slot
 */
WGPUBindGroup box_gpu_group_get(
    box_gpu_t *gpu,
    box_gpu_group_t *slot,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count);

/** Release the group of a slot and the references it holds.
 *
 * @param slot The slot
 */
void box_gpu_group_release(
    box_gpu_group_t *slot);

/** Find a bind group in a cache by its layout and entries, created when the cache has none, and
 * mark it as used by a packet.
 *
 * @param gpu The backend
 * @param cache The cache, of box_gpu_cached_group_t
 * @param frame Frame of the packet
 * @param layout Layout of the group
 * @param entries Entries of the group
 * @param count Entries
 * @return The group, owned by the cache
 */
WGPUBindGroup box_gpu_group_find(
    box_gpu_t *gpu,
    ecs_vec_t *cache,
    int64_t frame,
    WGPUBindGroupLayout layout,
    const WGPUBindGroupEntry *entries,
    int32_t count);

/** Release the groups of a cache that no packet used since a frame.
 *
 * @param cache The cache, of box_gpu_cached_group_t
 * @param oldest Frame of the oldest packet whose groups are kept
 */
void box_gpu_groups_sweep(
    ecs_vec_t *cache,
    int64_t oldest);

/** Release the groups of a cache and free it.
 *
 * @param cache The cache, of box_gpu_cached_group_t
 */
void box_gpu_groups_fini(
    ecs_vec_t *cache);

/** Get the state of a view a target renders, created on first use, and mark it as used in the
 * current cull pass.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @return The state, owned by the target
 */
box_gpu_view_state_t* box_gpu_view_state(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

/** Free the states of the views of a target and its effect images, or only the states not used
 * for idle cull passes and the parts of the others and the effect images that went unused for
 * the idle time of their kind.
 *
 * @param gpu The backend
 * @param t The target
 * @param idle Cull passes a state may go unused, -1 to free all
 */
void box_gpu_view_states_purge(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    int64_t idle);

/** Frees a value a backend structure owns.
 *
 * @param ptr The value
 */
typedef void (*box_gpu_free_t)(
    void *ptr);

/** Free and remove the values of a map of pointers that a packet did not mark as used.
 *
 * @param map The map, of pointers to values with an int64_t frame member
 * @param frame Frame of the packet: values marked with another frame are removed
 * @param frame_offset Offset of the frame member in a value
 * @param free_value Frees a removed value
 */
void box_gpu_map_sweep(
    ecs_map_t *map,
    int64_t frame,
    size_t frame_offset,
    box_gpu_free_t free_value);

/** Queue the outcome of a shader compilation for the main thread.
 *
 * @param gpu The backend
 * @param handle Handle of the shader
 * @param revision Revision of the compiled code
 * @param message Error text, NULL when the module compiled
 * @param label Label of the shader, used to prefix the message
 */
void box_gpu_shader_report(
    box_gpu_t *gpu,
    uint32_t handle,
    int32_t revision,
    const char *message,
    const char *label);

/** Get the command encoder the stages of a packet share, created on first use after a submit.
 *
 * Every submit on the queue of the thread submits it first (box_gpu_queue_submit), so the commands
 * of a stage with an encoder of its own still run after the ones recorded here before it.
 *
 * Queue writes made before that submit apply before all its commands: record here only passes that
 * read no buffer or texture a later stage writes through the queue. A buffer a stage maps must not
 * be used here unless the stage submits (box_gpu_frame_submit) before it maps.
 *
 * @param gpu The backend
 * @return The encoder, owned by the backend
 */
WGPUCommandEncoder box_gpu_frame_encoder(
    box_gpu_t *gpu);

/** Finish an encoder, submit it and release it.
 *
 * @param gpu The backend
 * @param encoder The encoder
 */
void box_gpu_submit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder);

/** Describe a uniform buffer binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that read it
 * @param min_size Smallest size of the bound range in bytes, 0 for any
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_uniform(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size);

/** Describe a uniform buffer binding with a dynamic offset of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that read it
 * @param min_size Smallest size of the bound range in bytes, 0 for any
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_dynamic(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size);

/** Describe a read only storage buffer binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that read it
 * @param min_size Smallest size of the bound range in bytes, 0 for any
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_readonly(
    uint32_t binding,
    WGPUShaderStage visibility,
    uint64_t min_size);

/** Describe a read write storage buffer binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that access it
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_storage(
    uint32_t binding,
    WGPUShaderStage visibility);

/** Describe a sampled texture binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that sample it
 * @param type Sample type of the texture
 * @param dimension Dimension of the view
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_texture(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUTextureSampleType type,
    WGPUTextureViewDimension dimension);

/** Describe a storage texture binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that access it
 * @param access Access of the stages
 * @param format Format of the view
 * @param dimension Dimension of the view
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_storage_texture(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUStorageTextureAccess access,
    WGPUTextureFormat format,
    WGPUTextureViewDimension dimension);

/** Describe a sampler binding of a bind group layout.
 *
 * @param binding The binding
 * @param visibility Stages that sample with it
 * @param type Kind of the sampler
 * @return The entry
 */
WGPUBindGroupLayoutEntry box_gpu_entry_sampler(
    uint32_t binding,
    WGPUShaderStage visibility,
    WGPUSamplerBindingType type);

/** Create a pipeline layout of one bind group layout.
 *
 * @param gpu The backend
 * @param layout The bind group layout
 * @return The pipeline layout
 */
WGPUPipelineLayout box_gpu_pipeline_layout1(
    box_gpu_t *gpu,
    WGPUBindGroupLayout layout);

/** Submit the commands recorded into the shared encoder of the packet, if any.
 *
 * @param gpu The backend
 */
void box_gpu_frame_submit(
    box_gpu_t *gpu);

/** Release the shared encoder of the packet without submitting it, for a device that is
 * released. */
void box_gpu_frame_drop(void);

/** Poll the device without waiting, so the maps that completed call back, once per packet: the
 * stages of a packet that wait for a map share the poll of the first one that asks.
 *
 * @param gpu The backend
 */
void box_gpu_poll(
    box_gpu_t *gpu);

/** Make a buffer hold a number of bytes: created again, with CopyDst added to its usage, at the
 * smallest power of two times a minimum that holds them when it is missing or smaller.
 *
 * @param gpu The backend
 * @param buffer The buffer, released when it is created again
 * @param size The bytes it holds, updated
 * @param needed The bytes it must hold
 * @param usage Its usage
 * @param min Bytes of the first buffer
 * @return Whether it was created again, which drops its content and its bind groups
 */
bool box_gpu_buffer_reserve(
    box_gpu_t *gpu,
    WGPUBuffer *buffer,
    uint64_t *size,
    uint64_t needed,
    WGPUBufferUsage usage,
    uint64_t min);

/** Take the next bytes of a ring for a draw, at an offset aligned to BOX_GPU_RING_ALIGN. A
 * ring that runs out is created again at least twice as large as what the packet took so far,
 * from offset 0, so the next packet fits.
 *
 * @param gpu The backend
 * @param ring The ring
 * @param need Bytes of the draw
 * @param usage Usage of the buffer besides CopyDst, Uniform or Storage, the same every call
 * @param min Bytes of the first buffer
 * @return Byte offset of the draw in ring->buffer
 */
uint64_t box_gpu_ring_reserve(
    box_gpu_t *gpu,
    box_gpu_ring_t *ring,
    uint64_t need,
    WGPUBufferUsage usage,
    uint64_t min);

/** Release the buffer of a ring.
 *
 * @param ring The ring
 */
void box_gpu_ring_fini(
    box_gpu_ring_t *ring);

/** Write bytes to a range of a buffer that only the backend writes, unless they are the bytes
 * it wrote there last. Of a range at the offset written last only the blocks that changed are
 * written.
 *
 * @param gpu The backend
 * @param w The bytes written last, updated
 * @param fresh Whether the buffer was created since, or a pass wrote the range: write always
 * @param buffer The buffer
 * @param offset Byte offset of the range
 * @param data The bytes
 * @param size Bytes of data
 * @return Whether the bytes were written
 */
bool box_gpu_write_changed(
    box_gpu_t *gpu,
    box_gpu_written_t *w,
    bool fresh,
    WGPUBuffer buffer,
    uint64_t offset,
    const void *data,
    size_t size);

/** Count the bytes of the blocks box_gpu_write_changed would write for bytes at the offset
 * written last.
 *
 * @param w The bytes written last
 * @param data The bytes
 * @param size Bytes of data
 * @return Bytes of the blocks that differ, size when nothing was written
 */
size_t box_gpu_written_changes(
    const box_gpu_written_t *w,
    const void *data,
    size_t size);

/** Forget the bytes last written to a range of a buffer and free them.
 *
 * @param w The bytes written last
 */
void box_gpu_written_free(
    box_gpu_written_t *w);

/** Make the buffer of a readback that is not in flight hold at least a number of bytes.
 *
 * @param gpu The backend
 * @param r The readback
 * @param size Bytes it must hold
 */
void box_gpu_readback_reserve(
    box_gpu_t *gpu,
    box_gpu_readback_t *r,
    uint64_t size);

/** Mark a readback copied once the copy into it is recorded; box_gpu_readback_poll maps it.
 *
 * @param r The readback
 * @param used Bytes copied into it from its start
 * @param frame Frame of the packet
 */
void box_gpu_readback_copied(
    box_gpu_readback_t *r,
    uint64_t used,
    int64_t frame);

/** Advance a readback: map a copied one, poll the device while it maps and free a failed one.
 * A map the backend cancels leaves it mapping.
 *
 * @param gpu The backend
 * @param r The readback, which must outlive its map
 * @return Its mapped bytes once mapped, until box_gpu_readback_free; NULL before
 */
const void* box_gpu_readback_poll(
    box_gpu_t *gpu,
    box_gpu_readback_t *r);

/** Unmap a mapped readback and make it free for the next copy.
 *
 * @param r The readback
 */
void box_gpu_readback_free(
    box_gpu_readback_t *r);

/** Unmap a readback and release its buffer.
 *
 * @param r The readback
 */
void box_gpu_readback_fini(
    box_gpu_readback_t *r);

/** Get the nanoseconds of one tick of the timestamps.
 *
 * @param gpu The backend
 * @return The period, 1 in the browser, which resolves timestamps in nanoseconds
 */
double box_gpu_timestamp_period(
    box_gpu_t *gpu);

/** Request a render pipeline for background creation and retain its cache entry until
 * box_gpu_pipeline_release. The cache owns the pipeline. Read it with box_gpu_pipeline_render.
 * Statistics include pending and completed requests.
 *
 * The first request of a descriptor starts the creation; the outcome is delivered at the start of
 * a packet. A headless or capturing packet creates it at once unless
 * box_render_gpu_options_t.compile_delivery holds.
 *
 * @param gpu The backend
 * @param desc The pipeline
 * @param groups The layouts its pipeline layout follows from, NULL for the layout of desc
 * @return The held entry
 */
box_gpu_pipeline_t* box_gpu_render_pipeline_hold(
    box_gpu_t *gpu,
    const WGPURenderPipelineDescriptor *desc,
    const box_gpu_layout_t *groups);

/** Request a compute pipeline and hold its entry like box_gpu_render_pipeline_hold.
 *
 * @param gpu The backend
 * @param desc The pipeline
 * @param groups The layouts its pipeline layout follows from, NULL for the layout of desc
 * @return The held entry
 */
box_gpu_pipeline_t* box_gpu_compute_pipeline_hold(
    box_gpu_t *gpu,
    const WGPUComputePipelineDescriptor *desc,
    const box_gpu_layout_t *groups);

/** End a hold of an entry of the cache, which the sweep removes BOX_GPU_PIPELINE_KEEP packets
 * after its last hold or request ends. Every hold ends before the cache is released.
 *
 * @param p The held entry, NULL for none
 */
void box_gpu_pipeline_release(
    box_gpu_pipeline_t *p);

/** Release held entries of the cache, the ones that are not NULL.
 *
 * @param p The held entries, set to NULL
 * @param count Entries
 */
void box_gpu_pipelines_release(
    box_gpu_pipeline_t **p,
    int32_t count);

/** Get the render pipeline of a held entry, owned by the cache.
 *
 * @param p The held entry, NULL for none
 * @return The pipeline, NULL while it is created, when it failed or without an entry
 */
WGPURenderPipeline box_gpu_pipeline_render(
    const box_gpu_pipeline_t *p);

/** Get the compute pipeline of a held entry, owned by the cache.
 *
 * @param p The held entry, NULL for none
 * @return The pipeline, NULL while it is created, when it failed or without an entry
 */
WGPUComputePipeline box_gpu_pipeline_compute(
    const box_gpu_pipeline_t *p);

/** Replace held entries once the outcome of every entry that replaces them was delivered: when
 * each of them was created the current ones are released and replaced, else the next ones are
 * released, so the current ones stay when one of them failed.
 *
 * @param current The held entries, released and replaced when every next one was created
 * @param next The held entries that replace them, set to NULL once every one was delivered
 * @param count Entries
 * @return Whether they were replaced
 */
bool box_gpu_pipelines_swap(
    box_gpu_pipeline_t **const *current,
    box_gpu_pipeline_t **next,
    int32_t count);

/** Get the pipelines being created: requested, and their outcome not delivered yet.
 *
 * @param gpu The backend
 * @return The pipelines
 */
int32_t box_gpu_pipelines_building(
    const box_gpu_t *gpu);

/** Get the pipelines in the cache: built, building or failed, until a sweep drops them.
 *
 * @param gpu The backend
 * @return The pipelines
 */
int32_t box_gpu_pipelines_cached(
    const box_gpu_t *gpu);

/** Premultiplied alpha over the color target */
extern const WGPUBlendState box_gpu_blend_over;

/** Add to the color of the target and keep its alpha */
extern const WGPUBlendState box_gpu_blend_add;

/** Add to the color of the target times the alpha of the output and keep its alpha: in scatter
 * over transmittance */
extern const WGPUBlendState box_gpu_blend_scatter;

/** Make a render pipeline match the module of its shader: when the shader was recompiled,
 * request the pipeline of the new module and replace the previous one once it exists.
 *
 * @param gpu The backend
 * @param stage The pipeline
 * @param desc The pipeline to make
 * @return The pipeline, NULL while the shader has no module or the first one is created
 */
WGPURenderPipeline box_gpu_render_stage(
    box_gpu_t *gpu,
    box_gpu_render_stage_t *stage,
    const box_gpu_pass_desc_t *desc);

/** Release the entries a render stage holds.
 *
 * @param stage The pipeline
 */
void box_gpu_render_stage_release(
    box_gpu_render_stage_t *stage);

/** Get the render pipeline of a variant and the color format of a pipeline set, made like
 * box_gpu_render_stage.
 *
 * @param gpu The backend
 * @param set The set
 * @param variant The variant, which picks the pipeline with the format of desc
 * @param desc The pipeline to make
 * @return The pipeline, NULL while the shader has no module or the first one is created
 */
WGPURenderPipeline box_gpu_pipeline_set_get(
    box_gpu_t *gpu,
    box_gpu_pipeline_set_t *set,
    uint32_t variant,
    const box_gpu_pass_desc_t *desc);

/** Release the entries the stages of a set hold, which can be used again after.
 *
 * @param set The set
 */
void box_gpu_pipeline_set_fini(
    box_gpu_pipeline_set_t *set);

/** Make the compute pipelines of a set match the module of its shader: when the shader was
 * recompiled, hold the pipelines of the new module and replace the set once every one of them
 * exists, so the set keeps its previous pipelines until then and when one of them failed.
 *
 * @param gpu The backend
 * @param set The set
 * @param shader Handle of the shader
 * @param entries The pipeline layout and entry point of each pipeline
 * @param count Pipelines, at most BOX_GPU_COMPUTE_SET_MAX
 * @return Whether the shader has a module and every pipeline of the set exists
 */
bool box_gpu_compute_set_update(
    box_gpu_t *gpu,
    box_gpu_compute_set_t *set,
    uint32_t shader,
    const box_gpu_compute_entry_t *entries,
    int32_t count);

/** Release the entries a set holds.
 *
 * @param set The set
 */
void box_gpu_compute_set_release(
    box_gpu_compute_set_t *set);

/** Get a compute pipeline of a set.
 *
 * @param set The set
 * @param index The pipeline, an index of the entries of box_gpu_compute_set_update
 * @return The pipeline, NULL until the first ones exist
 */
WGPUComputePipeline box_gpu_compute_set_pipeline(
    const box_gpu_compute_set_t *set,
    int32_t index);

/** Deliver the pipelines whose creation finished at the start of a packet, unless
 * box_render_gpu_options_t.compile_delivery holds them. A packet that waits for its pipelines
 * (headless or with a capture) first waits for the creations in progress.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_pipelines_deliver(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Stop the workers and release every pipeline; the browser frees the ones it still creates
 * when their outcome arrives.
 *
 * @param gpu The backend
 */
void box_gpu_pipelines_fini(
    box_gpu_t *gpu);

/** Hand the device errors reported on this thread to a capture until box_gpu_error_capture_end,
 * instead of the uncaptured error handler counting them.
 *
 * @param capture The capture, zeroed by the caller, which frees its message
 */
void box_gpu_error_capture_begin(
    box_gpu_error_capture_t *capture);

/** Stop handing the device errors reported on this thread to a capture. */
void box_gpu_error_capture_end(void);

/** Take a device error reported on this thread for its capture.
 *
 * @param message Error text
 * @return Whether a capture runs on this thread and took the error
 */
bool box_gpu_error_capture_take(
    WGPUStringView message);

/** Add the pending counters to the counters the main thread reads and copy the gauges to it,
 * under the lock once.
 *
 * @param gpu The backend
 */
void box_gpu_stats_publish(
    box_gpu_t *gpu);

/** Create, reconfigure or release a target.
 *
 * @param gpu The backend
 * @param op What happens to the target
 * @param handle Handle of the target
 * @param desc Size and kind of the target, NULL for a release
 */
void box_gpu_target_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_target_desc_t *desc);

/** Create the startup progress pass: its shader, built into the backend, compiles before any
 * other, so the progress of the startup draws from the first frame.
 *
 * @param gpu The backend
 */
void box_gpu_progress_init(
    box_gpu_t *gpu);

/** Draw the tasks of the startup progress of a packet in the middle of an image, when the
 * packet shows it. The pipeline of the format of the image is created on its first draw,
 * without waiting for the pipelines that are created in the background.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param desc Size of the target in pixels and points
 * @param format Format of the image
 * @param encoder The encoder of the frame
 * @param view The image
 */
void box_gpu_progress_draw(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_target_desc_t *desc,
    WGPUTextureFormat format,
    WGPUCommandEncoder encoder,
    WGPUTextureView view);

/** Release the startup progress pass.
 *
 * @param gpu The backend
 */
void box_gpu_progress_fini(
    box_gpu_t *gpu);

/** Clear a target, scale its scene to the presented image, capture it and present it.
 *
 * A window presents each frame once, FIFO with vsync; flecs paces a cap with its target fps.
 * Presenting a frame again holds two of the 3 drawables wgpu gives a CAMetalLayer (latency 2 + 1,
 * clamped to 1..2), and nextDrawable then waits on the compositor without a timeout.
 *
 * @param gpu The backend
 * @param packet The packet the target belongs to
 * @param frame The target of the packet
 */
void box_gpu_target_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_target_t *frame);

/** Release every target.
 *
 * @param gpu The backend
 */
void box_gpu_target_fini(
    box_gpu_t *gpu);

/** Create the view of a BOX_GPU_DEPTH_FORMAT texture that shaders sample: its depth aspect
 * only, which a depth and stencil format needs to be bound as a texture.
 *
 * @param texture The depth texture
 * @return The view
 */
WGPUTextureView box_gpu_depth_sample_view(
    WGPUTexture texture);

/** Compile, recompile or release a shader module.
 *
 * A module that fails to compile is reported and leaves the previous module in place. The clip
 * distances variant of the shadow shader is not compiled by a device without the feature.
 *
 * @param gpu The backend
 * @param op What happens to the module
 * @param handle Handle of the shader
 * @param desc Description followed by the code and the label, NULL for a release
 */
void box_gpu_shader_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_shader_desc_t *desc);

/** Rename the entry points of WGSL code with the shader salt of the backend, see
 * box_render_gpu_backend.
 *
 * @param gpu The backend
 * @param code The code
 * @return The renamed code, owned by the caller, NULL when the backend uses the shader caches
 */
char* box_gpu_shader_salt_code(
    const box_gpu_t *gpu,
    const char *code);

/** Get the module of a shader.
 *
 * @param gpu The backend
 * @param handle Handle of the shader
 * @return The module, NULL when the shader has none
 */
WGPUShaderModule box_gpu_shader_get(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the label of a shader module.
 *
 * @param gpu The backend
 * @param module The module
 * @return The label, NULL when the module is not the module of a shader
 */
const char* box_gpu_shader_label(
    box_gpu_t *gpu,
    WGPUShaderModule module);

/** Add the bindings an entry point of a shader module uses, the globals that it and the
 * functions it calls name.
 *
 * @param gpu The backend
 * @param module The module
 * @param entry The entry point
 * @param use Receives the bindings
 * @return Whether the module is the module of a shader that has the entry point
 */
bool box_gpu_shader_use(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    WGPUStringView entry,
    box_gpu_layout_use_t *use);

/** Report the error of a pipeline that failed to create as the outcome of the shader whose
 * installed module it was created from, so its ShaderStatus shows the error. A pipeline of a
 * module that is no longer installed is not reported.
 *
 * @param gpu The backend
 * @param module The module of the first stage of the pipeline
 * @param message Error text
 */
void box_gpu_shader_pipeline_failed(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    const char *message);

/** Finish the compiles whose outcome box_render_gpu_options_t.compile_delivery held.
 *
 * @param gpu The backend
 */
void box_gpu_shader_deliver(
    box_gpu_t *gpu);

/** Release every shader module.
 *
 * @param gpu The backend
 */
void box_gpu_shader_fini(
    box_gpu_t *gpu);

/** Get the blit pipeline of a color format, creating it on first use.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @return The pipeline, NULL without a blit shader or when too many formats are in use
 */
WGPURenderPipeline box_gpu_blit_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format);

/** Get the pipeline of a color format that writes the red of the image it samples into the
 * alpha of its target and keeps the color of the target, creating it on first use.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @return The pipeline, NULL without a blit shader or when too many formats are in use
 */
WGPURenderPipeline box_gpu_blit_alpha_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format);

/** Bytes of the SH of one probe */
#define BOX_GPU_PROBE_SIZE (BOX_RENDER_SH_COEFFICIENTS * 4 * sizeof(float))

/** Bytes of the ZH3 of one probe of a light probe volume */
#define BOX_GPU_VOLUME_PROBE_SIZE (BOX_RENDER_ZH3_VECTORS * 4 * sizeof(float))

/** Texels of the octahedral visibility map of a probe, VISIBILITY_SIZE squared in mesh.wgsl */
#define BOX_GPU_VISIBILITY_TEXELS (64)

/** Bytes of the visibility map of one probe, a word per texel */
#define BOX_GPU_VISIBILITY_SIZE (BOX_GPU_VISIBILITY_TEXELS * sizeof(uint32_t))

/** Texel of a visibility map that sees no surface: halves 2 and 4, the largest distance in
 * spacings of bake_sh.wgsl and its square, so every point is visible before a capture */
#define BOX_GPU_VISIBILITY_OPEN (0x44004000u)

/** Get the timestamp writes of a pass to measure with the GPU profile (gpu_profile.c), on
 * when the BOX_GPU_PROFILE environment variable is set or box_render_gpu_options_t.timing is on,
 * and for a pass that adds to a stat (box_gpu_profile_sum) while .stats_detail is on.
 *
 * @param gpu The backend
 * @param label Label of the pass, a string that outlives the backend
 * @param out Receives the writes
 * @return out, NULL when the profile is off or its queries are taken
 */
const WGPUPassTimestampWrites* box_gpu_profile_writes(
    box_gpu_t *gpu,
    const char *label,
    WGPUPassTimestampWrites *out);

/** Measure a pass that writes timestamps of its own with the GPU profile: the profile resolves
 * them with its own a packet after the frame, so the queries are not written again before the
 * second packet after it.
 *
 * @param gpu The backend
 * @param label Label of the pass, a string that outlives the backend
 * @param writes The timestamps of the pass
 */
void box_gpu_profile_borrow(
    box_gpu_t *gpu,
    const char *label,
    const WGPUPassTimestampWrites *writes);

/** Add the GPU time of the next pass the profile measures to a stat of the backend, once the
 * profile reads its timestamps back. Nothing is added when the profile does not measure the pass.
 *
 * @param gpu The backend
 * @param ns Nanoseconds the pass adds to, a member of gpu->pending
 * @param timed Passes ns holds, a member of gpu->pending
 */
void box_gpu_profile_sum(
    box_gpu_t *gpu,
    int64_t *ns,
    int64_t *timed);

/** Check whether detailed stats (box_render_gpu_options_t.stats_detail), timing or BOX_GPU_PROFILE
 * enable per-pass measurements. Each timed pass runs separately. Otherwise compute work shares a
 * pass (box_gpu_compute_pass_begin).
 *
 * @param gpu The backend
 * @return Whether the passes are timed
 */
bool box_gpu_profile_timed(
    box_gpu_t *gpu);

/** Begin a compute pass, timed when it has timestamp writes, and measured by the GPU profile
 * under a label: with the timestamps of the writes, or with its own without writes.
 *
 * Debug builds assert that the query set of the writes is set and that both indices are below
 * its count, so WGPU_QUERY_SET_INDEX_UNDEFINED fails natively too: emdawnwebgpu passes it on as
 * an out of range index, which makes the pass and its command buffer invalid in the browser.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param writes Timestamps the pass writes, NULL when the pass is not timed
 * @param label Label of the pass, a string that outlives the backend
 * @return The compute pass
 */
WGPUComputePassEncoder box_gpu_compute_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const WGPUPassTimestampWrites *writes,
    const char *label);

/** Color attachments of a render pass at most */
#define BOX_GPU_COLOR_ATTACHMENTS (8)

/** Make the first render pass that attaches the image of the target being rendered
 * (gpu->clear_view) clear it to the clear color of the target where it would load it.
 *
 * @param gpu The backend
 * @param desc The pass, whose attachments point to colors when it changes them
 * @param colors Room for BOX_GPU_COLOR_ATTACHMENTS attachments
 */
void box_gpu_target_clear_load(
    box_gpu_t *gpu,
    WGPURenderPassDescriptor *desc,
    WGPURenderPassColorAttachment *colors);

/** Begin a render pass that the GPU profile measures under a label when it is on, with the
 * timestamp writes of the pass when it has them. The first pass that attaches the image of the
 * target being rendered clears it (box_gpu_target_clear_load).
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param desc The pass
 * @param label Label of the pass, a string that outlives the backend
 * @return The pass
 */
WGPURenderPassEncoder box_gpu_render_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const WGPURenderPassDescriptor *desc,
    const char *label);

/** Record a render pass that draws a fullscreen triangle into one color target.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param pass The pass
 */
void box_gpu_fullscreen_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_fullscreen_t *pass);

/** End the frame of the GPU profile: resolve the timestamps of the packet, publish the timings
 * of the packets the GPU finished and, with BOX_GPU_PROFILE, log their means.
 *
 * @param gpu The backend
 * @param packet The packet the frame rendered
 */
void box_gpu_profile_frame(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Release the queries and buffers of the GPU profile, with the device.
 *
 * @param gpu The backend
 */
void box_gpu_profile_fini(
    box_gpu_t *gpu);

/** Split the render origin as the shaders take it (View and Cascade, render_origin of
 * render_origin.wgsl): the whole world units of X, Y and Z, clamped to 32 bits, and in w the rest
 * of a unit of each in BOX_GPU_ORIGIN_REST_BITS bits, X lowest. 0 for an origin of 0.
 *
 * Split in double precision, so a shader computes a world space pattern of the absolute position
 * without losing precision (origin_phase).
 *
 * @param origin Render origin
 * @param out Receives the split
 */
void box_gpu_origin_split(
    const double origin[3],
    int32_t out[4]);

/** Bits of the rest of a world unit of each axis of the split origin (box_gpu_origin_split) */
#define BOX_GPU_ORIGIN_REST_BITS (10)

/** Get the backend of a world for a readback from the main thread, the preamble of every
 * box_render_gpu_read_* and test readback.
 *
 * Asserts that the main thread renders, with RenderSettings.main_thread and box_render_sync.
 *
 * @param world The world
 * @param fn Name of the readback, for the assert
 * @return The backend, NULL when the world renders without a ready GPU backend or on another
 * thread
 */
box_gpu_t* box_gpu_inspect(
    ecs_world_t *world,
    const char *fn);

/** Copy a range of a buffer into memory, waiting for the copy.
 *
 * @param gpu The backend
 * @param buffer The buffer, with CopySrc usage
 * @param offset Byte offset in the buffer, a multiple of 4
 * @param size Bytes to copy, a multiple of 4
 * @param out Receives the bytes
 * @return Whether the bytes were copied
 */
bool box_gpu_read(
    box_gpu_t *gpu,
    WGPUBuffer buffer,
    uint32_t offset,
    uint32_t size,
    void *out);

/** Map a MapRead buffer, waiting for the map.
 *
 * @param gpu The backend
 * @param staging The buffer, its copies submitted
 * @param size Bytes to map from its start
 * @return The mapped bytes, until the buffer is unmapped; NULL when the map failed
 */
const void* box_gpu_map_wait(
    box_gpu_t *gpu,
    WGPUBuffer staging,
    uint64_t size);

/** Record a copy of a presented image into the readback buffer of its target.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param texture The presented image
 */
void box_gpu_capture_encode(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTexture texture);

/** Map the copy the frame recorded without waiting for it; once the GPU finished the copy the
 * map callback reads the image and a writer thread encodes it as a PNG file, as wgpu's
 * map_async and Bevy's screenshot thread do.
 *
 * @param gpu The backend
 * @param t The target
 * @param path The file, written next to it first and then renamed over it
 */
void box_gpu_capture_write(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const char *path);

/** Record a copy of mip 0 of an RGBA8 texture into a readback buffer of its own, such as an
 * impostor atlas.
 *
 * @param gpu The backend
 * @param encoder The encoder the copy is recorded in
 * @param texture The texture
 * @return The capture, which box_gpu_capture_texture_write maps once the encoder is submitted
 */
box_gpu_capture_t* box_gpu_capture_texture(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTexture texture);

/** Map the copy of a texture capture after its encoder was submitted, which writes the PNG
 * file like box_gpu_capture_write.
 *
 * @param gpu The backend
 * @param capture The capture of box_gpu_capture_texture, owned by the map from here on
 * @param path The file
 */
void box_gpu_capture_texture_write(
    box_gpu_t *gpu,
    box_gpu_capture_t *capture,
    const char *path);

/** Release the idle readback buffer of a target. Captures of the target that are still
 * mapping complete on their own.
 *
 * @param t The target
 */
void box_gpu_capture_fini(
    box_gpu_target_t *t);

/** Block on the device until every capture that is mapping wrote its file; captures a wait
 * does not complete are abandoned, so none outlives the device. The browser maps from its event
 * loop, so there it returns at once.
 *
 * @param gpu The backend
 */
void box_gpu_capture_wait(
    box_gpu_t *gpu);

/** Stop the writer of the captures once it wrote the captures it holds.
 *
 * @param gpu The backend
 */
void box_gpu_capture_writer_fini(
    box_gpu_t *gpu);

/** List a backend whose device the process waits for when it exits (gpu_exit.c), so a process
 * that exits with work still queued, such as a test whose assertion failed, lets the driver
 * finish that work before it goes. Listing it again does nothing.
 *
 * @param gpu The backend, whose device and queue exist
 */
void box_gpu_exit_add(
    box_gpu_t *gpu);

/** Take a backend off the list of box_gpu_exit_add, before it releases its device.
 *
 * @param gpu The backend
 */
void box_gpu_exit_remove(
    box_gpu_t *gpu);

/** Wait for the queued work of the devices of the listed backends, at most
 * BOX_GPU_EXIT_WAIT_SECONDS each, skipping lost devices, and empty the list. Runs at exit;
 * a second call finds the list empty.
 *
 * @return The backends it waited for
 */
int32_t box_gpu_exit_wait(void);

/** Seconds the exit waits for the queued work of one device at most */
#define BOX_GPU_EXIT_WAIT_SECONDS (2.0)

#endif

#endif
