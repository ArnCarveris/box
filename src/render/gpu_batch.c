/**
 * @file render/gpu_batch.c
 * @brief What the backend resolves once per packet for each batch of the packet.
 */

#include "gpu_batch.h"
#include "gpu_material.h"

#ifdef BOX_RENDER_WGPU

/** Get the resolved batches of the backend, created on first use.
 *
 * @param gpu The backend
 * @return The resolved batches
 */
static box_gpu_batches_t* box_gpu_batches_get(
    box_gpu_t *gpu)
{
    if (!gpu->batches) {
        gpu->batches = ecs_os_calloc_t(box_gpu_batches_t);
        ecs_vec_init_t(NULL, &gpu->batches->records, box_gpu_batch_t, 0);
        ecs_vec_init_t(NULL, &gpu->batches->pages, box_gpu_batch_page_t, 0);
    }

    return gpu->batches;
}

void box_gpu_batches_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_batches_t *s = box_gpu_batches_get(gpu);
    int32_t i, have = ecs_vec_count(&s->records), count = ecs_vec_count(&packet->batches);
    if (have < count) {
        ecs_vec_set_count_t(NULL, &s->records, box_gpu_batch_t, count);
        ecs_os_memset_n(ecs_vec_get_t(&s->records, box_gpu_batch_t, have), 0,
            box_gpu_batch_t, count - have);
    }

    box_gpu_batch_t *records = ecs_vec_first(&s->records);
    for (i = 0; i < count; i ++) {
        records[i].geometry = NULL;
        records[i].mesh = NULL;
        records[i].page = NULL;
        records[i].ready = false;
        records[i].data = false;
        records[i].reduced = 0;
        records[i].distinct = 0;
        records[i].binding = NULL;
        ecs_os_memset_t(&records[i].pipelines, 0, box_gpu_batch_pipelines_t);
    }

    ecs_vec_clear(&s->pages);
    s->first = ecs_vec_first(&packet->batches);
    s->count = count;
    s->resolved = false;
}

/** Resolve the levels of detail of a 3D batch every view draws whose first level is its mesh.
 * A level the backend has no mesh for draws the level before.
 *
 * @param gpu The backend
 * @param b The batch
 * @param r The record of the batch
 */
static void box_gpu_batch_levels_resolve(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    box_gpu_batch_t *r)
{
    int32_t l;
    if (b->view != -1 || !box_render_is_mesh(b->pipeline) || b->lods[0] != b->mesh) {
        goto done;
    }

    r->lod_pixels = b->lod_pixels;
    r->levels[0] = b->mesh;
    r->level_meshes[0] = r->mesh;
    for (l = 1; l < BOX_LOD_LEVELS_MAX; l ++) {
        uint32_t handle = b->lods[l];
        box_gpu_mesh_t *m = handle
            ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, handle) : NULL;
        r->levels[l] = m ? handle : r->levels[l - 1];
        r->level_meshes[l] = m ? m : r->level_meshes[l - 1];
        if (!r->reduced && r->levels[l] != b->mesh) {
            r->reduced = l;
        }

        if (r->levels[l] != r->levels[l - 1]) {
            r->distinct = l + 1;
        }
    }

done:
    return;
}

/** List the storage instance page of a 3D batch every view draws once per scene.
 *
 * @param s The resolved batches
 * @param b The batch
 * @param r The record of the batch
 */
static void box_gpu_batch_page_list(
    box_gpu_batches_t *s,
    const box_render_batch_t *b,
    box_gpu_batch_t *r)
{
    uint32_t words = r->page ? (uint32_t)(r->page->size / sizeof(box_render_transform_t)) : 0;
    int32_t i;
    if (!words || b->view != -1 || !box_render_is_mesh(b->pipeline)) {
        goto done;
    }

    if (r->page->counted == s->mark) {
        for (i = 0; i < ecs_vec_count(&s->pages); i ++) {
            const box_gpu_batch_page_t *p = ecs_vec_get_t(&s->pages, box_gpu_batch_page_t, i);
            if (p->handle == b->instances && p->scene == b->scene) {
                goto done;
            }
        }
    }

    r->page->counted = s->mark;
    *ecs_vec_append_t(NULL, &s->pages, box_gpu_batch_page_t) = (box_gpu_batch_page_t){
        .scene = b->scene,
        .handle = b->instances,
        .words = words
    };
done:
    return;
}

