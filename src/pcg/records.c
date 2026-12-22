/**
 * @file pcg/records.c
 * @brief Manage placement records and their promotion to entities.
 */

#include "place_area.h"
#include <math.h>

void box_pcg_select_variants(
    const ecs_world_t *world,
    ecs_vec_t *placements)
{
    box_pcg_placement_t *items = ecs_vec_first(placements);
    int32_t kept = 0;
    for (int32_t i = 0; i < ecs_vec_count(placements); i ++) {
        box_pcg_placement_t *pl = &items[i];
        ecs_entity_t set = pl->prefab;
        const PcgVariants *v = set && ecs_is_alive(world, set)
            ? ecs_get(world, set, PcgVariants) : NULL;
        if (v) {
            uint32_t count = (uint32_t)ecs_vec_count(&v->models);
            if (!count || ecs_get_typeid(world, set)) {
                continue;
            }

            const ecs_entity_t *models = ecs_vec_first(&v->models);
            ecs_entity_t model = models[(pl->id & INT32_MAX) % count];
            if (!model || !ecs_is_alive(world, model) || !ecs_has_id(world, model, EcsPrefab)) {
                continue;
            }

            pl->variant_set = set;
            pl->prefab = model;
        }

        if (kept != i) {
            items[kept] = *pl;
        }

        kept ++;
    }

    ecs_vec_set_count_t(NULL, placements, box_pcg_placement_t, kept);
}

void box_pcg_instances_apply(
    ecs_world_t *world,
    box_pcg_area_t *a,
    uint64_t key,
    ecs_vec_t *held,
    ecs_vec_t *placements,
    PcgStatus *status)
{
    int32_t count = ecs_vec_count(placements), last = ecs_vec_count(held);
    if (!count && !last) {
        goto done;
    }

    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, ecs_entity_t, count);
    status->created += box_pcg_named_apply(world, a->entity, PcgPlaced, placements,
        a->anchor, &next);
    const ecs_entity_t *e = ecs_vec_first_t(&next, ecs_entity_t);
    const ecs_entity_t *old = ecs_vec_first_t(held, ecs_entity_t);
    int32_t i, first = 0, end = ecs_vec_count(&next);
    for (i = 0; i < end; i ++) {
        ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (!owner) {
            ecs_map_insert(&a->owners, e[i], key);
            a->instances ++;
        } else {
            *owner = key;
        }
    }

    while (first < end && first < last && e[first] == old[first]) {
        first ++;
    }

    while (first < end && first < last && e[end - 1] == old[last - 1]) {
        last --;
        end --;
    }

    if (first < last) {
        ecs_map_t kept;
        ecs_map_init(&kept, NULL);
        for (i = first; i < end; i ++) {
            ecs_map_ensure(&kept, e[i]);
        }

        for (i = first; i < last; i ++) {
            const ecs_map_val_t *owner = ecs_map_get(&a->owners, old[i]);
            if (owner && *owner == key && !ecs_map_get(&kept, old[i])) {
                ecs_map_remove(&a->owners, old[i]);
                box_pcg_release(world, old[i], PcgPlaced);
                status->deleted ++;
                a->instances --;
            }
        }

        ecs_map_fini(&kept);
    }

    ecs_vec_fini_t(NULL, held, ecs_entity_t);
    *held = next;
done:
    return;
}

box_pcg_gpu_area_t* box_pcg_records_new(
    box_pcg_area_t *a)
{
    box_pcg_gpu_area_t *p = a->place = ecs_os_calloc_t(box_pcg_gpu_area_t);
    box_pcg_gpu_init(&p->program);
    ecs_map_init(&p->tiles, NULL);
    ecs_vec_init_t(NULL, &p->fixed, box_pcg_fixed_t, 0);
    ecs_vec_init_t(NULL, &p->scatters, box_pcg_scatter_t, 0);
    ecs_vec_init_t(NULL, &p->fixed_items, int32_t, 0);
    ecs_map_init(&p->fixed_ids, NULL);
    ecs_vec_init_t(NULL, &p->looks, box_pcg_look_t, 0);
    ecs_vec_init_t(NULL, &p->parts, box_pcg_part_t, 0);
    p->fixed_revision = -1;

    return p;
}

box_pcg_tile_t* box_pcg_records_tile(
    box_pcg_gpu_area_t *p,
    uint64_t key)
{
    box_pcg_tile_t *t = ecs_os_calloc_t(box_pcg_tile_t);
    t->key = key;
    ecs_vec_init_t(NULL, &t->records, uint32_t, 0);
    ecs_vec_init_t(NULL, &t->entities, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &t->shown, uint8_t, 0);
    ecs_vec_init_t(NULL, &t->is_entity, uint8_t, 0);
    ecs_map_insert_ptr(&p->tiles, key, t);

    return t;
}

