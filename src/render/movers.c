/**
 * @file render/movers.c
 * @brief Movers: the entities that own DynamicTransform, which place the mover batches.
 *
 * A shape that inherits DynamicTransform through DynamicTransformSpread keeps its transform
 * relative to its mover in a mover page, written when that transform changes.
 *
 * Movers take their index from the mover registry of box.transform. The mover table holds the
 * world transform of every mover with slots by that index, sent every frame a mover moved, and
 * the compose pass places the slots in the world with it.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "draw_mover.h"
#include "draw_store.h"
#include "transitions.h"
#include <math.h>

/** Records the mover table on the GPU holds at least, doubling from there */
#define BOX_DRAWS_MOVERS_MIN (64)

/** Relative change of the uniform scale of a mover past which its slots are written again */
#define BOX_DRAWS_MOVER_SCALE_EPSILON (1e-4f)

void box_draws_movers_init(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    ecs_vec_init_t(NULL, &d->movers, box_draw_mover_t, 0);
    box_draw_mover_t *identity = ecs_vec_append_t(NULL, &d->movers, box_draw_mover_t);
    ecs_os_memset_t(identity, 0, box_draw_mover_t);
    identity->pose.rows[0][0] = 1.0f;
    identity->pose.rows[1][1] = 1.0f;
    identity->pose.rows[2][2] = 1.0f;
    identity->was = identity->pose;
    identity->scale = 1.0f;
    d->registry = box_transform_movers(world);
    d->mover_watch = box_transform_movers_watch(d->registry);
    ecs_vec_init_t(NULL, &d->movers_moved, uint32_t, 0);
    ecs_map_init(&d->locals, NULL);
    ecs_map_init(&d->frame_poses, NULL);
    ecs_vec_init_t(NULL, &d->frame_cache, box_draw_frame_pose_t, 0);
    d->movers_size = 0;
}

void box_draws_movers_fini(
    box_render_draws_t *d)
{
    ecs_vec_fini_t(NULL, &d->movers, box_draw_mover_t);
    ecs_vec_fini_t(NULL, &d->movers_moved, uint32_t);
    ecs_map_fini(&d->locals);
    ecs_map_fini(&d->frame_poses);
    ecs_vec_fini_t(NULL, &d->frame_cache, box_draw_frame_pose_t);
}

void box_draws_movers_reset(
    box_render_draws_t *d)
{
    d->movers_size = 0;
    d->movers_dirty = true;
}

box_draw_mover_t* box_draws_mover(
    const box_render_draws_t *d,
    uint32_t index)
{
    return ecs_vec_get_t(&d->movers, box_draw_mover_t, (int32_t)index);
}

/** Write the world transform of a mover as the rows of a transform.
 *
 * @param out The transform
 * @param t World transform of the mover
 */
static void box_draws_mover_rows(
    box_render_transform_t *out,
    const WorldTransform *t)
{
    box_render_transform_world(out, t, NULL);
}

/** Flag a mover as moved in this extract, so the shadows of its casters are recorded and the
 * next send keeps where it was.
 *
 * @param d The state
 * @param m The mover
 * @param index The index of the mover
 */
static void box_draws_mover_moved(
    box_render_draws_t *d,
    box_draw_mover_t *m,
    uint32_t index)
{
    if (!m->moved) {
        m->moved = true;
        *ecs_vec_append_t(NULL, &d->movers_moved, uint32_t) = index;
    }
}

uint32_t box_draws_mover_ref(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t mover)
{
    uint32_t result = mover ? box_transform_mover_find(d->registry, mover) : 0;
    int32_t count = ecs_vec_count(&d->movers);
    box_draw_mover_t *m = result && result < (uint32_t)count ? box_draws_mover(d, result) : NULL;
    if (!mover || (m && m->refs)) {
        if (m) {
            m->refs ++;
        }

        goto done;
    }

    result = box_transform_mover_ref(world, d->registry, mover);
    if (result >= (uint32_t)count) {
        ecs_vec_set_count_t(NULL, &d->movers, box_draw_mover_t, (int32_t)result + 1);
        ecs_os_memset_n(box_draws_mover(d, (uint32_t)count), 0, box_draw_mover_t,
            (int32_t)result + 1 - count);
    }

    m = box_draws_mover(d, result);
    ecs_os_memset_t(m, 0, box_draw_mover_t);
    m->refs = 1;
    const WorldTransform *t = box_transform_mover_pose(d->registry, result);
    box_draws_mover_rows(&m->pose, t);
    m->scale = box_transform_world_scale(t);
    m->was = m->pose;
    box_draws_mover_moved(d, m, result);
done:
    return result;
}

