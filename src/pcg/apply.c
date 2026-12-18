/**
 * @file pcg/apply.c
 * @brief Instances of the placement grammar diffed by id: an instance whose id and prefab stay
 * keeps its entity and what is set on it, only its place follows the evaluation. Roots for the
 * Scatter front end, created in bulk; named children for pcg.Area and PathPlace.
 */

#include "pcg.h"
#include "../terrain/tileset.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

void box_pcg_roots_init(
    box_pcg_roots_t *r)
{
    ecs_vec_init_t(NULL, &r->ids, uint64_t, 0);
    ecs_vec_init_t(NULL, &r->entities, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &r->prefabs, ecs_entity_t, 0);
}

void box_pcg_roots_fini(
    box_pcg_roots_t *r)
{
    ecs_vec_fini_t(NULL, &r->ids, uint64_t);
    ecs_vec_fini_t(NULL, &r->entities, ecs_entity_t);
    ecs_vec_fini_t(NULL, &r->prefabs, ecs_entity_t);
}

void box_pcg_roots_clear(
    ecs_world_t *world,
    box_pcg_roots_t *r)
{
    const ecs_entity_t *entities = ecs_vec_first_t(&r->entities, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&r->entities);
    for (i = 0; i < count; i ++) {
        if (ecs_is_alive(world, entities[i])) {
            ecs_delete(world, entities[i]);
        }
    }

    ecs_vec_clear(&r->ids);
    ecs_vec_clear(&r->entities);
    ecs_vec_clear(&r->prefabs);
}

/** Give an instance the place of a placement where it differs.
 *
 * @param world The world
 * @param e The instance
 * @param p The position
 * @param r The rotation
 * @param s The scale
 */
static void box_pcg_pose(
    ecs_world_t *world,
    ecs_entity_t e,
    const Position *p,
    const Rotation *r,
    const Scale *s)
{
    const Position *cp = ecs_owns(world, e, Position) ? ecs_get(world, e, Position) : NULL;
    const Rotation *cr = ecs_owns(world, e, Rotation) ? ecs_get(world, e, Rotation) : NULL;
    const Scale *cs = ecs_owns(world, e, Scale) ? ecs_get(world, e, Scale) : NULL;
    bool same_p = cp && cp->x == p->x && cp->y == p->y && cp->z == p->z;
    bool same_r = cr && cr->x == r->x && cr->y == r->y && cr->z == r->z;
    bool same_s = cs && cs->x == s->x && cs->y == s->y && cs->z == s->z;
    if (!same_p) {
        ecs_set_ptr(world, e, Position, p);
    }

    if (!same_r) {
        ecs_set_ptr(world, e, Rotation, r);
    }

    if (!same_s) {
        ecs_set_ptr(world, e, Scale, s);
    }
}

/** Order pairs of an index and a key by the key, then by the index.
 *
 * @param a An index and its key
 * @param b An index and its key
 * @return Their order
 */
static int box_pcg_create_cmp(
    const void *a,
    const void *b)
{
    const uint64_t *pa = a, *pb = b;
    int result = (pa[1] > pb[1]) - (pa[1] < pb[1]);

    return result ? result : (pa[0] > pb[0]) - (pa[0] < pb[0]);
}

/** Create the root instances of placements in bulk, a batch per prefab.
 *
 * @param world The world
 * @param src The placements
 * @param create Pairs of an index of a placement and its prefab
 * @param count Number of pairs
 * @param spatial_ignore Add SpatialIgnore
 * @param out Receives the entity of each placement by its index, 0 for a dead prefab
 */
static void box_pcg_roots_create(
    ecs_world_t *world,
    const box_pcg_placement_t *src,
    uint64_t *create,
    int32_t count,
    bool spatial_ignore,
    ecs_entity_t *out)
{
    Position *p = ecs_os_malloc_n(Position, count ? count : 1);
    Rotation *r = ecs_os_malloc_n(Rotation, count ? count : 1);
    Scale *s = ecs_os_malloc_n(Scale, count ? count : 1);
    int32_t i = 0, j, k;
    qsort(create, (size_t)count, sizeof(uint64_t[2]), box_pcg_create_cmp);
    while (i < count) {
        ecs_entity_t prefab = (ecs_entity_t)create[2 * i + 1];
        for (j = i; j < count && create[2 * j + 1] == prefab; j ++) {
            const box_pcg_placement_t *pl = &src[create[2 * j]];
            p[j - i] = pl->p;
            r[j - i] = pl->r;
            s[j - i] = pl->s;
        }

        if (ecs_is_alive(world, prefab)) {
            ecs_bulk_desc_t desc = {
                .count = j - i,
                .ids = {
                    ecs_pair(EcsIsA, prefab),
                    ecs_id(Position),
                    ecs_id(Rotation),
                    ecs_id(Scale),
                    spatial_ignore && SpatialIgnore ? SpatialIgnore : 0
                },
                .data = (void*[]){ NULL, p, r, s, NULL }
            };
            const ecs_entity_t *created = ecs_bulk_init(world, &desc);
            for (k = i; k < j; k ++) {
                out[create[2 * k]] = created[k - i];
            }
        }

        i = j;
    }

    ecs_os_free(p);
    ecs_os_free(r);
    ecs_os_free(s);
}

