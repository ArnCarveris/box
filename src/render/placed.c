/**
 * @file render/placed.c
 * @brief Slots of the records of GPU placement that draw without entities: a slot per static
 * mesh (part) of the prefab of each record in placed batches, kept by tile, so the cull, the
 * levels of detail, the draw ranges and the shadows of the batches apply to them as to shapes.
 *
 * A placed batch is keyed like the shapes of the part of the prefab, apart from the shapes. Its
 * slots belong to no entity: each has a handle whose DrawSlot follows its slot when it moves.
 *
 * A tile writes its slots when its records arrive, and adds or removes the slots of the records
 * that stopped or started being entities.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "draw_mover.h"
#include "draw_store.h"
#include "render.h"
#include "../pcg/place.h"

/** The slots of a tile of an area */
typedef struct box_draw_placed_tile_t {
    ecs_entity_t area;         /**< The pcg.Area entity */
    uint64_t tile;             /**< Key of the tile */
    uint64_t generation;       /**< Generation of the records the slots were written for */
    uint64_t shown_revision;   /**< Revision of the records that draw the slots are of */
    uint64_t looks;            /**< Hash of the looks the slots were written with */
    int64_t tick;              /**< Update the tile was last in the rings in */
    ecs_vec_t first;           /**< int32_t per record, its first handle in handles, -1 when
                                *   it does not draw */
    ecs_vec_t handles;         /**< int32_t, handles of the slots of the parts of the records */
} box_draw_placed_tile_t;

/** The key and material of a part in this update */
typedef struct box_draw_placed_part_t {
    bool drawn;                /**< The part draws in a placed batch */
    box_draw_key_t key;        /**< Its key */
    ShapeMesh shape;           /**< Its mesh */
    box_draw_material_t material; /**< Its material */
    uint32_t material_id;      /**< Its slot of the material table */
} box_draw_placed_part_t;

void box_draws_placed_init(
    box_render_draws_t *d)
{
    ecs_vec_init_t(NULL, &d->placed_slots, DrawSlot, 0);
    ecs_vec_init_t(NULL, &d->placed_free, int32_t, 0);
    ecs_map_init(&d->placed_tiles, NULL);
    ecs_vec_init_t(NULL, &d->placed_visuals, box_pcg_visual_t, 0);
    ecs_map_init(&d->placed_keys, NULL);
    ecs_vec_init_t(NULL, &d->placed_parts, box_draw_placed_part_t, 0);
}

/** Free a tile.
 *
 * @param t The tile
 */
static void box_draws_placed_tile_free(
    box_draw_placed_tile_t *t)
{
    ecs_vec_fini_t(NULL, &t->first, int32_t);
    ecs_vec_fini_t(NULL, &t->handles, int32_t);
    ecs_os_free(t);
}

void box_draws_placed_fini(
    box_render_draws_t *d)
{
    ecs_map_iter_t it = ecs_map_iter(&d->placed_tiles);
    while (ecs_map_next(&it)) {
        box_draws_placed_tile_free(ecs_map_ptr(&it));
    }

    ecs_vec_fini_t(NULL, &d->placed_slots, DrawSlot);
    ecs_vec_fini_t(NULL, &d->placed_free, int32_t);
    ecs_map_fini(&d->placed_tiles);
    ecs_vec_fini_t(NULL, &d->placed_visuals, box_pcg_visual_t);
    ecs_map_fini(&d->placed_keys);
    ecs_vec_fini_t(NULL, &d->placed_parts, box_draw_placed_part_t);
}

DrawSlot* box_draws_placed_moved(
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t last,
    int32_t slot)
{
    int32_t handle = *ecs_vec_get_t(&b->placed, int32_t, last);
    *ecs_vec_get_t(&b->placed, int32_t, slot) = handle;

    return ecs_vec_get_t(&d->placed_slots, DrawSlot, handle);
}

/** Get the key and material of a part, found once per update.
 *
 * @param world The world
 * @param d The state
 * @param e The part entity
 * @return The part
 */
static const box_draw_placed_part_t* box_draws_placed_part(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e)
{
    const ecs_map_val_t *index = ecs_map_get(&d->placed_keys, e);
    box_draw_placed_part_t *p;
    if (index) {
        p = ecs_vec_get_t(&d->placed_parts, box_draw_placed_part_t, (int32_t)*index - 1);
        goto done;
    }

    p = ecs_vec_append_t(NULL, &d->placed_parts, box_draw_placed_part_t);
    ecs_os_memset_t(p, 0, box_draw_placed_part_t);
    ecs_map_insert(&d->placed_keys, e, (ecs_map_val_t)ecs_vec_count(&d->placed_parts));
    const ShapeMesh *shape = ecs_is_alive(world, e) ? ecs_get(world, e, ShapeMesh) : NULL;
    if (!shape || !shape->mesh) {
        goto done;
    }

    DrawSlot s = { .batch = -1, .slot = -1, .fade = 1.0f, .tint = { .keep = 1.0f } };
    p->shape = *shape;
    box_draws_shape_material(world, e, &s, &p->material);
    p->material.fade = 1.0f;
    p->material.inherited = NULL;
    if (p->material.shape2d ||
        !box_draws_key(world, d, e, shape, ecs_get(world, e, ShapeSurface), &p->material,
            &p->key))
    {
        goto done;
    }

    if (p->key.frame || p->key.skin || p->key.surface || p->key.mover ||
        !box_render_is_mesh(p->key.pipeline))
    {
        goto done;
    }

    p->key.placed = true;
    p->key.dynamic_transform = false;
    p->key.dynamic_material = false;
    p->key.bake = false;
    p->material_id = box_draws_planet_material(box_draws_material_id(world, d, e, false, false),
        p->key.planet);
    p->drawn = true;
done:
    return p;
}

