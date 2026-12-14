/**
 * @file render/gpu_api.h
 * @brief The counted webgpu API of the backend: the wrappers the backend sources record passes,
 * draws, dispatches, copies, writes and submits through, and the counters they add to.
 */

#ifndef BOX_RENDER_GPU_API_H
#define BOX_RENDER_GPU_API_H

#include "gpu_types.h"
#include "gpu_layout.h"

#ifdef BOX_RENDER_WGPU

#if defined(_MSC_VER)
/** Storage of a variable of which every thread has its own */
#define BOX_GPU_THREAD_LOCAL __declspec(thread)
#else
/** Storage of a variable of which every thread has its own */
#define BOX_GPU_THREAD_LOCAL _Thread_local
#endif

/** Commands this thread recorded through the webgpu API since box_gpu_stats_publish last took
 * them on that thread, defined in gpu.c. The box_gpu_pass_*, box_gpu_bundle_*, box_gpu_compute_*,
 * box_gpu_encoder_* and box_gpu_queue_* wrappers below count the calls the backend sources make
 * through them. */
extern BOX_GPU_THREAD_LOCAL box_render_gpu_api_t box_gpu_api;

/** The command encoder the stages of a packet share (box_gpu_frame_encoder), NULL while none
 * recorded into it since the last submit, defined in gpu.c */
extern BOX_GPU_THREAD_LOCAL WGPUCommandEncoder box_gpu_frame_shared;

/** The compute pass the untimed compute passes recorded one after the other into a command
 * encoder share, as every pass costs the backend two command buffers and its resource tracking.
 *
 * Each dispatch of a compute pass is a usage scope of its own, so a dispatch reads what the
 * one before it wrote as it would in a pass of its own. */
typedef struct box_gpu_api_shared_t {
    WGPUCommandEncoder encoder;     /**< Encoder of the open pass, NULL for none */
    WGPUComputePassEncoder pass;    /**< The open pass */
} box_gpu_api_shared_t;

/** The shared compute pass open on this thread, defined in gpu.c */
extern BOX_GPU_THREAD_LOCAL box_gpu_api_shared_t box_gpu_api_shared;

/** What a command a draw capture keeps does (gpu_bundle.h) */
typedef enum box_gpu_capture_op_t {
    BOX_GPU_CAPTURE_PIPELINE,       /**< Set the pipeline */
    BOX_GPU_CAPTURE_GROUP,          /**< Set a bind group */
    BOX_GPU_CAPTURE_VERTICES,       /**< Set a vertex buffer */
    BOX_GPU_CAPTURE_INDICES,        /**< Set the index buffer */
    BOX_GPU_CAPTURE_DRAW,           /**< Draw */
    BOX_GPU_CAPTURE_DRAW_INDEXED,   /**< Draw indexed */
    BOX_GPU_CAPTURE_DRAW_INDIRECT,  /**< Draw with indirect arguments */
    BOX_GPU_CAPTURE_DRAW_INDEXED_INDIRECT /**< Draw indexed with indirect arguments */
} box_gpu_capture_op_t;

/** A command recorded on a render pass while a draw capture runs on it, kept to be recorded
 * into a render bundle. Unused fields are zero, so equal commands compare equal bytewise. */
typedef struct box_gpu_capture_cmd_t {
    uint32_t op;                    /**< box_gpu_capture_op_t */
    uint32_t index;                 /**< Group index, vertex buffer slot or index format */
    const void *object;             /**< The pipeline, group or buffer */
    uint64_t offset;                /**< Byte offset in the buffer, the first instance of a
                                     *   direct indexed draw */
    uint64_t size;                  /**< Bytes bound, or the dynamic offsets of a group */
    uint32_t words[BOX_GPU_LAYOUT_OFFSETS]; /**< Dynamic offsets, or the counts of a direct
                                     *   draw */
} box_gpu_capture_cmd_t;

/** The render pass a draw capture records the commands of on this thread, NULL for none,
 * defined in gpu_bundle.c */
extern BOX_GPU_THREAD_LOCAL WGPURenderPassEncoder box_gpu_capture_pass;

/** Keep a command recorded on the render pass of the draw capture of this thread.
 *
 * @param cmd The command
 */
void box_gpu_capture_add(
    const box_gpu_capture_cmd_t *cmd);

/** Forget the bind groups remembered for the render passes before a pass that begins, whose
 * encoder may have the handle of one of them.
 *
 * @param pass The render pass
 */
void box_gpu_capture_pass_begin(
    WGPURenderPassEncoder pass);

