/**
 * @file render/gpu_types.h
 * @brief Constants and state types of the webgpu backend.
 *
 * Included by gpu.h, which declares the functions of the backend sources.
 */

#ifndef BOX_RENDER_GPU_TYPES_H
#define BOX_RENDER_GPU_TYPES_H

#include "render.h"
#include "shadows.h"
#include "packet_light.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"

#ifdef BOX_RENDER_WGPU

#ifdef __EMSCRIPTEN__
#include <webgpu/webgpu.h>
#else
#include <webgpu.h>
#include <wgpu.h>
#endif

#if defined(_MSC_VER)
/** Storage of a variable of which every thread has its own */
#define BOX_GPU_THREAD_LOCAL __declspec(thread)
#else
/** Storage of a variable of which every thread has its own */
#define BOX_GPU_THREAD_LOCAL _Thread_local
#endif

/** Commands a thread recorded through the webgpu API since box_gpu_stats_publish last took
 * them on that thread. The box_gpu_pass_*, box_gpu_bundle_*, box_gpu_compute_*, box_gpu_encoder_*
 * and box_gpu_queue_* wrappers below count the calls the backend sources make through them. */
typedef struct box_gpu_api_t {
    int32_t render_passes;          /**< wgpuCommandEncoderBeginRenderPass */
    int32_t compute_passes;         /**< wgpuCommandEncoderBeginComputePass */
    int32_t pipelines;              /**< SetPipeline of passes and bundles */
    int32_t bind_groups;            /**< SetBindGroup of passes and bundles */
    int32_t buffer_binds;           /**< SetVertexBuffer and SetIndexBuffer */
    int32_t draws;                  /**< Draw calls, direct and indirect */
    int64_t triangles;              /**< Vertices or indices of direct draws times their
                                     *   instances, over 3 */
    int32_t dispatches;             /**< Dispatches, direct and indirect */
    int64_t workgroups;             /**< Workgroups of direct dispatches */
    int32_t copies;                 /**< Copies of command encoders */
    int64_t copy_bytes;             /**< Bytes of buffer to buffer copies */
    int32_t writes;                 /**< wgpuQueueWriteBuffer and wgpuQueueWriteTexture */
    int64_t write_bytes;            /**< Bytes of those writes */
    int32_t submits;                /**< wgpuQueueSubmit */
    int32_t command_buffers;        /**< Command buffers submitted */
    int32_t bundles;                /**< Render bundles executed */
} box_gpu_api_t;

/** The webgpu commands this thread recorded, defined in gpu.c */
extern BOX_GPU_THREAD_LOCAL box_gpu_api_t box_gpu_api;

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
    box_gpu_api.draws ++;
    box_gpu_api.triangles += (int64_t)vertices * instances / 3;
    wgpuRenderPassEncoderDraw(pass, vertices, instances, first_vertex, first_instance);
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
    box_gpu_api.draws ++;
    box_gpu_api.triangles += (int64_t)indices * instances / 3;
    wgpuRenderPassEncoderDrawIndexed(pass, indices, instances, first_index, base_vertex,
        first_instance);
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
    box_gpu_api_flush(encoder);
    box_gpu_api.render_passes ++;

    return wgpuCommandEncoderBeginRenderPass(encoder, desc);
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
    box_gpu_api.pipelines ++;
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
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
    box_gpu_api.bind_groups ++;
    wgpuRenderPassEncoderSetBindGroup(pass, index, group, count, offsets);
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
    box_gpu_api.pipelines ++;
    wgpuRenderBundleEncoderSetPipeline(bundle, pipeline);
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
    box_gpu_api.bind_groups ++;
    wgpuRenderBundleEncoderSetBindGroup(bundle, index, group, count, offsets);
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
    box_gpu_api.pipelines ++;
    wgpuComputePassEncoderSetPipeline(pass, pipeline);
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
    box_gpu_api.bind_groups ++;
    wgpuComputePassEncoderSetBindGroup(pass, index, group, count, offsets);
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
    box_gpu_api.buffer_binds ++;
    wgpuRenderPassEncoderSetVertexBuffer(pass, slot, buffer, offset, size);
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
    box_gpu_api.buffer_binds ++;
    wgpuRenderPassEncoderSetIndexBuffer(pass, buffer, format, offset, size);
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
    box_gpu_api.draws ++;
    wgpuRenderPassEncoderDrawIndirect(pass, buffer, offset);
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
    box_gpu_api.draws ++;
    wgpuRenderPassEncoderDrawIndexedIndirect(pass, buffer, offset);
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

/** Color format of offscreen targets */
#define BOX_GPU_OFFSCREEN_FORMAT (WGPUTextureFormat_RGBA8UnormSrgb)

/** Color formats the particle and grass draw pipelines are created for, at most */
#define BOX_GPU_BLIT_FORMATS (8)

/** Format of sampled textures, which albedo and emissive layers read through an sRGB view */
#define BOX_GPU_TEXTURE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Format of the view of a texture that decodes display encoded colors */
#define BOX_GPU_TEXTURE_SRGB (WGPUTextureFormat_RGBA8UnormSrgb)

/** Format of single channel sampled textures, which every layer reads as stored */
#define BOX_GPU_TEXTURE_SINGLE (WGPUTextureFormat_R8Unorm)

/** First shader handle of the stages the backend generates for the texture graphs, above the
 * handles the main thread gives */
#define BOX_GPU_TEXTURE_GRAPH_SHADER_FIRST (0x70000000u)

/** TextureWrap modes the samplers are created for */
#define BOX_GPU_WRAPS (3)

/** Anisotropy levels the samplers are created for: 1, 2, 4, 8 and 16 samples */
#define BOX_GPU_ANISOTROPY_LEVELS (5)

/** Bytes a row of a texture to buffer copy is aligned to */
#define BOX_GPU_ROW_ALIGN (256)

/** Bytes of the grid of a sampled terrain without cells */
#define BOX_GPU_TERRAIN_SAMPLE_EMPTY (16u)

/** Depth format of the views, cleared to 0 and compared with greater for reversed Z */
#define BOX_GPU_DEPTH_FORMAT (WGPUTextureFormat_Depth32Float)

/** Bytes between the uniforms of two views, a multiple of the dynamic offset alignment */
#define BOX_GPU_VIEW_STRIDE (1280)

/** Sampled textures per shader stage of the WebGPU default limits, which the device raises to
 * what the adapter offers */
#define BOX_GPU_SAMPLED_TEXTURES (16u)

/** Bytes between the matrices of two cascades, the dynamic offset alignment of webgpu */
#define BOX_GPU_CASCADE_STRIDE (256)

/** Bytes of the uniforms of one cascade, tile or octant of the shadow pass, Cascade of
 * etc/shaders/shadow.wgsl: the matrix, the light of a point light tile and its octant, its near
 * and far plane, then the render origin (BOX_GPU_SHADOW_ORIGIN) */
#define BOX_GPU_SHADOW_UNIFORM_SIZE (sizeof(mat4) + 3 * sizeof(vec4))

/** Byte offset of the render origin in the uniforms of a cascade, tile
 * or octant, as box_gpu_origin_split packs it */
#define BOX_GPU_SHADOW_ORIGIN (sizeof(mat4) + 2 * sizeof(vec4))

/** Depth format of the shadow maps, cleared to 0 and compared with greater for reversed Z */
#define BOX_GPU_SHADOW_FORMAT (WGPUTextureFormat_Depth32Float)

/** Shadow pipelines made on first use per kind of tile (box_gpu_shadow_variant): the alpha
 * tested one with a TextureBlend and the three of the parametric surfaces, then the same six of
 * the casters with a WindSway (plain, alpha tested, with a TextureBlend, of meshes then of
 * surfaces).
 *
 * Then those twelve of the casters with a DrawRange (draw_range).
 *
 * Then the alpha tested ones of the meshes with per vertex data, which read it for a
 * VertexReveal (with and without a TextureBlend, of meshes then of surfaces, without then with
 * a WindSway), without then with a DrawRange.
 *
 * Then the plain ones of the swaying meshes with per vertex data, which read it for the pivots of
 * a WindSway (of meshes then of surfaces, without then with a DrawRange).
 *
 * Then those of the impostor cards, without then with a DrawRange */
#define BOX_GPU_SHADOW_VARIANTS (44)

/** Color format of the HDR target a view with effects renders into */
#define BOX_GPU_HDR_FORMAT (WGPUTextureFormat_RGBA16Float)

/** Effect passes, HDR targets and the state effects keep across frames */
typedef struct box_gpu_effects_t box_gpu_effects_t;

/** Pipelines of the ambient occlusion (Gtao) and its images per target and view */
typedef struct box_gpu_gtao_t box_gpu_gtao_t;

/** Pipelines and white fallback of the opaque snapshot of transmission */
typedef struct box_gpu_transmission_t box_gpu_transmission_t;

/** Opaque snapshot of a target that transmissive draws sample, with its blur pyramid */
typedef struct box_gpu_snapshot_t box_gpu_snapshot_t;

/** Opaque snapshots a target keeps, one per color format its views render in: the format of
 * the target for views without effects, BOX_GPU_HDR_FORMAT for views with effects */
#define BOX_GPU_SNAPSHOT_FORMATS (2)

/** Edge in texels of the shadow map of the probe captures */
#define BOX_GPU_CAPTURE_SHADOW_RESOLUTION (2048)

/** Texels the capture cascade reaches beyond the bounding sphere of the static bounds, at least
 * the filter footprint and normal offset of the capture lookup (box_gpu_shadow_margin) */
#define BOX_GPU_CAPTURE_SHADOW_MARGIN (8)

/** Textures, pipelines and timing of the probe captures */
typedef struct box_gpu_bake_t box_gpu_bake_t;

/** LUTs, pipelines and timing of the atmosphere passes */
typedef struct box_gpu_atmos_t box_gpu_atmos_t;

/** Pipelines and frame buffers of the particle passes */
typedef struct box_gpu_particles_t box_gpu_particles_t;

/** Pipelines, textures and frame buffers of the fields of WaterRipples */
typedef struct box_gpu_ripples_t box_gpu_ripples_t;

/** Pipelines, buffers and texture arrays of the spectra of WaterSpectrum */
typedef struct box_gpu_spectra_t box_gpu_spectra_t;

/** Pipelines and the buffer of the draws of the fog volumes */
typedef struct box_gpu_fog_volumes_t box_gpu_fog_volumes_t;

/** Pipelines and the buffer of the draws of the star fields */
typedef struct box_gpu_star_fields_t box_gpu_star_fields_t;

/** Pipelines and the buffer of the draws of the planet atmosphere shells */
typedef struct box_gpu_planets_t box_gpu_planets_t;

/** Pipelines and the uniform buffer of the debug passes of the views */
typedef struct box_gpu_debug_t box_gpu_debug_t;

/** Frozen cameras of the debug passes (gpu_debug_frustum.c) */
typedef struct box_gpu_frustum_t box_gpu_frustum_t;

typedef struct box_gpu_cascades_t box_gpu_cascades_t;

/** Images of the planar reflections of the views, per target, view and plane slot */
typedef struct box_gpu_planar_t box_gpu_planar_t;

/** A capture on its way from the GPU to its PNG file */
typedef struct box_gpu_capture_t box_gpu_capture_t;

/** Most compute pipelines of a box_gpu_compute_set_t */
#define BOX_GPU_COMPUTE_SET_MAX (8)

/** The pipeline layout and entry point of a compute pipeline of a set */
typedef struct box_gpu_compute_entry_t {
    WGPUPipelineLayout layout;      /**< Pipeline layout */
    const char *entry;              /**< Entry point in the module of the shader of the set */
} box_gpu_compute_entry_t;

/** The compute pipelines of entry points of one shader, made again when the shader is
 * recompiled (box_gpu_compute_set_update) */
typedef struct box_gpu_compute_set_t {
    int32_t revision;               /**< Revision of the shader the pipelines were made with */
    WGPUComputePipeline pipelines[BOX_GPU_COMPUTE_SET_MAX]; /**< Pipeline of each entry, NULL
                                     *   until the first ones exist */
} box_gpu_compute_set_t;

/** A render pipeline of a shader, made again when the shader is recompiled
 * (box_gpu_render_stage) */
typedef struct box_gpu_render_stage_t {
    WGPURenderPipeline pipeline;    /**< The pipeline, NULL until the first one exists */
    int32_t revision;               /**< Revision of the shader the pipeline was made with */
} box_gpu_render_stage_t;

/** The render pipelines of variants and color formats of a shader */
typedef struct box_gpu_pipeline_set_t {
    ecs_map_t stages;               /**< Variant << 32 | format to box_gpu_render_stage_t */
} box_gpu_pipeline_set_t;

/** A render pipeline that draws one triangle list into one color target */
typedef struct box_gpu_pass_desc_t {
    uint32_t shader;                /**< Handle of the shader */
    WGPUPipelineLayout layout;      /**< Pipeline layout */
    const char *vertex;             /**< Vertex entry point, NULL for vs */
    const char *fragment;           /**< Fragment entry point, NULL for fs */
    WGPUTextureFormat format;       /**< Format of the color target */
    const WGPUBlendState *blend;    /**< Blend of the color target, NULL to replace it */
    WGPUCompareFunction depth;      /**< Test against a depth target it does not write,
                                     *   Undefined without a depth target */
    WGPUCullMode cull;              /**< Faces culled */
} box_gpu_pass_desc_t;

/** A fullscreen triangle drawn into one color target (box_gpu_fullscreen_pass) */
typedef struct box_gpu_fullscreen_t {
    WGPUTextureView view;           /**< The color target */
    WGPULoadOp load;                /**< What happens to the target first, Clear clears it to 0 */
    WGPURenderPipeline pipeline;    /**< The pipeline */
    WGPUBindGroup group;            /**< Bind group 0 */
    const WGPUColor *constant;      /**< Blend constant, NULL for none */
    const char *label;              /**< Label of the pass, a string that outlives the backend */
} box_gpu_fullscreen_t;

/** Alignment of the offsets of the uniform rings */
#define BOX_GPU_UNIFORM_ALIGN (256)

/** A uniform buffer that the draws of a packet take their uniforms from in order, from offset
 * 0 each packet (box_gpu_ring_reserve) */
typedef struct box_gpu_uniform_ring_t {
    WGPUBuffer buffer;              /**< The buffer, NULL before the first draw */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes the draws of the packet took */
} box_gpu_uniform_ring_t;