/** Add the slot of a part of a record.
 *
 * @param world The world
 * @param d The state
 * @param part The part
 * @param entity The part entity
 * @param transform World transform of the record
 * @param local Transform of the part relative to the prefab
 * @return The handle, -1 when the part does not draw
 */
static int32_t box_draws_placed_add(
    ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_placed_part_t *part,
    ecs_entity_t entity,
    const WorldTransform *transform,
    const WorldTransform *local)
{
    int32_t result = -1;
    WorldTransform world_transform;
    if (!part->drawn) {
        goto done;
    }

    if (ecs_vec_count(&d->placed_free)) {
        result = *ecs_vec_last_t(&d->placed_free, int32_t);
        ecs_vec_remove_last(&d->placed_free);
    } else {
        result = ecs_vec_count(&d->placed_slots);
        ecs_vec_append_t(NULL, &d->placed_slots, DrawSlot);
    }

    DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, result);
    *s = (DrawSlot){ .fade = 1.0f, .tint = { .keep = 1.0f } };
    s->batch = box_draws_batch_ensure(d, &part->key);
    s->slot = box_draws_slot_add(d, s->batch, entity);
    box_draw_batch_t *b = box_draws_batch(d, s->batch);
    *ecs_vec_append_t(NULL, &b->placed, int32_t) = result;
    box_transform_mul(transform, local, &world_transform);
    box_draws_transform(box_draws_slot_transform(b, s->slot), &world_transform, &part->shape);
    box_draws_mesh_shading(box_draws_slot_mesh_shading(b, s->slot), part->material_id,
        &part->material);
    if (d->shadow_record && box_draws_caster(b)) {
        box_draws_shadow_slot(world, d, b, s->slot);
    }

    box_draws_slot_changed(b, s->slot, box_draws_batch_kinds(b));
done:
    return result;
}

/** Remove the slot of a handle.
 *
 * @param world The world
 * @param d The state
 * @param handle The handle
 */
static void box_draws_placed_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    int32_t handle)
{
    DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, handle);
    if (s->batch >= 0) {
        box_draws_slot_remove(world, d, s->batch, s->slot);
    }

    s->batch = -1;
    s->slot = -1;
    *ecs_vec_append_t(NULL, &d->placed_free, int32_t) = handle;
}

/** Add the slots of the parts of a record of a tile.
 *
 * @param world The world
 * @param d The state
 * @param t The tile
 * @param v The records of the tile
 * @param i The record
 */
static void box_draws_placed_show(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t,
    const box_pcg_visual_t *v,
    int32_t i)
{
    const uint32_t *r = &v->records[i * BOX_PCG_RECORD_WORDS];
    int32_t item = (int32_t)r[BOX_PCG_REC_ITEM], k, first = ecs_vec_count(&t->handles);
    const box_pcg_look_t *l = item >= 0 && item < v->item_count ? &v->items[item] : NULL;
    WorldTransform transform;
    float f[7];
    if (!l || !l->parts) {
        goto done;
    }

    ecs_os_memcpy_n(f, r, float, 7);
    box_transform_local(&(Position){0, 0, 0}, &(Rotation){ f[3], f[4], f[5] },
        &(Scale){ f[6], f[6], f[6] }, &transform);
    transform.position[0] = v->frame[0] + (double)f[0];
    transform.position[1] = v->frame[1] + (double)f[1];
    transform.position[2] = v->frame[2] + (double)f[2];
    for (k = 0; k < l->parts; k ++) {
        const box_pcg_part_t *part = &v->parts[l->part + k];
        const box_draw_placed_part_t *pp = box_draws_placed_part(world, d, part->entity);
        *ecs_vec_append_t(NULL, &t->handles, int32_t) = box_draws_placed_add(world, d, pp,
            part->entity, &transform, &part->local);
    }

    *ecs_vec_get_t(&t->first, int32_t, i) = first;
done:
    return;
}

/** Remove the slots of the parts of a record of a tile.
 *
 * @param world The world
 * @param d The state
 * @param t The tile
 * @param v The records of the tile
 * @param i The record
 */
