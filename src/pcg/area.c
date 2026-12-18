/**
 * @file pcg/area.c
 * @brief pcg.Area: a rule started on a region, evaluated in chunks within a budget, its instances
 * named children of the area diffed by id. The chunks are the loaded cells of a ChunkGrid on the
 * entity or tiles over its shape; each keeps what lands in it, so neighbors join without doubles.
 */

#include "model.h"
#include "../terrain/terrain.h"
#include "../terrain/tileset.h"
#include <math.h>
#include <stdlib.h>

ECS_TAG_DECLARE(PcgRule);
ECS_TAG_DECLARE(PcgPlaced);

/** Tiles of an area without a ChunkGrid at most, beyond which it is invalid */
#define BOX_PCG_AREA_TILES (65536)

/** Engine state of a pcg.Area, added with it */
typedef struct PcgAreaState {
    box_pcg_area_t *area;      /**< The runtime, created by the first run of the system */
} PcgAreaState;

static ECS_COMPONENT_DECLARE(PcgAreaState);

/** Get the key of a chunk.
 *
 * @param cx Column of the chunk
 * @param cz Row of the chunk
 * @return The key
 */
static int64_t box_pcg_chunk_key(
    int64_t cx,
    int64_t cz)
{
    return (int64_t)(((uint64_t)(uint32_t)(int32_t)cx << 32) | (uint64_t)(uint32_t)(int32_t)cz);
}

/** Queue a chunk for an evaluation.
 *
 * @param a The area
 * @param c The chunk
 */
static void box_pcg_chunk_dirty(
    box_pcg_area_t *a,
    box_pcg_chunk_t *c)
{
    c->dirty = true;
    if (!c->queued) {
        c->queued = true;
        *ecs_vec_append_t(NULL, &a->queue, int64_t) = c->key;
    }
}

/** Look up the placement tile of a chunk.
 *
 * @param a Placement area
 * @param c Chunk of the area
 * @return Tile or NULL
 */
static box_pcg_tile_t* box_pcg_chunk_tile(
    box_pcg_area_t *a,
    const box_pcg_chunk_t *c)
{
    box_pcg_gpu_area_t *p = a->place;

    return p && p->from_chunks ?
        ecs_map_get_deref(&p->tiles, box_pcg_tile_t, (uint64_t)c->key) : NULL;
}

/** Release the visual records held by a chunk.
 *
 * @param a Placement area
 * @param c Chunk of the area
 */
static void box_pcg_chunk_records_drop(
    box_pcg_area_t *a,
    const box_pcg_chunk_t *c)
{
    box_pcg_tile_t *t = box_pcg_chunk_tile(a, c);
    if (t) {
        a->visible -= t->visible;
        ecs_map_remove(&a->place->tiles, t->key);
        box_pcg_records_free(t);
    }
}

/** Discard unused items after the placement program changes.
 *
 * @param p Placement data of the area
 * @param program Identity of the current program
 */
static void box_pcg_chunk_items_prune(
    box_pcg_gpu_area_t *p,
    uint64_t program)
{
    int32_t i, n = ecs_vec_count(&p->program.items);
    if (p->compiled == program) {
        goto done;
    }

    p->compiled = program;
    if (!n) {
        goto done;
    }

    bool *used = ecs_os_calloc_n(bool, n);
    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        const box_pcg_tile_t *t = ecs_map_ptr(&it);
        const uint32_t *w = ecs_vec_first(&t->records);
        for (i = BOX_PCG_REC_ITEM; i < ecs_vec_count(&t->records); i += BOX_PCG_RECORD_WORDS) {
            used[w[i]] = true;
        }
    }

    box_pcg_item_t *items = ecs_vec_first(&p->program.items);
    for (i = 0; i < n; i ++) {
        if (!used[i] && items[i].prefab) {
            items[i].prefab = 0;
            p->items = box_pcg_hash(p->items, 0, (uint64_t)i);
        }
    }

    ecs_os_free(used);
done:
    return;
}

/** Refresh the visual representation of a chunk before evaluation.
 *
 * @param world The world
 * @param pw Shared procedural world state
 * @param a Placement area
 * @param entities Whether the area produces entities
 * @param render Whether rendering is active
 */
static void box_pcg_chunk_records_prepare(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    bool entities,
    bool render)
{
    box_pcg_gpu_area_t *p = a->place;
    bool records = entities && render;
    if (!entities && (!p || !p->from_chunks)) {
        goto done;
    }

    if (p && (!records || !p->from_chunks)) {
        box_pcg_place_free(world, a);
        pw->epoch ++;
        p = NULL;
    }

    if (!records) {
        goto done;
    }

    if (!p) {
        p = box_pcg_records_new(a);
        p->from_chunks = true;
    }

    box_pcg_chunk_items_prune(p, a->program.hash);
    bool moved = ecs_os_memcmp(p->frame, a->anchor, ECS_SIZEOF(double) * 3) != 0;
    ecs_os_memcpy_n(p->frame, a->anchor, double, 3);
    if (box_pcg_looks_update(world, pw, a->entity, p) || p->declared != a->declared || moved) {
        ecs_map_iter_t it = ecs_map_iter(&a->chunks);
        while (ecs_map_next(&it)) {
            box_pcg_chunk_t *c = ecs_map_ptr(&it);
            box_pcg_chunk_dirty(a, c);
            box_pcg_tile_t *t = moved ? box_pcg_chunk_tile(a, c) : NULL;
            if (t) {
                t->generation = ++ a->generation;
            }
        }

        p->declared = a->declared;
    }
done:
    return;
}

/** Resolve the drawable item for a placement.
 *
 * @param world The world
 * @param pw Shared procedural world state
 * @param a Placement area
 * @param pl Placement record
 * @return Item index or -1 for entity placement
 */
static int32_t box_pcg_chunk_item(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    const box_pcg_placement_t *pl)
{
    int32_t result = -1;
    if (!pl->prefab || pl->name[0] || pl->tags || pl->s.x != pl->s.y || pl->s.x != pl->s.z) {
        goto done;
    }

    box_pcg_gpu_area_t *p = a->place;
    ecs_vec_t *items = &p->program.items;
    const box_pcg_item_t *list = ecs_vec_first(items);
    int32_t i, count = ecs_vec_count(items), vacant = count;
    for (i = 0; i < count; i ++) {
        if (list[i].prefab == pl->prefab && list[i].variant_set == pl->variant_set) {
            break;
        }

        if (!list[i].prefab) {
            vacant = i;
        }
    }

    if (i == count) {
        if (!ecs_is_alive(world, pl->prefab) || !ecs_has_id(world, pl->prefab, EcsPrefab) ||
            ecs_has(world, pl->prefab, EcsScript))
        {
            goto done;
        }

        i = vacant;
        box_pcg_item_t *entry = i == count ? ecs_vec_append_t(NULL, items, box_pcg_item_t) :
            ecs_vec_get_t(items, box_pcg_item_t, i);
        *entry = (box_pcg_item_t){ .prefab = pl->prefab, .variant_set = pl->variant_set };
        p->items = box_pcg_hash(p->items, pl->prefab, (uint64_t)i);
        box_pcg_looks_update(world, pw, a->entity, p);
    }

    const box_pcg_look_t *l = ecs_vec_get_t(&p->looks, box_pcg_look_t, i);
    result = l->mode == BOX_PCG_VISUAL && l->parts ? i : -1;
done:
    return result;
}

/** Store visual placements as records and retain the remaining placements as entities.
 *
 * @param world The world
 * @param pw Shared procedural world state
 * @param a Placement area
 * @param c Chunk of the area
 * @param placements Generated placements
 */
