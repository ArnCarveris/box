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
#include "draw_order.h"
#include "packet_material.h"
#include "draw_store.h"
#include "render.h"
#include "../pcg/place.h"

void box_draws_placed_init(
    box_render_draws_t *d)
{
    ecs_vec_init_t(NULL, &d->placed_scratch_handles, int32_t, 0);
    ecs_vec_init_t(NULL, &d->placed_scratch_first, int32_t, 0);
    ecs_vec_init_t(NULL, &d->placed_slots, DrawSlot, 0);
    ecs_vec_init_t(NULL, &d->placed_free, int32_t, 0);
    ecs_map_init(&d->placed_tiles, NULL);
    ecs_vec_init_t(NULL, &d->placed_visuals, box_pcg_visual_t, 0);
    ecs_map_init(&d->placed_sources, NULL);
    ecs_map_init(&d->placed_keys, NULL);
    ecs_vec_init_t(NULL, &d->placed_parts, box_draw_placed_part_t, 0);
}

void box_draws_placed_changed(
    box_render_draws_t *d)
{
    if (d) {
        d->placed_revision ++;
    }
}

void box_draws_placed_source(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e)
{
    while (e && !ecs_map_get(&d->placed_sources, e) && ecs_is_alive(world, e)) {
        ecs_map_insert(&d->placed_sources, e, 1);
        ecs_entity_t base;
        int32_t i;
        for (i = 0; (base = ecs_get_target(world, e, EcsIsA, i)); i ++) {
            box_draws_placed_source(world, d, base);
        }

        e = ecs_get_parent(world, e);
    }
}

void BoxDrawsPlacedOnChange(
    ecs_iter_t *it)
{
    box_render_draws_t *d = it->ctx;
    if (d->placed_found == d->placed_revision + 1) {
        int32_t i;
        for (i = 0; i < it->count; i ++) {
            if (ecs_map_get(&d->placed_sources, it->entities[i])) {
                box_draws_placed_changed(d);
                break;
            }
        }
    }
}

void box_draws_placed_observers(
    ecs_world_t *world)
{
    ecs_id_t ids[2] = { EcsWildcard, ecs_pair(EcsWildcard, EcsWildcard) };
    const char *prefabs[2] = { "DrawsPlacedOnPrefab", "DrawsPlacedOnPrefabPair" };
    const char *disabled[2] = { "DrawsPlacedOnDisabled", "DrawsPlacedOnDisabledPair" };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        box_draws_observer(world, prefabs[i], (ecs_observer_desc_t){
            .query.terms = {
                { .id = ids[i], .src.id = EcsSelf },
                { .id = EcsPrefab, .src.id = EcsSelf, .inout = EcsInOutFilter }
            },
            .events = { EcsOnAdd, EcsOnRemove, EcsOnSet } }, BoxDrawsPlacedOnChange);
        box_draws_observer(world, disabled[i], (ecs_observer_desc_t){
            .query.terms = {
                { .id = ids[i], .src.id = EcsSelf },
                { .id = EcsDisabled, .src.id = EcsSelf, .inout = EcsInOutFilter }
            },
            .query.flags = EcsQueryMatchDisabled,
            .events = { EcsOnAdd, EcsOnRemove, EcsOnSet } }, BoxDrawsPlacedOnChange);
    }
}

/** Free a tile.
 *
 * @param t The tile
 */