/** A bind group kept across packets, made again when its layout or one of its entries changes */
typedef struct box_gpu_group_t {
    WGPUBindGroup group;            /**< The group, NULL before the first get */
    WGPUBindGroupLayout layout;     /**< Layout of the group, referenced */
    WGPUBindGroupEntry *entries;    /**< Entries of the group, referencing the bound objects so
                                     *   that a released handle is not reused under it */
    int32_t count;                  /**< Entries */
} box_gpu_group_t;

/** A bind group of a cache of groups found by their layout and entries (box_gpu_group_find) */
typedef struct box_gpu_cached_group_t {
    box_gpu_group_t group;          /**< The group */
    int64_t frame;                  /**< Frame of the last packet that used it */
} box_gpu_cached_group_t;

/** Backend state of a view a target renders, kept across packets */
typedef struct box_gpu_view_state_t {
    ecs_entity_t view;              /**< The view */
    int64_t stamp;                  /**< Cull pass the target last rendered the view in */
    box_gpu_group_t group;          /**< View group of its passes (view_layout) */
    box_gpu_group_t planar_group;   /**< View group of its planar reflection passes */
    box_gpu_group_t cluster_group;  /**< Group of its light cluster pass (cluster_layout) */
    struct box_gpu_cluster_t *cluster; /**< Light index list of its cluster pass, NULL until
                                     *   the view is lit by point or spot lights or probes */
    struct box_gpu_cull_history_t *history; /**< Visibility history of its occlusion culling,
                                     *   NULL until it culls against a depth pyramid */
    struct box_gpu_froxels_t *froxels; /**< Froxel grid of its fog volumes, NULL until it draws
                                     *   fog volumes */
} box_gpu_view_state_t;

/** A surface on the GPU: the image it presents and the image views render into */
typedef struct box_gpu_target_t {
    uint32_t handle;                /**< Handle the main thread assigned */
    box_render_target_desc_t desc;  /**< Size and kind of the target */
    WGPUSurface surface;            /**< Surface of a window, NULL for an offscreen target */
    WGPUTextureFormat format;       /**< Color format of the presented image */
    WGPUTextureUsage usage;         /**< Usage of the presented image */
    WGPUTexture output;             /**< Texture of an offscreen target, NULL for a window */
    WGPUTextureView output_view;    /**< View materials sample the output of a texture target */
    WGPUTexture scene;              /**< Render size texture, NULL when it equals the output */
    WGPUTextureView scene_view;     /**< View of the scene texture */
    WGPUBindGroup blit_group;       /**< Binds the scene texture to the blit pipeline */
    WGPUTexture depth;              /**< Depth texture of the views at the render size */
    WGPUTextureView depth_view;     /**< View of the depth texture */
    bool immediate;                 /**< The window can present without vertical sync */
    WGPUBuffer readback;            /**< Idle buffer the next capture copies the image into */
    uint64_t readback_size;         /**< Bytes of the idle readback buffer */
    box_gpu_capture_t *capture;     /**< Copy recorded in this frame, not yet mapped */
    box_gpu_snapshot_t *snapshots[BOX_GPU_SNAPSHOT_FORMATS]; /**< Opaque snapshots of the
                                     *   format of the target, then of BOX_GPU_HDR_FORMAT, NULL
                                     *   until a view draws a transmissive shape in that format */
    ecs_vec_t views;                /**< box_gpu_view_state_t* of the views it renders */
} box_gpu_target_t;

/** A compiled shader module */
typedef struct box_gpu_shader_t {
    WGPUShaderModule module;        /**< The module */
    int32_t revision;               /**< Times the module was compiled under its handle */
} box_gpu_shader_t;

/** An atlas of the cells of the slots of a terrain grid mesh, made again with more rows when a
 * slot does not fit */
typedef struct box_gpu_terrain_atlas_t {
    WGPUTexture texture;            /**< The atlas, NULL until a tile needs a cell */
    WGPUTextureView view;           /**< View of the atlas */
    uint32_t texels;                /**< Texels along an edge of a tile, the height of a cell */
    uint32_t columns;               /**< Cells across the atlas */
    uint32_t rows;                  /**< Cells down the atlas */
    uint32_t version;               /**< Texture serial taken when the atlas is made again, so
                                     *   the blend groups that bound it bind the new one */
} box_gpu_terrain_atlas_t;

/** The slots and atlases of a grid mesh of terrain tiles */
typedef struct box_gpu_terrain_mesh_t {
    uint32_t *serials;              /**< Serials of the heights and of the rough heights copied
                                     *   into each slot of its surface assets, two per slot, 0
                                     *   for none */
    int32_t slots;                  /**< Slots its surface assets hold */
    uint64_t slot_size;             /**< Bytes of a slot */
    box_gpu_terrain_atlas_t masks;  /**< Masks of the tiles, a cell twice as wide as high per
                                     *   slot (box_render_terrain_height_t) */
    uint32_t *mask_serials;         /**< Serials of the masks and the coarse masks copied into
                                     *   each cell, two per slot, 0 for none */
    WGPUTextureFormat mask_format;  /**< Format of the mask atlas, that of the masks */
    box_gpu_terrain_atlas_t bake;   /**< Bakes of the tiles, BOX_GPU_TERRAIN_BAKE_LAYERS layers,
                                     *   a cell per slot (box_render_terrain_bake_t); the coarse
                                     *   bake right of a bake has half as many intervals */
    struct box_gpu_terrain_bake_key_t *bake_keys; /**< What each cell was baked from, one per
                                     *   slot */
} box_gpu_terrain_mesh_t;

/** Vertex and index buffers of a mesh */
typedef struct box_gpu_mesh_t {
    WGPUBuffer surface_assets;      /**< Surface assets the shaders read, one vec4 without any */
    uint64_t surface_asset_size;    /**< Bytes of the surface assets */
    bool assets;                    /**< The mesh has surface assets, so its draws bind them */
    WGPUBuffer buffer;              /**< Mesh pool page buffer with the vertices and indices */
    int32_t page;                   /**< Page of the mesh pool */
    uint64_t offset;                /**< Offset of the vertices in the page buffer */
    uint64_t alloc_size;            /**< Bytes allocated from the page */
    uint64_t vertex_size;           /**< Bytes of the vertices */
    uint64_t index_offset;          /**< Offset of the indices in the page buffer */
    uint64_t index_size;            /**< Bytes of the indices */
    uint64_t data_offset;           /**< Offset of the per vertex data stream in the page
                                     *   buffer, two vec4 per vertex, after the vertices */
    uint64_t data_size;             /**< Bytes of the per vertex data stream, 0 for a mesh
                                     *   without data, whose draws bind no data stream */
    uint64_t id;                    /**< Id unique to this mesh, unlike its reusable handle */
    uint32_t index_count;           /**< Indices to draw */
    WGPUBindGroup wire;             /**< Vertices and indices as the storage buffers of a wire
                                     *   draw (debug_wire.wgsl), NULL until the first one */
    WGPUBindGroup wire_data;        /**< wire with the per vertex data, of the wire draws of
                                     *   vs_wind_data, NULL until the first one or without data */
    WGPUBuffer adjacency;           /**< Indices then edge adjacency of the wire draws, one
                                     *   uint32_t each per index (box_gpu_debug_adjacency),
                                     *   NULL when the mesh is not wireable */
    bool wireable;                  /**< The vertices and the adjacency fit in a storage buffer
                                     *   binding, so the mesh can be wired */
    bool wire_reported;             /**< The error of a mesh that is not wireable was logged */
    float center[3];                /**< Center of the box around the vertex positions */
    float extent[3];                /**< Half size of the box around the vertex positions */
    box_gpu_terrain_mesh_t terrain; /**< Grid mesh of terrain tiles: its slots and atlases */
} box_gpu_mesh_t;

/** Layers of the bake atlas of a terrain grid mesh: the albedo with the occlusion, the normal
 * with the roughness and metallic, and the sun and the ambient occlusion of the heights */
#define BOX_GPU_TERRAIN_BAKE_LAYERS (3)

/** Format of the layers of the bake atlas of a terrain grid mesh */
#define BOX_GPU_TERRAIN_BAKE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** What a cell of the bake atlas of a terrain grid mesh was baked from */
typedef struct box_gpu_terrain_bake_key_t {
    uint32_t serials[4];            /**< Serials of the heights, the rough heights, the masks
                                     *   and the coarse masks copied into the slot */
    uint64_t material;              /**< Hash of the material group and the layer values */
    uint32_t sun;                   /**< Quantized direction of the sun, 0 for none */
    uint32_t baked;                 /**< 1 once the cell holds a bake */
} box_gpu_terrain_bake_key_t;

/** Frames the CPU may submit before it waits for the GPU to finish the oldest */
#define BOX_GPU_FRAMES_IN_FLIGHT (2)

/** A free range of a page of the mesh pool */
typedef struct box_gpu_mesh_range_t {
    uint64_t offset;                /**< Offset of the range in the page buffer */
    uint64_t size;                  /**< Bytes of the range */
} box_gpu_mesh_range_t;

/** A buffer of the mesh pool that meshes take ranges of */
typedef struct box_gpu_mesh_page_t {
    WGPUBuffer buffer;              /**< The buffer, NULL when it could not be created */
    uint64_t size;                  /**< Bytes of the buffer */
    ecs_vec_t free;                 /**< box_gpu_mesh_range_t, the free ranges by offset */
} box_gpu_mesh_page_t;

/** A sampler of the backend with the state it was created with */
typedef struct box_gpu_sampler_t {
    WGPUAddressMode address[3];     /**< Address modes along u, v and w */
    WGPUFilterMode mag;             /**< Magnification filter */
    WGPUFilterMode min;             /**< Minification filter */
    WGPUMipmapFilterMode mip;       /**< Filter between mip levels */
    float lod_min;                  /**< Lowest level of detail */
    float lod_max;                  /**< Highest level of detail */
    WGPUCompareFunction compare;    /**< Comparison of a comparison sampler */
    uint32_t anisotropy;            /**< Maximum anisotropic samples */
    WGPUSampler sampler;            /**< The sampler */
} box_gpu_sampler_t;

/** A texture of one texel per layer, bound where a feature has no texture of its own */
typedef struct box_gpu_placeholder_t {
    WGPUTextureFormat format;       /**< Format of the texture */
    WGPUTextureViewDimension dimension; /**< Dimension of the view, 2D when undefined */
    WGPUTextureUsage usage;         /**< Usage besides TextureBinding, such as StorageBinding */
    uint32_t layers;                /**< Array layers, 1 when 0 */
    uint32_t size;                  /**< Bytes of the texel, 0 for a texel of zeros */
    union {                         /**< Value of every texel, size bytes of it */
        uint8_t u8[16];             /**< As bytes */
        uint16_t u16[8];            /**< As 16 bit channels, such as halfs */
        uint32_t u32[4];            /**< As 32 bit unsigned channels */
        float f32[4];               /**< As 32 bit float channels */
    } texel;
} box_gpu_placeholder_t;

/** A placeholder texture of the backend with the description it was created for */
typedef struct box_gpu_placeholder_entry_t {
    box_gpu_placeholder_t desc;     /**< Its description */
    WGPUTexture texture;            /**< The texture */
    WGPUTextureView view;           /**< Its view */
} box_gpu_placeholder_entry_t;

/** Color space the mip levels of a texture are averaged in */
typedef enum box_gpu_mip_space_t {
    BOX_GPU_MIP_UNKNOWN,            /**< No layer bound the texture yet */
    BOX_GPU_MIP_LINEAR,             /**< As stored, for the ORM, normal and distance layers */
    BOX_GPU_MIP_SRGB                /**< In linear light through the sRGB view, for the color
                                     *   layers */
} box_gpu_mip_space_t;

/** A sampled texture with its mip chain and the two views the layers bind */
typedef struct box_gpu_texture_t {
    WGPUTexture texture;            /**< The texture */
    WGPUTextureView linear;         /**< View of every mip level as stored */
    WGPUTextureView srgb;           /**< View of every mip level decoded from sRGB, as stored
                                     *   for a format without an sRGB variant */
    WGPUTextureFormat format;       /**< Format of the texture, BOX_GPU_TEXTURE_FORMAT or
                                     *   BOX_GPU_TEXTURE_SINGLE for an uploaded image */
    uint32_t width;                 /**< Width of the first level */
    uint32_t height;                /**< Height of the first level */
    uint32_t mips;                  /**< Mip levels of the texture */
    uint32_t serial;                /**< Serial of the image it holds, unique across textures,
                                     *   which the blend arrays and groups compare */
    box_gpu_mip_space_t space;      /**< Space of the generated levels or of the layer that
                                     *   binds it */
    bool mipped;                    /**< The levels below the first were generated */
    bool single;                    /**< BOX_GPU_TEXTURE_SINGLE, whose levels average stored
                                     *   values */
    bool output;                    /**< The output of a texture graph (box_gpu_texture_output),
                                     *   not an uploaded image */
} box_gpu_texture_t;

/** Textures of the key of a material group: the layers, then the foam texture of a water batch */
#define BOX_GPU_MATERIAL_TEXTURES (BOX_RENDER_TEXTURE_SLOTS + 1)

/** Bind group of the texture layers and sampler of a batch, cached by its key */
typedef struct box_gpu_material_t {
    uint32_t textures[BOX_GPU_MATERIAL_TEXTURES]; /**< Texture handles of the layers, then of
                                     *   the foam texture of a water batch, 0 for the default */
    uint32_t wrap;                  /**< TextureWrap of the sampler */
    uint32_t anisotropy;            /**< Anisotropic samples of the sampler */
    WGPUBindGroup group;            /**< The bind group */
    struct box_gpu_material_t *next; /**< Next material with the same hash */
} box_gpu_material_t;

/** Slices a texture array of the blends and layers holds at most: the heights of the kinds of
 * a TileTerrain followed by the maps of the layers of a TextureLayers */
#define BOX_GPU_ARRAY_SLICES (BOX_RENDER_BLEND_SLICES + BOX_RENDER_LAYERS * BOX_RENDER_LAYER_MAPS)

/** Map of a texture array of the layers of a TextureLayers, the maps of each layer (and the
 * heights of a TextureBlend before them) as stored, a slice default of white or a flat normal */
#define BOX_GPU_LAYER_MAP (BOX_RENDER_BLEND_SOURCES)

/** A texture array of one map of the layers of TextureBlend batches, a slice per layer, shared
 * by every blend with the same sources; or of the maps of the layers of TextureLayers batches */