void box_draws_mover_unref(
    box_render_draws_t *d,
    uint32_t index)
{
    box_draw_mover_t *m;
    if (!index || index >= (uint32_t)ecs_vec_count(&d->movers)) {
        goto done;
    }

    m = box_draws_mover(d, index);
    if (m->refs && !(-- m->refs)) {
        box_transform_mover_unref(d->registry, index);
    }
done:
    return;
}

void box_draws_movers_send(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&d->movers), moved_count;
    const uint32_t *moved = box_transform_movers_moved(d->registry, d->mover_watch,
        &moved_count);
    (void)p;
    for (i = 0; i < ecs_vec_count(&d->movers_moved); i ++) {
        box_draw_mover_t *m = box_draws_mover(d, *ecs_vec_get_t(&d->movers_moved, uint32_t, i));
        m->was = m->pose;
        m->moved = false;
        d->movers_dirty = true;
    }

    ecs_vec_clear(&d->movers_moved);
    for (i = 0; i < moved_count; i ++) {
        uint32_t index = moved[i];
        box_draw_mover_t *m = index < (uint32_t)count ? box_draws_mover(d, index) : NULL;
        ecs_entity_t e = m && m->refs ? box_transform_mover_entity(d->registry, index) : 0;
        box_render_transform_t pose;
        if (!e || !ecs_is_alive(world, e)) {
            continue;
        }

        const WorldTransform *t = box_transform_mover_pose(d->registry, index);
        box_draws_mover_rows(&pose, t);
        if (ecs_os_memcmp_t(&pose, &m->pose, box_render_transform_t)) {
            m->pose = pose;
            box_draws_mover_moved(d, m, index);
            d->movers_dirty = true;
        }

        float scale = box_transform_world_scale(t);
        if (fabsf(scale - m->scale) > BOX_DRAWS_MOVER_SCALE_EPSILON * fabsf(m->scale)) {
            m->scale = scale;
            *ecs_vec_append_t(NULL, &d->moved, box_draw_moved_t) = (box_draw_moved_t){
                .root = e, .kinds = BOX_DRAW_TRANSFORM | BOX_DRAW_FADE
            };
        }
    }
}

/** Send the mover table when a mover moved or joined, creating it larger when it outgrew its
 * buffer.
 *
 * @param d The state
 * @param p The packet
 */
static void box_draws_movers_upload(
    box_render_draws_t *d,
    box_render_packet_t *p)
{
    int32_t i, count = ecs_vec_count(&d->movers);
    if ((uint32_t)count > d->movers_size) {
        uint32_t size = d->movers_size ? d->movers_size : BOX_DRAWS_MOVERS_MIN;
        while (size < (uint32_t)count) {
            size *= 2;
        }

        box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
            BOX_RENDER_CREATE, BOX_RENDER_BUFFER_MOVERS, sizeof(box_render_buffer_desc_t));
        desc->size = (uint64_t)size * sizeof(box_render_transform_t);
        desc->usage = BOX_RENDER_BUFFER_STORAGE;
        d->movers_size = size;
        d->movers_dirty = true;
    }

    if (d->movers_dirty) {
        uint32_t size = (uint32_t)count * (uint32_t)sizeof(box_render_transform_t);
        box_render_transform_t *out = box_render_packet_upload(p, BOX_RENDER_BUFFER_MOVERS, 0,
            size);
        for (i = 0; i < count; i ++) {
            out[i] = box_draws_mover(d, (uint32_t)i)->pose;
        }

        d->stats.upload_bytes += size;
        d->stats.transform_bytes += size;
        d->movers_dirty = false;
    }
}