/** Remember the bind group set on a render pass at an index, which a draw capture that begins
 * on the pass binds first, and keep it when the pass is the one of the capture.
 *
 * @param pass The render pass
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets
 */
void box_gpu_capture_bound(
    WGPURenderPassEncoder pass,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    uint32_t const * offsets);

/** End the shared compute pass of a command encoder, before the encoder records anything else.
 *
 * @param encoder The encoder
 */
static inline void box_gpu_api_flush(
    WGPUCommandEncoder encoder)
{
    if (box_gpu_api_shared.pass && box_gpu_api_shared.encoder == encoder) {
        wgpuComputePassEncoderEnd(box_gpu_api_shared.pass);
        wgpuComputePassEncoderRelease(box_gpu_api_shared.pass);
        box_gpu_api_shared.pass = NULL;
        box_gpu_api_shared.encoder = NULL;
    }
}

/** Begin a compute pass, or continue the shared compute pass of the encoder for a pass
 * without timestamps, and count the passes begun.
 *
 * A pass with timestamps is a pass of its own. So is a pass of an encoder other than the one
 * of the shared pass while that one is open, as its user may still record into it.
 *
 * @param encoder The encoder
 * @param desc The pass, NULL for an untimed pass
 * @return The pass
 */
static inline WGPUComputePassEncoder box_gpu_compute_pass_begin(
    WGPUCommandEncoder encoder,
    WGPUComputePassDescriptor const *desc)
{
    box_gpu_api_shared_t *s = &box_gpu_api_shared;
    WGPUComputePassEncoder result = NULL;
    bool plain = !desc || (!desc->timestampWrites && !desc->nextInChain && !desc->label.length);
    if (plain && s->pass && s->encoder == encoder) {
        result = s->pass;
        goto done;
    }

    box_gpu_api_flush(encoder);
    box_gpu_api.compute_passes ++;
    result = wgpuCommandEncoderBeginComputePass(encoder, desc);
    box_gpu_bind_begin(result);
    if (plain && !s->pass) {
        s->encoder = encoder;
        s->pass = result;
    }

done:
    return result;
}

/** End and release a compute pass; the shared pass stays open until its encoder records
 * anything else, and is released when it ends.
 *
 * @param pass The pass
 */
static inline void box_gpu_compute_pass_end(
    WGPUComputePassEncoder pass)
{
    if (pass != box_gpu_api_shared.pass) {
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);
    }
}

/** Count a direct draw of a render pass and record it.
 *
 * @param pass The render pass
 * @param vertices Vertices per instance
 * @param instances Instances
 * @param first_vertex First vertex
 * @param first_instance First instance
 */
static inline void box_gpu_pass_draw(
    WGPURenderPassEncoder pass,
    uint32_t vertices,
    uint32_t instances,
    uint32_t first_vertex,
    uint32_t first_instance)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_DRAW,
            .words = { vertices, instances, first_vertex, first_instance } });
    } else {
        box_gpu_api.draws ++;
        box_gpu_api.triangles += (int64_t)vertices * instances / 3;
        wgpuRenderPassEncoderDraw(pass, vertices, instances, first_vertex, first_instance);
    }
}

/** Count a direct draw of a render bundle and record it.
 *
 * @param bundle The render bundle encoder
 * @param vertices Vertices per instance
 * @param instances Instances
 * @param first_vertex First vertex
 * @param first_instance First instance
 */
static inline void box_gpu_bundle_draw(
    WGPURenderBundleEncoder bundle,
    uint32_t vertices,
    uint32_t instances,
    uint32_t first_vertex,
    uint32_t first_instance)
{
    box_gpu_api.draws ++;
    box_gpu_api.triangles += (int64_t)vertices * instances / 3;
    wgpuRenderBundleEncoderDraw(bundle, vertices, instances, first_vertex, first_instance);
}

/** Count a direct indexed draw of a render pass and record it.
 *
 * @param pass The render pass
 * @param indices Indices per instance
 * @param instances Instances
 * @param first_index First index
 * @param base_vertex Added to every index
 * @param first_instance First instance
 */
static inline void box_gpu_pass_draw_indexed(
    WGPURenderPassEncoder pass,
    uint32_t indices,
    uint32_t instances,
    uint32_t first_index,
    int32_t base_vertex,
    uint32_t first_instance)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_DRAW_INDEXED,
            .offset = first_instance,
            .words = { indices, instances, first_index, (uint32_t)base_vertex } });
    } else {
        box_gpu_api.draws ++;
        box_gpu_api.triangles += (int64_t)indices * instances / 3;
        wgpuRenderPassEncoderDrawIndexed(pass, indices, instances, first_index, base_vertex,
            first_instance);
    }
}