static void box_pcg_chunk_records(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    ecs_vec_t *placements)
{
    box_pcg_gpu_area_t *p = a->place;
    if (!p || !p->from_chunks) {
        goto done;
    }

    box_pcg_tile_t *t = box_pcg_chunk_tile(a, c);
    int32_t i, count = ecs_vec_count(placements), entities = 0, records = 0, visible = 0;
    int32_t last = t ? ecs_vec_count(&t->shown) : 0;
    box_pcg_placement_t *pls = ecs_vec_first(placements);
    bool changed = false, shown_changed = false;
    for (i = 0; i < count; i ++) {
        const box_pcg_placement_t *pl = &pls[i];
        int32_t item = box_pcg_chunk_item(world, pw, a, pl);
        if (item >= 0) {
            if (!t) {
                t = box_pcg_records_tile(p, (uint64_t)c->key);
                t->wanted = true;
            }

            float f[7] = { (float)(pl->p.x - p->frame[0]), (float)(pl->p.y - p->frame[1]),
                (float)(pl->p.z - p->frame[2]), pl->r.x, pl->r.y, pl->r.z, pl->s.x };
            uint32_t r[BOX_PCG_RECORD_WORDS];
            ecs_os_memcpy_n(r, f, float, 7);
            r[BOX_PCG_REC_ITEM] = (uint32_t)item;
            r[BOX_PCG_REC_ID] = (uint32_t)pl->id;
            r[BOX_PCG_REC_ID + 1] = (uint32_t)(pl->id >> 32);
            uint8_t draw = !box_pcg_record_entity(world, a, p, r, false);
            uint32_t *w;
            uint8_t *shown;
            if (records < last) {
                w = ecs_vec_get_t(&t->records, uint32_t, records * BOX_PCG_RECORD_WORDS);
                shown = ecs_vec_get_t(&t->shown, uint8_t, records);
                changed |= memcmp(w, r, sizeof(r)) != 0;
                shown_changed |= *shown != draw;
            } else {
                w = ecs_vec_grow_t(NULL, &t->records, uint32_t, BOX_PCG_RECORD_WORDS);
                shown = ecs_vec_append_t(NULL, &t->shown, uint8_t);
            }

            ecs_os_memcpy_n(w, r, uint32_t, BOX_PCG_RECORD_WORDS);
            *shown = draw;
            records ++;
            if (draw) {
                visible ++;
                continue;
            }
        }

        if (entities != i) {
            pls[entities] = *pl;
        }

        entities ++;
    }

    if (records) {
        ecs_vec_set_count_t(NULL, &t->records, uint32_t, records * BOX_PCG_RECORD_WORDS);
        ecs_vec_set_count_t(NULL, &t->shown, uint8_t, records);
        ecs_vec_set_count_t(NULL, placements, box_pcg_placement_t, entities);
        if (changed || last != records) {
            box_pcg_record_bounds(t);
            t->generation = ++ a->generation;
        }

        t->shown_revision += shown_changed || last != records;
        a->visible += visible - t->visible;
        t->visible = visible;
    } else if (t) {
        box_pcg_chunk_records_drop(a, c);
    }
done:
    return;
}
#define BOX_PCG_CHUNK_CANDIDATES (1024.0)
#define BOX_PCG_AUTO_CHUNKS (4096)

/** Choose a chunk size from the area bounds and candidate density.
 *
 * @param config Area settings
 * @param a Placement area
 * @return Chunk edge length
 */
static double box_pcg_chunk_spacing(
    const PcgArea *config,
    const box_pcg_area_t *a)
{
    double result;
    if (config->chunk > 0 && isfinite(config->chunk)) {
        result = (double)config->chunk;
        goto done;
    }

    double size = 64.0;
    if (!a->shape.valid || config->cap > 0 || a->program.layout) {
        result = size;
        goto done;
    }

    const box_pcg_prod_t *prods = ecs_vec_first(&a->program.prods);
    double density = 0.0;
    for (int32_t i = 0; i < ecs_vec_count(&a->program.prods); i ++) {
        const box_pcg_prod_t *p = &prods[i];
        box_pcg_lattice_t lat;
        if (p->op == BoxPcgScatter &&
            box_pcg_lattice_init(&lat, p->density, p->spacing, p->mode, 0))
        {
            density += 1.0 / (lat.lattice * lat.lattice);
        }
    }

    const double *b = a->shape.bounds;
    while (density * size * size > BOX_PCG_CHUNK_CANDIDATES && size >= 2.0) {
        double next = size * 0.5;
        double width = floor(b[2] / next) - floor(b[0] / next) + 1.0;
        double depth = floor(b[3] / next) - floor(b[1] / next) + 1.0;
        if (width * depth > BOX_PCG_AUTO_CHUNKS || next < a->program.margin * 2.0) {
            break;
        }

        size = next;
    }

    result = size;
done:
    return result;
}

/** Refresh the producers used by dependent areas.
 *
 * @param pw Shared procedural world state
 */
static void box_pcg_producers_update(
    box_pcg_world_t *pw)
{
    box_pcg_producer_t *prev = ecs_vec_first(&pw->producers);
    int32_t count = ecs_vec_count(&pw->producers);
    box_pcg_area_t **areas = ecs_vec_first(&pw->areas);
    ecs_vec_clear(&pw->next_producers);
    for (int32_t i = 0; pw->active && i < ecs_vec_count(&pw->areas); i ++) {
        box_pcg_area_t *a = areas[i];
        if (!a->places) {
            continue;
        }

        box_pcg_producer_t *old = a->producer < count ? &prev[a->producer] : NULL;
        if (old && old->entity != a->entity) {
            old = NULL;
        }

        a->producer = ecs_vec_count(&pw->next_producers);
        box_pcg_producer_t *p = ecs_vec_append_t(NULL, &pw->next_producers, box_pcg_producer_t);
        p->entity = a->entity;
        p->inputs = a->inputs;
        p->kinds = a->places;
        ecs_os_memcpy_n(p->bounds, a->bounds, double, 4);
        if (old && old->inputs == p->inputs && old->kinds == p->kinds) {
            old->kinds = 0;
            continue;
        }

        if (old && !ecs_os_memcmp(old->bounds, p->bounds, ECS_SIZEOF(p->bounds))) {
            box_pcg_changed(pw, old->kinds | p->kinds, p->bounds);
            old->kinds = 0;
        } else if (pw->frame > 1) {
            box_pcg_changed(pw, p->kinds, p->bounds);
        }
    }

    for (int32_t i = 0; pw->active && i < count; i ++) {
        if (prev[i].kinds) {
            box_pcg_changed(pw, prev[i].kinds, prev[i].bounds);
        }
    }

    ecs_vec_t tmp = pw->producers;
    pw->producers = pw->next_producers;
    pw->next_producers = tmp;
}

/** Get a chunk of an area, made when missing.
 *
 * @param a The area
 * @param key Key of the chunk
 * @param rect Absolute rectangle of the chunk
 * @return The chunk
 */
static box_pcg_chunk_t* box_pcg_chunk_ensure(
    box_pcg_area_t *a,
    int64_t key,
    const double rect[4])
{
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
    if (!c) {
        c = ecs_os_calloc_t(box_pcg_chunk_t);
        c->key = key;
        ecs_os_memcpy_n(c->rect, rect, double, 4);
        ecs_vec_init_t(NULL, &c->entities, ecs_entity_t, 0);
        ecs_map_insert_ptr(&a->chunks, key, c);
        box_pcg_chunk_dirty(a, c);
    }

    return c;
}