static void box_draws_placed_tile_free(
    box_draw_placed_tile_t *t)
{
    ecs_vec_fini_t(NULL, &t->parts, uint64_t);
    ecs_vec_fini_t(NULL, &t->records, uint32_t);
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

    ecs_vec_fini_t(NULL, &d->placed_scratch_handles, int32_t);
    ecs_vec_fini_t(NULL, &d->placed_scratch_first, int32_t);
    ecs_vec_fini_t(NULL, &d->placed_slots, DrawSlot);
    ecs_vec_fini_t(NULL, &d->placed_free, int32_t);
    ecs_map_fini(&d->placed_tiles);
    ecs_vec_fini_t(NULL, &d->placed_visuals, box_pcg_visual_t);
    ecs_map_fini(&d->placed_sources);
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

/** Compose the fade and tints of the ancestors of a part or card: those of the prefab or the
 * disabled copy of the prefab it belongs to, nearest first, then those of the area, as an
 * instance below the area has them.
 *
 * @param world The world
 * @param from The nearest ancestor in the prefab or its copy, 0 for none
 * @param area The pcg.Area entity
 * @param out Receives the fade and tints
 */
static void box_draws_placed_tints(
    const ecs_world_t *world,
    ecs_entity_t from,
    ecs_entity_t area,
    DrawSlot *out)
{
    ecs_entity_t cur;
    *out = (DrawSlot){ .batch = -1, .slot = -1, .fade = 1.0f, .tint = { .keep = 1.0f } };
    for (cur = from; cur && (ecs_has_id(world, cur, EcsPrefab) ||
        ecs_has_id(world, cur, EcsDisabled)); cur = ecs_get_parent(world, cur))
    {
        box_draws_fade_step(ecs_get(world, cur, Opacity), ecs_get(world, cur, Tint), &out->fade,
            &out->tint);
    }

    for (cur = area; cur; cur = ecs_get_parent(world, cur)) {
        box_draws_fade_step(ecs_get(world, cur, Opacity), ecs_get(world, cur, Tint), &out->fade,
            &out->tint);
    }

    out->tinted = out->tint.keep < 1.0f;
}

/** Hash the key and shading of a part that draws.
 *
 * @param p The part
 */
static void box_draws_placed_hash(
    box_draw_placed_part_t *p)
{
    p->hash = box_hash_bytes(p->hash ? p->hash : BOX_HASH_SEED, &p->key,
        ECS_SIZEOF(box_draw_key_t));
    p->hash = box_hash_bytes(p->hash, &p->shading, ECS_SIZEOF(box_render_mesh_shading_t));
    p->hash = box_hash_bytes(p->hash, &p->shape, ECS_SIZEOF(ShapeMesh));
    if (p->key.surface) {
        p->hash = box_hash_bytes(p->hash, &p->surface, ECS_SIZEOF(box_render_surface_t));
    }

    p->hash += !p->hash;
}

/** Find the key and material of a part of a prefab drawn below an area, ending at the cards of
 * the impostor of the prefab when it has them.
 *
 * @param world The world
 * @param d The state
 * @param p Receives the part
 * @param e The part entity
 * @param area The pcg.Area entity
 * @param impostor The prefab with the Impostor, 0 for none
 */
static void box_draws_placed_part_find(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_part_t *p,
    ecs_entity_t e,
    ecs_entity_t area,
    ecs_entity_t impostor)
{
    const ShapeMesh *shape = ecs_is_alive(world, e) ? ecs_get(world, e, ShapeMesh) : NULL;
    bool drawn;
    DrawSlot tints;
    box_draw_material_t shading;
    if (!shape || !shape->mesh) {
        goto done;
    }

    box_draws_placed_tints(world, ecs_get_parent(world, e), area, &tints);
    p->shape = *shape;
    box_draws_shape_material(world, e, &tints, &shading);
    d->placed_impostor = impostor;
    const ShapeSurface *surface = ecs_get(world, e, ShapeSurface);
    drawn = !shading.shape2d && box_draws_key(world, d, e, shape, surface, &shading, &p->key);
    d->placed_impostor = 0;
    if (!drawn || p->key.frame || p->key.skin || p->key.mover ||
        !box_render_is_mesh(p->key.pipeline))
    {
        goto done;
    }

    p->key.placed = true;
    p->key.dynamic_transform = false;
    p->key.dynamic_material = false;
    p->key.bake = false;
    if (p->key.surface) {
        box_draws_surface(&p->surface, surface);
    }

    uint32_t id = box_draws_planet_material(box_draws_material_id(world, d, e,
        !ecs_has_id(world, e, EcsPrefab), false), p->key.planet);
    box_draws_mesh_shading(&p->shading, id, &shading);
    TextureFit fit;
    if (box_draws_texture_fit(world, e, NULL, &fit)) {
        box_draw_material_t material;
        box_draws_material_of(world, e, 0, &material);
        if (!material.scroll && !material.sway && !material.water && !material.distortion) {
            box_render_material_t record = {0};
            material.fit = NULL;
            box_draws_material_pack(&record, &material);
            p->hash = box_hash_bytes(BOX_HASH_SEED, &record, ECS_SIZEOF(box_render_material_t));
            p->fitted = true;
        }
    }

    p->drawn = true;
done:
    return;
}

/** Get the key and material of a part drawn below an area, or of the card of an impostor when
 * e is 0, found once per update.
 *
 * @param world The world
 * @param d The state
 * @param e The part entity, 0 for the card
 * @param area The pcg.Area entity
 * @param impostor The prefab with the Impostor, 0 for none
 * @return The part
 */
static const box_draw_placed_part_t* box_draws_placed_part(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t e,
    ecs_entity_t area,
    ecs_entity_t impostor)
{
    ecs_entity_t ids[3] = { e, area, impostor };
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, ids, ECS_SIZEOF(ids));
    const ecs_map_val_t *index = ecs_map_get(&d->placed_keys, key);
    box_draw_placed_part_t *p;
    if (index) {
        p = ecs_vec_get_t(&d->placed_parts, box_draw_placed_part_t, (int32_t)*index - 1);
        goto done;
    }

    p = ecs_vec_append_t(NULL, &d->placed_parts, box_draw_placed_part_t);
    ecs_os_memset_t(p, 0, box_draw_placed_part_t);
    ecs_map_insert(&d->placed_keys, key, (ecs_map_val_t)ecs_vec_count(&d->placed_parts));
    box_draws_placed_source(world, d, e);
    box_draws_placed_source(world, d, impostor);
    if (e) {
        box_draws_placed_part_find(world, d, p, e, area, impostor);
    } else if (ecs_is_alive(world, impostor)) {
        DrawSlot tints;
        box_draw_material_t shading;
        uint32_t id;
        box_draws_placed_tints(world, impostor, area, &tints);
        p->drawn = box_draws_placed_card(world, d, area, impostor, &tints, &p->key,
            &p->shape, &shading, &id);
        if (p->drawn) {
            box_draws_mesh_shading(&p->shading, id, &shading);
        }
    }

    if (p->drawn) {
        box_draws_placed_hash(p);
    }

done:
    return p;
}

