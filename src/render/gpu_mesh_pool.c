/**
 * @file render/gpu_mesh_pool.c
 * @brief Pool of large buffers the vertices and indices of meshes are suballocated from.
 *
 * Each page is a buffer with a sorted list of free ranges. A range is taken from the first page
 * that fits it, and a new page is created when none does. The range of a mesh holds its surface
 * assets, its vertices, its per vertex data and its indices (box_gpu_mesh_t).
 */

#include "gpu.h"
#include "gpu_batch.h"
#include "gpu_draw.h"
#include "packet_light.h"
#include "packet_material.h"
#include "packet_water.h"
#include <stddef.h>

#ifdef BOX_RENDER_WGPU

/** Bytes of a page of the mesh pool, unless a range needs a larger one */
#define BOX_GPU_MESH_PAGE_SIZE (32ull * 1024 * 1024)

/** Take a range from the first free range of a page that fits it.
 *
 * @param pg The page
 * @param size Bytes of the range, aligned
 * @param offset Receives the offset of the range
 * @return Whether the page had a free range that fits
 */
static bool box_gpu_mesh_pool_take(
    box_gpu_mesh_page_t *pg,
    uint64_t size,
    uint64_t *offset)
{
    int32_t i, count = ecs_vec_count(&pg->free);
    bool result = false;
    for (i = 0; i < count; i ++) {
        box_gpu_mesh_range_t *r = ecs_vec_get_t(&pg->free, box_gpu_mesh_range_t, i);
        if (r->size < size) {
            continue;
        }

        *offset = r->offset;
        r->offset += size;
        r->size -= size;
        if (!r->size) {
            ecs_os_memmove_n(r, r + 1, box_gpu_mesh_range_t, count - i - 1);
            ecs_vec_remove_last(&pg->free);
        }

        result = true;
        break;
    }

    return result;
}

/** Add a page to the mesh pool with a single free range over its buffer.
 *
 * @param gpu The backend
 * @param size Bytes the page must hold at least
 * @return The page, whose buffer is NULL when it could not be created
 */
static box_gpu_mesh_page_t* box_gpu_mesh_pool_page_new(
    box_gpu_t *gpu,
    uint64_t size)
{
    box_gpu_mesh_page_t *pg = ecs_vec_append_t(NULL, &gpu->mesh_pages, box_gpu_mesh_page_t);
    pg->size = size > BOX_GPU_MESH_PAGE_SIZE ? size : BOX_GPU_MESH_PAGE_SIZE;
    pg->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_Index |
            WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = pg->size
    });
    ecs_vec_init_t(NULL, &pg->free, box_gpu_mesh_range_t, 1);
    *ecs_vec_append_t(NULL, &pg->free, box_gpu_mesh_range_t) = (box_gpu_mesh_range_t){
        .offset = 0,
        .size = pg->size
    };

    return pg;
}

bool box_gpu_mesh_pool_alloc(
    box_gpu_t *gpu,
    uint64_t size,
    int32_t *page,
    uint64_t *offset)
{
    int32_t i, count = ecs_vec_count(&gpu->mesh_pages);
    bool result = false;
    size = box_gpu_mesh_align(size);
    for (i = 0; i < count; i ++) {
        box_gpu_mesh_page_t *pg = ecs_vec_get_t(&gpu->mesh_pages, box_gpu_mesh_page_t, i);
        if (box_gpu_mesh_pool_take(pg, size, offset)) {
            *page = i;
            result = true;
            goto done;
        }
    }

    box_gpu_mesh_page_t *pg = box_gpu_mesh_pool_page_new(gpu, size);
    if (pg->buffer && box_gpu_mesh_pool_take(pg, size, offset)) {
        *page = count;
        result = true;
    }

done:
    return result;
}