/** Release the instances a chunk holds.
 *
 * @param world The world
 * @param a The area
 * @param c The chunk
 * @param deleting Whether the instances go with the area entity, which deletes them
 * @return Instances released
 */
static int32_t box_pcg_chunk_clear(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    bool deleting)
{
    const ecs_entity_t *e = ecs_vec_first_t(&c->entities, ecs_entity_t);
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&c->entities); i ++) {
        const ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (owner && (int64_t)*owner == c->key) {
            ecs_map_remove(&a->owners, e[i]);
            if (!deleting) {
                box_pcg_release(world, e[i], PcgPlaced);
            }

            result ++;
        }
    }

    box_pcg_chunk_records_drop(a, c);
    ecs_vec_clear(&c->entities);
    a->instances -= result;

    return result;
}

/** Remove a chunk of an area and release its instances.
 *
 * @param world The world
 * @param a The area
 * @param key Key of the chunk
 * @param deleting Whether the instances go with the area entity
 */
static void box_pcg_chunk_remove(
    ecs_world_t *world,
    box_pcg_area_t *a,
    int64_t key,
    bool deleting)
{
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
    if (c) {
        box_pcg_chunk_clear(world, a, c, deleting);
        ecs_vec_fini_t(NULL, &c->entities, ecs_entity_t);
        ecs_map_remove(&a->chunks, key);
        ecs_os_free(c);
    }
}

/** Remove the chunks of an area, releasing their instances unless they go with the entity.
 *
 * @param world The world
 * @param a The area
 * @param deleting Whether the instances go with the area entity
 */
static void box_pcg_chunks_clear(
    ecs_world_t *world,
    box_pcg_area_t *a,
    bool deleting)
{
    ecs_vec_t keys;
    int32_t i;
    ecs_vec_init_t(NULL, &keys, int64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        *ecs_vec_append_t(NULL, &keys, int64_t) = (int64_t)ecs_map_key(&it);
    }

    for (i = 0; i < ecs_vec_count(&keys); i ++) {
        box_pcg_chunk_remove(world, a, *ecs_vec_get_t(&keys, int64_t, i), deleting);
    }

    ecs_vec_fini_t(NULL, &keys, int64_t);
    ecs_vec_clear(&a->queue);
}

/** Resize the chunk grid to match the selected spacing.
 *
 * @param world The world
 * @param a Placement area
 */
static void box_pcg_chunks_resize(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        box_pcg_chunk_t *c = ecs_map_ptr(&it);
        const ecs_entity_t *e = ecs_vec_first(&c->entities);
        for (int32_t i = 0; i < ecs_vec_count(&c->entities); i ++) {
            const ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
            if (owner && (int64_t)*owner == c->key) {
                ecs_map_ensure(&a->displaced, e[i]);
            }
        }
    }

    box_pcg_chunks_clear(world, a, true);
}

/** Reconcile retained chunks with the current area.
 *
 * @param world The world
 * @param a Placement area
 * @return Number of affected chunks
 */
static int32_t box_pcg_chunks_reconcile(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    int32_t released = 0;
    if (ecs_map_count(&a->displaced)) {
        ecs_map_iter_t it = ecs_map_iter(&a->displaced);
        while (ecs_map_next(&it)) {
            ecs_entity_t e = ecs_map_key(&it);
            if (!ecs_map_get(&a->owners, e)) {
                box_pcg_release(world, e, PcgPlaced);
                released ++;
            }
        }

        ecs_map_clear(&a->displaced);
    }

    return released;
}

/** Free the runtime of an area, releasing its instances unless they go with the entity.
 *
 * @param world The world
 * @param a The area
 * @param deleting Whether the instances go with the area entity
 */
static void box_pcg_area_free(
    ecs_world_t *world,
    box_pcg_area_t *a,
    bool deleting)
{
    box_pcg_world_area_remove(a);
    if (!deleting) {
        box_pcg_chunks_reconcile(world, a);
    }

    ecs_map_fini(&a->displaced);
    box_pcg_chunks_clear(world, a, deleting);
    box_pcg_place_free(deleting ? NULL : world, a);
    box_pcg_layout_free(deleting ? NULL : world, a);
    ecs_map_fini(&a->chunks);
    ecs_map_fini(&a->owners);
    ecs_map_fini(&a->promoted);
    ecs_vec_fini_t(NULL, &a->queue, int64_t);
    ecs_vec_fini_t(NULL, &a->exclusions, ecs_entity_t);
    box_pcg_program_fini(&a->program);
    box_pcg_shape_fini(&a->shape);
    ecs_os_free(a);
}

/** Construct PcgAreaState values without a runtime.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    ecs_os_memset(ptr, 0, ECS_SIZEOF(PcgAreaState) * count);
}

/** Free the runtimes of PcgAreaState values, without deleting the instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PcgAreaState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (values[i].area) {
            box_pcg_area_free(NULL, values[i].area, true);
            values[i].area = NULL;
        }
    }
}

/** Move PcgAreaState values, the runtime with them.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components, left without a runtime
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PcgAreaState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    box_pcg_state_dtor(dst_ptr, count, ti);
    for (i = 0; i < count; i ++) {
        dst[i] = src[i];
        src[i].area = NULL;
    }
}

/** Copy PcgAreaState values as new ones: the instances belong to the source.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_pcg_state_dtor(dst_ptr, count, ti);
    box_pcg_state_ctor(dst_ptr, count, ti);
}

/** Release the instances of areas whose pcg.Area is removed, unless the entity is deleted with
 * them.
 *
 * @param it The iterator
 */
static void box_pcg_area_on_remove(
    ecs_iter_t *it)
{
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        PcgAreaState *s = ecs_get_mut(it->world, it->entities[i], PcgAreaState);
        if (s && s->area) {
            box_pcg_area_t *a = s->area;
            s->area = NULL;
            box_pcg_area_free(it->world, a, false);
        }
    }

done:
    return;
}

/** Raise the revision of the rules for a change of a production, a rule or a condition.
 *
 * @param it The iterator, its ctx the shared state
 */
static void box_pcg_rules_changed(
    ecs_iter_t *it)
{
    box_pcg_world_t *ctx = it->ctx;
    if (!box_types_fini(it->world)) {
        ctx->revision ++;
        for (int32_t i = 0; i < it->count; i ++) {
            ecs_entity_t e = it->entities[i];
            ecs_entity_t parent = ecs_get_parent(it->world, e);
            ecs_map_ensure(&ctx->changed_rules, e);
            if (parent) {
                ecs_map_ensure(&ctx->changed_rules, parent);
            }
        }
    }
}

/** Find the entity whose shape is the region of an area, and the width of its band.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param width Receives the width of the band along an outline
 * @return The shape entity, 0 for none
 */
static ecs_entity_t box_pcg_area_shape(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    float *width)
{
    const TerrainArea *ta = ecs_id(TerrainArea) ? ecs_get(world, e, TerrainArea) : NULL;
    ecs_entity_t result = 0;
    *width = 0;
    if (config->shape) {
        result = config->shape;
    } else if (ta) {
        result = ta->shape ? ta->shape : e;
        *width = ta->width;
    } else if (ecs_has(world, e, Path2D) || ecs_has(world, e, Path3D) ||
        (ecs_id(Ellipse) && ecs_has(world, e, Ellipse)) ||
        (ecs_id(Rectangle) && ecs_has(world, e, Rectangle)))
    {
        result = e;
    }

    return result;
}