/** Hash the drawable parts of each item in a placement tile.
 *
 * @param world The world
 * @param d Draw extraction state
 * @param t Cached placement tile
 * @param v Visible placement data
 * @return Vector of item hashes
 */
static ecs_vec_t box_draws_placed_parts_hash(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t,
    const box_pcg_visual_t *v)
{
    box_draws_placed_source(world, d, v->area);
    ecs_entity_t area = v->area;
    while (area && !ecs_has(world, area, Tint) && !ecs_has(world, area, Opacity)) {
        area = ecs_get_parent(world, area);
    }

    t->tint_area = area;
    ecs_vec_t result;
    ecs_vec_init_t(NULL, &result, uint64_t, v->item_count);
    int32_t i, k;
    for (i = 0; i < v->item_count; i ++) {
        const box_pcg_look_t *l = &v->items[i];
        uint64_t hash = BOX_HASH_SEED;
        for (k = 0; k < l->parts; k ++) {
            uint64_t h = box_draws_placed_part(world, d, v->parts[l->part + k].entity, area,
                l->impostor)->hash;
            hash = box_hash_bytes(hash, &h, ECS_SIZEOF(uint64_t));
        }

        if (l->parts && l->impostor) {
            uint64_t h = box_draws_placed_part(world, d, 0, v->area, l->impostor)->hash;
            hash = box_hash_bytes(hash, &h, ECS_SIZEOF(uint64_t));
        }

        *ecs_vec_append_t(NULL, &result, uint64_t) = hash;
    }

    return result;
}

/** Read the persistent identifier of a placement record.
 *
 * @param r Packed placement record
 * @return Placement identifier
 */
static uint64_t box_draws_placed_id(
    const uint32_t *r)
{
    return (uint64_t)r[BOX_PCG_REC_ID] | ((uint64_t)r[BOX_PCG_REC_ID + 1] << 32);
}

/** Fit and retain the material of a placed part at its world scale.
 *
 * @param world The world
 * @param d Draw extraction state
 * @param s Destination draw slot
 * @param shading Shading to update
 * @param part Cached prefab part
 * @param entity Entity that supplies the material
 * @param transform World transform
 */
