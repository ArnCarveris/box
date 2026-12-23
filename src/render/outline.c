/**
 * @file render/outline.c
 * @brief The instances the views outline (ViewOutline): the mesh instances of the entities of
 * an outline and of their descendants, which the backend draws into a mask (gpu_outline.c).
 *
 * The draw extract sends them after the batches, so every instance points at the record of its
 * batch in the packet; a view without an outline, or whose entities draw no mesh, sends none.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_mover.h"
#include <math.h>
#include <stdlib.h>

/** Order the instances of an outline by batch, level and active, so that consecutive ones
 * draw together, then by slot.
 *
 * @param a The first instance
 * @param b The second instance
 * @return Negative when a comes first
 */
static int box_draws_outline_cmp(
    const void *a,
    const void *b)
{
    const box_render_outline_t *x = a, *y = b;
    int result = (x->batch > y->batch) - (x->batch < y->batch);
    if (!result) {
        result = (x->level > y->level) - (x->level < y->level);
    }

    if (!result) {
        result = (x->active > y->active) - (x->active < y->active);
    }

    if (!result) {
        result = (x->slot > y->slot) - (x->slot < y->slot);
    }

    return result;
}

/** Get the level of detail a view draws a slot of an opaque batch at, as the cull pass picks
 * it (cull_lod of cull.wgsl): the last level whose distance the bounding sphere of the slot is
 * at from the camera, without the crossfade.
 *
 * @param d The state
 * @param b The batch
 * @param slot The slot
 * @param v The view
 * @return The level, 0 for a view without levels or a blended batch
 */
static uint32_t box_draws_outline_level(
    const box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    const box_render_view_t *v)
{
    uint32_t result = 0;
    box_render_transform_t tmp;
    mat4 m;
    vec3 center;
    int32_t l;
    if (v->lod.levels < 2 || b->key.blend != Opaque || !b->local_valid) {
        goto done;
    }

    const box_render_transform_t *w = b->key.mover
        ? box_draws_slot_world(d, b, slot, &tmp)
        : ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_TRANSFORM], box_render_transform_t, slot);
    box_render_transform_mat4(w, d->origin, m);
    glm_mat4_mulv3(m, (vec3){ b->local[0], b->local[1], b->local[2] }, 1.0f, center);
    float scale = glm_max(glm_max(glm_vec3_norm(m[0]), glm_vec3_norm(m[1])),
        glm_vec3_norm(m[2]));
    float radius = glm_vec3_norm((vec3){ b->local[3], b->local[4], b->local[5] }) * scale;
    const vec4 *camera = v->freeze.enabled ? v->freeze.camera_transform : v->camera_transform;
    float distance = glm_max(glm_vec3_distance(center, ECS_CONST_CAST(float*, camera[3])) -
        radius, 0.0f);
    for (l = 1; l < v->lod.levels; l ++) {
        if (distance >= v->lod.distances[l]) {
            result = (uint32_t)l;
        }
    }

done:
    return result;
}

/** Add the mesh instance of an entity to the outline of a view: an entity whose batch is in
 * the packet, draws a 3D mesh other than a terrain tile and belongs to the scene of the view.
 *
 * @param d The state
 * @param p The packet
 * @param v The view
 * @param e The entity
 * @param active Whether the entity is under the active entity of the outline
 * @param out The instances, appended to
 */
static void box_draws_outline_add(
    box_render_draws_t *d,
    const box_render_packet_t *p,
    const box_render_view_t *v,
    const DrawSlot *e,
    bool active,
    ecs_vec_t *out)
{
    box_draw_batch_t *b = e && e->batch >= 0 ? box_draws_batch(d, e->batch) : NULL;
    if (!b || !b->alive || !b->ready || b->record_frame != p->frame ||
        b->key.scene != v->scene || !box_render_is_mesh(b->key.pipeline) || b->key.terrain ||
        e->slot < 0 || e->slot >= ecs_vec_count(&b->entities))
    {
        goto done;
    }

    box_render_outline_t *o = ecs_vec_append_t(NULL, out, box_render_outline_t);
    o->batch = b->record;
    o->slot = b->first + (uint32_t)e->slot;
    o->level = box_draws_outline_level(d, b, e->slot, v);
    o->active = active ? 1u : 0u;
done:
    return;
}