typedef struct box_gpu_blend_array_t {
    uint32_t map;                   /**< BOX_RENDER_BLEND_ALBEDO, _ORM, _NORMAL, _HEIGHT or
                                     *   BOX_GPU_LAYER_MAP */
    uint32_t count;                 /**< Slices */
    uint32_t quality;               /**< Largest dimension of a slice */
    uint32_t flat;                  /**< Slices whose default is a flat normal, bit per slice,
                                     *   else white */
    uint32_t sources[BOX_GPU_ARRAY_SLICES]; /**< Texture handle of each slice, 0 for the
                                     *   default of the slice */
    uint32_t serials[BOX_GPU_ARRAY_SLICES]; /**< Serial of the image of each source it was
                                     *   built from, 0 for none: another serial rebuilds it */
    uint32_t version;               /**< Builds of the array, which the bind groups compare */
    WGPUTexture texture;            /**< The array, BOX_GPU_TEXTURE_FORMAT */
    WGPUTextureView view;           /**< 2D array view of every level, decoded from sRGB for the
                                     *   albedo */
    uint64_t bytes;                 /**< Bytes of the array with its mip levels */
    int32_t refs;                   /**< Bind groups that bind it */
    int64_t used;                   /**< Frame of the last packet that drew with it */
    struct box_gpu_blend_array_t *next; /**< Next array */
} box_gpu_blend_array_t;

/** Bind group of the texture_blend variant of the mesh pipeline: the arrays of the layers, the
 * mask, the emissive layer, the sampler and the uniforms of the layers. The heights array is
 * only made with a contrast above 0, else the group binds blend_flat_heights */
typedef struct box_gpu_blend_group_t {
    box_render_texture_blend_t blend; /**< The blend it binds */
    uint32_t emissive;              /**< Texture handle of the emissive layer, 0 for none */
    uint32_t wrap;                  /**< TextureWrap of the sampler */
    uint32_t anisotropy;            /**< Anisotropic samples of the sampler */
    box_gpu_blend_array_t *arrays[BOX_RENDER_BLEND_SOURCES]; /**< Its arrays, referenced, the
                                     *   heights NULL with a contrast of 0 */
    uint32_t versions[BOX_RENDER_BLEND_SOURCES]; /**< Versions of the arrays it binds */
    uint32_t mask_serial;           /**< Serial of the image of the mask it binds */
    uint32_t emissive_serial;       /**< Serial of the image of the emissive layer it binds */
    uint32_t bake_serial;           /**< Version of the bake atlas of a terrain blend it binds */
    box_render_grass_far_t grass;   /**< Far field of the Grass on a terrain blend its uniforms
                                     *   hold, all zero without one */
    WGPUBuffer uniforms;            /**< BlendUniforms of mesh.wgsl */
    WGPUBindGroup group;            /**< The bind group, NULL until made */
    int64_t used;                   /**< Frame of the last packet that drew with it */
    int64_t checked;                /**< Frame its arrays and images were last checked */
    int64_t bound;                  /**< Frame its bind group was last made, which the layers
                                     *   groups that extend it compare */
    uint32_t seen_textures;         /**< Texture serial of the backend when its arrays and
                                     *   images were last compared and found current, 0 for
                                     *   never */
    uint32_t seen_meshes;           /**< Mesh serial of the backend at that check */
    struct box_gpu_blend_group_t *next; /**< Next group */
} box_gpu_blend_group_t;

/** Uniform buffer of the values of one TextureLayer entity (TextureLayer of mesh_layers.wgsl),
 * shared by every layers group that binds the entity, written when its values change */
typedef struct box_gpu_layer_buffer_t {
    ecs_entity_t entity;            /**< The layer entity */
    box_render_texture_layer_t values; /**< Values last written */
    WGPUBuffer buffer;              /**< The uniform buffer */
    int64_t used;                   /**< Frame of the last packet that drew with it */
    struct box_gpu_layer_buffer_t *next; /**< Next buffer */
} box_gpu_layer_buffer_t;

/** What a layers group binds: the group of the batch without its layers (its textures or its
 * TextureBlend) and its layers, zeroed before it is filled so it compares as bytes */
typedef struct box_gpu_layer_key_t {
    uint32_t blend;                 /**< 1 for a TextureBlend batch, whose blend group it extends,
                                     *   0 for the material group of the plain variant */
    uint32_t textures[BOX_GPU_MATERIAL_TEXTURES]; /**< Texture handles of the plain variant */
    uint32_t wrap;                  /**< TextureWrap of the sampler */
    uint32_t anisotropy;            /**< Anisotropic samples of the sampler */
    box_render_texture_blend_t record; /**< The TextureBlend of a blend batch */
    uint32_t emissive;              /**< Emissive handle of a blend batch */
    uint32_t pad;                   /**< Unused, zero */
    ecs_entity_t entities[BOX_RENDER_LAYERS]; /**< Layer entities of the slots, 0 for none */
    uint32_t maps[BOX_RENDER_LAYERS][BOX_RENDER_LAYER_MAPS]; /**< Texture handles of the maps */
    uint32_t count;                 /**< Slots of the layers */
    uint32_t quality;               /**< Largest dimension of a slice */
} box_gpu_layer_key_t;

/** Bind group of the layers variant of the mesh pipelines: the entries of the material or blend
 * group of the batch, the texture array of the layer maps and the uniform buffer of each layer */
typedef struct box_gpu_layer_group_t {
    box_gpu_layer_key_t key;        /**< What it binds */
    box_gpu_blend_array_t *array;   /**< Array of the layer maps (after the heights of a blend),
                                     *   referenced */
    uint32_t version;               /**< Version of the array it binds */
    int64_t base;                   /**< Frame the blend group whose entries it binds was
                                     *   bound (box_gpu_blend_group_t.bound), 0 for the plain
                                     *   variant */
    uint32_t serials[BOX_GPU_MATERIAL_TEXTURES]; /**< Serials of the images of the textures of
                                     *   the plain variant it binds */
    WGPUBuffer buffers[BOX_RENDER_LAYERS]; /**< Layer buffers it binds */
    WGPUBindGroup group;            /**< The bind group, NULL until made */
    int64_t used;                   /**< Frame of the last packet that drew with it */
    int64_t checked;                /**< Frame it was last checked */
    uint32_t seen_textures;         /**< Texture serial of the backend when its array and images
                                     *   were last compared and found current, 0 for never */
    struct box_gpu_layer_group_t *next; /**< Next group */
} box_gpu_layer_group_t;

/** Streams an instance bind group binds, by its layout */
typedef enum box_gpu_instance_binds_t {
    BOX_GPU_INSTANCE_TRANSFORMS = 0, /**< transform_layout: transforms, surface assets, surfaces */
    BOX_GPU_INSTANCE_ALL = 1,       /**< instance_layout: every stream and the material table */
    BOX_GPU_INSTANCE_MATERIALS = 2  /**< material_instance_layout: all but the frame stream */
} box_gpu_instance_binds_t;

/** Bind group of an instance page with the surface assets of a mesh that has them */
typedef struct box_gpu_instance_group_t {
    uint32_t mesh;                  /**< Handle of the mesh */
    int32_t binds;                  /**< box_gpu_instance_binds_t, the layout it is made for */
    WGPUBuffer assets;              /**< Surface assets of the mesh it binds, held */
    WGPUBindGroup group;            /**< The bind group */
} box_gpu_instance_group_t;

/** A buffer the main thread created by handle */
typedef struct box_gpu_buffer_t {
    WGPUBuffer buffer;              /**< The buffer */
    uint64_t size;                  /**< Bytes of the buffer */
    uint32_t usage;                 /**< box_render_buffer_usage_t flags */
    WGPUBindGroup instances;        /**< Binds the streams of the instance page whose transform
                                     *   stream it is for the draws of meshes without surface
                                     *   assets (instance_layout), made on use */
    WGPUBindGroup transforms;       /**< The same without the shading stream, for the passes
                                     *   that read no material (transform_layout) */
    WGPUBindGroup materials;        /**< The same without the frame stream, for the wire draws
                                     *   of the batches with a WindSway (material_instance_layout) */
    ecs_vec_t mesh_groups;          /**< box_gpu_instance_group_t, binds the page with the
                                     *   surface assets of a mesh that has them, made on use */
    int64_t counted;                /**< History ranges pass that last counted its words */
    uint64_t version;               /**< Write that last changed it, unique across buffers */
    WGPUBuffer composed;            /**< World records the compose pass writes from a transform
                                     *   or frame stream of a mover page, which the passes bind in
                                     *   place of the stream; NULL for any other buffer */
    box_gpu_group_t compose_group;  /**< Binds the streams of its mover page to the compose pass,
                                     *   kept on its transform stream */
    uint8_t *mirror;                /**< The bytes the uploads wrote into a buffer of at most
                                     *   BOX_GPU_UPLOAD_MIRROR bytes, so an upload of the bytes
                                     *   it holds is not written; NULL until its first upload */
    uint32_t *mirror_known;         /**< Bit per 4 bytes of mirror: an upload wrote them */
    uint64_t mirror_version;        /**< version after the last upload: a later write of
                                     *   another kind makes the mirror unknown again */
} box_gpu_buffer_t;

/** Bytes of the largest buffer whose uploads are mirrored on the CPU (box_gpu_upload) */
#define BOX_GPU_UPLOAD_MIRROR ((uint64_t)1 << 20)

/** How box_gpu_copy runs a copy of a packet */
typedef enum box_gpu_copy_mode_t {
    BOX_GPU_COPY_SKIP,              /**< Invalid or empty, not run */
    BOX_GPU_COPY_DIRECT,            /**< From the source buffer into the destination buffer */
    BOX_GPU_COPY_STAGED             /**< Through the staging buffer: source and destination are
                                     *   the same buffer, or another copy of the packet writes a
                                     *   range of the source it reads */
} box_gpu_copy_mode_t;

/** Range a copy of a packet writes, sorted by buffer and offset to find the copies whose source
 * another copy writes */
typedef struct box_gpu_copy_write_t {
    uint32_t buffer;                /**< Handle of the buffer written */
    uint64_t start;                 /**< First byte written */
    uint64_t end;                   /**< Byte past the last one written, then the largest end
                                     *   of the ranges of the buffer up to this one */
} box_gpu_copy_write_t;

/** Levels of a depth pyramid at most, enough for a 16384 pixel axis */
#define BOX_GPU_HIZ_LEVELS (15)

/** Levels of a depth pyramid one dispatch of the pyramid shader writes */
#define BOX_GPU_HIZ_STEP (4)

/** Depth pyramid of a render size: power of two levels, each texel the farthest depth below it.
 *
 * The views of every target of that render size share it; a view builds it from its own depth
 * right before its late cull phase reads it.
 */
typedef struct box_gpu_hiz_t {
    uint32_t width;                 /**< Width of the first level, a power of two */
    uint32_t height;                /**< Height of the first level, a power of two */
    uint32_t levels;                /**< Levels down to one texel */
    int64_t stamp;                  /**< Cull pass the pyramid was last used in */
    int64_t freeze;                 /**< Frame that captured the camera of the frozen view whose
                                     *   pyramid it is, which is built once, 0 for the others */
    bool built;                     /**< The pyramid was built */
    WGPUTexture texture;            /**< R32Float texture with every level */
    WGPUTextureView view;           /**< View of every level, read by the cull pass */
    WGPUTextureView mips[BOX_GPU_HIZ_LEVELS]; /**< View of each level */
    WGPUBindGroup reduce[BOX_GPU_HIZ_LEVELS]; /**< Reduces the level below into each level */
    box_gpu_group_t first;          /**< Reduces the depth into its first levels, made on use */
} box_gpu_hiz_t;

/** A buffer of history words, at most one storage binding window large */
typedef struct box_gpu_hiz_page_t {
    WGPUBuffer buffer;              /**< The words, zero when created */
    uint32_t capacity;              /**< Words of the buffer */
    uint32_t used;                  /**< Words handed out to ranges */
    box_gpu_group_t group;          /**< Binds the words and the pyramid for the cull pass */
} box_gpu_hiz_page_t;

/** Which instances a view drew in its previous frame, one word per instance slot.
 *
 * Each instance page the view draws from has a range of words indexed by page slot, 0 for an
 * instance that was drawn, which grows with the page.
 *
 * A range is only a guess for the early phase: after a slot moved, a run of a batch moved to
 * other slots (it reads the words those slots had) or a page was replaced, the late phase still
 * tests and draws every instance the early phase missed.
 */
typedef struct box_gpu_cull_history_t {
    ecs_vec_t pages;                /**< box_gpu_hiz_page_t, each bound whole as storage */
    ecs_map_t ranges;               /**< Instance page handle to page, offset and words */
    int64_t stamp;                  /**< Cull pass the view was last culled in */
} box_gpu_cull_history_t;

/** Frustums of a cull group at most, one bit each of the u32 mask of a job */
#define BOX_GPU_CULL_GROUP_VIEWS (32)

/** Flag of a frustum that draws only shadow casters: opaque mesh batches that cast shadows */
#define BOX_GPU_CULL_CASTERS (1u << 0)

/** Flag of a frustum that tests the smallest projected size */
#define BOX_GPU_CULL_SIZE (1u << 1)

/** Flag of a frustum with an occlusion history, culled in an early and a late phase */
#define BOX_GPU_CULL_HISTORY (1u << 2)

/** Flag of a frustum of probe captures: the batches baked into the captures */
#define BOX_GPU_CULL_BAKE (1u << 3)

/** Flag of a frustum that draws nothing, a camera without a depth range */
#define BOX_GPU_CULL_EMPTY (1u << 4)

/** Flag of a frustum of a planar reflection: the 3D meshes of the scene and of its view that
 * are not transmissive, without occlusion */
#define BOX_GPU_CULL_REFLECT (1u << 5)

/** Flag of a frustum that skips the batches whose world bounds (box_render_batch_t.bounds) are
 * outside it or too small in it, CullSettings.bounds */
#define BOX_GPU_CULL_BOUNDS (1u << 6)

/** Bytes between the uniforms of two dispatches, the dynamic offset alignment of webgpu */
#define BOX_GPU_CULL_STRIDE (256)

/** Invocations of a workgroup of the cull shader */
#define BOX_GPU_CULL_GROUP (64)

/** Words of the indexed indirect draw arguments of one draw */
#define BOX_GPU_DRAW_ARGS (5)

/** Scan words of a workgroup of a parallel dispatch: two mask words and its count or offset */
#define BOX_GPU_CULL_SCAN_WORDS (3)

/** Phase of a dispatch without occlusion: draw what is in the frustum */
#define BOX_GPU_CULL_PHASE_ALL (0)

/** Phase that draws what is in the frustum and was drawn the previous frame */
#define BOX_GPU_CULL_PHASE_EARLY (1)

