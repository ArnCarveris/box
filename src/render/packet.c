/**
 * @file render/packet.c
 * @brief Render packet storage: appending views, batches, uploads, copies and resource changes.
 */

#include "render.h"
#include "particles.h"
#include "packet_atmosphere.h"
#include "packet_effect.h"
#include "packet_light.h"
#include "packet_material.h"
#include "packet_portal.h"
#include "packet_probe.h"
#include "packet_terrain.h"
#include "packet_texture_graph.h"
#include "packet_transition.h"
#include "shadows.h"
#include "packet_water.h"
#include <stddef.h>
#include <string.h>

/** The element type of a vector of a packet */
typedef struct box_render_packet_vec_t {
    ecs_size_t size;        /**< Size of an element */
    const char *name;       /**< Name of the vector type, for debugging */
} box_render_packet_vec_t;

/** The element type of a vector of a packet, at the index of the member in
 * box_render_packet_t.vecs */
#define BOX_RENDER_PACKET_VEC(member, T)\
    [(offsetof(box_render_packet_t, member) - offsetof(box_render_packet_t, vecs)) /\
        sizeof(ecs_vec_t)] = { ECS_SIZEOF(T), "vec<" #T ">" }

/** The element types of the vectors of a packet, by their index in box_render_packet_t.vecs */
static const box_render_packet_vec_t box_render_packet_vecs[BOX_RENDER_PACKET_VECS] = {
    BOX_RENDER_PACKET_VEC(resources, box_render_resource_t),
    BOX_RENDER_PACKET_VEC(uploads, box_render_upload_t),
    BOX_RENDER_PACKET_VEC(scatters, box_render_scatter_t),
    BOX_RENDER_PACKET_VEC(composes, box_render_compose_t),
    BOX_RENDER_PACKET_VEC(copies, box_render_copy_t),
    BOX_RENDER_PACKET_VEC(views, box_render_view_t),
    BOX_RENDER_PACKET_VEC(batches, box_render_batch_t),
    BOX_RENDER_PACKET_VEC(runs, box_render_run_t),
    BOX_RENDER_PACKET_VEC(targets, box_render_target_t),
    BOX_RENDER_PACKET_VEC(effects, box_render_effect_t),
    BOX_RENDER_PACKET_VEC(bakes, box_render_bake_batch_t),
    BOX_RENDER_PACKET_VEC(probes, box_render_probe_capture_t),
    BOX_RENDER_PACKET_VEC(reflections, box_render_reflect_batch_t),
    BOX_RENDER_PACKET_VEC(particles, box_render_particle_pool_t),
    BOX_RENDER_PACKET_VEC(shadow_atlases, box_render_shadow_atlas_t),
    BOX_RENDER_PACKET_VEC(shadow_tiles, box_render_shadow_tile_t),
    BOX_RENDER_PACKET_VEC(shadow_regions, box_render_shadow_region_t),
    BOX_RENDER_PACKET_VEC(fog_volumes, box_render_fog_volume_t),
    BOX_RENDER_PACKET_VEC(planet_atmospheres, box_render_planet_atmos_t),
    BOX_RENDER_PACKET_VEC(star_fields, box_render_star_field_t),
    BOX_RENDER_PACKET_VEC(planet_lights, box_render_planet_light_t),
    BOX_RENDER_PACKET_VEC(planar_reflections, box_render_planar_t),
    BOX_RENDER_PACKET_VEC(water_ripples, box_render_water_ripples_t),
    BOX_RENDER_PACKET_VEC(ripple_sources, box_render_ripple_source_t),
    BOX_RENDER_PACKET_VEC(ripple_flows, box_render_ripple_flow_t),
    BOX_RENDER_PACKET_VEC(water_spectra, box_render_water_spectrum_t),
    BOX_RENDER_PACKET_VEC(impostor_blits, box_render_impostor_blit_t),
    BOX_RENDER_PACKET_VEC(impostor_reads, box_render_impostor_read_t),
    BOX_RENDER_PACKET_VEC(terrain_heights, box_render_terrain_height_t),
    BOX_RENDER_PACKET_VEC(terrain_stacks, box_render_terrain_stack_t),
    BOX_RENDER_PACKET_VEC(terrain_bakes, box_render_terrain_bake_t),
    BOX_RENDER_PACKET_VEC(terrain_indices, box_render_terrain_index_t),
    BOX_RENDER_PACKET_VEC(terrain_samples, box_render_terrain_sample_t),
    BOX_RENDER_PACKET_VEC(pcg_batches, box_render_pcg_batch_t),
    BOX_RENDER_PACKET_VEC(grasses, box_render_grass_t),
    BOX_RENDER_PACKET_VEC(debug_boxes, box_render_debug_box_t),
    BOX_RENDER_PACKET_VEC(debug_poses, mat4),
    BOX_RENDER_PACKET_VEC(portal_debug_boxes, box_render_debug_box_t),
    BOX_RENDER_PACKET_VEC(portal_debug_poses, mat4),
    BOX_RENDER_PACKET_VEC(portals, vec4),
    BOX_RENDER_PACKET_VEC(sectors, vec4),
    BOX_RENDER_PACKET_VEC(sunlit, bool),
    BOX_RENDER_PACKET_VEC(portal_marks, box_render_portal_mark_t),
    BOX_RENDER_PACKET_VEC(portal_mark_verts, vec4),
    BOX_RENDER_PACKET_VEC(portal_regions, box_render_portal_region_t),
    BOX_RENDER_PACKET_VEC(transitions, box_render_transition_record_t),
    BOX_RENDER_PACKET_VEC(progress, box_render_progress_t),
    BOX_RENDER_PACKET_VEC(redraw_changed, ecs_entity_t),
    BOX_RENDER_PACKET_VEC(redraw_live, ecs_entity_t),
    BOX_RENDER_PACKET_VEC(data, uint8_t),
};

/* The named vectors of a packet are exactly the vectors of vecs */
typedef char box_render_packet_vecs_check_t[
    offsetof(box_render_packet_t, data) + sizeof(ecs_vec_t) ==
        offsetof(box_render_packet_t, vecs) + sizeof(((box_render_packet_t*)0)->vecs) ? 1 : -1];

/** The storage of a packet: its vectors and the trim state of its data block, which a reset and
 * a copy keep while they assign the rest of the packet whole */
typedef struct box_render_packet_storage_t {
    ecs_vec_t vecs[BOX_RENDER_PACKET_VECS]; /**< The vectors */
    int32_t data_idle;      /**< box_render_packet_t.data_idle */
    int32_t data_peak;      /**< box_render_packet_t.data_peak */
} box_render_packet_storage_t;

/** Take the storage out of a packet.
 *
 * @param p The packet
 * @param out Receives the storage
 */
static void box_render_packet_storage_get(
    const box_render_packet_t *p,
    box_render_packet_storage_t *out)
{
    ecs_os_memcpy(out->vecs, p->vecs, ECS_SIZEOF(p->vecs));
    out->data_idle = p->data_idle;
    out->data_peak = p->data_peak;
}

/** Put the storage back into a packet.
 *
 * @param p The packet
 * @param storage The storage
 */
static void box_render_packet_storage_set(
    box_render_packet_t *p,
    const box_render_packet_storage_t *storage)
{
    ecs_os_memcpy(p->vecs, storage->vecs, ECS_SIZEOF(p->vecs));
    p->data_idle = storage->data_idle;
    p->data_peak = storage->data_peak;
}

void box_render_packet_init(
    box_render_packet_t *p)
{
    int32_t i;
    ecs_os_memset_t(p, 0, box_render_packet_t);
    for (i = 0; i < BOX_RENDER_PACKET_VECS; i ++) {
        const box_render_packet_vec_t *vec = &box_render_packet_vecs[i];
        ecs_assert(vec->size > 0, ECS_INTERNAL_ERROR, NULL);
        ecs_vec_init_w_dbg_info(NULL, &p->vecs[i], vec->size, 0, vec->name);
    }
}

void box_render_packet_fini(
    box_render_packet_t *p)
{
    int32_t i;
    for (i = 0; i < BOX_RENDER_PACKET_VECS; i ++) {
        ecs_vec_fini(NULL, &p->vecs[i], box_render_packet_vecs[i].size);
    }
}

void box_render_packet_reset(
    box_render_packet_t *p)
{
    int32_t used = ecs_vec_count(&p->data);
    int32_t capacity = ecs_vec_size(&p->data);
    box_render_packet_storage_t storage;
    int32_t i;
    box_render_packet_storage_get(p, &storage);
    *p = (box_render_packet_t){ .transmission_roughness = 1.0f };
    box_render_packet_storage_set(p, &storage);
    for (i = 0; i < BOX_RENDER_PACKET_VECS; i ++) {
        ecs_vec_clear(&p->vecs[i]);
    }

    if (capacity > BOX_RENDER_DATA_KEEP && (used <= BOX_RENDER_DATA_KEEP ||
        used < capacity / BOX_RENDER_DATA_TRIM_FILL))
    {
        p->data_peak = p->data_idle && p->data_peak > used ? p->data_peak : used;
        p->data_idle ++;
    } else {
        p->data_idle = 0;
    }

    if (p->data_idle >= BOX_RENDER_DATA_TRIM_RESETS) {
        ecs_vec_fini_t(NULL, &p->data, uint8_t);
        ecs_vec_init_t(NULL, &p->data, uint8_t, p->data_peak);
        p->data_idle = 0;
    }
}

/** Copy one vector of a packet into another, reusing the storage of the destination.
 *
 * @param dst The destination vector
 * @param src The source vector
 * @param size The element size
 */
static void box_render_vec_copy(
    ecs_vec_t *dst,
    const ecs_vec_t *src,
    ecs_size_t size)
{
    int32_t count = ecs_vec_count(src);
    ecs_vec_set_count(NULL, dst, size, count);
    if (count) {
        ecs_os_memcpy(ecs_vec_first(dst), ecs_vec_first(src), size * count);
    }
}

void box_render_packet_copy(
    box_render_packet_t *dst,
    const box_render_packet_t *src)
{
    box_render_packet_storage_t storage;
    int32_t i;
    box_render_packet_storage_get(dst, &storage);
    *dst = *src;
    box_render_packet_storage_set(dst, &storage);
    for (i = 0; i < BOX_RENDER_PACKET_VECS; i ++) {
        box_render_vec_copy(&dst->vecs[i], &src->vecs[i], box_render_packet_vecs[i].size);
    }
}

/** Check whether an element of a vector of a packet changes what the views of a frame show:
 * a resource, upload, scatter, compose, copy or transition record, or a capture or bake that
 * writes what the views sample.
 *
 * @param p The packet
 * @param vec The vector
 * @return Whether it is such a vector
 */
static bool box_render_packet_changes(
    const box_render_packet_t *p,
    const ecs_vec_t *vec)
{
    return vec == &p->resources || vec == &p->uploads || vec == &p->scatters ||
        vec == &p->composes || vec == &p->copies || vec == &p->transitions ||
        vec == &p->bakes || vec == &p->probes || vec == &p->reflections ||
        vec == &p->impostor_blits;
}

void* box_render_packet_append(
    box_render_packet_t *p,
    ecs_vec_t *vec,
    ecs_size_t size)
{
    ecs_assert(vec >= p->vecs && vec < &p->vecs[BOX_RENDER_PACKET_VECS],
        ECS_INVALID_PARAMETER, NULL);
    ecs_assert(box_render_packet_vecs[vec - p->vecs].size == size, ECS_INVALID_PARAMETER, NULL);
    if (box_render_packet_changes(p, vec)) {
        box_render_redraw_changed(p);
    }

    void *result = ecs_vec_append(NULL, vec, size);
    ecs_os_memset(result, 0, size);

    return result;
}

box_render_transition_record_t* box_render_packet_transition(
    box_render_packet_t *p,
    box_render_transition_op_t op,
    uint32_t node)
{
    box_render_transition_record_t *result = box_render_packet_append_t(
        p, transitions, box_render_transition_record_t);
    result->op = op;
    result->node = node;

    return result;
}

box_render_batch_t* box_render_packet_batch(
    box_render_packet_t *p)
{
    box_render_batch_t *result = box_render_packet_append_t(p, batches, box_render_batch_t);
    result->view = -1;

    return result;
}

void box_render_packet_batch_use(
    box_render_packet_t *p,
    const box_render_batch_t *b)
{
    box_render_packet_use(p, b->pipeline);
    if (box_render_is_mesh(b->pipeline)) {
        box_render_packet_use(p, b->depth);
        box_render_packet_use(p, BOX_RENDER_SHADER_CLUSTER);
        box_render_packet_use(p, BOX_RENDER_SHADER_SHADOW);
        box_render_packet_use(p, BOX_RENDER_SHADER_SHADOW_CLIP);
        box_render_packet_use(p, BOX_RENDER_SHADER_CULL);
        box_render_packet_use(p, BOX_RENDER_SHADER_RECEIVERS);
    }

    if (b->pipeline == BOX_RENDER_SHADER_SHAPE2D) {
        box_render_packet_use(p, BOX_RENDER_SHADER_CULL);
    }

    if (b->transmissive) {
        box_render_packet_use(p, BOX_RENDER_SHADER_TRANSMISSION);
    }
}

void box_render_packet_view_use(
    box_render_packet_t *p,
    const box_render_view_t *v)
{
    if (v->debug.grid.enabled) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_GRID);
    }

    if (v->debug.wireframe != WireframeOff) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_WIRE);
    }

    if (v->debug.overdraw != OverdrawOff) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_OVERDRAW);
    }

    if (v->debug.light_probes || v->debug.reflection_probes) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_PROBES);
    }

    if (v->debug_box_count) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_BVH);
    }

    if (v->freeze.enabled || v->debug.cascades) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_FRUSTUM);
    }

    if (v->debug.cascades) {
        box_render_packet_use(p, BOX_RENDER_SHADER_DEBUG_CASCADES);
    }
}