/** Find the terrain an area places on: its ground, else its nearest Terrain ancestor.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @return The terrain, 0 for the plane
 */
static ecs_entity_t box_pcg_area_ground(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config)
{
    ecs_entity_t result = box_pcg_terrain(world, config->ground);
    ecs_entity_t cur = config->ground ? 0 : ecs_get_parent(world, e);
    while (cur && !result) {
        result = box_pcg_terrain(world, cur);
        cur = ecs_get_parent(world, cur);
    }

    return result;
}

/** Hash the fields of an area that its chunks depend on.
 *
 * @param config The area
 * @param h The running hash
 * @return The hash
 */
static uint64_t box_pcg_config_hash(
    const PcgArea *config,
    uint64_t h)
{
    h = box_hash_bytes(h, &config->rule, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->seed, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &config->ground, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->shape, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->materials, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &config->chunk, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &config->cap, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &config->order, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &config->exclusive, ECS_SIZEOF(bool));

    return h;
}

/** Compile the program of an area again when its rules changed.
 *
 * @param world The world
 * @param config The area
 * @param a The area runtime
 * @param revision Revision of the rules
 */
static void box_pcg_area_compile(
    const ecs_world_t *world,
    const PcgArea *config,
    box_pcg_area_t *a,
    uint64_t revision)
{
    if (!a->compiled || a->revision != revision || a->rule != config->rule ||
        a->materials != config->materials)
    {
        box_pcg_program_fini(&a->program);
        box_pcg_compile(world, config, &a->program);
        a->compiled = true;
        a->revision = revision;
        a->rule = config->rule;
        a->materials = config->materials;
    }
}

/** Set the size of the chunks of an area and the rectangle they cover.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param a The area runtime, its shape measured
 */
static void box_pcg_area_extent(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a)
{
    const ChunkGrid *grid = ecs_get(world, e, ChunkGrid);
    double size = box_pcg_chunk_spacing(config, a);
    a->size[0] = a->size[1] = size;
    if (grid && grid->cell_size[0] > 0 && grid->cell_size[2] > 0) {
        a->size[0] = (double)grid->cell_size[0];
        a->size[1] = (double)grid->cell_size[2];
    }

    if (a->shape.valid) {
        ecs_os_memcpy_n(a->bounds, a->shape.bounds, double, 4);
    } else if (grid) {
        a->bounds[0] = a->bounds[1] = -1e300;
        a->bounds[2] = a->bounds[3] = 1e300;
    } else {
        a->bounds[0] = a->bounds[1] = 1;
        a->bounds[2] = a->bounds[3] = -1;
    }
}

/** Hash the roads the lots of an area run along: their shapes and widths.
 *
 * @param world The world
 * @param a The area runtime, compiled
 * @return The hash
 */
static uint64_t box_pcg_area_roads(
    const ecs_world_t *world,
    const box_pcg_area_t *a)
{
    const box_pcg_prod_t *prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t);
    uint64_t h = BOX_HASH_SEED;
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&a->program.prods); i ++) {

        for (k = 0; prods[i].op == BoxPcgLots && k < prods[i].road_count; k ++) {
            ecs_entity_t road = prods[i].roads[k];
            const TerrainArea *ta = ecs_is_alive(world, road) ?
                ecs_get(world, road, TerrainArea) : NULL;
            ecs_entity_t shape = ta && ta->shape ? ta->shape : road;
            h = box_hash_bytes(h, &road, ECS_SIZEOF(ecs_entity_t));
            if (ta) {
                h = box_hash_bytes(h, &ta->width, ECS_SIZEOF(float));
            }

            if (ecs_is_alive(world, shape)) {
                h = box_terrain_shape_hash(world, shape, h);
            }
        }
    }

    return h;
}

/** Bring the shape, ground and anchor of an area up to date and dirty every chunk when any of
 * them or its program changed, invalidating what reads the kinds it places.
 *
 * @param world The world
 * @param pw The relations
 * @param e The area entity
 * @param config The area
 * @param a The area runtime
 */
static void box_pcg_area_inputs(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a)
{
    WorldTransform t;
    float width = 0;
    int32_t i;
    ecs_entity_t shape = box_pcg_area_shape(world, e, config, &width);
    uint64_t sh = box_hash_bytes(BOX_HASH_SEED, &shape, ECS_SIZEOF(ecs_entity_t));
    sh = box_hash_bytes(sh, &width, ECS_SIZEOF(float));
    if (shape && ecs_is_alive(world, shape)) {
        sh = box_terrain_shape_hash(world, shape, sh);
    }

    if (sh != a->shape_hash || !a->inputs) {
        a->shape_hash = sh;
        box_pcg_shape_fini(&a->shape);
        if (shape) {
            box_pcg_shape_init(world, shape, width, &a->shape);
        }
    }

    double size = a->size[0];
    box_pcg_area_extent(world, e, config, a);
    if (size != a->size[0] && ecs_map_count(&a->chunks) && !ecs_has(world, e, ChunkGrid)) {
        box_pcg_chunks_resize(world, a);
    }

    a->shape_entity = a->shape.valid ? shape : 0;
    a->roads = box_pcg_area_roads(world, a);
    box_terrain_transform(world, e, &t);
    a->ground = box_pcg_area_ground(world, e, config);
    a->seed = config->seed;
    uint64_t h = box_pcg_config_hash(config, BOX_HASH_SEED);
    h = box_hash_bytes(h, &a->program.hash, ECS_SIZEOF(uint64_t));
    pcg_watch_input(world, &pw->inputs, e);
    pcg_watch_input(world, &pw->inputs, shape);
    pcg_watch_input(world, &pw->inputs, config->ground);
    pcg_watch_input(world, &pw->inputs, a->ground);
    h = pcg_conditions_hash(world, a, config, &pw->inputs, h);
    h = box_hash_bytes(h, &a->link, ECS_SIZEOF(uint64_t));
    h = box_hash_bytes(h, &shape, ECS_SIZEOF(ecs_entity_t));
    h = box_pcg_shape_hash(&a->shape, h);
    if (shape && ecs_has(world, shape, Path3D)) {
        ecs_entity_t type = pcg_component(world, shape, ecs_id(PcgSpan));
        if (type) {
            float section[] = {pcg_float(world, shape, type, "width"),
                pcg_float(world, shape, type, "height")};
            h = box_hash_bytes(h, section, sizeof(section));
            h = box_hash_bytes(h, &sh, sizeof(sh));
        }
    }

    h = box_hash_bytes(h, &a->ground, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &a->roads, ECS_SIZEOF(uint64_t));
    h = box_hash_bytes(h, t.position, ECS_SIZEOF(dvec3));
    for (i = 0; i < 3; i ++) {
        a->anchor[i] = t.position[i];
    }

    if (a->ground) {
        double frame[3];
        box_terrain_origin(world, a->ground, frame);
        h = box_hash_bytes(h, frame, ECS_SIZEOF(frame));
    }

    if (h != a->inputs) {
        a->inputs = h;
        ecs_map_iter_t it = ecs_map_iter(&a->chunks);
        while (ecs_map_next(&it)) {
            box_pcg_chunk_dirty(a, ecs_map_ptr(&it));
        }
    }
}

/** Make the chunks of an area without a grid: the tiles over its shape, removing those that no
 * longer touch it.
 *
 * @param world The world
 * @param a The area runtime
 * @return Whether the tiles fit, false for an area too large or without a shape
 */