static void box_draws_placed_hide(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t,
    const box_pcg_visual_t *v,
    int32_t i)
{
    int32_t *first = ecs_vec_get_t(&t->first, int32_t, i);
    int32_t item = (int32_t)v->records[i * BOX_PCG_RECORD_WORDS + BOX_PCG_REC_ITEM], k;
    int32_t parts = item >= 0 && item < v->item_count ? v->items[item].parts : 0;
    int32_t *handles = ecs_vec_first_t(&t->handles, int32_t);
    for (k = 0; *first >= 0 && k < parts; k ++) {
        if (handles[*first + k] >= 0) {
            box_draws_placed_remove(world, d, handles[*first + k]);
            handles[*first + k] = -1;
        }
    }

    *first = -1;
}

/** Remove every slot of a tile.
 *
 * @param world The world
 * @param d The state
 * @param t The tile
 */
static void box_draws_placed_clear(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t)
{
    const int32_t *handles = ecs_vec_first_t(&t->handles, int32_t);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&t->handles); i ++) {
        if (handles[i] >= 0) {
            box_draws_placed_remove(world, d, handles[i]);
        }
    }

    ecs_vec_clear(&t->handles);
    ecs_vec_clear(&t->first);
}

/** Bring the slots of a tile up to date with its records.
 *
 * @param world The world
 * @param d The state
 * @param t The tile
 * @param v Its records
 */
static void box_draws_placed_sync(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t,
    const box_pcg_visual_t *v)
{
    int32_t i;
    bool rebuild = t->generation != v->generation || t->looks != v->looks ||
        ecs_vec_count(&t->first) != v->count;
    if (!rebuild && t->shown_revision == v->shown_revision) {
        goto done;
    }

    if (rebuild) {
        box_draws_placed_clear(world, d, t);
        ecs_vec_set_count_t(NULL, &t->first, int32_t, v->count);
        for (i = 0; i < v->count; i ++) {
            *ecs_vec_get_t(&t->first, int32_t, i) = -1;
        }
    }

    for (i = 0; i < v->count; i ++) {
        bool drawn = *ecs_vec_get_t(&t->first, int32_t, i) >= 0;
        if (v->shown[i] && !drawn) {
            box_draws_placed_show(world, d, t, v, i);
        } else if (!v->shown[i] && drawn) {
            box_draws_placed_hide(world, d, t, v, i);
        }
    }

    t->generation = v->generation;
    t->shown_revision = v->shown_revision;
    t->looks = v->looks;
done:
    return;
}

void box_draws_placed_update(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    int32_t i;
    d->placed_tick ++;
    box_pcg_visuals(world, &d->placed_visuals);
    if (!ecs_vec_count(&d->placed_visuals) && !ecs_map_count(&d->placed_tiles)) {
        goto done;
    }

    ecs_map_clear(&d->placed_keys);
    ecs_vec_clear(&d->placed_parts);
    const box_pcg_visual_t *v = ecs_vec_first_t(&d->placed_visuals, box_pcg_visual_t);
    for (i = 0; i < ecs_vec_count(&d->placed_visuals); i ++) {
        uint64_t key = box_hash_bytes(v[i].tile, &v[i].area, ECS_SIZEOF(ecs_entity_t));
        box_draw_placed_tile_t *t = ecs_map_get_deref(&d->placed_tiles,
            box_draw_placed_tile_t, key);
        if (!t) {
            t = ecs_os_calloc_t(box_draw_placed_tile_t);
            t->area = v[i].area;
            t->tile = v[i].tile;
            ecs_vec_init_t(NULL, &t->first, int32_t, 0);
            ecs_vec_init_t(NULL, &t->handles, int32_t, 0);
            ecs_map_insert_ptr(&d->placed_tiles, key, t);
        }

        t->tick = d->placed_tick;
        box_draws_placed_sync(world, d, t, &v[i]);
    }

    ecs_vec_t gone;
    ecs_vec_init_t(NULL, &gone, uint64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&d->placed_tiles);
    while (ecs_map_next(&it)) {
        box_draw_placed_tile_t *t = ecs_map_ptr(&it);
        if (t->tick != d->placed_tick) {
            box_draws_placed_clear(world, d, t);
            *ecs_vec_append_t(NULL, &gone, uint64_t) = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        uint64_t key = *ecs_vec_get_t(&gone, uint64_t, i);
        box_draws_placed_tile_free(ecs_map_get_deref(&d->placed_tiles,
            box_draw_placed_tile_t, key));
        ecs_map_remove(&d->placed_tiles, key);
    }

    ecs_vec_fini_t(NULL, &gone, uint64_t);
done:
    return;
}

bool box_render_draws_placed(
    const ecs_world_t *world,
    box_render_placed_stats_t *out)
{
    box_render_draws_t *d = box_draws_state(world);
    int32_t i;
    ecs_os_memset_t(out, 0, box_render_placed_stats_t);
    for (i = 0; d && i < ecs_vec_count(&d->batches); i ++) {
        const box_draw_batch_t *b = ecs_vec_get_t(&d->batches, box_draw_batch_t, i);
        if (!b->alive || !b->key.placed || !ecs_vec_count(&b->entities)) {
            continue;
        }

        out->batches ++;
        out->slots += ecs_vec_count(&b->entities);
        out->casters += b->key.shadow;
        out->leveled += b->lods[1] && b->lods[1] != b->lods[0];
        out->ranged += b->key.range[1] > 0.0f;
    }

    return d != NULL;
}
