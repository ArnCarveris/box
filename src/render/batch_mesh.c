/**
 * @file render/batch_mesh.c
 * @brief Meshes of the batches: sent to the backend, held and released with their last shape.
 *
 * The meshes of the levels of detail of a batch are sent and held as its own mesh is, for the
 * views with LodSettings; the cull pass of each view picks the level of each instance.
 */

#include "draw.h"
#include "draw_batch.h"
#include <float.h>

/** Compute a shared radius for a small batch with uniform scale.
 *
 * @param b Draw batch
 * @param mesh Mesh data
 * @param count Number of instances in the batch
 * @return World radius or zero
 */
static float box_draws_lod_radius(
    const box_draw_batch_t *b,
    const box_mesh_t *mesh,
    int32_t count)
{
    float result = 0;
    if (count >= BOX_LOD_BATCH_MIN || b->key.mover || !count ||
        ecs_vec_count(&b->streams[BOX_RENDER_STREAM_TRANSFORM]) != count)
    {
        goto done;
    }

    const box_render_transform_t *t = ecs_vec_first(&b->streams[BOX_RENDER_STREAM_TRANSFORM]);
    float smallest = FLT_MAX, largest = 0.0f;
    for (int32_t i = 0; i < count; i ++) {
        float scale = 0.0f;
        for (int32_t j = 0; j < 3; j ++) {
            float x = t[i].rows[0][j], y = t[i].rows[1][j], z = t[i].rows[2][j];
            scale = glm_max(scale, x * x + y * y + z * z);
        }

        smallest = glm_min(smallest, scale);
        largest = glm_max(largest, scale);
    }

    if (largest > smallest * 1.0001f) {
        goto done;
    }

    vec3 extent;
    glm_vec3_sub(ECS_CONST_CAST(float*, mesh->max), ECS_CONST_CAST(float*, mesh->min), extent);
    result = 0.5f * sqrtf(glm_vec3_norm2(extent) * largest);
done:
    return result;
}

bool box_draws_mesh_send(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    bool result = true;
    const box_mesh_t *mesh;
    if (ecs_map_get(&d->meshes, handle)) {
        goto done;
    }

    mesh = box_mesh_cache_get(cache, handle);
    if (!mesh || !mesh->vertex_count || !mesh->index_count) {
        result = false;
        goto done;
    }

    uint64_t total_size = sizeof(box_render_mesh_desc_t) +
        (uint64_t)mesh->vertex_count * sizeof(box_vertex_t) +
        (uint64_t)mesh->index_count * sizeof(uint32_t) +
        (uint64_t)mesh->surface_asset_count * sizeof(vec4) +
        (mesh->data ? (uint64_t)mesh->vertex_count * BOX_RENDER_DATA_VECS * sizeof(vec4) : 0);
    if (total_size + (uint64_t)ecs_vec_count(&p->data) + BOX_RENDER_DATA_ALIGN > INT32_MAX) {
        ecs_err("surface render packet capacity exceeded");
        result = false;
        goto done;
    }

    uint32_t vertex_size = (uint32_t)mesh->vertex_count * (uint32_t)sizeof(box_vertex_t);
    uint32_t index_size = (uint32_t)mesh->index_count * (uint32_t)sizeof(uint32_t);
    uint32_t asset_size = (uint32_t)mesh->surface_asset_count * (uint32_t)sizeof(vec4);
    uint32_t data_size = mesh->data
        ? (uint32_t)mesh->vertex_count * BOX_RENDER_DATA_VECS * (uint32_t)sizeof(vec4) : 0;
    box_render_mesh_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_MESH,
        BOX_RENDER_CREATE, handle,
        (uint32_t)sizeof(box_render_mesh_desc_t) + vertex_size + index_size + asset_size +
        data_size);
    uint8_t *data = (uint8_t*)(desc + 1);
    desc->surface_asset_count = (uint32_t)mesh->surface_asset_count;
    desc->vertex_count = (uint32_t)mesh->vertex_count;
    desc->index_count = (uint32_t)mesh->index_count;
    desc->data = mesh->data ? 1u : 0u;
    ecs_os_memcpy(data, mesh->vertices, (ecs_size_t)vertex_size);
    ecs_os_memcpy(data + vertex_size, mesh->indices, (ecs_size_t)index_size);
    if (mesh->surface_asset_count) {
        ecs_os_memcpy(data + vertex_size + index_size, mesh->surface_assets,
            mesh->surface_asset_count * sizeof(vec4));
    }

    if (data_size) {
        vec4 *out = (vec4*)(void*)(data + vertex_size + index_size + asset_size);
        int32_t i;
        for (i = 0; i < mesh->vertex_count; i ++) {
            vec4 *v = &out[i * BOX_RENDER_DATA_VECS];
            glm_vec4_copy(mesh->data[i * 2], v[0]);
            glm_vec4_copy(mesh->data[i * 2 + 1], v[1]);
            if (mesh->data_upper) {
                glm_vec4_copy(mesh->data_upper[i * 2], v[2]);
                glm_vec4_copy(mesh->data_upper[i * 2 + 1], v[3]);
            } else {
                glm_vec4_zero(v[2]);
                glm_vec4_zero(v[3]);
            }
        }
    }

    box_mesh_cache_hold(cache, handle);
    ecs_map_insert(&d->meshes, handle, 1);