/** Phase that draws what is in the frustum, not hidden and not drawn early */
#define BOX_GPU_CULL_PHASE_LATE (2)

/** Bytes of the frustums of a cull group in the uniforms, a multiple of the uniform stride */
#define BOX_GPU_CULL_FRUSTUMS_SIZE \
    ((uint32_t)sizeof(box_gpu_cull_frustum_t) * BOX_GPU_CULL_GROUP_VIEWS)

/** A frustum the cull pass tests instances against: a view, or a cascade of its shadows */
typedef struct box_gpu_cull_view_t {
    ecs_entity_t view;              /**< Entity of the view */
    int32_t slot;                   /**< Slot of the view in the view buffer */
    int32_t cascade;                /**< Cascade of its shadow map, -1 for the view itself */
    int32_t first_draw;             /**< First of its draws */
    int32_t draw_count;             /**< Batches it draws */
    uint32_t flags;                 /**< BOX_GPU_CULL_CASTERS, _SIZE, _HISTORY, _BAKE, _EMPTY */
    uint32_t counter;               /**< Index of its counters */
    box_gpu_hiz_t *hiz;             /**< Pyramid of a view that culls by occlusion, else NULL */
    bool report;                    /**< Its counts become the CullStatus, false for captures */
    int32_t skipped;                /**< Batches it does not draw by their bounds */
    int32_t skipped_untested;       /**< Instances of those without a job, which count as tested
                                     *   and frustum culled; the job of the frustum with a
                                     *   history still runs, so the GPU counts those */
} box_gpu_cull_view_t;

/** Key of a cull view in box_gpu_cull_t::view_index, by its slot and cascade */
#define BOX_GPU_CULL_VIEW_KEY(slot, cascade) \
    (((uint64_t)(uint32_t)(slot) << 32) | (uint64_t)(uint32_t)(cascade))

/** A batch a cull view draws: where its visible instances and its draw arguments are */
typedef struct box_gpu_cull_draw_t {
    int32_t batch;                  /**< Index of the batch in the packet */
    uint32_t args;                  /**< Index of its indexed indirect draw arguments */
    uint32_t late;                  /**< Arguments of its late phase, UINT32_MAX for none */
    uint32_t page;                  /**< Page that holds its visible slots */
    uint32_t base;                  /**< First of its entries in the visible slots of the page */
    uint32_t first;                 /**< First slot of the instances it tests in the instance
                                     *   page, unused when its batch is listed */
    uint32_t count;                 /**< Instances it tests */
    bool skip;                      /**< Its cull view skips the batch by its bounds: a pass
                                     *   records no draw but requests its pipelines, as when it
                                     *   draws no instance. Only the frustum with a history has
                                     *   arguments for it, else args and late are UINT32_MAX */
    uint32_t lod;                   /**< First draw arguments of its levels of detail,
                                     *   UINT32_MAX for a draw at level 0 only: levels for the
                                     *   early or only phase, then with a late phase levels for
                                     *   the late phase and levels for both (merged) */
    uint32_t lod_base;              /**< First entry of its levels in the visible slots of the
                                     *   page: levels runs of lod_stride entries for the early
                                     *   or only phase, then with a late phase levels runs of
                                     *   count entries for the late phase */
    uint32_t lod_stride;            /**< Entries of a run of the early or only phase, count, or
                                     *   twice count with a late phase, which appends to it */
    int32_t levels;                 /**< Levels it draws, 0 for none */
    bool merged;                    /**< The late phase ran, so the merged arguments draw what
                                     *   both phases kept */
    uint32_t meshes[BOX_LOD_LEVELS_MAX]; /**< Mesh handle of each of its levels */
} box_gpu_cull_draw_t;

/** A dispatch of the cull pass: the parallel job of a batch of a group and phase, with the
 * frustums that draw it, or an ordered dispatch over the jobs of one instance page */
typedef struct box_gpu_cull_dispatch_t {
    uint32_t buffer;                /**< Handle of the instance page */
    uint32_t groups;                /**< Workgroups to dispatch */
    bool ordered;                   /**< One invocation per job keeps the order of its slots */
    bool late;                      /**< Runs after the early draw, against the pyramid */
    uint32_t page;                  /**< Page that holds the visible slots of its jobs */
    WGPUBindGroup history;          /**< History page and pyramid, NULL for those of the group */
    uint32_t first;                 /**< Its job */
    uint32_t uniform;               /**< Byte offset of the uniforms of an ordered dispatch */
    uint32_t mask;                  /**< Frustums of the group that draw a parallel job */
    int32_t first_entry;            /**< First of the draws of its frustums in entries, in the
                                     *   order of their bits */
    uint32_t scan;                  /**< First scan word of a parallel job, then those of each
                                     *   of its frustums in the order of their bits */
} box_gpu_cull_dispatch_t;

/** The parallel jobs of one cull group, phase and page that one cull_scan and one cull_write
 * dispatch finish, per (job, frustum) entry */
typedef struct box_gpu_cull_table_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t uniform;               /**< Byte offset of its uniforms in the uniform buffer */
    uint32_t buffer;                /**< An instance page of its jobs, for group 1 */
    uint32_t entries;               /**< (job, frustum) entries, the workgroups of cull_scan */
    uint32_t groups;                /**< Workgroups of its jobs, those of cull_write */
} box_gpu_cull_table_t;

/** One cull_instances dispatch over consecutive parallel jobs of a table that share an
 * instance page and a history */
typedef struct box_gpu_cull_run_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t uniform;               /**< Its part of the workgroup list, then the byte offset of
                                     *   its uniforms */
    uint32_t buffer;                /**< Instance page of its jobs, bound as group 1 */
    WGPUBindGroup history;          /**< History page and pyramid, NULL for those of the group */
    uint32_t groups;                /**< Workgroups of its jobs */
} box_gpu_cull_run_t;

/** Range of instances of one batch the cull shader tests, as in Job of cull.wgsl */
typedef struct box_gpu_cull_job_t {
    uint32_t first;                 /**< First slot in the instance page */
    uint32_t count;                 /**< Slots to test */
    uint32_t args;                  /**< Draw arguments of an ordered job */
    uint32_t base;                  /**< First entry an ordered job writes in the visible slots */
    float center[3];                /**< Center of the mesh bounds */
    uint32_t history;               /**< First history word of its page, UINT32_MAX for none */
    float extent[3];                /**< Half size of the mesh bounds */
    uint32_t list;                  /**< 1 when first indexes the slot lists, 0 for a range */
    uint32_t mask;                  /**< Frustums of its group that draw a parallel job */
    uint32_t fixture;               /**< 1 for a batch of LightFixture shapes: a frustum with a
                                     *   light inside the world box of an instance skips it */
    uint32_t exclude;               /**< Page slot plus one of the instance no frustum of the
                                     *   group draws, the shape of a planar reflection, 0 for
                                     *   none */
    uint32_t reach;                 /**< Bits of the float world distance the vertices of a
                                     *   batch with a WindSway move at most, which the world box
                                     *   of each instance grows by; 0 for other batches */
    float range[4];                 /**< DrawRange near, far and fade of the batch, all 0 for
                                     *   none: the instances out of range from the camera of the
                                     *   uniforms are culled; w: levels a level job adds to the
                                     *   level the camera picks, without a crossfade */
} box_gpu_cull_job_t;

/** Workgroups along x of a cull_lod dispatch at most; each one strides over the instances */
#define BOX_GPU_CULL_LOD_PARTS (256)

/** Jobs of a cull_lod dispatch at most, its workgroups along y: the WebGPU dispatch size limit */
#define BOX_GPU_CULL_LOD_JOBS (65535)

/** A job of the cull_lod dispatch: sorts the instances one draw of a cull view kept in a phase
 * into the runs of its levels (cull_lod of cull.wgsl). Uses the fields of a job as follows.
 *
 * first is the first visible entry of the draw, count its instances at most, args its draw
 * arguments, center and extent the bounds of its mesh, mask its levels; base is the first
 * visible entry of its level runs, history the entries of a run and list the first draw
 * arguments of its levels. fixture is the first merged arguments plus one, 0 for none, and for
 * a late job exclude is the first entry of the early runs plus one and reach their entries, which
 * it appends to at the merged count. range is the DrawRange of a batch with one, whose passes
 * dither, so its instances crossfade between levels (LodSettings.fade); 0 for the others. */
typedef struct box_gpu_cull_lod_job_t {
    box_gpu_cull_job_t job;         /**< The job as the shader reads it */
    int32_t group;                  /**< Index of its cull group */
    bool late;                      /**< Runs after the late cull phase */
    uint32_t page;                  /**< Page that holds the visible slots of the draw */
    uint32_t buffer;                /**< Handle of the instance page of the draw */
} box_gpu_cull_lod_job_t;

/** One cull_lod dispatch over consecutive level jobs of a cull group and phase that share a
 * page and an instance page */
typedef struct box_gpu_cull_lod_t {
    int32_t group;                  /**< Index of the cull group */
    bool late;                      /**< Phase of its jobs */
    uint32_t page;                  /**< Page of its jobs */
    uint32_t buffer;                /**< Instance page of its jobs, bound as group 1 */
    uint32_t first;                 /**< Its first job in lod_jobs */
    uint32_t count;                 /**< Its jobs, the workgroups along y */
    uint32_t parts;                 /**< Workgroups along x */
    uint32_t uniform;               /**< Byte offset of its uniforms */
} box_gpu_cull_lod_t;

/** A frustum of a cull group in the uniforms, as in Frustum of cull.wgsl */
typedef struct box_gpu_cull_frustum_t {
    vec4 planes[6];                 /**< World space planes, inside where non negative */
    vec4 clip_w;                    /**< Row of the view projection that gives clip w */
    vec4 size;                      /**< Pixels per unit at w 1, smallest size, w guard, unused */
    uint32_t flags[4];              /**< Index of its counters, its flags, two unused */
    vec4 light;                     /**< World position of the light of a shadow tile, w 1, w 0
                                     *   for a frustum without a light */
} box_gpu_cull_frustum_t;

/** A frustum a cull group is built with */
typedef struct box_gpu_cull_desc_t {
    ecs_entity_t view;              /**< Entity of the view it culls for, 0 for captures */
    int32_t slot;                   /**< Slot of the view in the view buffer */
    int32_t cascade;                /**< Cascade of its shadow map, -1 for the view itself */
    int32_t index;                  /**< Index of the view in the packet, whose own batches it
                                     *   draws, -1 for none */
    uint32_t flags;                 /**< BOX_GPU_CULL_CASTERS, _SIZE, _HISTORY, _BAKE, _EMPTY */
    bool report;                    /**< Its counts become the CullStatus of the view */
    box_gpu_cull_frustum_t frustum; /**< Its planes and smallest size */
} box_gpu_cull_desc_t;

/** Uniforms of one cull dispatch, as in Cull of cull.wgsl; the frustums of its group are
 * bound next to them */
typedef struct box_gpu_cull_uniforms_t {
    uint32_t jobs[4];               /**< First job, jobs, phase, frustum of an ordered dispatch */
    mat4 view_proj;                 /**< World to clip space of the view */
    uint32_t hiz[4];                /**< Pyramid width, height and levels, 0 levels for none */
    uint32_t scan[4];               /**< Table entries, their count, workgroup list, workgroups */
    float camera[4];                /**< World position of the camera that picks the levels of
                                     *   detail and that the draw ranges are measured from, w 1,
                                     *   w 0 for a group without a camera, which culls no
                                     *   instance by its range */
    float lod[4];                   /**< LodSettings.fade, then the distance at which level i
                                     *   starts for levels 1 to 3, LodSettings.distances */
    int32_t origin[4];              /**< The render origin, which the world positions are
                                     *   relative to, as box_gpu_origin_split packs it */
} box_gpu_cull_uniforms_t;

/** The frustums one pass of the cull shader tests together: a view of a target and the
 * cascades of its shadows, frustum 0 being the view, or the frustum of probe captures */
typedef struct box_gpu_cull_group_t {
    int32_t slot;                   /**< Slot of its view in the view buffer */
    int32_t first_view;             /**< First of its cull views */
    int32_t view_count;             /**< Its cull views, at most BOX_GPU_CULL_GROUP_VIEWS */
    int32_t first_dispatch;         /**< First of its dispatches */
    int32_t dispatch_count;         /**< Its dispatches, parallel jobs and ordered ones */
    uint32_t frustums;              /**< Byte offset of its frustums in the uniform buffer */
    bool occlusion;                 /**< A frustum has a history: an early and a late phase */
    box_gpu_cull_uniforms_t base;   /**< Uniforms of its view: view projection and pyramid */
    WGPUBindGroup history;          /**< History and pyramid of its view, or the empty ones */
} box_gpu_cull_group_t;

/** What a view culled in a target, kept until its counters are read back */
typedef struct box_gpu_cull_record_t {
    ecs_entity_t view;              /**< Entity of the view */
    int32_t tested;                 /**< Instances it tested */
    int32_t untested;               /**< Instances of the batches it skipped by their bounds
                                     *   without testing them, frustum culled */
    int32_t skipped;                /**< Batches it skipped by their bounds */
    int32_t casters_skipped;        /**< Batches its cascades skipped by their bounds */
    uint32_t counter;               /**< Index of its counters */
} box_gpu_cull_record_t;

/** The transmissive instances of a view in a frame and how many of them its cull pass kept */
typedef struct box_gpu_cull_glass_t {
    ecs_entity_t view;              /**< Entity of the view */
    int64_t frame;                  /**< Frame of the packet */
    int32_t tested;                 /**< Transmissive instances the view tested */
    int32_t visible;                /**< Those its cull pass drew */
    int32_t first;                  /**< First of its draw arguments in glass_args of a copy */
    int32_t count;                  /**< Its draw arguments there */
} box_gpu_cull_glass_t;

/** State of a readback of the backend: a mappable copy of what its passes wrote */
typedef enum box_gpu_readback_state_t {
    BOX_GPU_READBACK_FREE,          /**< Unused */
    BOX_GPU_READBACK_RECORDING,     /**< The passes of the packet being rendered write into it */
    BOX_GPU_READBACK_WRITTEN,       /**< Submitted, resolved or copied a packet later */
    BOX_GPU_READBACK_COPIED,        /**< The copy is recorded, mapped once it was submitted */
    BOX_GPU_READBACK_MAPPING,       /**< Waiting for the map (box_gpu_readback_map) */
    BOX_GPU_READBACK_MAPPED,        /**< Mapped, the copy can be read */
    BOX_GPU_READBACK_FAILED         /**< The map failed */
} box_gpu_readback_state_t;