void box_draws_compose(
    box_render_transform_t *out,
    const box_render_transform_t *pose,
    const box_render_transform_t *local)
{
    const box_render_transform_t *placed = pose->cell[3] ? pose : local;
    box_render_transform_t result;
    int32_t r, c, k;
    for (r = 0; r < 3; r ++) {
        for (c = 0; c < 4; c ++) {
            float sum = c == 3 ? pose->rows[r][3] : 0.0f;
            for (k = 0; k < 3; k ++) {
                sum += pose->rows[r][k] * local->rows[k][c];
            }

            result.rows[r][c] = sum;
        }
    }

    ecs_os_memcpy(result.cell, placed->cell, ECS_SIZEOF(result.cell));
    *out = result;
}

void box_draws_relative(
    box_render_transform_t *out,
    const WorldTransform *mover,
    const box_render_transform_t *model)
{
    double a[3][3], inv[3][3], t[3], det;
    dvec3 position;
    int32_t r, c, k;
    if (!mover) {
        *out = *model;
        goto done;
    }

    box_render_transform_position(model, position);
    for (r = 0; r < 3; r ++) {
        for (c = 0; c < 3; c ++) {
            a[r][c] = mover->basis[c][r];
        }

        t[r] = mover->position[r];
    }

    inv[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    inv[0][1] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    inv[0][2] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    inv[1][0] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    inv[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    inv[1][2] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    inv[2][0] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    inv[2][1] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    inv[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    det = a[0][0] * inv[0][0] + a[0][1] * inv[1][0] + a[0][2] * inv[2][0];
    if (!(fabs(det) > 1e-30) || !isfinite(det)) {
        *out = *model;
        goto done;
    }

    for (r = 0; r < 3; r ++) {
        for (c = 0; c < 3; c ++) {
            inv[r][c] /= det;
        }
    }

    for (r = 0; r < 3; r ++) {
        for (c = 0; c < 4; c ++) {
            double sum = 0.0;
            for (k = 0; k < 3; k ++) {
                sum += inv[r][k] * (c == 3 ? position[k] - t[k] : (double)model->rows[k][c]);
            }

            out->rows[r][c] = (float)sum;
        }

        out->cell[r] = 0;
    }

    out->cell[3] = 0;

done:
    return;
}

uint32_t* box_draws_slot_mover(
    box_draw_batch_t *b,
    int32_t slot)
{
    return b->key.mover
        ? ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_MOVER], uint32_t, slot)
        : NULL;
}

const box_render_transform_t* box_draws_slot_world(
    const box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    box_render_transform_t *tmp)
{
    const box_render_transform_t *result = box_draws_slot_transform(b, slot);
    uint32_t *mover = box_draws_slot_mover(b, slot);
    if (mover) {
        box_draws_compose(tmp, &box_draws_mover(d, *mover & BOX_RENDER_MOVER_INDEX)->pose,
            result);
        result = tmp;
    }

    return result;
}

void box_draws_frame_write(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    box_draw_batch_t *b,
    int32_t slot,
    const box_render_transform_t *model,
    bool lookup)
{
    box_draw_frame_src_t *src = box_draws_slot_frame_src(b, slot);
    box_render_transform_t *out = box_draws_slot_frame(b, slot);
    uint32_t *mover = box_draws_slot_mover(b, slot);
    bool was_live = src->live;
    if (lookup) {
        box_draws_frame_src(world, e, src);
    }

    if (!mover) {
        box_draws_frame_record(world, d, src, out, model);
        goto done;
    }

    const box_draw_frame_pose_t *pose = src->frame
        ? box_draws_frame_pose(world, d, src->frame) : NULL;
    if (src->mode == MappingObject || !pose || !pose->valid) {
        box_draws_frame_record(world, d, src, out, box_draws_slot_transform(b, slot));
        *mover |= BOX_RENDER_MOVER_FRAME;
        goto done;
    }

    ecs_entity_t own = box_transform_mover_entity(d->registry,
        *mover & BOX_RENDER_MOVER_INDEX);
    src->live = box_transform_mover_of(world, src->frame) != own;
    box_draws_frame_record(world, d, src, out, model);
    *mover &= ~BOX_RENDER_MOVER_FRAME;
done:
    b->live_frames += (int32_t)src->live - (int32_t)was_live;

    return;
}

/** Hash the local transform of an entity: its Position, Rotation and Scale, owned or inherited,
 * or the WorldTransform a ManualTransform entity has.
 *
 * @param world The world
 * @param e The entity
 * @return The hash, never 0
 */
static uint64_t box_draws_local_hash(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const WorldTransform *manual = ecs_has_id(world, e, ManualTransform)
        ? ecs_get(world, e, WorldTransform) : NULL;
    const void *parts[5] = {
        ecs_get(world, e, Position), ecs_get(world, e, Rotation), ecs_get(world, e, Scale),
        manual ? (const void*)manual->position : NULL, manual ? (const void*)manual->basis : NULL
    };
    const ecs_size_t sizes[5] = {
        ECS_SIZEOF(Position), ECS_SIZEOF(Rotation), ECS_SIZEOF(Scale), ECS_SIZEOF(dvec3),
        ECS_SIZEOF(mat3)
    };
    uint64_t result = BOX_HASH_SEED;
    uint8_t i;
    for (i = 0; i < 5; i ++) {
        uint8_t tag = (uint8_t)(i + 1);
        result = box_hash_bytes(result, &tag, ECS_SIZEOF(tag));
        if (parts[i]) {
            result = box_hash_bytes(result, parts[i], sizes[i]);
        }
    }

    return result ? result : 1;
}

/** Remember the entities under a mover whose local transform changed as roots of subtrees that
 * move in the frame of their mover, which keep their keys.
 *
 * A mover that moves itself does not move its subtree in its frame, and an entity set to the
 * local transform its subtree was last written with, as a template run again, writes nothing.
 *
 * @param it The iterator of the observer
 */
static void BoxDrawsOnLocal(
    ecs_iter_t *it)
{
    box_render_draws_t *d = it->ctx;
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (box_transform_mover_of(it->world, e) == e) {
            continue;
        }

        uint64_t hash = box_draws_local_hash(it->world, e);
        ecs_map_val_t *last = ecs_map_ensure(&d->locals, e);
        if (*last == hash) {
            continue;
        }

        *last = hash;
        *ecs_vec_append_t(NULL, &d->moved, box_draw_moved_t) = (box_draw_moved_t){
            .root = e, .kinds = BOX_DRAW_TRANSFORM | BOX_DRAW_FADE
        };
    }

done:
    return;
}