done:
    return result;
}

int32_t box_draws_lod_levels(
    const box_render_packet_t *p)
{
    int32_t result = 0, i;
    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        int32_t levels = ecs_vec_get_t(&p->views, box_render_view_t, i)->lod.levels;
        result = levels > result ? levels : result;
    }

    return result > 1 ? result : 0;
}

#define BOX_LOD_VARIANT_INDICES (3 * 512)
#define BOX_LOD_TOTAL_INDICES (3 * 4096)

void box_draws_lod_collect(
    box_render_draws_t *d,
    const box_mesh_cache_t *cache,
    const box_draw_batch_t *b)
{
    if (!b->key.surface && b->key.blend == Opaque && !b->key.impostor &&
        box_render_is_mesh(b->key.pipeline))
    {
        const box_mesh_t *mesh = box_mesh_cache_get(cache, b->key.mesh);
        if (mesh && mesh->index_count >= BOX_LOD_VARIANT_INDICES) {
            ecs_entity_t component = box_mesh_cache_component(cache, b->key.mesh);
            *ecs_map_ensure(&d->lod_indices, component) +=
                (uint64_t)mesh->index_count * ecs_vec_count(&b->entities);
        }
    }
}

void box_draws_lods(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache,
    box_draw_batch_t *b,
    int32_t levels)
{
    int32_t l;
    bool projected = !levels;
    b->lod_pixels = 0;
    b->lod_radius = 0;
    ecs_os_memset_n(b->lods, 0, uint32_t, BOX_LOD_LEVELS_MAX);
    if (!b->ready || b->key.blend != Opaque || !box_render_is_mesh(b->key.pipeline) ||
        b->key.impostor)
    {
        goto done;
    }

    int32_t count = ecs_vec_count(&b->entities);
    if (!b->key.surface) {
        const box_mesh_t *mesh = box_mesh_cache_get(cache, b->key.mesh);
        if (mesh && mesh->index_count >= 72) {
            bool heavy = (int64_t)mesh->index_count * count >= BOX_LOD_TOTAL_INDICES;
            bool variant = projected && count < BOX_LOD_BATCH_MIN &&
                mesh->index_count >= BOX_LOD_VARIANT_INDICES;
            ecs_entity_t component = heavy || variant
                ? box_mesh_cache_component(cache, b->key.mesh) : 0;
            const ecs_map_val_t *indices = variant ? ecs_map_get(&d->lod_indices, component) : NULL;
            const box_shape_t *shape = component ? box_mesh_cache_shape(cache, component) : NULL;
            if (shape && ((heavy && (count >= BOX_LOD_BATCH_MIN || shape->authored_lods)) ||
                (indices && *indices >= BOX_LOD_TOTAL_INDICES)))
            {
                b->lod_pixels = shape->lod_limit ?
                    shape->lod_limit(box_mesh_cache_key(cache, b->key.mesh)) :
                    shape->desc.lod_pixels;
                if (b->lod_pixels > 0.0f) {
                    b->lod_radius = box_draws_lod_radius(b, mesh, count);
                    levels = BOX_LOD_LEVELS_MAX;
                }
            }
        }
    }

    b->lods[0] = b->key.mesh;
    for (l = 1; l < levels; l ++) {
        uint32_t handle = box_mesh_cache_lod_for_view(cache, b->key.mesh, l, projected);
        bool sent = handle && box_draws_mesh_send(p, d, cache, handle);
        b->lods[l] = sent ? handle : b->lods[l - 1];
    }

done:
    return;
}

void box_draws_meshes_release(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache)
{
    int32_t i;
    ecs_vec_clear(&d->released);
    if (d->meshes_releases == box_mesh_cache_releases(cache) &&
        d->meshes_checked == (int32_t)ecs_map_count(&d->meshes))
    {
        goto done;
    }

    d->meshes_releases = box_mesh_cache_releases(cache);
    ecs_map_iter_t it = ecs_map_iter(&d->meshes);
    while (ecs_map_next(&it)) {
        uint32_t handle = (uint32_t)ecs_map_key(&it);
        if (!box_mesh_cache_users(cache, handle)) {
            *ecs_vec_append_t(NULL, &d->released, uint32_t) = handle;
        }
    }

    for (i = 0; i < ecs_vec_count(&d->released); i ++) {
        uint32_t handle = *ecs_vec_get_t(&d->released, uint32_t, i);
        box_render_packet_resource(p, BOX_RENDER_MESH, BOX_RENDER_DESTROY, handle, 0);
        box_mesh_cache_unhold(cache, handle);
        ecs_map_remove(&d->meshes, handle);
    }

    d->meshes_checked = ecs_vec_count(&d->released) ? -1 : (int32_t)ecs_map_count(&d->meshes);
done:
    return;
}