/** Add the mesh instances of an entity and its descendants to the outline of a view, leaving
 * out prefabs.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 * @param v The view
 * @param e The entity
 * @param active Whether the entity is under the active entity of the outline
 * @param out The instances, appended to
 */
static void box_draws_outline_walk(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_render_packet_t *p,
    const box_render_view_t *v,
    ecs_entity_t e,
    bool active,
    ecs_vec_t *out)
{
    int32_t i;
    box_draws_outline_add(d, p, v, ecs_get(world, e, DrawSlot), active, out);
    if (ecs_map_count(&d->placed_tiles) && ecs_has(world, e, PcgArea)) {
        ecs_map_iter_t tiles = ecs_map_iter(&d->placed_tiles);
        while (ecs_map_next(&tiles)) {
            const box_draw_placed_tile_t *tile = ecs_map_ptr(&tiles);
            if (tile->area != e) {
                continue;
            }

            const int32_t *handles = ecs_vec_first(&tile->handles);
            for (i = 0; i < ecs_vec_count(&tile->handles); i ++) {
                if (handles[i] >= 0) {
                    const DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, handles[i]);
                    box_draws_outline_add(d, p, v, s, active, out);
                }
            }
        }
    }

    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (!ecs_has_id(world, it.entities[i], EcsPrefab)) {
                box_draws_outline_walk(world, d, p, v, it.entities[i], active, out);
            }
        }
    }
}

/** Fill the outline of a view from the ViewOutline of its View entity, which a capture of its
 * camera shares: its look, and its instances in the packet data, ordered by
 * box_draws_outline_cmp.
 *
 * @param world The world
 * @param d The state
 * @param p The packet
 * @param v The view
 */
static void box_draws_send_outline(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const ViewOutline *o = v->view && !v->outer ? ecs_get(world, v->view, ViewOutline) : NULL;
    int32_t i, count = o ? ecs_vec_count(&o->entities) : 0;
    uint32_t offset = 0;
    ecs_vec_clear(&d->outlines);
    if (!o || !(o->width > 0.0f) || !box_camera_has_depth(&v->camera_data)) {
        goto done;
    }

    box_render_packet_use(p, BOX_RENDER_SHADER_OUTLINE);
    v->outline.width = o->width;
    const ecs_entity_t *entities = ecs_vec_first(&o->entities);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = entities[i];
        if (e && ecs_is_alive(world, e)) {
            box_draws_outline_walk(world, d, p, v, e, e == o->active, &d->outlines);
        }
    }

    int32_t total = ecs_vec_count(&d->outlines);
    if (!total) {
        goto done;
    }

    box_render_outline_t *sorted = ecs_vec_first(&d->outlines);
    qsort(sorted, (size_t)total, sizeof(box_render_outline_t), box_draws_outline_cmp);
    box_render_outline_t *data = box_render_packet_reserve(p,
        (uint32_t)total * (uint32_t)sizeof(box_render_outline_t), &offset);
    ecs_os_memcpy_n(data, sorted, box_render_outline_t, total);
    v->outline = (box_render_view_outline_t){
        .color = o->color,
        .active_color = o->active_color,
        .width = o->width,
        .hidden = glm_clamp(isfinite(o->hidden) ? o->hidden : 0.0f, 0.0f, 1.0f),
        .data = offset,
        .count = total
    };
done:
    return;
}

void box_draws_send_outlines(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        v->outline = (box_render_view_outline_t){0};
        box_draws_send_outline(world, d, p, v);
    }
}