/** A copy of the cull counters of a target on its way back to the main thread */
typedef struct box_gpu_cull_readback_t {
    WGPUBuffer buffer;              /**< Mappable copy of the counters */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes copied into it */
    int32_t state;                  /**< box_gpu_readback_state_t */
    int64_t frame;                  /**< Frame of the packet */
    ecs_vec_t records;              /**< box_gpu_cull_record_t of the views */
    uint64_t stamp_offset;          /**< Byte offset of the timestamps after the counters */
    uint32_t stamps;                /**< Timestamp pairs of its cull passes, 0 for none */
    ecs_vec_t view_args;            /**< uint32_t, draw arguments the views drew with */
    ecs_vec_t shadow_args;          /**< uint32_t, draw arguments the cascades drew with */
    ecs_vec_t glass;                /**< box_gpu_cull_glass_t of the views with transmissive
                                     *   draws, visible not yet counted */
    ecs_vec_t glass_args;           /**< uint32_t, draw arguments of those draws, by view */
    uint64_t args_offset;           /**< Byte offset of the draw arguments after the timestamps */
    uint32_t args_words;            /**< Words of draw arguments copied, 0 for none */
} box_gpu_cull_readback_t;

/** The cluster buffer of a view in a target and the read back of the entries its pass allocated */
typedef struct box_gpu_cluster_t {
    WGPUBuffer buffer;              /**< Allocated entries, offset and count per cluster, list */
    uint64_t entries;               /**< Entries the light and probe index list holds */
    WGPUBuffer readback;            /**< Mappable copy of the allocated entries */
    int32_t state;                  /**< Free, copied, mapping, mapped or failed */
    int64_t frame;                  /**< Frame of the packet the copy was recorded in */
    int64_t stamp;                  /**< Cull pass the view last bound the buffer in */
    uint64_t copied;                /**< Entries the list held in the pass of the read back in
                                     *   flight */
    int64_t oversized;              /**< Cull pass from which every read back fit in a quarter
                                     *   of the list, -1 while one did not */
    uint64_t peak;                  /**< Most entries a pass allocated since oversized */
    bool cut;                       /**< The list is at its largest and a read back pass listed
                                     *   fewer lights or probes than reach, warned once */
} box_gpu_cluster_t;

/** The material group of a batch found earlier in a packet (box_gpu_forward_group) */
typedef struct box_gpu_forward_memo_t {
    uint64_t stamp;                 /**< gpu->forward_stamp when it was found */
    uint32_t rendering;             /**< Target being rendered then, whose image no batch samples */
    WGPUBindGroup group;            /**< The group */
} box_gpu_forward_memo_t;

/** The bytes the backend last wrote to a range of a buffer that only it writes, kept so that
 * writing the same bytes again is skipped: every write on the queue allocates a staging buffer */
typedef struct box_gpu_written_t {
    uint8_t *data;                  /**< The bytes, NULL before the first write */
    uint64_t size;                  /**< Bytes written */
    uint64_t capacity;              /**< Bytes data holds */
    uint64_t offset;                /**< Byte offset of the range in the buffer */
} box_gpu_written_t;

/** Visible slots and slot lists of a group of draws, each bound whole as storage */
typedef struct box_gpu_cull_page_t {
    WGPUBuffer visible;             /**< Slots of the visible instances of its draws */
    WGPUBuffer lists;               /**< Slots of its listed jobs in draw order */
    WGPUBuffer scan;                /**< Masks, counts and offsets of the workgroups culling it */
    uint64_t visible_size;          /**< Bytes of the visible buffer */
    uint64_t lists_size;            /**< Bytes of the list buffer */
    uint64_t scan_size;             /**< Bytes of the scan buffer */
    uint32_t scan_used;             /**< Scan words its parallel dispatches and tables use */
    uint32_t table_base;            /**< First scan word of its tables */
    ecs_vec_t table_data;           /**< uint32_t, its tables and workgroup lists */
    ecs_vec_t list_data;            /**< uint32_t, the slot lists of the target */
    box_gpu_written_t table_written; /**< Tables last written to the scan buffer */
    box_gpu_written_t list_written; /**< Slot lists last written to the list buffer */
    uint32_t used;                  /**< Visible slots its draws use in the target */
    WGPUBindGroup group;            /**< Binds the shared buffers and its own */
} box_gpu_cull_page_t;

/** Slots of one page of visible slots or history words: the 128 MiB storage binding every
 * WebGPU device supports, in 4 byte words */
#define BOX_GPU_CULL_WINDOW ((uint32_t)((128u << 20) / sizeof(uint32_t)))

/** Copies of the cull counters in flight at most */
#define BOX_GPU_CULL_READBACKS (4)

/** A batch of the packet in the order a cull group adds its draws */
typedef struct box_gpu_cull_sort_t {
    int32_t phase;                  /**< Phase of the batch, see box_gpu_cull_phase */
    int32_t batch;                  /**< Index of the batch in the packet */
    int32_t run;                    /**< Index of the run of an ordered batch in the packet, -1
                                     *   for a batch drawn whole */
    uint64_t state;                 /**< Pipeline state of an opaque mesh batch, else 0 */
    uint64_t material;              /**< Hash of its material group, else 0 */
} box_gpu_cull_sort_t;

/** Cull pass state: the frustums, draws and buffers of the target being rendered */
typedef struct box_gpu_cull_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the cull pass */
    WGPUBindGroupLayout history_layout; /**< Binds the history and pyramid of a cull view */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the cull pass */
    WGPUComputePipeline parallel;   /**< Tests one instance per invocation, NULL without shader */
    WGPUComputePipeline ordered;    /**< Tests one job per invocation, keeping slot order */
    WGPUComputePipeline scan;       /**< Turns the workgroup counts of a dispatch into offsets */
    WGPUComputePipeline write;      /**< Writes the drawn slots of a dispatch at their offsets */
    WGPUComputePipeline lod;        /**< Sorts the drawn slots of a draw into its levels */
    WGPUBindGroupLayout hiz_first_layout; /**< Binds the depth and the first level */
    WGPUSampler hiz_sampler;        /**< Nearest, clamping sampler the depth is gathered with */
    WGPUBindGroupLayout hiz_reduce_layout; /**< Binds a level and the level above it */
    WGPUPipelineLayout hiz_first_pipeline_layout; /**< Pipeline layout of the first level */
    WGPUPipelineLayout hiz_reduce_pipeline_layout; /**< Pipeline layout of the other levels */
    WGPUComputePipeline hiz_first;  /**< Reduces the depth into the first level */
    WGPUComputePipeline hiz_reduce; /**< Reduces a level into the next */
    int32_t revision;               /**< Revision of the shader the pipelines were made with */
    WGPUBuffer uniforms;            /**< box_gpu_cull_uniforms_t per dispatch */
    WGPUBuffer jobs;                /**< box_gpu_cull_job_t */
    WGPUBuffer args;                /**< Indexed indirect draw arguments, per draw */
    WGPUBuffer counters;            /**< Drawn and frustum culled instances per cull view */
    uint64_t uniforms_size;         /**< Bytes of the uniform buffer */
    uint64_t jobs_size;             /**< Bytes of the job buffer */
    uint64_t args_size;             /**< Bytes of the argument buffer */
    uint64_t counters_size;         /**< Bytes of the counter buffer */
    box_gpu_written_t uniforms_written; /**< Uniforms last written to the uniform buffer */
    box_gpu_written_t jobs_written; /**< Jobs last written to the job buffer */
    ecs_vec_t pages;                /**< box_gpu_cull_page_t, kept between targets */
    int32_t page_count;             /**< Pages the draws of the target use */
    bool bound;                     /**< A pass uploaded its buffers and bound its pages */
    WGPUBuffer empty_history;       /**< History of the cull views without occlusion */
    WGPUTextureView empty_hiz_view; /**< Pyramid of the cull views without occlusion */
    WGPUTexture hiz_spare;          /**< Layers written instead of the levels past the last of a
                                     *   pyramid by a dispatch of BOX_GPU_HIZ_STEP levels */
    WGPUTextureView hiz_spares[BOX_GPU_HIZ_STEP - 1]; /**< View of each spare layer */
    WGPUBindGroup empty_group;      /**< Binds the empty history and pyramid */
    ecs_map_t pyramids;             /**< Render size to box_gpu_hiz_t */
    ecs_map_t frozen;               /**< Frozen view to its box_gpu_hiz_t */
    int64_t stamp;                  /**< Cull passes begun, ages histories and pyramids */
    box_gpu_cull_readback_t readbacks[BOX_GPU_CULL_READBACKS]; /**< Counter copies */
    int64_t triangle_frame;         /**< Frame of the last read back whose triangles counted */
    ecs_vec_t status;               /**< box_render_cull_status_t, under the lock of the gpu */
    ecs_vec_t glass;                /**< box_gpu_cull_glass_t, the last counts read back of each
                                     *   view with transmissive draws (box_gpu_cull_glass_hidden) */
    int64_t frame;                  /**< Frame of the packet of the target being rendered */
    ecs_vec_t views;                /**< box_gpu_cull_view_t of the target */
    ecs_map_t view_index;           /**< Index plus one in views of the first view of each
                                     *   slot and cascade, by BOX_GPU_CULL_VIEW_KEY */
    ecs_vec_t draws;                /**< box_gpu_cull_draw_t of the target */
    ecs_vec_t dispatches;           /**< box_gpu_cull_dispatch_t of the target */
    ecs_vec_t uniform_data;         /**< Bytes of the uniforms of the dispatches */
    ecs_vec_t job_data;             /**< box_gpu_cull_job_t of the target */
    ecs_vec_t arg_data;             /**< uint32_t, the draw arguments before culling */
    ecs_vec_t order;                /**< uint64_t, instance page and draw of blended draws */
    ecs_vec_t tables;               /**< box_gpu_cull_table_t of the target */
    ecs_vec_t runs;                 /**< box_gpu_cull_run_t of the target */
    ecs_vec_t groups;               /**< box_gpu_cull_group_t of the target */
    ecs_vec_t entries;              /**< int32_t, the draw of each frustum of a parallel job */
    ecs_vec_t masks;                /**< uint32_t, the frustums of the group being added that
                                     *   draw each batch of the packet */
    ecs_vec_t skips;                /**< uint32_t, the frustums of the group being added that
                                     *   skip each batch of the packet by its bounds */
    ecs_vec_t sort;                 /**< box_gpu_cull_sort_t, the batches of the group being
                                     *   added in the order of their draws */
    ecs_vec_t frustums;             /**< Frustums of the view being added */
    ecs_vec_t lod_jobs;             /**< box_gpu_cull_lod_job_t of the target, by group */
    ecs_vec_t lod_late;             /**< box_gpu_cull_lod_job_t of the late phase of the group
                                     *   being added, appended after its other jobs */
    ecs_vec_t lods;                 /**< box_gpu_cull_lod_t of the target */
    int32_t lod_levels;             /**< Levels of detail of the group being added, 0 for none */
    uint32_t exclude_page;          /**< Instance page of the instance the jobs of the group
                                     *   being added leave out, 0 for none */
    uint32_t exclude_slot;          /**< Its slot in the page */
    int64_t counting;               /**< History ranges passes, marks the pages counted */
    WGPUQuerySet stamps;            /**< Begin and end of the cull passes of a target, NULL
                                     *   without timestamp queries */
    WGPUBuffer stamp_resolve;       /**< Resolved timestamps, copied into the readback */
    uint32_t stamp_count;           /**< Timestamps the passes of the target wrote */
    WGPURenderPassEncoder mesh_pass; /**< Pass the mesh buffers below were bound in */
    WGPUBuffer mesh_vertices;       /**< Vertex buffer bound at slot 0 of mesh_pass */
    uint64_t mesh_vertex_offset;    /**< Its offset */
    WGPUBuffer mesh_visible;        /**< Visible slots bound whole in mesh_pass on a device with
                                     *   indirect-first-instance, NULL for none */
    WGPUBuffer mesh_data;           /**< Per vertex data bound at slot 2 of mesh_pass */
    uint64_t mesh_data_offset;      /**< Its offset */
    WGPUBuffer mesh_indices;        /**< Index buffer bound in mesh_pass */
    uint64_t mesh_index_offset;     /**< Its offset */
} box_gpu_cull_t;

/** Uniforms of a view, written per target because the projection follows its size.
 *
 * The layout matches View in etc/shaders/include/view.wgsl.
 */