static bool box_pcg_area_tiles(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    double size = a->size[0];
    const double *b = a->shape.bounds;
    int64_t x0 = 0, x1 = -1, z0 = 0, z1 = -1, cx, cz;
    bool result = a->shape.valid;
    if (result) {
        x0 = (int64_t)floor(b[0] / size);
        x1 = (int64_t)floor(b[2] / size);
        z0 = (int64_t)floor(b[1] / size);
        z1 = (int64_t)floor(b[3] / size);
        result = (double)(x1 - x0 + 1) * (double)(z1 - z0 + 1) <= BOX_PCG_AREA_TILES;
    }

    a->seen ++;
    for (cz = z0; cz <= z1 && result; cz ++) {
        for (cx = x0; cx <= x1; cx ++) {
            double rect[4] = { (double)cx * size, (double)cz * size,
                (double)(cx + 1) * size, (double)(cz + 1) * size };
            box_pcg_chunk_ensure(a, box_pcg_chunk_key(cx, cz), rect)->seen = a->seen;
        }
    }

    ecs_vec_t stale;
    ecs_vec_init_t(NULL, &stale, int64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        box_pcg_chunk_t *c = ecs_map_ptr(&it);
        if (c->seen != a->seen) {
            *ecs_vec_append_t(NULL, &stale, int64_t) = c->key;
        }
    }

    for (cx = 0; cx < ecs_vec_count(&stale); cx ++) {
        box_pcg_chunk_remove(world, a, *ecs_vec_get_t(&stale, int64_t, (int32_t)cx), false);
    }

    ecs_vec_fini_t(NULL, &stale, int64_t);

    return result;
}

/** Add a loaded cell of the grid of an area as a chunk.
 *
 * @param a The area runtime
 * @param cell The cell
 */
static void box_pcg_area_cell(
    box_pcg_area_t *a,
    const ChunkGridCell *cell)
{
    double rect[4] = {
        (double)cell->cell[0] * (double)cell->size[0],
        (double)cell->cell[2] * (double)cell->size[2],
        (double)(cell->cell[0] + 1) * (double)cell->size[0],
        (double)(cell->cell[2] + 1) * (double)cell->size[2]
    };
    if (cell->size[0] > 0 && cell->size[2] > 0 && !cell->cell[1]) {
        box_pcg_chunk_ensure(a, box_pcg_chunk_key(cell->cell[0], cell->cell[2]), rect);
    }
}

/** Add the cells its grid loaded before the area had a runtime.
 *
 * @param world The world
 * @param e The area entity
 * @param a The area runtime
 */
static void box_pcg_area_scan(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_pcg_area_t *a)
{
    int32_t i;
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const ChunkGridCell *cell = ecs_get(world, it.entities[i], ChunkGridCell);
            if (cell) {
                box_pcg_area_cell(a, cell);
            }
        }
    }

    a->scanned = true;
}

/** Get the runtime of the area that is the parent of a cell, when it has one.
 *
 * @param world The world
 * @param cell The cell entity
 * @return The runtime, NULL for none
 */
static box_pcg_area_t* box_pcg_cell_area(
    ecs_world_t *world,
    ecs_entity_t cell)
{
    ecs_entity_t parent = ecs_get_parent(world, cell);
    PcgAreaState *s = parent && ecs_has(world, parent, PcgArea) ?
        ecs_get_mut(world, parent, PcgAreaState) : NULL;

    return s ? s->area : NULL;
}

/** Add the cells a grid loads to its area as chunks.
 *
 * @param it The iterator
 */
static void box_pcg_cell_set(
    ecs_iter_t *it)
{
    const ChunkGridCell *cells = ecs_field(it, ChunkGridCell, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_pcg_area_t *a = box_pcg_cell_area(it->world, it->entities[i]);
        if (a && a->scanned) {
            box_pcg_area_cell(a, &cells[i]);
        }
    }
}

/** Raise the declared revision of the area a script declares a child of, so its records
 * placed on the GPU that draw without entities see the override.
 *
 * @param it The iterator
 */
static void box_pcg_child_declared(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_entity_t parent = ecs_get_parent(it->world, it->entities[i]);
        const PcgAreaState *s = parent ? ecs_get(it->world, parent, PcgAreaState) : NULL;
        if (s && s->area) {
            s->area->declared ++;
        }
    }
}

/** Remove the cells a grid unloads from its area, with their instances.
 *
 * @param it The iterator
 */
static void box_pcg_cell_remove(
    ecs_iter_t *it)
{
    const ChunkGridCell *cells = ecs_field(it, ChunkGridCell, 0);
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_pcg_area_t *a = box_pcg_cell_area(it->world, it->entities[i]);
        if (a) {
            box_pcg_chunk_remove(it->world, a,
                box_pcg_chunk_key(cells[i].cell[0], cells[i].cell[2]), false);
        }
    }

done:
    return;
}

void box_pcg_area_touch(
    box_pcg_area_t *a,
    const double rect[4])
{
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        box_pcg_chunk_t *c = ecs_map_ptr(&it);
        if (c->rect[0] <= rect[2] && rect[0] <= c->rect[2] && c->rect[1] <= rect[3] &&
            rect[1] <= c->rect[3])
        {
            box_pcg_chunk_dirty(a, c);
        }
    }
}

/** Evaluate the placements of a rectangle of an area.
 *
 * @param pw The relations, NULL to ignore them
 * @param a The area runtime
 * @param rect Absolute x0, z0, x1, z1 of what is kept
 * @param limit Productions of this stratum and higher are skipped
 * @param group Group whose relations to itself are skipped, -1 for none
 * @param cap Placements at most, 0 for no limit, -1 for none
 * @param out Receives box_pcg_placement_t
 * @param stats Receives the counts, NULL for none
 * @return Whether it evaluated, false while a relation waits for another area
 */
static bool box_pcg_area_eval(
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    const double rect[4],
    int32_t limit,
    int32_t group,
    int32_t cap,
    ecs_vec_t *out,
    box_pcg_stats_t *stats)
{
    box_pcg_ground_t ground;
    box_pcg_eval_t ev;
    box_pcg_ground_init(a->anchor[1], &ground);
    ecs_entity_t terrain = a->ground ? a->ground : pcg_water_ground(pw->world, a->entity);
    box_terrain_sampler_t sampler;
    if (terrain && box_terrain_sampler_init(pw->world, terrain, &sampler)) {
        ground.sampler = &sampler;
    }

    box_pcg_eval_init(&ev, pw->world, &a->program, &ground, rect, out);
    ev.shape = a->shape.valid ? &a->shape : NULL;
    ev.area = a->entity;
    ev.shape_entity = a->shape_entity;
    ev.cap = cap;
    ev.pw = pw->active ? pw : NULL;
    ev.limit = limit;
    ev.group = group;
    if (cap >= 0) {
        box_pcg_eval_run(&ev, a->seed);
        for (int32_t i = 0; i < ecs_vec_count(&a->exclusions); i ++) {
            box_pcg_exclude(pw->world, *ecs_vec_get_t(&a->exclusions, ecs_entity_t, i), out);
        }
    }

    bool result = !ev.failed;
    box_pcg_eval_fini(&ev);
    if (stats) {
        *stats = ev.stats;
    }

    return result;
}