static void box_draws_placed_fit(
    ecs_world_t *world,
    box_render_draws_t *d,
    DrawSlot *s,
    box_render_mesh_shading_t *shading,
    const box_draw_placed_part_t *part,
    ecs_entity_t entity,
    const WorldTransform *transform)
{
    TextureFit fit = {0};
    box_draw_material_t material;
    box_render_material_t record = {0};
    if (!box_draws_texture_fit(world, entity, transform, &fit)) {
        goto done;
    }

    box_draws_material_of(world, entity, d->materials.epoch, &material);
    material.fit = &fit;
    box_draws_material_pack(&record, &material);
    uint32_t old = s->fitted ? shading->material & BOX_RENDER_MESH_MATERIAL_MASK : UINT32_MAX;
    uint32_t id = box_draws_material_shared(d, 0, old, &record);
    if (id >= BOX_RENDER_MATERIALS_MAX) {
        box_materials_drop(&d->materials, id);
        shading->material = part->shading.material;
        s->fitted = false;
        goto done;
    }

    s->fitted = true;
    shading->material = box_draws_planet_material(id, part->key.planet);
done:
    return;
}

/** Update the transform, shadows and fitted material of a retained slot.
 *
 * @param world The world
 * @param d Draw extraction state
 * @param handle Slot handle of the placed part
 * @param part Cached prefab part
 * @param root Transform of the placed instance
 * @param local Transform of the part relative to its instance
 */
static void box_draws_placed_move(
    ecs_world_t *world,
    box_render_draws_t *d,
    int32_t handle,
    const box_draw_placed_part_t *part,
    const WorldTransform *root,
    const WorldTransform *local)
{
    if (handle < 0) {
        goto done;
    }

    DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, handle);
    box_draw_batch_t *b = box_draws_batch(d, s->batch);
    box_render_transform_t *out = box_draws_slot_transform(b, s->slot);
    box_render_transform_t old = *out;
    WorldTransform transform;
    if (local) {
        box_transform_mul(root, local, &transform);
        root = &transform;
    }

    box_draws_transform(out, root, &part->shape);
    if (ecs_os_memcmp_t(&old, out, box_render_transform_t)) {
        if (box_draws_shadow_records(d, b)) {
            const box_render_surface_t *surface = box_draws_slot_surface(b, s->slot);
            box_draws_shadow_region(world, d, b, &old, surface, -1);
            box_draws_shadow_region(world, d, b, out, surface, 1);
        }

        uint8_t changed = BOX_DRAW_TRANSFORM;
        if (part->fitted) {
            box_render_mesh_shading_t *shading = box_draws_slot_mesh_shading(b, s->slot);
            uint32_t prior = shading->material;
            ecs_entity_t entity = *ecs_vec_get_t(&b->entities, ecs_entity_t, s->slot);
            box_draws_placed_fit(world, d, s, shading, part, entity, root);
            if (shading->material != prior) {
                changed |= BOX_DRAW_SHADING;
            }
        }

        box_draws_slot_changed(b, s->slot, changed);
    }
done:
    return;
}