typedef struct box_gpu_view_uniforms_t {
    mat4 view_proj;                 /**< Projection times view matrix */
    mat4 view;                      /**< View matrix, the inverse of the camera transform */
    vec4 camera;                    /**< World position of the camera */
    vec4 viewport;                  /**< Render width and height in pixels, and their inverse */
    vec4 ambient_sky;               /**< Linear ambient light from above */
    vec4 ambient_ground;            /**< Linear ambient light from below */
    vec4 cluster;                   /**< Inverse projection scale of x and y, slice near, far */
    uint32_t lights[4];             /**< Directional lights, lights, 1 lit or 0 unlit (an
                                     *   impostor channel plus one), orthographic */
    uint32_t grid[4];               /**< Clusters per axis, reflection probes the clusters list */
    mat4 shadow_matrix[BOX_RENDER_SHADOW_CASCADES]; /**< World to shadow clip per cascade */
    vec4 shadow_depth;              /**< Clip depth range of each cascade over its half
                                     *   extent */
    vec4 shadow_bias;               /**< Depth added to the compared depth per cascade */
    vec4 shadow_offset;             /**< World offset along the geometric normal per cascade
                                     *   at grazing light */
    vec4 shadow_params;             /**< Fade start, shadow end, texel in uv, unused */
    vec4 shadow_edge;               /**< Margin a cascade box shrinks by in clip units, blend
                                     *   band in half extents, two unused */
    uint32_t shadow_config[4];      /**< Cascades, 0 without shadows, width of the tent
                                     *   filter in texels, two unused */
    uint32_t reflection[4];         /**< Probes of the reflection probe buffer the view samples,
                                     *   0 for none, 1 when the view ignores tints as the
                                     *   captures do and 0 when not, two unused */
    vec4 aerial;                    /**< Aerial perspective: km per world unit, inverse of the
                                     *   volume distance in km, its slices, 1 when the view
                                     *   applies it and 0 when not */
    vec4 environment;               /**< Environment: intensity, cosine and sine of the yaw, 1
                                     *   when the view is lit by a processed environment and 0
                                     *   when not */
    uint32_t spot_config[4];        /**< Tile records of the shadow atlas the view samples, 0
                                     *   without spot shadows, width of the tent filter in
                                     *   texels, two unused */
    vec4 spot_bias;                 /**< Depth bias and normal offset at grazing light in texels
                                     *   of a tile, two unused */
    vec4 cookie;                    /**< LightCookie of the first directional light: one over
                                     *   its size, height of its plane, threshold, softness */
    vec4 cookie_offset;             /**< Its wrapped offset in world units, strength, unused */
    vec4 cookie_x;                  /**< Local X axis of the light, w unused */
    vec4 cookie_y;                  /**< Local Y axis of the light, w unused */
    uint32_t cookie_config[4];      /**< 1 when the view applies the cookie and 0 when not,
                                     *   its LightCookieProjection, two unused */
    mat4 inv_view_proj;             /**< Inverse of view_proj, clip space of the target to
                                     *   world, which the blur of a DiffuseTransmission reads
                                     *   the depth of the opaque snapshot with */
    vec4 planar[BOX_PLANAR_REFLECTION_MAX]; /**< Per planar reflection slot: distortion, share
                                     *   of the width and height of the reflection array its
                                     *   image covers, mips of the array; 0 without an image */
    vec4 planar_owner[BOX_PLANAR_REFLECTION_MAX * 3]; /**< Rows of the transform of the
                                     *   instance of the shape of each slot */
    uint32_t planar_slots[4];       /**< Page slot plus one of the instance of the shape of
                                     *   each slot, 0 for none */
    vec4 ripple_a;                  /**< Field of WaterRipples of the scene (gpu_ripples.c):
                                     *   world XZ of the window corner, 1 / cell, strength */
    vec4 ripple_b;                  /**< World Y of its Water, tolerance, border cells, cell */
    uint32_t ripple_c[4];           /**< Resolution, texel of the window corner X and Z, 1 for a
                                     *   field and 0 without one */
    vec4 spectrum_a;                /**< Spectrum of WaterSpectrum of the scene
                                     *   (gpu_spectrum.c): world XZ offset of its tiles,
                                     *   detail, height scale */
    vec4 spectrum_b;                /**< 1 / world units of the tile of each cascade, unused */
    uint32_t spectrum_c[4];         /**< Cascades, 0 without a spectrum, three unused */
    int32_t origin[4];              /**< Render origin
                                     *   as box_gpu_origin_split packs it */
    mat4 prev_view_proj;            /**< view_proj of the previous frame the view rendered,
                                     *   view_proj without a valid history (temporal.c) */
    uint32_t temporal[4];           /**< Frames since the last reset of the history, 1 when it
                                     *   is valid, two unused */
    vec4 fog_grid;                  /**< Froxel grid of the fog volumes (gpu_fog_volume.c): the
                                     *   share of the grid the render size covers across and
                                     *   down, slices, 1 when the view has fog volumes */
    vec4 fog_range;                 /**< View depth of the near plane and of the far end of
                                     *   the grid, 1 for orthographic, unused */
    vec4 shadow_plane;              /**< Dot with a world position gives the view depth the
                                     *   shadows fade and end by, in the camera that culls */
} box_gpu_view_uniforms_t;

/** Camera a view culls with in a target, as box_gpu_lens_write makes it */
typedef struct box_gpu_lens_t {
    mat4 proj;                      /**< Projection for the size of the target */
    mat4 view;                      /**< View matrix */
    mat4 view_proj;                 /**< Projection times view matrix */
    vec4 camera;                    /**< World position, w 1 */
} box_gpu_lens_t;

_Static_assert(sizeof(box_gpu_view_uniforms_t) <= BOX_GPU_VIEW_STRIDE,
    "the uniforms of a view fit in its stride");

/** The shadow atlas of a scene: the depth texture its spot and point light tiles render into */
typedef struct box_gpu_atlas_t {
    WGPUTexture texture;            /**< BOX_GPU_SHADOW_FORMAT, resolution squared */
    WGPUTextureView view;           /**< 2D view, sampled by the forward pass and rendered into */
    int32_t resolution;             /**< Edge of the atlas in texels */
    bool valid;                     /**< Every tile of the last pass rendered, so the tiles that
                                     *   did not change may be kept; false once created */
    int32_t revision;               /**< Revision of the shadow shader its tiles rendered with */
    uint32_t point_shader;          /**< Shadow shader variant its point light tiles rendered
                                     *   with, 0 for none */
    int32_t point_revision;         /**< Revision of that variant */
} box_gpu_atlas_t;

/** Packets a cascade store outlives the last packet that rendered its view */
#define BOX_GPU_CASCADE_STORE_FRAMES (16)

/** A shadow map: a BOX_GPU_SHADOW_FORMAT texture with a layer per cascade */
typedef struct box_gpu_shadow_map_t {
    WGPUTexture texture;            /**< The texture, NULL before it exists */
    WGPUTextureView array;          /**< Array view, which the shadow lookups sample */
    WGPUTextureView layers[BOX_RENDER_SHADOW_CASCADES]; /**< View of each layer, which the
                                     *   casters render into */
    int32_t resolution;             /**< Edge of a layer in texels, 0 before it exists */
    int32_t cascades;               /**< Layers */
} box_gpu_shadow_map_t;

/** Uniform blocks of BOX_GPU_CASCADE_STRIDE bytes the shadow passes bind one of through
 * shadow_layout at a dynamic offset (box_gpu_shadow_blocks_upload) */
typedef struct box_gpu_shadow_blocks_t {
    WGPUBuffer buffer;              /**< The blocks, NULL before the first upload */
    box_gpu_group_t group;          /**< Binds a block of the buffer */
    ecs_vec_t data;                 /**< uint8_t, the bytes of the blocks of the packet */
    int32_t capacity;               /**< Blocks the buffer holds */
    box_gpu_written_t written;      /**< Bytes last written to the buffer */
} box_gpu_shadow_blocks_t;

/** The shadow map of a view that keeps cascades between frames (box_render_view_shadows_t.reuse):
 * its own, so no other view renders into it, with the cascade each layer was rendered with */
typedef struct box_gpu_cascade_store_t {
    ecs_entity_t view;              /**< The view entity */
    box_gpu_shadow_map_t map;       /**< The shadow map, sampled by the forward pass */
    WGPUTexture casters;            /**< Copy of the layers the grass casts into with only the
                                     *   casters, restored before the grass draws again */
    box_render_cascade_t fits[BOX_RENDER_SHADOW_CASCADES]; /**< Cascade each layer rendered
                                     *   with, or renders with in the packet, relative to the
                                     *   render origin of the backend */
    uint32_t valid;                 /**< Mask of the layers that hold the render of their fit */
    uint32_t casters_valid;         /**< Mask of the layers whose casters the copy holds */
    mat4 proj;                      /**< Projection of the view the fits were made with */
    int32_t revision;               /**< Revision of the shadow shader the layers rendered with */
    int64_t frame;                  /**< Frame of the last packet that rendered the view */
} box_gpu_cascade_store_t;

/** The cascades of a view of the target being drawn */
typedef struct box_gpu_cascade_slot_t {
    int32_t store;                  /**< Index of its cascade store, -1 for the shared map */
    uint32_t renders;               /**< Mask of the cascades that render in the packet */
    uint32_t live;                  /**< Mask of the cascades the grass casts into */
    uint32_t grass;                 /**< Mask of the cascades that keep their casters, restored
                                     *   from the copy of the store, and render only the grass */
} box_gpu_cascade_slot_t;

#define BOX_GPU_ATLAS_FRUSTUM(tile, octant) ((tile) * BOX_RENDER_SHADOW_OCTANTS + (octant))

/** A draw of the casters of a tile of the last packet, read by box_render_gpu_cull_tile */
typedef struct box_gpu_atlas_read_t {
    int32_t tile;                   /**< Index of the tile in the shadow tiles of the packet */
    uint32_t args;                  /**< Index of its draw arguments */
    uint32_t count;                 /**< Instances it tested */
} box_gpu_atlas_read_t;

/** Bytes of the tile records of a shadow atlas, the uniform array the forward pass binds */
#define BOX_GPU_ATLAS_TILES_SIZE \
    ((uint64_t)BOX_RENDER_SHADOW_TILES * sizeof(box_render_shadow_record_t))

/** Binding of the planet light table in the view group, PlanetLight of planet_light.wgsl per
 * planet light slot */
#define BOX_GPU_PLANET_LIGHTS_BINDING (22)

/** Binding of the view group of the wave table of the Water materials
 * (BOX_RENDER_BUFFER_WATER_WAVES), water_wave_sets of mesh_extended.wgsl */
#define BOX_GPU_WATER_WAVES_BINDING (24)

/** Binding of the view group of the heights of the field of WaterRipples of the scene of the
 * view, an r32float read only storage texture, water_ripple_heights of mesh_extended.wgsl; a 1x1
 * zero texture without one. Its record is in the View uniform (ripple_a, ripple_b, ripple_c). */
#define BOX_GPU_RIPPLES_HEIGHTS_BINDING (25)

/** Binding of the view group of the foam of the field of WaterRipples of the scene of the view,
 * an r32float read only storage texture, water_ripple_foam of mesh_extended.wgsl; the 1x1 zero
 * texture without one. */
#define BOX_GPU_RIPPLES_FOAM_BINDING (26)

/** Binding of the view group of the velocity of the field of WaterRipples of the scene of the
 * view, a read-only rgba32float storage texture in the addressing of the heights, water_ripple_flow of
 * mesh_extended.wgsl: the world velocity of the water of a cell (xy) and its velocity relative
 * to the frame of the field (zw); the 1x1 zero texture without one. */
#define BOX_GPU_RIPPLES_FLOW_BINDING (27)

/** Binding of the view group of the slopes of the spectrum of WaterSpectrum of the scene of the
 * view, an rgba16float 2D array with mips sampled through the cookie sampler (binding 18),
 * water_spectrum of mesh_extended.wgsl: a layer per cascade of the slope along X and Z, the
 * height and the square of the slope; a 1x1 zero array without one. Its record is in the View
 * uniform (spectrum_a, spectrum_b, spectrum_c). */
#define BOX_GPU_SPECTRUM_BINDING (28)

/** Binding of the view group of the integrated froxel grid of the fog volumes of the view
 * (gpu_fog_volume.c), a 3D texture sampled through the aerial perspective sampler (binding 10),
 * fog_grid of fog_blend.wgsl, which blended draws fog themselves with; a texel of no light and
 * full transmittance without one. Its slicing is in the View uniform (fog_grid, fog_range). */
#define BOX_GPU_FOG_GRID_BINDING (29)

/** Bindings of the view group, the highest binding plus one */
#define BOX_GPU_VIEW_BINDINGS (30)

/** Binding of the transmittance and sky irradiance LUT array of the planet lights in the view
 * group */
#define BOX_GPU_PLANET_LUTS_BINDING (23)

/** Planet light of a slot in the view group, PlanetLight of planet_light.wgsl */
typedef struct box_gpu_planet_light_t {
    float center[4];                /**< World center, km per world unit, 0 for an empty slot */
    float radii[4];                 /**< Bottom and top radius in km, layer of its
                                     *   transmittance and sky irradiance LUTs, scale of its sky
                                     *   light */
    float sun[4];                   /**< Direction toward its sun, w the angular radius of the
                                     *   sun disk in radians */
} box_gpu_planet_light_t;

/** Bytes of the planet light table */
#define BOX_GPU_PLANET_LIGHTS_SIZE \
    ((uint64_t)BOX_RENDER_PLANET_LIGHT_MAX * sizeof(box_gpu_planet_light_t))

/** Uniforms of a probe volume, as in Volume of etc/shaders/mesh.wgsl */
typedef struct box_gpu_volume_uniforms_t {
    float origin[4];                /**< First probe, w is the spacing */
    uint32_t size[4];               /**< Probes per axis, w is 1 when views sample the probes */
} box_gpu_volume_uniforms_t;

/** An irradiance probe volume: grid uniforms, two buffers with the SH of every probe, which
 * the passes of a bake read and write in turn, the validity mask and the visibility maps */
typedef struct box_gpu_volume_t {
    WGPUBuffer grid;                /**< box_gpu_volume_uniforms_t */
    WGPUBuffer probes[2];           /**< BOX_RENDER_ZH3_VECTORS vec4 per probe */
    WGPUBuffer valid;               /**< A byte per cell, a bit per corner probe views sample */
    WGPUBuffer visibility;          /**< BOX_GPU_VISIBILITY_TEXELS packed halves per probe */
    uint32_t count;                 /**< Probes of the volume */
    float spacing;                  /**< World units between neighbouring probes */
    double origin[3];               /**< World position of the first probe, relative to the
                                     *   origin of the world */
    uint32_t size[3];               /**< Probes per axis */
    WGPUBindGroup group[2];         /**< Binds the grid, a probe buffer, the mask and the
                                     *   visibility as group 3 */
} box_gpu_volume_t;

/** Format of the reflection probe cubemaps, the smallest one that is filterable and writable
 * as a storage texture on core WebGPU everywhere */
#define BOX_GPU_REFLECT_FORMAT (WGPUTextureFormat_RGBA16Float)

/** Face edge in texels of the last prefiltered mip level of a reflection cubemap at least */
#define BOX_GPU_REFLECT_MIN_MIP (4)

/** What a cube array is created with */
typedef struct box_gpu_reflect_desc_t {
    uint32_t resolution;            /**< Face edge of mip 0 in texels */
    uint32_t cubes;                 /**< Cubemap slots */
    bool source;                    /**< A full mip chain down to 1 texel, else down to
                                     *   BOX_GPU_REFLECT_MIN_MIP texels */
    uint64_t sh_size;               /**< Bytes of the SH buffer, 0 for none */
    WGPUBufferUsage sh_usage;       /**< Usage of the SH buffer */
    uint64_t visibility_size;       /**< Bytes of the visibility buffer, 0 for none */
} box_gpu_reflect_desc_t;

/** Cubemap array of the reflection probes of a scene: 6 layers per slot, mip 0 the mirror and
 * each higher mip level down to BOX_GPU_REFLECT_MIN_MIP texels the GGX prefiltered radiance of
 * a rougher surface, with the L2 SH irradiance of each slot.
 *
 * The source cubes the prefilter of a chunk samples are one too, with a full box filtered mip
 * chain and no SH. */