bool box_pcg_area_objects(
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    const double rect[4],
    int32_t limit,
    int32_t group,
    ecs_vec_t *out)
{
    double r[4] = {
        rect[0] > a->bounds[0] ? rect[0] : a->bounds[0],
        rect[1] > a->bounds[1] ? rect[1] : a->bounds[1],
        rect[2] < a->bounds[2] ? rect[2] : a->bounds[2],
        rect[3] < a->bounds[3] ? rect[3] : a->bounds[3]
    };
    int64_t cx, cz;
    bool result = true;
    if (box_pcg_place_active(a)) {
        box_pcg_place_objects(a, rect, limit, out);
        goto done;
    }

    if (a->ground || r[2] < r[0] || r[3] < r[1] || a->size[0] <= 0 || a->size[1] <= 0) {
        goto done;
    }

    int64_t x0 = (int64_t)floor(r[0] / a->size[0]), x1 = (int64_t)floor(r[2] / a->size[0]);
    int64_t z0 = (int64_t)floor(r[1] / a->size[1]), z1 = (int64_t)floor(r[3] / a->size[1]);
    if ((double)(x1 - x0 + 1) * (double)(z1 - z0 + 1) > BOX_PCG_AREA_TILES) {
        ecs_warn("pcg: a relation reads more than %d chunks", BOX_PCG_AREA_TILES);
        goto done;
    }

    for (cz = z0; cz <= z1 && result; cz ++) {
        for (cx = x0; cx <= x1 && result; cx ++) {
            double cr[4] = { (double)cx * a->size[0], (double)cz * a->size[1],
                (double)(cx + 1) * a->size[0], (double)(cz + 1) * a->size[1] };
            ecs_vec_t placements;
            ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
            result = box_pcg_area_eval(pw, a, cr, limit, group, 0, &placements, NULL);
            const box_pcg_placement_t *pl = ecs_vec_first_t(&placements, box_pcg_placement_t);
            int32_t i, n = result ? ecs_vec_count(&placements) : 0;
            for (i = 0; i < n; i ++) {
                *ecs_vec_append_t(NULL, out, box_pcg_object_t) = (box_pcg_object_t){
                    .x = pl[i].p.x, .z = pl[i].p.z, .kinds = pl[i].kinds,
                    .origin = pl[i].origin, .rank = pl[i].rank, .stratum = pl[i].stratum,
                    .group = pl[i].group };
            }

            a->cached += result;
            ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
        }
    }

done:
    return result;
}

/** Evaluate a chunk and diff its instances by id.
 *
 * @param world The world
 * @param pw The relations
 * @param config The area
 * @param a The area runtime
 * @param c The chunk
 * @param status Counts the evaluation
 * @return Whether it evaluated, false while it waits for its layout or another area
 */
static bool box_pcg_chunk_eval(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    const PcgArea *config,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    PcgStatus *status)
{
    box_pcg_stats_t stats = {0};
    ecs_vec_t placements;
    int32_t held = ecs_vec_count(&c->entities);
    box_pcg_tile_t *tile = config->cap > 0 ? box_pcg_chunk_tile(a, c) : NULL;
    held += tile ? tile->visible : 0;
    int32_t cap = config->cap > 0 ? config->cap - (a->instances + a->visible - held) : 0;
    cap = config->cap > 0 && cap <= 0 ? -1 : cap;
    bool result = box_pcg_layout_ready(world, pw, a);
    if (!result) {
        goto done;
    }

    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
    result = box_pcg_area_eval(pw, a, c->rect, BOX_PCG_ALL, -1, cap, &placements, &stats);
    if (!result) {
        ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
        goto done;
    }

    if (a->program.variants) {
        box_pcg_select_variants(world, &placements);
    }

    box_pcg_placements_sort(&placements);
    box_pcg_chunk_records(world, pw, a, c, &placements);
    box_pcg_instances_apply(world, a, (uint64_t)c->key, &c->entities, &placements, status);
    status->candidates += stats.candidates;
    status->thinned += stats.thinned;
    status->filtered += stats.filtered;
    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
    c->dirty = false;
    a->evaluations ++;
done:
    return result;
}

/** Get the milliseconds an area may evaluate for this frame: what the budget of its grid left,
 * else its own budget; 0 for no limit.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @return The milliseconds, negative when the grid used its budget
 */
static double box_pcg_area_budget(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config)
{
    const App *app = ecs_singleton_get(world, App);
    const ChunkGrid *grid = ecs_get(world, e, ChunkGrid);
    const ChunkGridStatus *gs = grid ? ecs_get(world, e, ChunkGridStatus) : NULL;
    double result = grid ? (double)grid->budget_ms : (double)config->budget_ms;
    if (grid && result > 0) {
        result -= gs ? (double)gs->time_ms : 0.0;
        result = result > 0 ? result : -1.0;
    }

    return app && app->headless && !app->async_loads ? 0 : result;
}

/** Evaluate the chunks of an area that wait, nearest the queue first, within the budget.
 *
 * @param world The world
 * @param pw The relations
 * @param e The area entity
 * @param config The area
 * @param a The area runtime
 * @param status Counts the evaluations
 */
static void box_pcg_area_run(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a,
    PcgStatus *status)
{
    double budget = box_pcg_area_budget(world, e, config);
    int32_t i, count = ecs_vec_count(&a->queue), evaluated = 0;
    ecs_vec_t left;
    ecs_time_t start;
    ecs_os_get_time(&start);
    ecs_vec_init_t(NULL, &left, int64_t, 0);
    for (i = 0; i < count; i ++) {
        int64_t key = *ecs_vec_get_t(&a->queue, int64_t, i);
        box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
        bool over = budget != 0 && evaluated &&
            ecs_time_measure(&(ecs_time_t){ start.sec, start.nanosec }) * 1000.0 >= budget;
        if (!c || !c->dirty) {
            if (c) {
                c->queued = false;
            }
        } else if (over || !box_pcg_chunk_eval(world, pw, config, a, c, status)) {
            *ecs_vec_append_t(NULL, &left, int64_t) = key;
            status->waiting += !over;
        } else {
            c->queued = false;
            evaluated ++;
        }
    }

    ecs_vec_fini_t(NULL, &a->queue, int64_t);
    a->queue = left;
    status->pending = ecs_vec_count(&left);
    status->time_ms = (float)(ecs_time_measure(&start) * 1000.0);
}

/** Get the runtime of an area, made when missing.
 *
 * @param world The world
 * @param e The area entity
 * @return The runtime
 */
static box_pcg_area_t* box_pcg_area_get(
    ecs_world_t *world,
    ecs_entity_t e)
{
    PcgAreaState *s = ecs_ensure(world, e, PcgAreaState);
    if (!s->area) {
        s->area = ecs_os_calloc_t(box_pcg_area_t);
        ecs_map_init(&s->area->chunks, NULL);
        ecs_map_init(&s->area->owners, NULL);
        ecs_map_init(&s->area->displaced, NULL);
        ecs_map_init(&s->area->promoted, NULL);
        ecs_vec_init_t(NULL, &s->area->queue, int64_t, 0);
        ecs_vec_init_t(NULL, &s->area->emitted, box_pcg_emitted_ent_t, 0);
        ecs_vec_init_t(NULL, &s->area->exclusions, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &s->area->fixed, box_pcg_fixed_t, 0);
        ecs_vec_init_t(NULL, &s->area->scatters, box_pcg_scatter_t, 0);
        ecs_vec_init_t(NULL, &s->area->stations, box_pcg_fixed_t, 0);
        ecs_iter_t it = ecs_children(world, e);
        while (ecs_children_next(&it)) {
            for (int32_t i = 0; i < it.count; i ++) {
                s->area->declared += box_pcg_declared(world, it.entities[i]);
            }
        }
    }

    s->area->entity = e;

    return s->area;
}

/** Link the areas again when what the link is made from changed, then bring the objects placed
 * by hand and the shapes of the area kinds up to date.
 *
 * @param world The world
 * @param pw The relations, its areas compiled
 */