/** Remember the entities that got or lost an owned DynamicTransform as roots of subtrees whose
 * mover changed, and make the 2D draw order again, as a mover's z may no longer order it
 * (box_draws_z of order.c).
 *
 * The root itself takes its key again: a shape under a mover that owns DynamicTransform leaves
 * the mover batches, and joins them again when it loses it.
 *
 * @param it The iterator of the observer
 */
static void BoxDrawsOnMover(
    ecs_iter_t *it)
{
    box_render_draws_t *d = it->ctx;
    int32_t i;
    d->order_dirty = true;
    for (i = 0; !ecs_is_fini(it->world) && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_draws_mark(it->world, d, e, BOX_DRAW_ALL);
        *ecs_vec_append_t(NULL, &d->moved, box_draw_moved_t) = (box_draw_moved_t){
            .root = e, .kinds = BOX_DRAW_TRANSFORM | BOX_DRAW_FADE
        };
    }
}

void box_draws_mover_observers(
    ecs_world_t *world)
{
    ecs_id_t ids[] = { ecs_id(Position), ecs_id(Rotation), ecs_id(Scale) };
    const char *names[] = { "DrawsOnLocalPosition", "DrawsOnLocalRotation", "DrawsOnLocalScale" };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        box_draws_observer(world, names[i], (ecs_observer_desc_t){
            .query.terms = {
                { .id = ids[i] },
                { .id = DynamicTransform, .inout = EcsInOutNone }
            },
            .events = { EcsOnSet } }, BoxDrawsOnLocal);
    }

    box_draws_observer(world, "DrawsOnManualWorld", (ecs_observer_desc_t){
        .query.terms = {
            { .id = ecs_id(WorldTransform) },
            { .id = ManualTransform, .inout = EcsInOutNone },
            { .id = DynamicTransform, .inout = EcsInOutNone }
        },
        .events = { EcsOnSet } }, BoxDrawsOnLocal);
    box_draws_observer(world, "DrawsOnMover", (ecs_observer_desc_t){
        .query.terms = {{ .id = DynamicTransform, .src.id = EcsSelf }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxDrawsOnMover);
}

void box_draws_live_frames(
    const ecs_world_t *world,
    box_render_draws_t *d)
{
    int32_t i, s, count = ecs_vec_count(&d->batches);
    for (i = 0; i < count; i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        if (!b->alive || !b->key.mover || !b->key.frame || !b->live_frames) {
            continue;
        }

        for (s = 0; s < ecs_vec_count(&b->entities); s ++) {
            box_draw_frame_src_t *src = box_draws_slot_frame_src(b, s);
            box_render_transform_t tmp;
            if (src->live) {
                box_draws_frame_record(world, d, src, box_draws_slot_frame(b, s),
                    box_draws_slot_world(d, b, s, &tmp));
            }
        }
    }
}

void box_draws_composes(
    box_render_packet_t *p,
    box_render_draws_t *d)
{
    static const int32_t stores[] = {
        BOX_DRAWS_STORE_MOVER, BOX_DRAWS_STORE_MOVER_SURFACE, BOX_DRAWS_STORE_MOVER_FRAME,
        BOX_DRAWS_STORE_MOVER_FRAME_SURFACE
    };
    int32_t i, pg, composes = ecs_vec_count(&p->composes);
    box_render_redraw_scope_t scope = box_render_redraw_push(p, BOX_RENDER_REDRAW_NONE, 0);
    for (i = 0; i < (int32_t)(sizeof(stores) / sizeof(stores[0])); i ++) {
        box_draw_store_t *store = &d->stores[stores[i]];
        for (pg = 0; pg < ecs_vec_count(&store->pages); pg ++) {
            const box_draw_page_t *page = box_draws_store_page(store, pg);
            if (!page->alive || !page->capacity || !page->top) {
                continue;
            }

            box_render_compose_t *c = box_render_packet_compose(p);
            c->page = box_draws_store_handle(store, pg, BOX_RENDER_STREAM_TRANSFORM);
            c->count = page->top < page->capacity ? page->top : page->capacity;
        }
    }

    box_render_redraw_pop(p, scope);
    if (ecs_vec_count(&p->composes) > composes) {
        box_draws_movers_upload(d, p);
    }
}

bool box_draws_mover_table(
    const ecs_world_t *world,
    const ecs_table_t *table,
    bool flat,
    ecs_id_t spread)
{
    return !flat && ecs_table_has_id(world, table, spread) &&
        !ecs_table_has_id(world, table, DynamicTransform) &&
        !ecs_table_has_id(world, table, TransitionTransform) &&
        !ecs_table_has_id(world, table, ecs_id(PlanarReflection));
}

void box_draws_shadow_slot(
    const ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    int32_t change)
{
    box_render_transform_t tmp;
    if (box_draws_shadow_records(d, b)) {
        box_draws_shadow_region(world, d, b, box_draws_slot_world(d, b, slot, &tmp),
            box_draws_slot_surface(b, slot), change);
    }
}

void box_draws_key_bake(
    ecs_world_t *world,
    ecs_entity_t e,
    bool allowed,
    box_draw_key_t *key)
{
    key->bake = allowed && key->blend == Opaque && !ecs_has_id(world, e, DynamicTransform) &&
        !ecs_has_id(world, e, TransitionTransform) && !ecs_has_id(world, e, ManualTransform) &&
        !ecs_has_id(world, e, NoBake) && !box_projection_anchored(world, e) &&
        (ecs_has(world, key->scene ? key->scene : ecs_id(LightBake), LightBake) ||
         ecs_has(world, key->scene ? key->scene : ecs_id(ReflectionBake), ReflectionBake));
    key->carried = allowed && key->blend == Opaque && !ecs_has_id(world, e, NoBake) &&
        (key->mover || ecs_has_id(world, e, DynamicTransform));
}