typedef struct box_gpu_reflect_t {
    WGPUTexture texture;            /**< The texture, BOX_GPU_REFLECT_FORMAT */
    WGPUTextureView cube;           /**< Cube array view of every mip level */
    WGPUTextureView *levels;        /**< 2D array view of every layer of each mip level */
    WGPUBuffer sh;                  /**< BOX_RENDER_SH_COEFFICIENTS vec4 per slot, in the basis
                                     *   and order of mesh.wgsl, NULL for source cubes */
    WGPUBuffer visibility;          /**< Visibility maps the projection writes besides the SH,
                                     *   unused, NULL for source cubes */
    uint32_t resolution;            /**< Face edge of mip 0 in texels */
    uint32_t cubes;                 /**< Cubemap slots */
    uint32_t mips;                  /**< Mip levels */
} box_gpu_reflect_t;

/** A level of the uniforms of a sampled terrain (TerrainSampleLevel of terrain_sample.wgsl),
 * 32 bytes */
typedef struct box_gpu_terrain_sample_level_t {
    int32_t whole[2];               /**< Absolute x and z of the corner of the window of the
                                     *   level, whole meters */
    float rest[2];                  /**< The rest of the corner below a meter */
    float size;                     /**< Edge of a tile of the level in meters */
    float morph[2];                 /**< Distances of the focus from the center of a tile where
                                     *   its morph starts and ends */
    uint32_t first;                 /**< Index of the first cell of the level in the grid */
} box_gpu_terrain_sample_level_t;

/** The uniforms of a sampled terrain (TerrainSampleParams of terrain_sample.wgsl), 640 bytes */
typedef struct box_gpu_terrain_sample_params_t {
    uint32_t counts[4];             /**< Levels, cells along an edge of a window, vertices along
                                     *   an edge of a tile, foci */
    uint32_t layout[4];             /**< Floats of a row of the heights of a slot, floats of a
                                     *   slot, texels along an edge of the masks of a tile (0
                                     *   without masks), cells across the mask atlas */
    int32_t origin_whole[4];        /**< World x and z of the frame of the terrain, whole
                                     *   meters, then 1 when the terrain is bounded */
    float origin[4];                /**< The rest of x and z, the extent of a bounded terrain and
                                     *   the y of the frame of the terrain relative to the render
                                     *   origin */
    float foci[4][4];               /**< Two foci per vec4, x and z relative to the corner of the
                                     *   window of level 0 */
    box_gpu_terrain_sample_level_t levels[BOX_RENDER_TERRAIN_LEVELS]; /**< The levels */
} box_gpu_terrain_sample_params_t;

/** The bindings of a terrain with TerrainSampled (box_gpu_terrain_samples) */
typedef struct box_gpu_terrain_sample_t {
    WGPUBuffer params;              /**< Uniform buffer of the params */
    WGPUBuffer grid;                /**< Storage buffer of the cells */
    uint64_t grid_size;             /**< Bytes of grid */
    box_gpu_terrain_sample_params_t written; /**< The params params holds */
    uint32_t *cells;                /**< The cells grid holds */
    int32_t cell_count;             /**< Cells in cells */
    WGPUBindGroup group;            /**< The bind group of terrain_sample_layout */
    WGPUBuffer group_heights;       /**< Surface assets the group binds, a reference held so
                                     *   a buffer made again never has its address */
    WGPUTextureView group_masks;    /**< Mask atlas view the group binds, a reference held */
    WGPUBuffer group_grid;          /**< Grid the group binds, a reference held */
    int64_t frame;                  /**< Frame of the last packet that sampled the terrain */
} box_gpu_terrain_sample_t;

/** Backend state of the terrains: their sampling, the walk of the tiles of the last packet
 * and the bakes of a packet */
typedef struct box_gpu_terrain_t {
    WGPUBindGroupLayout sample_layout; /**< Bind group layout of a sampled terrain
                                     *   (terrain_sample.wgsl), compute, vertex and fragment */
    ecs_map_t samples;              /**< Terrain entity to its box_gpu_terrain_sample_t, the
                                     *   terrains the last packet sampled */
    WGPUBuffer none_params;         /**< Zero params of the sampled terrain of no terrain */
    WGPUBuffer none_grid;           /**< Empty grid of the sampled terrain of no terrain */
    WGPUBindGroup none;             /**< Binds them, the sampled terrain of terrain 0 */
    box_render_terrain_height_t *tiles; /**< The terrain tiles of the last packet whose
                                     *   heights and masks were walked (box_gpu_terrain_heights) */
    int32_t tile_count;             /**< Tiles in tiles, -1 before the first walk */
    uint32_t tile_textures;         /**< Texture serial of the backend after that walk */
    uint32_t tile_meshes;           /**< Mesh serial of the backend at that walk */
    WGPUBindGroupLayout bake_layout; /**< Group 3 of the terrain bake pipelines: the
                                     *   terrain indices and the parameters of a bake, made on
                                     *   first use */
    WGPUPipelineLayout bake_layouts[2]; /**< Pipeline layouts of the terrain bakes of
                                     *   the blend and the blend layers variants */
    WGPUBuffer bake_params;         /**< Parameters of the bakes of a packet, one per draw at
                                     *   a dynamic offset */
    uint64_t bake_params_size;      /**< Bytes of bake_params */
    WGPUBuffer bake_index;          /**< Terrain indices of the bakes of a packet */
    uint64_t bake_index_size;       /**< Bytes of bake_index */
    WGPUBuffer bake_slots;          /**< Instance slots of the bakes of a packet */
    uint64_t bake_slots_size;       /**< Bytes of bake_slots */
    WGPUTexture scratch;            /**< Image the bakes of a packet render into before
                                     *   they are copied into the bake atlases, which the
                                     *   material groups of the bakes sample */
    WGPUTextureView scratch_layers[3]; /**< View of each layer of the scratch */
    uint32_t scratch_texels;        /**< Texels of the bakes of a cell of the scratch */
    uint32_t scratch_columns;       /**< Cells across the scratch */
    WGPUTextureView bake_empty_view; /**< One texel array the terrain blends without a
                                     *   bake atlas bind */
} box_gpu_terrain_t;