static void box_pcg_world_update(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &pw->revision, ECS_SIZEOF(uint64_t));
    int32_t i;
    for (i = 0; i < ecs_vec_count(&pw->areas); i ++) {
        h = box_pcg_hash(h, areas[i]->entity, areas[i]->program.hash);
    }

    pw->refresh = box_terrain_watch_take(world, &pw->inputs) || h != pw->link_areas;
    if (pw->refresh) {
        box_terrain_watch_clear(&pw->inputs);
    }

    if (box_terrain_watch_take(world, &pw->link) || h != pw->link_areas) {
        pw->link_areas = h;
        uint64_t inputs = box_pcg_link_inputs(world, pw);
        if (inputs != pw->linked) {
            pw->settled = false;
            box_pcg_link(world, pw);
            pw->linked = box_pcg_link_inputs(world, pw);
        }

        box_terrain_watch_clear(&pw->link);
        box_pcg_link_watch(world, pw);
    }

    if (pw->active) {
        box_pcg_hand_update(world, pw);
        box_pcg_kinds_refresh(world, pw);
    } else {
        ecs_map_clear(&pw->pending);
    }
}

/** Evaluate the pcg.Area entities: bring their inputs and the link of their relations up to
 * date, make their chunks and evaluate those that wait within the budget, then write their
 * status.
 *
 * @param it The iterator of the system
 */
static void BoxPcgUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_pcg_world_t *pw = it->ctx;
    ecs_vec_t entities;
    int32_t i, count;
    ecs_vec_init_t(NULL, &entities, ecs_entity_t, 0);
    while (ecs_query_next(it)) {
        for (i = 0; i < it->count; i ++) {
            *ecs_vec_append_t(NULL, &entities, ecs_entity_t) = it->entities[i];
        }
    }

    count = ecs_vec_count(&entities);
    pw->world = world;
    pw->frame ++;
    if (!pw->watching) {
        box_terrain_watch_init(world, &pw->looks);
        box_terrain_watch_any(world, &pw->looks);
        box_terrain_watch_init(world, &pw->anchors);
        box_terrain_watch_init(world, &pw->link);
        box_terrain_watch_any(world, &pw->link);
        box_terrain_watch_init(world, &pw->inputs);
        box_terrain_watch_any(world, &pw->inputs);
        box_terrain_watch_kind(world, &pw->inputs, ecs_id(PcgArea));
        box_terrain_watch_kind(world, &pw->inputs, ecs_id(EcsScript));
        box_terrain_watch_kind(world, &pw->inputs, ecs_id(PcgOccupied));
        box_terrain_watch_kind(world, &pw->inputs, ecs_id(PcgExclude));
        box_terrain_watch_kind(world, &pw->inputs, ecs_id(TerrainWater));
        pw->watching = true;
    }

    if (box_terrain_watch_take(world, &pw->looks)) {
        box_terrain_watch_clear(&pw->looks);
        pw->looks_epoch ++;
        pw->settled = false;
    }

    uint64_t placed = box_hash_bytes(BOX_HASH_SEED, ecs_vec_first(&entities),
        count * ECS_SIZEOF(ecs_entity_t));
    bool producers_changed = placed != pw->placed;
    pw->epoch += box_terrain_watch_take(world, &pw->anchors) || producers_changed;
    pw->placed = placed;
    box_pcg_world_areas_clear(pw);
    const ecs_entity_t *ents = ecs_vec_first_t(&entities, ecs_entity_t);
    bool *valid = NULL;
    for (i = 0; i < count; i ++) {
        box_pcg_area_t *a = box_pcg_area_get(world, ents[i]);
        if (a->compiled && !a->materials && a->revision == pw->compiled_revision &&
            a->revision != pw->revision &&
            !box_pcg_program_changed(&a->program, &pw->changed_rules))
        {
            a->revision = pw->revision;
        }

        box_pcg_area_compile(world, ecs_get(world, ents[i], PcgArea), a, pw->revision);
        a->cached = 0;
        box_pcg_world_area_add(pw, a);
    }

    pw->compiled_revision = pw->revision;
    ecs_map_clear(&pw->changed_rules);
    box_pcg_world_update(world, pw);
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    for (i = 0; i < count && pw->settled; i ++) {
        box_pcg_area_t *a = areas[i];
        box_pcg_gpu_area_t *p = a->place;
        pw->settled = (!p || p->declared == a->declared) && a->inputs &&
            !a->stations_revision && !ecs_vec_count(&a->queue) &&
            (!a->ground || (ecs_is_alive(world, a->ground) &&
                a->height_hash == box_terrain_height_hash(world, a->ground)));
    }

    if (pw->settled && !pw->refresh) {
        goto done;
    }

    pw->settled = true;
    valid = ecs_os_calloc_n(bool, count ? count : 1);
    bool backend = box_pcg_place_gpu(world);
    for (i = 0; i < count; i ++) {
        PcgArea config = *ecs_get(world, ents[i], PcgArea);
        box_pcg_area_t *a = areas[i];
        bool grid = ecs_has(world, ents[i], ChunkGrid);
        pw->settled &= !grid && !a->program.layout;
        valid[i] = true;
        uint64_t inputs = a->inputs;
        box_pcg_area_inputs(world, pw, ents[i], &config, a);
        producers_changed |= inputs != a->inputs;
        bool cpu = pcg_entity_rules(world, a) ||
            (!a->ground && (!backend || !config.gpu || box_pcg_place_unsupported(a)));
        if (grid && !a->scanned) {
            box_pcg_area_scan(world, ents[i], a);
        } else if (!grid && cpu) {
            valid[i] = box_pcg_area_tiles(world, a);
        }

        bool changed = false;
        box_pcg_layout_update(world, pw, ents[i], a, !cpu, &changed);
        if (cpu && a->ground) {
            uint64_t heights = box_terrain_height_hash(world, a->ground);
            changed |= a->height_hash != heights;
            a->height_hash = heights;
        }

        if (changed) {
            ecs_map_iter_t cit = ecs_map_iter(&a->chunks);
            while (ecs_map_next(&cit)) {
                box_pcg_chunk_dirty(a, ecs_map_ptr(&cit));
            }
        }
    }

    if (producers_changed) {
        box_pcg_producers_update(pw);
    }

    box_pcg_layout_register(world, pw);
    for (i = 0; i < count; i ++) {
        PcgArea config = *ecs_get(world, ents[i], PcgArea);
        PcgStatus status = {0};
        box_pcg_area_t *a = areas[i];
        bool entities = pcg_entity_rules(world, a);
        pw->settled &= entities;
        box_pcg_chunk_records_prepare(world, pw, a, entities,
            backend && (a->ground || config.gpu));
        bool gpu = !entities && box_pcg_place_update(world, pw, &config, a, &status);
        bool unplaced = !gpu && a->ground && !entities;
        if ((gpu || unplaced) && ecs_map_count(&a->chunks)) {
            box_pcg_chunks_clear(world, a, false);
        }

        if (unplaced && !backend && !pw->unavailable) {
            char *path = ecs_get_path(world, ents[i]);
            ecs_warn("pcg: %s: an area on a terrain places nothing without a GPU backend",
                path);
            ecs_os_free(path);
            pw->unavailable = true;
        }

        if (!gpu && !unplaced) {
            if (ecs_vec_count(&a->queue)) {
                box_pcg_area_run(world, pw, ents[i], &config, a, &status);
            }

            status.chunks = (int32_t)ecs_map_count(&a->chunks);
        }

        if (!ecs_vec_count(&a->queue)) {
            status.deleted += box_pcg_chunks_reconcile(world, a);
        }

        status.unavailable = unplaced && !backend;
        status.invalid = !valid[i] || a->program.invalid || a->cyclic || a->layout_invalid ||
            (unplaced && backend);
        status.modifiers = a->modifiers;
        status.areas = a->areas;
        status.layout = a->program.layout && a->laid &&
            box_pcg_layout_ready(world, pw, a);
        status.instances = a->instances + a->visible;
        status.evaluations = gpu ? status.evaluations : a->evaluations;
        status.strata = a->strata;
        status.cached = a->cached;
        const PcgStatus *last = ecs_get(world, ents[i], PcgStatus);
        if (!last || ecs_os_memcmp_t(last, &status, PcgStatus)) {
            ecs_set_ptr(world, ents[i], PcgStatus, &status);
        }
    }