/** Count a direct dispatch and record it.
 *
 * @param pass The compute pass
 * @param x Workgroups across
 * @param y Workgroups down
 * @param z Workgroups deep
 */
static inline void box_gpu_compute_dispatch(
    WGPUComputePassEncoder pass,
    uint32_t x,
    uint32_t y,
    uint32_t z)
{
    box_gpu_api.dispatches ++;
    box_gpu_api.workgroups += (int64_t)x * y * z;
    wgpuComputePassEncoderDispatchWorkgroups(pass, x, y, z);
}

/** Count a submit and make it. The commands the stages of the packet recorded into their shared
 * encoder (box_gpu_frame_encoder) are submitted with it, before its command buffers, so they
 * run in the order they were recorded.
 *
 * @param queue The queue
 * @param count Command buffers
 * @param buffers The command buffers
 */
static inline void box_gpu_queue_submit(
    WGPUQueue queue,
    size_t count,
    WGPUCommandBuffer const *buffers)
{
    WGPUCommandEncoder shared = box_gpu_frame_shared;
    WGPUCommandBuffer both[2];
    box_gpu_api.submits ++;
    box_gpu_api.command_buffers += (int32_t)count;
    if (!shared) {
        wgpuQueueSubmit(queue, count, buffers);
        goto done;
    }

    box_gpu_frame_shared = NULL;
    box_gpu_api.command_buffers ++;
    box_gpu_api_flush(shared);
    both[0] = wgpuCommandEncoderFinish(shared, NULL);
    if (count == 1) {
        both[1] = buffers[0];
        wgpuQueueSubmit(queue, 2, both);
    } else {
        wgpuQueueSubmit(queue, 1, both);
        if (count) {
            box_gpu_api.submits ++;
            wgpuQueueSubmit(queue, count, buffers);
        }
    }

    wgpuCommandBufferRelease(both[0]);
    wgpuCommandEncoderRelease(shared);
done:
    return;
}

/** Count a buffer write and make it.
 *
 * @param queue The queue
 * @param buffer The buffer
 * @param offset Byte offset in the buffer
 * @param data The bytes
 * @param size Bytes to write
 */
static inline void box_gpu_queue_write_buffer(
    WGPUQueue queue,
    WGPUBuffer buffer,
    uint64_t offset,
    void const *data,
    size_t size)
{
    box_gpu_api.writes ++;
    box_gpu_api.write_bytes += (int64_t)size;
    wgpuQueueWriteBuffer(queue, buffer, offset, data, size);
}

/** Count a texture write and make it.
 *
 * @param queue The queue
 * @param dst The texture region written
 * @param data The bytes
 * @param size Bytes of data
 * @param layout Layout of the bytes
 * @param extent Texels written
 */
static inline void box_gpu_queue_write_texture(
    WGPUQueue queue,
    WGPUTexelCopyTextureInfo const *dst,
    void const *data,
    size_t size,
    WGPUTexelCopyBufferLayout const *layout,
    WGPUExtent3D const *extent)
{
    box_gpu_api.writes ++;
    box_gpu_api.write_bytes += (int64_t)size;
    wgpuQueueWriteTexture(queue, dst, data, size, layout, extent);
}

/** Count a copy between buffers and record it.
 *
 * @param encoder The command encoder
 * @param src The source buffer
 * @param src_offset Byte offset in the source
 * @param dst The destination buffer
 * @param dst_offset Byte offset in the destination
 * @param size Bytes to copy
 */
static inline void box_gpu_encoder_copy_buffer(
    WGPUCommandEncoder encoder,
    WGPUBuffer src,
    uint64_t src_offset,
    WGPUBuffer dst,
    uint64_t dst_offset,
    uint64_t size)
{
    box_gpu_api.copies ++;
    box_gpu_api.copy_bytes += (int64_t)size;
    box_gpu_api_flush(encoder);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, src, src_offset, dst, dst_offset, size);
}

/** End the shared compute pass of an encoder, count a render pass and begin it.
 *
 * @param encoder The command encoder
 * @param desc The pass
 * @return The pass
 */