void box_gpu_batches_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_batches_t *s = box_gpu_batches_get(gpu);
    int32_t i, count = ecs_vec_count(&packet->batches);
    ecs_assert(s->first == ecs_vec_first(&packet->batches), ECS_INTERNAL_ERROR, NULL);
    s->mark ++;
    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        box_gpu_batch_t *r = ecs_vec_get_t(&s->records, box_gpu_batch_t, i);
        box_gpu_buffer_t *page = ecs_map_get_deref(
            &gpu->buffers, box_gpu_buffer_t, b->instances);
        r->mesh = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->mesh);
        r->page = page && (page->usage & BOX_RENDER_BUFFER_STORAGE) ? page : NULL;
        r->geometry = b->terrain_grid
            ? ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, b->terrain_grid) : r->mesh;
        r->ready = r->mesh && r->geometry && r->page;
        r->data = r->mesh && r->mesh->data_size && box_render_is_mesh(b->pipeline);
        if (r->mesh) {
            box_gpu_batch_levels_resolve(gpu, b, r);
        }

        box_gpu_batch_page_list(s, b, r);
    }

    s->resolved = true;
}

void box_gpu_batches_end(
    box_gpu_t *gpu)
{
    if (gpu->batches) {
        gpu->batches->first = NULL;
        gpu->batches->count = 0;
        gpu->batches->resolved = false;
    }
}

box_gpu_batch_t* box_gpu_batch_get(
    const box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    box_gpu_batches_t *s = gpu->batches;
    box_gpu_batch_t *result = NULL;
    if (s && s->first && b >= s->first && b < s->first + s->count) {
        result = ecs_vec_get_t(&s->records, box_gpu_batch_t, (int32_t)(b - s->first));
    }

    return result;
}

box_gpu_batch_t* box_gpu_batch_resolved(
    const box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    return gpu->batches && gpu->batches->resolved ? box_gpu_batch_get(gpu, b) : NULL;
}

box_gpu_batch_t* box_gpu_batch_at(
    box_gpu_t *gpu,
    int32_t index)
{
    ecs_assert(gpu->batches->resolved, ECS_INTERNAL_ERROR, NULL);

    return ecs_vec_get_t(&gpu->batches->records, box_gpu_batch_t, index);
}

box_gpu_binding_t* box_gpu_batch_binding(
    box_gpu_t *gpu,
    const box_render_batch_t *b)
{
    box_gpu_batch_t *r = box_gpu_batch_get(gpu, b);
    box_gpu_binding_t *result = r ? r->binding : NULL;
    if (!result) {
        result = box_gpu_binding_get(gpu, b->binding);
    }

    if (r) {
        r->binding = result;
    }

    return result;
}

int32_t box_gpu_batch_levels(
    const box_gpu_batch_t *r,
    int32_t levels)
{
    if (levels == BOX_GPU_LOD_PROJECTED) {
        levels = r->lod_pixels > 0.0f ? BOX_LOD_LEVELS_MAX : 0;
    }

    int32_t result = levels < r->distinct ? levels : r->distinct;

    return levels >= 2 && r->reduced && r->reduced < levels ? result : 0;
}

void box_gpu_batches_fini(
    box_gpu_t *gpu)
{
    if (gpu->batches) {
        ecs_vec_fini_t(NULL, &gpu->batches->records, box_gpu_batch_t);
        ecs_vec_fini_t(NULL, &gpu->batches->pages, box_gpu_batch_page_t);
        ecs_os_free(gpu->batches);
        gpu->batches = NULL;
    }
}

#endif