done:
    box_pcg_place_frame(world, pw);
    ecs_os_free(valid);
    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
}

bool box_pcg_area_gpu_compile(
    const ecs_world_t *world,
    ecs_entity_t area,
    box_pcg_gpu_t *out)
{
    const PcgAreaState *s = ecs_get(world, area, PcgAreaState);
    ecs_entity_t system = ecs_lookup(world, "box.world.PcgUpdate");
    const ecs_system_t *sys = system ? ecs_system_get(world, system) : NULL;
    box_pcg_area_t *a = s ? s->area : NULL;
    const Terrain *terrain = a && a->ground ? ecs_get(world, a->ground, Terrain) : NULL;
    double frame[3] = {0, 0, 0};
    bool result = a && sys && sys->ctx && terrain;
    if (result) {
        box_terrain_origin(world, a->ground, frame);
        box_pcg_gpu_compile(world, sys->ctx, a, frame,
            terrain->tile_size > 0 ? (double)terrain->tile_size : 32.0, out);
    }

    return result;
}

const box_pcg_fixed_t* box_pcg_area_fixed(
    const ecs_world_t *world,
    ecs_entity_t area,
    int32_t *count)
{
    const PcgAreaState *s = ecs_get(world, area, PcgAreaState);
    const box_pcg_area_t *a = s ? s->area : NULL;
    *count = a ? ecs_vec_count(&a->fixed) : 0;

    return *count ? ecs_vec_first_t(&a->fixed, box_pcg_fixed_t) : NULL;
}

void box_pcg_area_stations(
    ecs_world_t *world,
    ecs_entity_t area,
    const box_pcg_fixed_t *list,
    int32_t count)
{
    box_pcg_area_t *a = box_pcg_area_get(world, area);
    if (count != ecs_vec_count(&a->stations) || (count &&
        ecs_os_memcmp(list, ecs_vec_first(&a->stations), count * ECS_SIZEOF(box_pcg_fixed_t))))
    {
        ecs_vec_set_count_t(NULL, &a->stations, box_pcg_fixed_t, count);
        if (count) {
            ecs_os_memcpy_n(ecs_vec_first(&a->stations), list, box_pcg_fixed_t, count);
        }

        a->stations_revision ++;
    }
}

ecs_entity_t box_pcg_instance(
    const ecs_world_t *world,
    ecs_entity_t area,
    uint64_t id)
{
    char name[32];
    box_pcg_slot_name(id, name);
    ecs_entity_t result = ecs_lookup_child(world, area, name);

    return result && ecs_has_id(world, result, PcgPlaced) ? result : 0;
}

uint64_t box_pcg_instance_id(
    const ecs_world_t *world,
    ecs_entity_t instance)
{
    const char *name = ecs_get_name(world, instance);
    uint64_t result = 0;
    if (name && name[0] == 'p' && ecs_os_strlen(name) == 17 &&
        ecs_has_id(world, instance, PcgPlaced))
    {
        result = (uint64_t)strtoull(name + 1, NULL, 16);
    }

    return result;
}

/** Free the state the observers share with the system.
 *
 * @param ptr The relations
 */
static void box_pcg_ctx_free(
    void *ptr)
{
    box_pcg_world_fini(NULL, ptr);
    ecs_os_free(ptr);
}

/** The promote script function: make an instance a pcg.Area placed on the GPU an entity
 * (box_pcg_promote), as the editor does with the record a click picks (PickHit.record).
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The pcg.Area entity and the id of the instance
 * @param result Receives the entity, 0 when the area has no such record in its rings
 */
static void box_pcg_promote_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t area = *(ecs_entity_t*)argv[0].ptr;
    uint64_t id = *(uint64_t*)argv[1].ptr;
    (void)argc;
    *(ecs_entity_t*)result->ptr = area && id && ecs_is_alive(ctx->world, area)
        ? box_pcg_promote(ctx->world, area, id) : 0;
}

void box_world_pcg_import(
    ecs_world_t *world)
{
    box_pcg_world_t *ctx = ecs_os_calloc_t(box_pcg_world_t);
    box_pcg_world_init(ctx);
    box_pcg_model_import(world);
    ECS_COMPONENT_DEFINE(world, PcgAreaState);
    ecs_set_hooks(world, PcgAreaState, {
        .ctor = box_pcg_state_ctor,
        .dtor = box_pcg_state_dtor,
        .move = box_pcg_state_move,
        .copy = box_pcg_state_copy
    });
    ecs_set_hooks(world, PcgArea, { .on_remove = box_pcg_area_on_remove });
    ecs_add_pair(world, ecs_id(PcgArea), EcsWith, ecs_id(PcgAreaState));
    ecs_add_pair(world, ecs_id(PcgArea), EcsWith, ecs_id(PcgStatus));
    ecs_add_pair(world, PcgRule, EcsWith, EcsOrderedChildren);
    ecs_add_pair(world, PcgPlaced, EcsOnInstantiate, EcsDontInherit);

    ecs_id_t watched[] = { ecs_id(PcgScatter), ecs_id(PcgCluster), ecs_id(PcgPlace),
        ecs_id(PcgChoice), ecs_id(PcgWhen), PcgRule, ecs_id(PcgKind), ecs_id(PcgBand),
        ecs_id(PcgAlong), ecs_id(PcgLots), ecs_id(PcgSplit), ecs_id(PcgInset), ecs_id(PcgStamp),
        ecs_id(PcgGrade), ecs_id(PcgAt), ecs_id(PcgVariants) };
    for (int32_t i = 0; i < (int32_t)(sizeof(watched) / sizeof(watched[0])); i ++) {
        ecs_observer(world, {
            .query.terms = {{ .id = watched[i] }},
            .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
            .callback = box_pcg_rules_changed,
            .ctx = ctx
        });
    }

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGridCell) }},
        .events = { EcsOnSet },
        .callback = box_pcg_cell_set
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGridCell) }},
        .events = { EcsOnRemove },
        .callback = box_pcg_cell_remove
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_pair(ecs_id(EcsScript), EcsWildcard) }},
        .events = { EcsOnAdd },
        .callback = box_pcg_child_declared
    });
    ecs_function(world, {
        .name = "promote",
        .parent = ecs_lookup_child(world, ecs_get_scope(world), "pcg"),
        .return_type = ecs_id(ecs_entity_t),
        .params = {{ "area", ecs_id(ecs_entity_t) }, { "record", ecs_id(ecs_u64_t) }},
        .callback = box_pcg_promote_function
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PcgUpdate" }),
        .query.terms = {{ .id = ecs_id(PcgArea), .inout = EcsIn }},
        .phase = EcsPostUpdate,
        .run = BoxPcgUpdate,
        .ctx = ctx,
        .ctx_free = box_pcg_ctx_free,
        .immediate = true
    });
}