void box_gpu_mesh_pool_free(
    box_gpu_t *gpu,
    int32_t page,
    uint64_t offset,
    uint64_t size)
{
    box_gpu_mesh_page_t *pg = ecs_vec_get_t(&gpu->mesh_pages, box_gpu_mesh_page_t, page);
    int32_t i, count = ecs_vec_count(&pg->free);
    size = box_gpu_mesh_align(size);
    for (i = 0; i < count; i ++) {
        if (ecs_vec_get_t(&pg->free, box_gpu_mesh_range_t, i)->offset > offset) {
            break;
        }
    }

    box_gpu_mesh_range_t *prev = i ? ecs_vec_get_t(&pg->free, box_gpu_mesh_range_t, i - 1) : NULL;
    box_gpu_mesh_range_t *next = i < count ?
        ecs_vec_get_t(&pg->free, box_gpu_mesh_range_t, i) : NULL;
    if (prev && prev->offset + prev->size == offset) {
        prev->size += size;
        if (next && offset + size == next->offset) {
            prev->size += next->size;
            ecs_os_memmove_n(next, next + 1, box_gpu_mesh_range_t, count - i - 1);
            ecs_vec_remove_last(&pg->free);
        }
    } else if (next && offset + size == next->offset) {
        next->offset = offset;
        next->size += size;
    } else {
        ecs_vec_append_t(NULL, &pg->free, box_gpu_mesh_range_t);
        box_gpu_mesh_range_t *r = ecs_vec_get_t(&pg->free, box_gpu_mesh_range_t, i);
        ecs_os_memmove_n(r + 1, r, box_gpu_mesh_range_t, count - i);
        *r = (box_gpu_mesh_range_t){ .offset = offset, .size = size };
    }
}

void box_gpu_mesh_bounds(
    box_gpu_mesh_t *m,
    const box_vertex_t *vertices,
    uint32_t count)
{
    vec3 lo, hi;
    uint32_t i;
    glm_vec3_copy(ECS_CONST_CAST(float*, vertices[0].position), lo);
    glm_vec3_copy(lo, hi);
    for (i = 1; i < count; i ++) {
        glm_vec3_minv(lo, ECS_CONST_CAST(float*, vertices[i].position), lo);
        glm_vec3_maxv(hi, ECS_CONST_CAST(float*, vertices[i].position), hi);
    }

    glm_vec3_center(lo, hi, m->center);
    glm_vec3_sub(hi, m->center, m->extent);
}

bool box_gpu_vertex_data(
    const box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    const box_gpu_batch_t *r = box_gpu_batch_resolved(gpu, b);
    const box_gpu_mesh_t *m = NULL;
    bool result;
    if (r) {
        result = r->data;
        goto done;
    }

    m = box_render_is_mesh(b->pipeline)
        ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh) : NULL;
    result = m && m->data_size;
done:
    return result;
}

/** Attributes of the vertex stream of a mesh: position, normal and uv (box_vertex_t) */
static const WGPUVertexAttribute box_gpu_mesh_vertex_attrs[3] = {
    { .format = WGPUVertexFormat_Float32x3, .offset = 0, .shaderLocation = 0 },
    { .format = WGPUVertexFormat_Float32x3, .offset = 12, .shaderLocation = 1 },
    { .format = WGPUVertexFormat_Float32x2, .offset = 24, .shaderLocation = 2 }
};

/** Attributes of the visible entries of a mesh draw (box_gpu_visible_t): the slot of the
 * instance, then the surface asset base and baseVertex of the mesh and the owner code of the
 * batch (VertexIn.draw) */
static const WGPUVertexAttribute box_gpu_mesh_slot_attrs[2] = {
    { .format = WGPUVertexFormat_Uint32, .offset = 0, .shaderLocation = 3 },
    {
        .format = WGPUVertexFormat_Uint32x3,
        .offset = offsetof(box_gpu_visible_t, asset_base),
        .shaderLocation = 8
    }
};

/** Attributes of the per vertex data stream of a mesh: data0 to data3 (VertexData) */
static const WGPUVertexAttribute box_gpu_mesh_data_attrs[BOX_RENDER_DATA_VECS] = {
    { .format = WGPUVertexFormat_Float32x4, .offset = 0, .shaderLocation = 4 },
    { .format = WGPUVertexFormat_Float32x4, .offset = sizeof(vec4), .shaderLocation = 5 },
    { .format = WGPUVertexFormat_Float32x4, .offset = 2 * sizeof(vec4), .shaderLocation = 6 },
    { .format = WGPUVertexFormat_Float32x4, .offset = 3 * sizeof(vec4), .shaderLocation = 7 }
};