/** Add the slot of a part of a record.
 *
 * @param world The world
 * @param d The state
 * @param part The part
 * @param entity The part entity
 * @param transform World transform of the record
 * @param local Transform of the part relative to the prefab, NULL for that of the record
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
    if (local) {
        box_transform_mul(transform, local, &world_transform);
    } else {
        world_transform = *transform;
    }

    box_draws_transform(box_draws_slot_transform(b, s->slot), &world_transform, &part->shape);
    box_render_mesh_shading_t *shading = box_draws_slot_mesh_shading(b, s->slot);
    *shading = part->shading;
    if (part->key.surface) {
        *box_draws_slot_surface(b, s->slot) = part->surface;
    }

    if (part->fitted) {
        box_draws_placed_fit(world, d, s, shading, part, entity, &world_transform);
    }

    if (box_draws_shadow_records(d, b)) {
        box_draws_shadow_slot(world, d, b, s->slot, 1);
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
        if (s->fitted) {
            box_draw_batch_t *b = box_draws_batch(d, s->batch);
            uint32_t id = box_draws_slot_mesh_shading(b, s->slot)->material;
            box_materials_drop(&d->materials, id & BOX_RENDER_MESH_MATERIAL_MASK);
        }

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
    int32_t item = (int32_t)r[BOX_PCG_REC_ITEM], k;
    int32_t first = *ecs_vec_get_t(&t->first, int32_t, i);
    const box_pcg_look_t *l = item >= 0 && item < v->item_count ? &v->items[item] : NULL;
    WorldTransform transform;
    float f[7];
    if (!l || !l->parts) {
        goto done;
    }

    bool update = first >= 0;
    if (!update) {
        first = ecs_vec_count(&t->handles);
        ecs_vec_set_count_t(NULL, &t->handles, int32_t, first + l->parts + (l->impostor != 0));
    }

    int32_t *handles = ecs_vec_first_t(&t->handles, int32_t) + first;
    ecs_os_memcpy_n(f, r, float, 7);
    Scale scale = { f[6], f[6], f[6] };
    uint64_t id = box_draws_placed_id(r);
    const ecs_map_val_t *fi = v->fixed_ids ? ecs_map_get(v->fixed_ids, id) : NULL;
    if (fi) {
        const box_pcg_fixed_t *fx = &v->fixed[*fi - 1];
        scale = fx->s;
        scale.y = fx->ground & BOX_PCG_GROUND_SKIRT ? f[6] : fx->s.y;
    }

    box_transform_local(&(Position){0, 0, 0}, &(Rotation){ f[3], f[4], f[5] }, &scale,
        &transform);
    transform.position[0] = v->frame[0] + (double)f[0];
    transform.position[1] = v->frame[1] + (double)f[1];
    transform.position[2] = v->frame[2] + (double)f[2];
    for (k = 0; k < l->parts; k ++) {
        const box_pcg_part_t *part = &v->parts[l->part + k];
        const box_draw_placed_part_t *pp = box_draws_placed_part(world, d, part->entity,
            t->tint_area, l->impostor);
        if (update) {
            box_draws_placed_move(world, d, handles[k], pp, &transform, &part->local);
        } else {
            handles[k] = box_draws_placed_add(world, d, pp,
                part->entity, &transform, &part->local);
        }
    }

    if (l->impostor) {
        const box_draw_placed_part_t *card = box_draws_placed_part(world, d, 0, v->area,
            l->impostor);
        if (update) {
            box_draws_placed_move(world, d, handles[k], card, &transform, NULL);
        } else {
            handles[k] = box_draws_placed_add(world, d, card,
                l->impostor, &transform, NULL);
        }
    }

    *ecs_vec_get_t(&t->first, int32_t, i) = first;
done:
    return;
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
    int32_t i, j = 0;
    bool rebuild = t->looks != v->looks || ecs_vec_count(&t->parts) != v->item_count;
    bool moved = ecs_os_memcmp(t->frame, v->frame, 3 * ECS_SIZEOF(double)) != 0;
    bool changed = false;
    ecs_vec_t previous = t->parts;
    if (rebuild || t->found != d->placed_found || !t->found) {
        t->parts = box_draws_placed_parts_hash(world, d, t, v);
        changed = !rebuild && v->item_count && memcmp(
            ecs_vec_first(&previous), ecs_vec_first(&t->parts), sizeof(uint64_t) * v->item_count);
        if (!changed) {
            ecs_vec_fini_t(NULL, &previous, uint64_t);
        }

        t->found = d->placed_found;
    }

    if (!rebuild && !changed && !moved && t->generation == v->generation &&
        t->shown_revision == v->shown_revision && ecs_vec_count(&t->first) == v->count)
    {
        goto done;
    }

    box_draw_placed_tile_t old = *t;
    t->handles = d->placed_scratch_handles;
    t->first = d->placed_scratch_first;
    ecs_vec_set_count_t(NULL, &t->first, int32_t, v->count);
    int32_t *first = ecs_vec_first(&t->first);
    const uint32_t *before = ecs_vec_first(&old.records);
    const int32_t *offsets = ecs_vec_first(&old.first);
    int32_t *handles = ecs_vec_first(&old.handles);
    int32_t count = rebuild ? 0 : ecs_vec_count(&old.first);
    for (i = 0; i < v->count; i ++) {
        first[i] = -1;
        if (!v->shown[i] || j == count) {
            continue;
        }

        const uint32_t *r = &v->records[i * BOX_PCG_RECORD_WORDS];
        uint64_t id = box_draws_placed_id(r);
        while (j < count && box_draws_placed_id(&before[j * BOX_PCG_RECORD_WORDS]) < id) {
            j ++;
        }

        if (j == count || offsets[j] < 0) {
            continue;
        }

        const uint32_t *prior = &before[j * BOX_PCG_RECORD_WORDS];
        uint32_t item = r[BOX_PCG_REC_ITEM];
        if (box_draws_placed_id(prior) != id || prior[BOX_PCG_REC_ITEM] != item ||
            item >= (uint32_t)v->item_count || (changed &&
            *ecs_vec_get_t(&previous, uint64_t, item) != *ecs_vec_get_t(&t->parts, uint64_t, item)))
        {
            continue;
        }

        const box_pcg_look_t *l = &v->items[item];
        int32_t n = l->parts + (l->impostor != 0);
        int32_t *src = &handles[offsets[j]];
        first[i] = ecs_vec_count(&t->handles);
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &t->handles, int32_t, n), src, int32_t, n);
        ecs_os_memset(src, -1, n * ECS_SIZEOF(int32_t));
        if (moved || memcmp(prior, r, BOX_PCG_REC_ITEM * sizeof(uint32_t)) ||
            (v->fixed_ids && ecs_map_get(v->fixed_ids, id)))
        {
            box_draws_placed_show(world, d, t, v, i);
        }

        j ++;
    }

    box_draws_placed_clear(world, d, &old);
    d->placed_scratch_handles = old.handles;
    d->placed_scratch_first = old.first;
    for (i = 0; i < v->count; i ++) {
        if (v->shown[i] && first[i] < 0) {
            box_draws_placed_show(world, d, t, v, i);
        }
    }

    int32_t words = v->count * BOX_PCG_RECORD_WORDS;
    ecs_vec_set_count_t(NULL, &t->records, uint32_t, words);
    ecs_os_memcpy_n(ecs_vec_first(&t->records), v->records, uint32_t, words);
    ecs_os_memcpy_n(t->frame, v->frame, double, 3);
    t->generation = v->generation;
    t->shown_revision = v->shown_revision;
    t->looks = v->looks;
    if (changed) {
        ecs_vec_fini_t(NULL, &previous, uint64_t);
    }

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

    if (d->placed_found != d->placed_revision + 1) {
        ecs_map_clear(&d->placed_sources);
        ecs_map_clear(&d->placed_keys);
        ecs_vec_clear(&d->placed_parts);
        d->placed_found = d->placed_revision + 1;
    }

    const box_pcg_visual_t *v = ecs_vec_first_t(&d->placed_visuals, box_pcg_visual_t);
    for (i = 0; i < ecs_vec_count(&d->placed_visuals); i ++) {
        uint64_t ids[2] = { v[i].area, v[i].tile };
        uint64_t key = box_hash_bytes(BOX_HASH_SEED, ids, ECS_SIZEOF(ids));
        box_draw_placed_tile_t *t = ecs_map_get_deref(&d->placed_tiles,
            box_draw_placed_tile_t, key);
        if (!t) {
            t = ecs_os_calloc_t(box_draw_placed_tile_t);
            t->area = v[i].area;
            t->tile = v[i].tile;
            ecs_vec_init_t(NULL, &t->parts, uint64_t, 0);
            ecs_vec_init_t(NULL, &t->records, uint32_t, 0);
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
            if (!ecs_is_alive(world, t->area)) {
                box_draws_placed_changed(d);
            }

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
    int32_t i, s;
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
        out->blended += b->key.blend != Opaque;
        out->cards += b->key.impostor ? ecs_vec_count(&b->entities) : 0;
        for (s = 0; s < ecs_vec_count(&b->entities); s ++) {
            const box_render_mesh_shading_t *sh = box_draws_slot_mesh_shading(
                ECS_CONST_CAST(box_draw_batch_t*, b), s);
            out->tinted += (sh->tint[1] >> 16) < 0xFFFFu;
        }
    }

    return d != NULL;
}