box_render_scatter_t* box_render_packet_scatter(
    box_render_packet_t *p)
{
    box_render_scatter_t *result = box_render_packet_append_t(p, scatters, box_render_scatter_t);
    box_render_packet_use(p, BOX_RENDER_SHADER_SCATTER);

    return result;
}

box_render_compose_t* box_render_packet_compose(
    box_render_packet_t *p)
{
    box_render_compose_t *result = box_render_packet_append_t(p, composes, box_render_compose_t);
    box_render_packet_use(p, BOX_RENDER_SHADER_COMPOSE);

    return result;
}

/** Reserve an aligned block in the data of a packet.
 *
 * @param p The packet
 * @param size Bytes to reserve
 * @param offset_out The offset of the block
 * @return The block, NULL when size is 0
 */
static void* box_render_packet_alloc(
    box_render_packet_t *p,
    uint32_t size,
    uint32_t *offset_out)
{
    void *result = NULL;
    int32_t count = ecs_vec_count(&p->data);
    int32_t offset = (count + BOX_RENDER_DATA_ALIGN - 1) & ~(BOX_RENDER_DATA_ALIGN - 1);
    *offset_out = (uint32_t)offset;
    if (!size) {
        goto done;
    }

    ecs_vec_set_count_t(NULL, &p->data, uint8_t, offset + (int32_t)size);
    result = ecs_vec_get_t(&p->data, uint8_t, offset);
done:
    return result;
}