const WGPUConstantEntry box_gpu_draw_range = {
    .key = { .data = "draw_range", .length = WGPU_STRLEN },
    .value = 1.0
};

void box_gpu_mesh_vertex_layout(
    WGPUVertexBufferLayout *out)
{
    out[0] = (WGPUVertexBufferLayout){
        .stepMode = WGPUVertexStepMode_Vertex,
        .arrayStride = sizeof(box_vertex_t),
        .attributeCount = 3,
        .attributes = box_gpu_mesh_vertex_attrs
    };
    out[1] = (WGPUVertexBufferLayout){
        .stepMode = WGPUVertexStepMode_Instance,
        .arrayStride = sizeof(box_gpu_visible_t),
        .attributeCount = 2,
        .attributes = box_gpu_mesh_slot_attrs
    };
    out[2] = (WGPUVertexBufferLayout){
        .stepMode = WGPUVertexStepMode_Vertex,
        .arrayStride = BOX_RENDER_DATA_VECS * sizeof(vec4),
        .attributeCount = BOX_RENDER_DATA_VECS,
        .attributes = box_gpu_mesh_data_attrs
    };
}

/** Attributes of the visible entries of a pooled draw: the slot of the instance, the header of
 * its mesh, the surface asset base of the mesh and the owner code of its batch (PooledIn) */
static const WGPUVertexAttribute box_gpu_pool_attrs[4] = {
    { .format = WGPUVertexFormat_Uint32, .offset = 0, .shaderLocation = 3 },
    {
        .format = WGPUVertexFormat_Uint32,
        .offset = offsetof(box_gpu_visible_t, asset_base),
        .shaderLocation = 9
    },
    {
        .format = WGPUVertexFormat_Uint32,
        .offset = offsetof(box_gpu_visible_t, base_vertex),
        .shaderLocation = 10
    },
    {
        .format = WGPUVertexFormat_Uint32,
        .offset = offsetof(box_gpu_visible_t, owner),
        .shaderLocation = 11
    }
};

void box_gpu_pool_vertex_layout(
    WGPUVertexBufferLayout *out)
{
    *out = (WGPUVertexBufferLayout){
        .stepMode = WGPUVertexStepMode_Instance,
        .arrayStride = sizeof(box_gpu_visible_t),
        .attributeCount = 4,
        .attributes = box_gpu_pool_attrs
    };
}

size_t box_gpu_shadow_vertex_constants(
    bool wind,
    bool range,
    WGPUConstantEntry *out)
{
    size_t count = 0;
    if (wind) {
        out[count ++] = (WGPUConstantEntry){
            .key = { .data = "material_wind", .length = WGPU_STRLEN },
            .value = 1.0
        };
    }

    if (range) {
        out[count ++] = box_gpu_draw_range;
    }

    return count;
}

WGPUBuffer box_gpu_mesh_pool_buffer(
    const box_gpu_t *gpu,
    int32_t page)
{
    return ecs_vec_get_t(&gpu->mesh_pages, box_gpu_mesh_page_t, page)->buffer;
}

void box_gpu_mesh_pool_fini(
    box_gpu_t *gpu)
{
    int32_t i, count = ecs_vec_count(&gpu->mesh_pages);
    for (i = 0; i < count; i ++) {
        box_gpu_mesh_page_t *pg = ecs_vec_get_t(&gpu->mesh_pages, box_gpu_mesh_page_t, i);
        BOX_GPU_RELEASE(pg->buffer, wgpuBufferRelease);

        ecs_vec_fini_t(NULL, &pg->free, box_gpu_mesh_range_t);
    }

    ecs_vec_fini_t(NULL, &gpu->mesh_pages, box_gpu_mesh_page_t);
}

#endif