static inline WGPURenderPassEncoder box_gpu_render_pass_begin(
    WGPUCommandEncoder encoder,
    WGPURenderPassDescriptor const * desc)
{
    WGPURenderPassEncoder result;
    box_gpu_api_flush(encoder);
    box_gpu_api.render_passes ++;
    result = wgpuCommandEncoderBeginRenderPass(encoder, desc);
    box_gpu_bind_begin(result);
    box_gpu_capture_pass_begin(result);

    return result;
}

/** End the shared compute pass of an encoder and finish it.
 *
 * @param encoder The command encoder
 * @param desc The command buffer, NULL for none
 * @return The pass
 */
static inline WGPUCommandBuffer box_gpu_encoder_finish(
    WGPUCommandEncoder encoder,
    WGPUCommandBufferDescriptor const * desc)
{
    box_gpu_api_flush(encoder);

    return wgpuCommandEncoderFinish(encoder, desc);
}

/** End the shared compute pass of an encoder and release it.
 *
 * @param encoder The command encoder
 */
static inline void box_gpu_encoder_release(
    WGPUCommandEncoder encoder)
{
    box_gpu_api_flush(encoder);
    wgpuCommandEncoderRelease(encoder);
}

/** End the shared compute pass of an encoder and record a clear of a buffer.
 *
 * @param encoder The command encoder
 * @param buffer The buffer
 * @param offset Byte offset in the buffer
 * @param size Bytes to clear
 */
static inline void box_gpu_encoder_clear_buffer(
    WGPUCommandEncoder encoder,
    WGPUBuffer buffer,
    uint64_t offset,
    uint64_t size)
{
    box_gpu_api_flush(encoder);
    wgpuCommandEncoderClearBuffer(encoder, buffer, offset, size);
}

/** End the shared compute pass of an encoder and record a resolve of queries.
 *
 * @param encoder The command encoder
 * @param set The query set
 * @param first First query
 * @param count Queries
 * @param dst The buffer the results are written to
 * @param offset Byte offset in the buffer
 */
static inline void box_gpu_encoder_resolve_queries(
    WGPUCommandEncoder encoder,
    WGPUQuerySet set,
    uint32_t first,
    uint32_t count,
    WGPUBuffer dst,
    uint64_t offset)
{
    box_gpu_api_flush(encoder);
    wgpuCommandEncoderResolveQuerySet(encoder, set, first, count, dst, offset);
}

/** Count a pipeline set on a render pass and set it.
 *
 * @param pass The render pass
 * @param pipeline The pipeline
 */
static inline void box_gpu_pass_bind_pipeline(
    WGPURenderPassEncoder pass,
    WGPURenderPipeline pipeline)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_PIPELINE,
            .object = pipeline });
    } else {
        box_gpu_bind_pipeline(BOX_GPU_BIND_RENDER, pass, pipeline);
    }
}

/** Count a bind group set on a render pass and set it.
 *
 * @param pass The render pass
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets
 */
static inline void box_gpu_pass_bind_group(
    WGPURenderPassEncoder pass,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    uint32_t const * offsets)
{
    box_gpu_capture_bound(pass, index, group, count, offsets);
    if (pass != box_gpu_capture_pass) {
        box_gpu_bind_group(BOX_GPU_BIND_RENDER, pass, index, group, count, offsets);
    }
}

/** Count a pipeline set on a render bundle and set it.
 *
 * @param bundle The render bundle encoder
 * @param pipeline The pipeline
 */
static inline void box_gpu_bundle_bind_pipeline(
    WGPURenderBundleEncoder bundle,
    WGPURenderPipeline pipeline)
{
    box_gpu_bind_pipeline(BOX_GPU_BIND_BUNDLE, bundle, pipeline);
}

/** Count a bind group set on a render bundle and set it.
 *
 * @param bundle The render bundle encoder
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets
 */
static inline void box_gpu_bundle_bind_group(
    WGPURenderBundleEncoder bundle,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    uint32_t const * offsets)
{
    box_gpu_bind_group(BOX_GPU_BIND_BUNDLE, bundle, index, group, count, offsets);
}

/** Count a pipeline set on a compute pass and set it.
 *
 * @param pass The compute pass
 * @param pipeline The pipeline
 */
static inline void box_gpu_compute_bind_pipeline(
    WGPUComputePassEncoder pass,
    WGPUComputePipeline pipeline)
{
    box_gpu_bind_pipeline(BOX_GPU_BIND_COMPUTE, pass, pipeline);
}

/** Count a bind group set on a compute pass and set it.
 *
 * @param pass The compute pass
 * @param index Index of the group
 * @param group The group
 * @param count Dynamic offsets
 * @param offsets The dynamic offsets
 */