void box_pcg_records_free(
    box_pcg_tile_t *t)
{
    ecs_vec_fini_t(NULL, &t->records, uint32_t);
    ecs_vec_fini_t(NULL, &t->entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &t->shown, uint8_t);
    ecs_vec_fini_t(NULL, &t->is_entity, uint8_t);
    ecs_os_free(t);
}

void box_pcg_record_bounds(
    box_pcg_tile_t *t)
{
    const uint32_t *r = ecs_vec_first(&t->records);
    int32_t words = ecs_vec_count(&t->records);
    vec3 lo = {0}, hi = {0};
    t->max_scale = 0;
    for (int32_t i = 0; i < words; i += BOX_PCG_RECORD_WORDS) {
        vec3 v;
        float scale;
        ecs_os_memcpy_n(v, r + i, float, 3);
        ecs_os_memcpy_t(&scale, &r[i + 6], float);
        t->max_scale = fmaxf(t->max_scale, fabsf(scale));
        if (!i) {
            glm_vec3_copy(v, lo);
            glm_vec3_copy(v, hi);
        } else {
            glm_vec3_minv(v, lo, lo);
            glm_vec3_maxv(v, hi, hi);
        }
    }

    double square = 0;
    for (int32_t i = 0; i < 3; i ++) {
        t->record_center[i] = ((double)lo[i] + hi[i]) * 0.5;
        double half = (double)hi[i] - t->record_center[i];
        square += half * half;
    }

    t->record_radius = sqrt(square);
}

bool box_pcg_record_read(
    const box_pcg_gpu_area_t *p,
    const uint32_t *r,
    box_pcg_placement_t *pl)
{
    bool result = false;
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    int32_t item_count = ecs_vec_count(&p->program.items);
    float f[7];
    int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
    if (item < 0 || item >= item_count || !items[item].prefab) {
        goto done;
    }

    ecs_os_memcpy_n(f, r, float, 7);
    uint64_t id = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID],
        r[BOX_PCG_REC_ID + 1] });
    const ecs_map_val_t *fi = items[item].node < 0 ? ecs_map_get(&p->fixed_ids, id) : NULL;
    const box_pcg_fixed_t *fx = fi ? ecs_vec_get_t(&p->fixed, box_pcg_fixed_t,
        (int32_t)*fi - 1) : NULL;
    if (items[item].node < 0 && !fx) {
        goto done;
    }

    *pl = (box_pcg_placement_t){
        .variant_set = items[item].variant_set,
        .id = id, .prefab = items[item].prefab, .item = item, .kinds = items[item].kinds,
        .tags = items[item].tags[0] ? items[item].tags : NULL, .group = -1,
        .p = { p->frame[0] + (double)f[0], p->frame[1] + (double)f[1],
            p->frame[2] + (double)f[2] },
        .r = { f[3], f[4], f[5] }, .s = { f[6], f[6], f[6] }
    };
    if (fx) {
        pl->s = fx->s;
        pl->s.y = fx->ground & BOX_PCG_GROUND_SKIRT ? f[6] : fx->s.y;
    }

    result = true;
done:
    return result;
}

void box_pcg_chunk_promote(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_tile_t *t,
    int32_t index)
{
    uint8_t *shown = ecs_vec_get_t(&t->shown, uint8_t, index);
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, t->key);
    if (!*shown || !c) {
        goto done;
    }

    const uint32_t *r = ecs_vec_get_t(&t->records, uint32_t, index * BOX_PCG_RECORD_WORDS);
    box_pcg_placement_t pl;
    if (!box_pcg_record_read(a->place, r, &pl)) {
        goto done;
    }

    ecs_vec_t v;
    ecs_vec_init_t(NULL, &v, box_pcg_placement_t, 1);
    *ecs_vec_append_t(NULL, &v, box_pcg_placement_t) = pl;
    int32_t count = ecs_vec_count(&c->entities);
    box_pcg_named_apply(world, a->entity, PcgPlaced, &v, a->anchor, &c->entities);
    ecs_vec_fini_t(NULL, &v, box_pcg_placement_t);
    if (count != ecs_vec_count(&c->entities)) {
        ecs_entity_t e = *ecs_vec_last_t(&c->entities, ecs_entity_t);
        a->instances += !ecs_map_get(&a->owners, e);
        *ecs_map_ensure(&a->owners, e) = t->key;
        t->shown_revision ++;
        t->visible --;
        a->visible --;
        *shown = 0;
    }
done:
    return;
}