/** Delete a root instance when alive, counting the time.
 *
 * @param world The world
 * @param e The instance
 * @param ms The milliseconds of deletion, incremented
 */
static void box_pcg_roots_delete(
    ecs_world_t *world,
    ecs_entity_t e,
    float *ms)
{
    ecs_time_t t;
    ecs_os_get_time(&t);
    if (ecs_is_alive(world, e)) {
        ecs_delete(world, e);
    }

    *ms += (float)(ecs_time_measure(&t) * 1000.0);
}

void box_pcg_roots_apply(
    ecs_world_t *world,
    box_pcg_roots_t *r,
    const ecs_vec_t *placements,
    bool spatial_ignore,
    float *create_ms,
    float *delete_ms)
{
    const box_pcg_placement_t *src = ecs_vec_first_t(placements, box_pcg_placement_t);
    const uint64_t *old_ids = ecs_vec_first_t(&r->ids, uint64_t);
    const ecs_entity_t *old_e = ecs_vec_first_t(&r->entities, ecs_entity_t);
    const ecs_entity_t *old_p = ecs_vec_first_t(&r->prefabs, ecs_entity_t);
    int32_t n = ecs_vec_count(placements), old = ecs_vec_count(&r->ids), i = 0, j = 0;
    int32_t creates = 0;
    ecs_entity_t *entities = ecs_os_calloc_n(ecs_entity_t, n ? n : 1);
    uint64_t *create = ecs_os_malloc_n(uint64_t, 2 * (n ? n : 1));
    uint64_t *order = ecs_os_malloc_n(uint64_t, 2 * (n ? n : 1));
    ecs_time_t t;
    *create_ms = 0;
    *delete_ms = 0;
    for (j = 0; j < n; j ++) {
        order[2 * j] = (uint64_t)j;
        order[2 * j + 1] = src[j].id;
    }

    qsort(order, (size_t)n, sizeof(uint64_t[2]), box_pcg_create_cmp);
    j = 0;
    while (i < old || j < n) {
        const box_pcg_placement_t *pl = j < n ? &src[order[2 * j]] : NULL;
        if (!pl || (i < old && old_ids[i] < pl->id)) {
            box_pcg_roots_delete(world, old_e[i ++], delete_ms);
            continue;
        }

        if (i < old && old_ids[i] == pl->id && old_p[i] == pl->prefab &&
            ecs_is_alive(world, old_e[i]))
        {
            box_pcg_pose(world, old_e[i], &pl->p, &pl->r, &pl->s);
            entities[order[2 * j]] = old_e[i ++];
        } else {
            if (i < old && old_ids[i] == pl->id) {
                box_pcg_roots_delete(world, old_e[i ++], delete_ms);
            }

            create[2 * creates] = order[2 * j];
            create[2 * creates ++ + 1] = pl->prefab;
        }

        j ++;
    }

    ecs_os_get_time(&t);
    box_pcg_roots_create(world, src, create, creates, spatial_ignore, entities);
    *create_ms = (float)(ecs_time_measure(&t) * 1000.0);
    ecs_vec_clear(&r->ids);
    ecs_vec_clear(&r->entities);
    ecs_vec_clear(&r->prefabs);
    for (j = 0; j < n; j ++) {
        int32_t k = (int32_t)order[2 * j];
        if (entities[k]) {
            *ecs_vec_append_t(NULL, &r->ids, uint64_t) = src[k].id;
            *ecs_vec_append_t(NULL, &r->entities, ecs_entity_t) = entities[k];
            *ecs_vec_append_t(NULL, &r->prefabs, ecs_entity_t) = src[k].prefab;
        }
    }

    ecs_os_free(entities);
    ecs_os_free(create);
    ecs_os_free(order);
}