static inline void box_gpu_compute_bind_group(
    WGPUComputePassEncoder pass,
    uint32_t index,
    WGPUBindGroup group,
    size_t count,
    uint32_t const * offsets)
{
    box_gpu_bind_group(BOX_GPU_BIND_COMPUTE, pass, index, group, count, offsets);
}

/** Count a vertex buffer set on a render pass and set it.
 *
 * @param pass The render pass
 * @param slot Vertex buffer slot
 * @param buffer The buffer
 * @param offset Byte offset in the buffer
 * @param size Bytes bound
 */
static inline void box_gpu_pass_bind_vertices(
    WGPURenderPassEncoder pass,
    uint32_t slot,
    WGPUBuffer buffer,
    uint64_t offset,
    uint64_t size)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_VERTICES,
            .index = slot, .object = buffer, .offset = offset, .size = size });
    } else {
        box_gpu_api.buffer_binds ++;
        wgpuRenderPassEncoderSetVertexBuffer(pass, slot, buffer, offset, size);
    }
}

/** Count an index buffer set on a render pass and set it.
 *
 * @param pass The render pass
 * @param buffer The buffer
 * @param format Format of the indices
 * @param offset Byte offset in the buffer
 * @param size Bytes bound
 */
static inline void box_gpu_pass_bind_indices(
    WGPURenderPassEncoder pass,
    WGPUBuffer buffer,
    WGPUIndexFormat format,
    uint64_t offset,
    uint64_t size)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_INDICES,
            .index = (uint32_t)format, .object = buffer, .offset = offset, .size = size });
    } else {
        box_gpu_api.buffer_binds ++;
        wgpuRenderPassEncoderSetIndexBuffer(pass, buffer, format, offset, size);
    }
}

/** Count a vertex buffer set on a render bundle and set it.
 *
 * @param bundle The render bundle encoder
 * @param slot Vertex buffer slot
 * @param buffer The buffer
 * @param offset Byte offset in the buffer
 * @param size Bytes bound
 */
static inline void box_gpu_bundle_bind_vertices(
    WGPURenderBundleEncoder bundle,
    uint32_t slot,
    WGPUBuffer buffer,
    uint64_t offset,
    uint64_t size)
{
    box_gpu_api.buffer_binds ++;
    wgpuRenderBundleEncoderSetVertexBuffer(bundle, slot, buffer, offset, size);
}

/** Count an index buffer set on a render bundle and set it.
 *
 * @param bundle The render bundle encoder
 * @param buffer The buffer
 * @param format Format of the indices
 * @param offset Byte offset in the buffer
 * @param size Bytes bound
 */
static inline void box_gpu_bundle_bind_indices(
    WGPURenderBundleEncoder bundle,
    WGPUBuffer buffer,
    WGPUIndexFormat format,
    uint64_t offset,
    uint64_t size)
{
    box_gpu_api.buffer_binds ++;
    wgpuRenderBundleEncoderSetIndexBuffer(bundle, buffer, format, offset, size);
}

/** Count an indirect draw of a render pass and record it.
 *
 * @param pass The render pass
 * @param buffer The buffer of the arguments
 * @param offset Byte offset of the arguments
 */
static inline void box_gpu_pass_draw_indirect(
    WGPURenderPassEncoder pass,
    WGPUBuffer buffer,
    uint64_t offset)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){ .op = BOX_GPU_CAPTURE_DRAW_INDIRECT,
            .object = buffer, .offset = offset });
    } else {
        box_gpu_api.draws ++;
        wgpuRenderPassEncoderDrawIndirect(pass, buffer, offset);
    }
}

/** Count an indirect indexed draw of a render pass and record it.
 *
 * @param pass The render pass
 * @param buffer The buffer of the arguments
 * @param offset Byte offset of the arguments
 */
static inline void box_gpu_pass_draw_indexed_indirect(
    WGPURenderPassEncoder pass,
    WGPUBuffer buffer,
    uint64_t offset)
{
    if (pass == box_gpu_capture_pass) {
        box_gpu_capture_add(&(box_gpu_capture_cmd_t){
            .op = BOX_GPU_CAPTURE_DRAW_INDEXED_INDIRECT, .object = buffer, .offset = offset });
    } else {
        box_gpu_api.draws ++;
        wgpuRenderPassEncoderDrawIndexedIndirect(pass, buffer, offset);
    }
}

/** Count an indirect indexed draw of a render bundle and record it.
 *
 * @param bundle The render bundle encoder
 * @param buffer The buffer of the arguments
 * @param offset Byte offset of the arguments
 */