/** The webgpu backend: device, shared objects and targets */
typedef struct box_gpu_t {
    WGPUInstance instance;          /**< The instance */
    WGPUAdapter adapter;            /**< The adapter */
    WGPUDevice device;              /**< The device */
    WGPULimits limits;              /**< Limits of the device, read once when it is created;
                                     *   undefined when the device does not tell */
    WGPUQueue queue;                /**< Queue of the device */
    WGPUBindGroupLayout blit_layout; /**< Bind group layout of the blit */
    WGPUPipelineLayout blit_pipeline_layout; /**< Pipeline layout of the blit */
    WGPUSampler sampler;            /**< Linear sampler of the blit */
    box_gpu_pipeline_set_t blits;   /**< Blit pipeline per color format */
    WGPUBindGroupLayout view_layout; /**< Bind group layout of the view uniforms */
    WGPUBindGroupLayout material_layout; /**< Bind group layout of the texture layers */
    WGPUBuffer draw_kinds;          /**< DrawKind of mesh.wgsl of every kind, a
                                     *   BOX_GPU_DRAW_KIND_STRIDE apart (box_gpu_draw_kind) */
    ecs_vec_t samplers;             /**< box_gpu_sampler_t, created on use */
    ecs_vec_t placeholders;         /**< box_gpu_placeholder_entry_t, created on use */
    box_gpu_texture_t *white;       /**< Default of the albedo, emissive and ORM layers */
    box_gpu_texture_t *flat;        /**< Default of the normal layer, an unperturbed normal */
    box_gpu_texture_t *no_cookie;   /**< 1x1 white R8 texture bound as the light cookie of the
                                     *   views without one */
    ecs_map_t textures;             /**< Handle to box_gpu_texture_t */
    ecs_map_t materials;            /**< Key hash to the first box_gpu_material_t */
    ecs_vec_t mips;                 /**< uint32_t, textures whose mip levels are not generated */
    uint32_t texture_serial;        /**< Serial of the last image written into a texture */
    WGPUBindGroupLayout blend_layout; /**< Bind group layout of the texture_blend variant */
    WGPUTextureView blend_flat_heights; /**< One slice array view of white, the heights a blend
                                     *   with a contrast of 0 binds and does not sample */
    WGPUPipelineLayout blend_mesh_layout; /**< Pipeline layout of the texture_blend variant of
                                     *   the forward pass: mesh_layout with blend_layout */
    box_gpu_blend_array_t *blend_arrays; /**< Texture arrays of the TextureBlend layers */
    box_gpu_blend_group_t *blend_groups; /**< Bind groups of the TextureBlend batches */
    WGPUBindGroupLayout layer_layout; /**< Bind group layout of the layers variant of the
                                     *   plain mesh pipelines, made on first use */
    WGPUBindGroupLayout blend_layer_layout; /**< Bind group layout of the layers variant of the
                                     *   texture_blend pipelines, made on first use */
    WGPUPipelineLayout layer_mesh_layout; /**< mesh_layout with layer_layout */
    WGPUPipelineLayout blend_layer_mesh_layout; /**< mesh_layout with blend_layer_layout */
    WGPUBuffer layer_none;          /**< Zero TextureLayer of the slots without a layer */
    box_gpu_layer_buffer_t *layer_buffers; /**< Buffers of the layer entities */
    box_gpu_layer_group_t *layer_groups; /**< Bind groups of the TextureLayers batches */
    uint64_t blend_bytes;           /**< Bytes of the blend arrays */
    int64_t blend_frame;            /**< Packets the blend caches have seen */
    ecs_vec_t blend_hints;          /**< box_gpu_blend_group_t*, the blend group the batch at
                                     *   each index of the last packets drew with, compared
                                     *   before the groups are searched */
    ecs_vec_t layer_hints;          /**< box_gpu_layer_group_t*, the same for the layers groups */
    ecs_vec_t forward_memo;         /**< box_gpu_forward_memo_t per batch of the packet: the
                                     *   group box_gpu_forward_group found for it, valid while its
                                     *   stamp is forward_stamp */
    uint64_t forward_stamp;         /**< Changes with every packet and whenever a material, blend
                                     *   or layers group is released or bound again */
    int32_t blend_alive;            /**< Blend groups, layers groups and layer buffers alive */
    int32_t blend_marks;            /**< Of those, the ones the batches of the packet drew
                                     *   with, so a packet that drew with all sweeps none */
    bool blend_arrays_stale;        /**< A group let go of an array since the arrays no group
                                     *   uses were last released */
    bool blend_retry;               /**< An array of the packet could not be built yet, so the
                                     *   groups keep checking their arrays */
    uint32_t mesh_serial;           /**< Mesh creates, replacements and destroys applied, which
                                     *   the caches keyed on a mesh compare */
    WGPUPipelineLayout mesh_layout; /**< Pipeline layout of the forward pass */
    WGPUBindGroupLayout prepass_empty_layout; /**< An empty bind group layout */
    WGPUBindGroup prepass_empty;    /**< The empty bind group of prepass_empty_layout */
    box_gpu_terrain_t terrain;      /**< Terrain sampling, walks and bakes */
    WGPUBindGroupLayout volume_layout; /**< Binds the probe volume a view samples */
    ecs_map_t volumes;              /**< Handle to box_gpu_volume_t */
    box_gpu_volume_t *no_volume;    /**< 1x1x1 volume of the views that use the hemisphere */
    ecs_map_t reflections;          /**< Handle to box_gpu_reflect_t */
    WGPUBindGroupLayout reflect_store_layout; /**< Binds a face atlas and mip 0 of a cube array */
    WGPUPipelineLayout reflect_store_pipeline_layout; /**< Pipeline layout of the store */
    WGPUComputePipeline reflect_store; /**< Store pipeline, NULL until the bake shader exists */
    WGPUBindGroupLayout reflect_mip_layout; /**< Binds two mip levels of a cube array */
    WGPUPipelineLayout reflect_mip_pipeline_layout; /**< Pipeline layout of the mip pass */
    WGPUComputePipeline reflect_mip; /**< Mip pipeline, NULL until the bake shader exists */
    WGPUBindGroupLayout reflect_prefilter_layout; /**< Binds the source cubes and a mip level */
    WGPUPipelineLayout reflect_prefilter_pipeline_layout; /**< Pipeline layout of the prefilter */
    WGPUComputePipeline reflect_prefilter; /**< Prefilter pipeline, NULL until the bake shader
                                            *   exists */
    WGPUSampler reflect_sampler;    /**< Trilinear sampler of the source cubes */
    box_gpu_reflect_t *reflect_source; /**< Source cubes of a chunk, NULL before the first */
    box_gpu_reflect_t *no_reflection; /**< One black slot, bound by views without probes */
    ecs_map_t forward;              /**< Forward and depth prepass pipelines by shader, format,
                                     *   blend, back face, alpha test, texture blend and depth
                                     *   mode (box_gpu_forward_key) */
    ecs_map_t forward_previous;     /**< Forward pipelines of the modules a recompile replaced,
                                     *   by the same key, drawn with until the pipeline of the
                                     *   new module of their key exists */
    WGPUBuffer view_buffer;         /**< Uniforms of the views of a target */
    int32_t view_capacity;          /**< Views the view buffer holds */
    WGPUBindGroupLayout cluster_layout; /**< Bind group layout of the cluster pass */
    WGPUPipelineLayout cluster_pipeline_layout; /**< Pipeline layout of the cluster pass */
    box_gpu_compute_set_t cluster;  /**< Cluster pipeline */
    uint64_t cluster_entries;       /**< Index entries of the cluster buffers alive */
    WGPUBuffer no_lights;           /**< Light buffer of a view whose light buffer is missing */
    WGPUBuffer no_probes;           /**< Reflection probe buffer of a cluster pass without probes */
    WGPUBuffer no_clips;            /**< Clip buffer of the views while no element clips */
    ecs_vec_t view_data;            /**< Bytes of the view uniforms of a target */
    ecs_vec_t lenses;               /**< box_gpu_lens_t per view slot of the target */
    ecs_vec_t view_unfogged;        /**< int32_t per view slot, the slot of a copy of its
                                     *   uniforms whose blended draws are not fogged, which the
                                     *   draws before the fog in front of its glass bind, -1 for
                                     *   a view without fog volumes */
    WGPUBindGroupLayout shadow_layout; /**< Bind group layout of the shadow pass */
    WGPUPipelineLayout shadow_pipeline_layout; /**< Pipeline layout of the shadow pass: the
                                     *   cascade, the instance and the material group */
    WGPURenderPipeline shadow;      /**< Shadow pipeline, NULL until the shader exists */
    WGPURenderPipeline shadow_cutout; /**< Shadow pipeline of the alpha tested casters */
    int32_t shadow_revision;        /**< Revision of the shader the pipelines were made with */
    WGPURenderPipeline shadow_point; /**< Pipeline of the octants of the point light tiles */
    WGPURenderPipeline shadow_point_cutout; /**< Its pipeline of the alpha tested casters */
    WGPUPipelineLayout shadow_blend_layout; /**< Pipeline layout of the alpha tested casters
                                     *   with a TextureBlend: the shadow pass groups and the blend
                                     *   group, NULL until the first one draws */
    WGPURenderPipeline shadow_variants[2][BOX_GPU_SHADOW_VARIANTS]; /**< Pipelines made on
                                     *   first use by box_gpu_shadow_variant, of the cascades and
                                     *   spot tiles, then of the point light octants */
    uint32_t shadow_point_shader;   /**< Handle of the shadow shader variant they were made
                                     *   with, BOX_RENDER_SHADER_SHADOW_CLIP or _SHADOW */
    int32_t shadow_point_revision;  /**< Revision of that shader */
    WGPUSampler shadow_sampler;     /**< Comparison sampler of the shadow lookups */
    WGPUTextureView shadow_empty_view; /**< Shadow map bound by views without shadows */
    box_gpu_shadow_map_t shadow_map; /**< Shadow map the views render their cascades into */
    ecs_vec_t cascade_stores;       /**< box_gpu_cascade_store_t, the shadow maps of the views
                                     *   that keep cascades between frames */
    ecs_vec_t cascade_slots;        /**< box_gpu_cascade_slot_t of each view slot of a target */
    box_gpu_shadow_blocks_t cascade_blocks; /**< Cascade matrices of the views of a target,
                                     *   BOX_RENDER_SHADOW_CASCADES blocks per view slot */
    double origin[3];               /**< Render origin of the packet being rendered, which the
                                     *   world data on the GPU is relative to */
    box_gpu_shadow_map_t capture_shadow; /**< Shadow map of the probe captures, one cascade */
    box_gpu_shadow_blocks_t capture_blocks; /**< Matrix of the cascade of the captures */
    ecs_map_t atlases;              /**< Handle to box_gpu_atlas_t, the shadow atlases */
    WGPUTextureView no_atlas_view;  /**< Atlas bound by views without spot shadows */
    WGPUBuffer no_tiles;            /**< Zero tile records bound by views without spot shadows */
    box_gpu_shadow_blocks_t tile_blocks; /**< Tile matrices of the atlases of a packet, one
                                     *   block per spot light tile and one per octant of a point
                                     *   light tile */
    ecs_vec_t atlas_blocks;         /**< int32_t, the first block of each tile of a packet */
    ecs_vec_t atlas_renders;        /**< bool, whether each tile of a packet renders: its render
                                     *   flag, or every tile of an atlas that cannot keep them */
    WGPUPipelineLayout shadow_clear_layout; /**< Pipeline layout without bind groups */
    WGPURenderPipeline shadow_clear; /**< Writes depth 0 over the viewport with compare always,
                                     *   which clears a tile of an atlas the pass loads */
    WGPUBuffer atlas_counts;        /**< Copy of the draw arguments the cull of the tiles of the
                                     *   last packet wrote, for box_render_gpu_cull_tile */
    uint64_t atlas_counts_size;     /**< Bytes of that copy */
    ecs_vec_t atlas_reads;          /**< box_gpu_atlas_read_t, the draws of those tiles */
    WGPUBindGroupLayout instance_layout; /**< Binds the streams of an instance page: 0
                                     *   transforms, 1 surface assets, 2 shading, 3 surfaces,
                                     *   4 material table, 5 frames; forward pass and alpha
                                     *   tested casters */
    WGPUBindGroupLayout transform_layout; /**< instance_layout without the shading stream: the
                                     *   cull, the shadow casters and the capture cull */
    WGPUBindGroupLayout material_instance_layout; /**< instance_layout without the frame
                                     *   stream: the wire draws of the batches with a WindSway,
                                     *   whose wire mesh group leaves no room for more */
    WGPUBuffer no_assets;           /**< One zero vec4, the surface assets of the draws of
                                     *   meshes without any */
    WGPUBuffer no_surfaces;         /**< One zero box_render_surface_t, the surface stream of
                                     *   the pages without one, the plain mesh and 2D pages */
    WGPUBuffer no_frames;           /**< One zero box_render_transform_t, the frame stream of
                                     *   the pages without one, all but the frame pages */
    WGPUBuffer no_materials;        /**< One default material record, the material table of
                                     *   the draws before the main thread sent one */
    WGPUBuffer no_water_waves;      /**< A zero wave table, bound by the view groups before
                                     *   the main thread sent one: no waves */
    box_gpu_cull_t cull;            /**< Cull pass state */
    WGPUBindGroupLayout scatter_layout; /**< Bind group layout of the scatter pass */
    WGPUPipelineLayout scatter_pipeline_layout; /**< Pipeline layout of the scatter pass */
    box_gpu_compute_set_t scatter;  /**< Scatter pipeline */
    WGPUBindGroupLayout compose_layout; /**< Bind group layout of the compose pass */
    WGPUPipelineLayout compose_pipeline_layout; /**< Pipeline layout of the compose pass */
    box_gpu_compute_set_t compose;  /**< Compose pipeline */
    WGPUBuffer compose_sink;        /**< One writable record, the frame output of the compose of
                                     *   a mover page without the frame stream */
    ecs_map_t meshes;               /**< Handle to box_gpu_mesh_t */
    ecs_vec_t mesh_pages;           /**< box_gpu_mesh_page_t, the pages of the mesh pool */
    uint64_t mesh_ids;              /**< Last id given to a mesh */
    WGPUTextureView clear_view;     /**< Image of the target being rendered not cleared yet,
                                     *   which the first pass that loads it clears instead
                                     *   (box_gpu_target_clear_load), NULL once cleared */
    WGPUColor clear_color;          /**< Linear clear color of that target */
    bool polled;                    /**< The device was polled for the packet being rendered
                                     *   (box_gpu_poll) */
    WGPUDevice paced_device;        /**< Device the submissions of paced were made on */
    uint64_t paced[BOX_GPU_FRAMES_IN_FLIGHT]; /**< Submission index of each frame in flight */
    int32_t paced_count;            /**< Frames in paced */
    int32_t paced_next;             /**< Entry of paced the next frame writes */
    ecs_map_t buffers;              /**< Handle to box_gpu_buffer_t */
    WGPUBuffer copy_staging;        /**< Staging buffer of the staged copies of a packet, NULL
                                     *   until one stages: the smallest power of two from 64 KiB
                                     *   that holds them, at most BOX_RENDER_COPY_MAX.
                                     *
                                     *   Released after BOX_RENDER_COPY_STAGING_FRAMES packets
                                     *   without staged copies, else shrunk at most once per that
                                     *   many to what the most a packet among them staged needs */
    uint64_t copy_staging_size;     /**< Bytes of copy_staging, at most BOX_RENDER_COPY_MAX */
    uint64_t copy_staging_peak;     /**< Largest staged bytes of a packet since the last check
                                     *   whether copy_staging shrinks */
    int32_t copy_staging_frames;    /**< Packets since that check */
    int32_t copy_staging_idle;      /**< Packets in a row that staged nothing, at most
                                     *   BOX_RENDER_COPY_STAGING_FRAMES */
    ecs_vec_t copy_writes;          /**< box_gpu_copy_write_t, scratch of box_gpu_copy */
    ecs_vec_t copy_modes;           /**< box_gpu_copy_mode_t by copy, scratch of box_gpu_copy */
    ecs_map_t targets;              /**< Handle to box_gpu_target_t */
    ecs_map_t shaders;              /**< Handle to box_gpu_shader_t */
    ecs_vec_t held_compiles;        /**< box_gpu_compile_t* whose outcome arrived during a
                                     *   delayed compile delivery, oldest first (gpu_shader.c) */
    ecs_vec_t results;              /**< box_render_shader_result_t not yet taken */
    ecs_os_mutex_t lock;            /**< Protects the counters and the results */
    box_render_gpu_options_t options_set; /**< Options box_render_gpu_set_options set, under
                                     *   the lock */
    box_render_gpu_options_t options; /**< Options of this packet, render thread only: a copy
                                     *   of options_set taken before the packet */
    box_render_gpu_device_t device_info; /**< The device box_render_gpu_device reads, under
                                     *   the lock */
    ecs_vec_t timings;              /**< box_render_gpu_timing_t not yet taken, under the lock */
    struct box_gpu_profile_t *profile; /**< Timestamps of the passes (gpu_profile.c), created
                                     *   when the timing or BOX_GPU_PROFILE first needs them */
    bool profile_log;               /**< The BOX_GPU_PROFILE environment variable is set: the
                                     *   passes are timed and their means logged */
    uint64_t buffer_writes;         /**< Writes to buffers, the version of the last one */
    box_render_gpu_stats_t stats;   /**< Counters read by the main thread */
    box_render_gpu_stats_t pending; /**< Counter changes not yet published, render thread only */
    ecs_os_thread_id_t thread;      /**< Thread that ran init, the only one using the device */
    uint32_t canvas;                /**< Target presented on the page canvas, 0 for none */
    box_gpu_effects_t *effects;     /**< Effect passes of the views */
    box_gpu_gtao_t *gtao;           /**< Ambient occlusion of the views */
    ecs_vec_t histories;            /**< box_render_history_t of the views of the targets */
    ecs_vec_t history_pairs;        /**< box_gpu_history_pair_t*, the history textures of the
                                     *   temporal passes (gpu_history.c) */
    box_gpu_transmission_t *transmission; /**< Opaque snapshots of transmission */
    uint32_t rendering;             /**< Target that is rendering, materials cannot sample it */
    bool timestamps;                /**< The device has timestamp queries */
    bool clip_distances;            /**< The device has clip distances */
    bool first_instance;            /**< The device has indirect-first-instance: the arguments of
                                     *   an indirect draw hold the first visible entry of its
                                     *   run, so a pass binds the visible slots of a page once
                                     *   for all its draws instead of once per draw */
    box_gpu_bake_t *bake;           /**< Probe captures, created on the first capture */
    box_gpu_atmos_t *atmosphere;    /**< Atmosphere passes */
    ecs_map_t environments;         /**< Handle to box_gpu_environment_t* */
    struct box_gpu_env_image_t *environment_image; /**< Conversion of environment images,
                                                    *   created by the first image */
    box_gpu_particles_t *particles; /**< Particle passes */
    struct box_gpu_grass_t *grass;  /**< Grass passes and the blades of the Grass entities */
    box_gpu_ripples_t *ripples;     /**< Fields of WaterRipples */
    box_gpu_spectra_t *spectra;     /**< Spectra of WaterSpectrum */
    struct box_gpu_impostor_t *impostor; /**< Impostor frame copies, created by the first */
    box_gpu_fog_volumes_t *fog_volumes; /**< Fog volume draws */
    box_gpu_star_fields_t *star_fields; /**< Star field draws */
    box_gpu_planets_t *planets;     /**< Planet atmosphere shell draws */
    box_gpu_debug_t *debug;         /**< Debug passes of the views */
    box_gpu_frustum_t *frustum;     /**< Frozen cameras of the debug passes */
    box_gpu_cascades_t *cascades;   /**< Shadow cascades of the debug passes */
    box_gpu_planar_t *planar;       /**< Planar reflections of the views */
    struct box_gpu_env_process_t *environment_process; /**< Processing of the environments,
                                                        *   created on first use */
    struct box_gpu_env_background_t *environment_background; /**< Background draw of the
                                                              *   views, created on first use */
    WGPUTextureView no_environment; /**< Black cube of one texel per face, bound by views
                                     *   without an environment */
    WGPUBuffer no_environment_sh;   /**< Zero SH uniform of views without an environment */
    ecs_vec_t captures;             /**< box_gpu_capture_t* whose readback is mapping */
    struct box_gpu_pipelines_t *pipelines; /**< Render and compute pipelines created in the
                                     *   background, created by the first request */
    bool pipeline_wait;             /**< Requests of this packet wait for their pipeline:
                                     *   natively, a headless run or a packet that captures */
    struct box_gpu_texgraphs_t *texture_graphs; /**< Texture graphs, their programs and
                                     *   intermediates, created by the first graph or kind */
    ecs_vec_t graph_results;        /**< box_render_texture_graph_result_t not yet taken, under
                                     *   the lock */
    ecs_vec_t graph_requests;       /**< box_render_texture_read_t, readbacks the main thread
                                     *   requested, under the lock */
    ecs_vec_t graph_reads;          /**< box_render_texture_read_t, delivered readbacks not yet
                                     *   taken, under the lock */
    int32_t texture_graph_count;    /**< Texture graphs alive */
    int32_t texture_graph_programs; /**< Texture graph programs alive */
    uint64_t texture_graph_pool_bytes; /**< Bytes of the pooled intermediates */
    uint64_t texture_graph_key_bytes; /**< Bytes of the key images of interpolated graphs */
    uint64_t texture_graph_cached_bytes; /**< Bytes of the cached texture graph values */
    int32_t texture_graph_cached;   /**< Cached texture graph values */
    bool lost;                      /**< The device was lost, the ring recreates it */
    bool lose;                      /**< box_render_gpu_lose_device asked to destroy it, under
                                     *   the lock */
} box_gpu_t;

/** Render and compute pipelines of the backend and the workers that create them */
typedef struct box_gpu_pipelines_t box_gpu_pipelines_t;

/** The device errors a creation on a thread reports, which box_gpu_on_error hands to it instead
 * of counting them. Natively error scopes belong to the device, not to a thread, so a scope
 * cannot tell a creation on the render thread from one on a pipeline worker. */
typedef struct box_gpu_error_capture_t {
    char *message;                  /**< The first error, NULL without one */
    bool failed;                    /**< An error was reported */
} box_gpu_error_capture_t;

#ifdef __EMSCRIPTEN__
/** Stand in for the wgpu-native poll, which the browser has no equivalent of.
 *
 * The browser maps buffers from its event loop, so a readback that waits inside a frame never
 * completes there; the web build does not record captures and aborts a blocking readback.
 *
 * @param device The device
 * @param wait Whether to wait for the queue
 * @param index Unused submission index
 * @return Never returns
 */
static inline WGPUBool wgpuDevicePoll(
    WGPUDevice device,
    WGPUBool wait,
    const void *index)
{
    (void)device;
    (void)wait;
    (void)index;
    ecs_abort(ECS_UNSUPPORTED, "blocking GPU readback is not available in the browser");

    return 0;
}
#endif

#endif

#endif