bool box_pcg_declared(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_id(EcsScript) && ecs_has_pair(world, e, ecs_id(EcsScript), EcsWildcard);
}

void box_pcg_release(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t tag)
{
    if (!ecs_is_alive(world, e)) {
        goto done;
    }

    if (!box_pcg_declared(world, e)) {
        ecs_delete(world, e);
        goto done;
    }

    ecs_entity_t children[64];
    int32_t n = 0, i;
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count && n < 64; i ++) {
            if (!box_pcg_declared(world, it.entities[i])) {
                children[n ++] = it.entities[i];
            }
        }
    }

    for (i = 0; i < n; i ++) {
        ecs_delete(world, children[i]);
    }

    ecs_remove_pair(world, e, EcsIsA, EcsWildcard);
    ecs_entity_t set = ecs_get_target(world, e, PcgPlaced, 0);
    if (set) {
        ecs_remove_id(world, e, set);
        ecs_remove_pair(world, e, PcgPlaced, set);
    }

    if (tag) {
        ecs_remove_id(world, e, tag);
    }

done:
    return;
}

void box_pcg_slot_name(
    uint64_t id,
    char out[32])
{
    snprintf(out, 32, "p%016" PRIx64, id);
}

int32_t box_pcg_named_apply(
    ecs_world_t *world,
    ecs_entity_t owner,
    ecs_entity_t tag,
    const ecs_vec_t *placements,
    const double offset[3],
    ecs_vec_t *out)
{
    const box_pcg_placement_t *src = ecs_vec_first_t(placements, box_pcg_placement_t);
    int32_t i, k, count = ecs_vec_count(placements), result = 0;
    float yaw = 0;
    double c = 1, s = 0;
    if (count) {
        WorldTransform t;
        box_terrain_transform(world, owner, &t);
        yaw = atan2f(-t.basis[0][2], t.basis[0][0]);
        c = cos(yaw);
        s = sin(yaw);
    }

    for (i = 0; i < count; i ++) {
        const box_pcg_placement_t *pl = &src[i];
        char buf[32];
        const char *name = pl->name[0] ? pl->name : buf;
        if (!ecs_is_alive(world, pl->prefab)) {
            continue;
        }

        if (!pl->name[0]) {
            box_pcg_slot_name(pl->id, buf);
        }

        ecs_entity_t child = ecs_lookup_child(world, owner, name);
        bool prefab = ecs_has_id(world, pl->prefab, EcsPrefab);
        if (child && !(prefab ? ecs_has_pair(world, child, EcsIsA, pl->prefab) :
            ecs_has_id(world, child, pl->prefab)))
        {
            if (box_pcg_declared(world, child)) {
                box_pcg_release(world, child, tag);
            } else {
                ecs_delete(world, child);
                child = 0;
            }
        }

        ecs_entity_t old_set = child ? ecs_get_target(world, child, PcgPlaced, 0) : 0;
        if (!child) {
            child = ecs_entity(world, { .parent = owner, .name = name });
            result ++;
        }

        if (prefab && !ecs_has_pair(world, child, EcsIsA, pl->prefab)) {
            ecs_add_pair(world, child, EcsIsA, pl->prefab);
        }

        if (old_set != pl->variant_set) {
            if (old_set) {
                ecs_remove_id(world, child, old_set);
                ecs_remove_pair(world, child, PcgPlaced, old_set);
            }

            if (pl->variant_set) {
                ecs_add_id(world, child, pl->variant_set);
                ecs_add_pair(world, child, PcgPlaced, pl->variant_set);
            }
        }

        if (tag && !ecs_has_id(world, child, tag)) {
            ecs_add_id(world, child, tag);
        }

        for (k = 0; pl->tags && k < BOX_PCG_PLACE_KINDS; k ++) {
            if (pl->tags[k] && ecs_is_alive(world, pl->tags[k]) &&
                !ecs_has_id(world, child, pl->tags[k]))
            {
                ecs_add_id(world, child, pl->tags[k]);
            }
        }

        double x = pl->p.x - offset[0], z = pl->p.z - offset[2];
        Position p = { c * x - s * z, pl->p.y - offset[1], s * x + c * z };
        Rotation r = pl->r;
        r.y -= yaw;
        box_pcg_pose(world, child, &p, &r, &pl->s);
        if (!prefab) {
            box_pcg_place_value(world, child, pl);
        }

        *ecs_vec_append_t(NULL, out, ecs_entity_t) = child;
    }

    return result;
}