static inline void box_gpu_bundle_draw_indexed_indirect(
    WGPURenderBundleEncoder bundle,
    WGPUBuffer buffer,
    uint64_t offset)
{
    box_gpu_api.draws ++;
    wgpuRenderBundleEncoderDrawIndexedIndirect(bundle, buffer, offset);
}

/** Count an indirect draw of a render bundle and record it.
 *
 * @param bundle The render bundle encoder
 * @param buffer The buffer of the arguments
 * @param offset Byte offset of the arguments
 */
static inline void box_gpu_bundle_draw_indirect(
    WGPURenderBundleEncoder bundle,
    WGPUBuffer buffer,
    uint64_t offset)
{
    box_gpu_api.draws ++;
    wgpuRenderBundleEncoderDrawIndirect(bundle, buffer, offset);
}

/** Count a direct indexed draw of a render bundle and record it.
 *
 * @param bundle The render bundle encoder
 * @param indices Indices per instance
 * @param instances Instances
 * @param first_index First index
 * @param base_vertex Added to every index
 * @param first_instance First instance
 */
static inline void box_gpu_bundle_draw_indexed(
    WGPURenderBundleEncoder bundle,
    uint32_t indices,
    uint32_t instances,
    uint32_t first_index,
    int32_t base_vertex,
    uint32_t first_instance)
{
    box_gpu_api.draws ++;
    box_gpu_api.triangles += (int64_t)indices * instances / 3;
    wgpuRenderBundleEncoderDrawIndexed(bundle, indices, instances, first_index, base_vertex,
        first_instance);
}

/** Count an indirect dispatch and record it.
 *
 * @param pass The compute pass
 * @param buffer The buffer of the workgroups
 * @param offset Byte offset of the workgroups
 */
static inline void box_gpu_compute_dispatch_indirect(
    WGPUComputePassEncoder pass,
    WGPUBuffer buffer,
    uint64_t offset)
{
    box_gpu_api.dispatches ++;
    wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, buffer, offset);
}

/** Count the execution of render bundles in a render pass and record it.
 *
 * @param pass The render pass
 * @param count Bundles
 * @param bundles The bundles
 */
static inline void box_gpu_pass_execute_bundles(
    WGPURenderPassEncoder pass,
    size_t count,
    WGPURenderBundle const * bundles)
{
    box_gpu_api.bundles ++;
    wgpuRenderPassEncoderExecuteBundles(pass, count, bundles);
}

/** End the shared compute pass of an encoder, count a copy of a buffer into a texture and
 * record it.
 *
 * @param encoder The command encoder
 * @param src The source
 * @param dst The destination
 * @param extent Texels to copy
 */
static inline void box_gpu_encoder_copy_buffer_to_texture(
    WGPUCommandEncoder encoder,
    WGPUTexelCopyBufferInfo const * src,
    WGPUTexelCopyTextureInfo const * dst,
    WGPUExtent3D const * extent)
{
    box_gpu_api_flush(encoder);
    box_gpu_api.copies ++;
    wgpuCommandEncoderCopyBufferToTexture(encoder, src, dst, extent);
}

/** End the shared compute pass of an encoder, count a copy of a texture into a buffer and
 * record it.
 *
 * @param encoder The command encoder
 * @param src The source
 * @param dst The destination
 * @param extent Texels to copy
 */
static inline void box_gpu_encoder_copy_texture_to_buffer(
    WGPUCommandEncoder encoder,
    WGPUTexelCopyTextureInfo const * src,
    WGPUTexelCopyBufferInfo const * dst,
    WGPUExtent3D const * extent)
{
    box_gpu_api_flush(encoder);
    box_gpu_api.copies ++;
    wgpuCommandEncoderCopyTextureToBuffer(encoder, src, dst, extent);
}

/** End the shared compute pass of an encoder, count a copy between textures and record it.
 *
 * @param encoder The command encoder
 * @param src The source
 * @param dst The destination
 * @param extent Texels to copy
 */
static inline void box_gpu_encoder_copy_texture(
    WGPUCommandEncoder encoder,
    WGPUTexelCopyTextureInfo const * src,
    WGPUTexelCopyTextureInfo const * dst,
    WGPUExtent3D const * extent)
{
    box_gpu_api_flush(encoder);
    box_gpu_api.copies ++;
    wgpuCommandEncoderCopyTextureToTexture(encoder, src, dst, extent);
}

#endif

#endif