void* box_render_packet_upload(
    box_render_packet_t *p,
    uint32_t buffer,
    uint32_t offset,
    uint32_t size)
{
    box_render_upload_t *upload = ecs_vec_append_t(NULL, &p->uploads, box_render_upload_t);
    box_render_redraw_changed(p);
    upload->buffer = buffer;
    upload->offset = offset;
    upload->size = size;

    return box_render_packet_alloc(p, size, &upload->data);
}

box_render_target_t* box_render_packet_target(
    box_render_packet_t *p,
    uint32_t handle,
    const char *capture)
{
    uint32_t size = capture ? (uint32_t)ecs_os_strlen(capture) + 1 : 0;
    uint32_t offset = 0;
    char *path = box_render_packet_alloc(p, size, &offset);
    box_render_target_t *result = box_render_packet_append_t(p, targets, box_render_target_t);
    result->handle = handle;
    result->capture = offset;
    result->capture_size = size;
    if (path) {
        ecs_os_memcpy(path, capture, (ecs_size_t)size);
    }

    return result;
}

void* box_render_packet_resource(
    box_render_packet_t *p,
    box_render_resource_kind_t kind,
    box_render_resource_op_t op,
    uint32_t handle,
    uint32_t size)
{
    box_render_resource_t *resource = ecs_vec_append_t(
        NULL, &p->resources, box_render_resource_t);
    resource->kind = kind;
    resource->op = op;
    resource->handle = handle;
    resource->size = size;
    if (kind != BOX_RENDER_TARGET) {
        box_render_redraw_changed(p);
    }

    if (kind == BOX_RENDER_TEXTURE_GRAPH && op != BOX_RENDER_DESTROY) {
        box_render_packet_use(p, BOX_RENDER_SHADER_TEXTURE_GRAPH);
    } else if ((kind == BOX_RENDER_ATMOSPHERE && op != BOX_RENDER_DESTROY) ||
        kind == BOX_RENDER_ATMOSPHERE_ENVIRONMENT)
    {
        box_render_packet_use(p, BOX_RENDER_SHADER_ATMOSPHERE);
    }

    if (kind == BOX_RENDER_ENVIRONMENT_IMAGE) {
        box_render_packet_use(p, BOX_RENDER_SHADER_ENVIRONMENT);
    }

    if (kind == BOX_RENDER_ENVIRONMENT_IMAGE || kind == BOX_RENDER_ATMOSPHERE_ENVIRONMENT ||
        (kind == BOX_RENDER_ENVIRONMENT && op != BOX_RENDER_DESTROY))
    {
        box_render_packet_use(p, BOX_RENDER_SHADER_BAKE);
    }

    return box_render_packet_alloc(p, size, &resource->data);
}

void* box_render_packet_reserve(
    box_render_packet_t *p,
    uint32_t size,
    uint32_t *offset_out)
{
    return box_render_packet_alloc(p, size, offset_out);
}

const void* box_render_packet_data(
    const box_render_packet_t *p,
    uint32_t offset)
{
    return ECS_OFFSET(p->data.array, offset);
}
