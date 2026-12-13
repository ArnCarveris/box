/**
 * @file pcg/place_import.c
 * @brief What the job of a tile of an area that places on the GPU imports: the records of the
 * coarser tiles of the area, the objects placed by hand, its fixed points and the records and
 * fixed points of the other areas on the same ground whose kinds its relations read.
 */

#include "place_area.h"
#include <math.h>

/** Add an import of a job.
 *
 * @param out The words, NULL to only hash
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param kinds Kinds of the object
 * @param level Stratum of the object plus one, 0 for an object placed by hand
 * @param job The job
 * @param h The hash, updated
 */
static void box_pcg_import_add(
    ecs_vec_t *out,
    float x,
    float z,
    uint64_t kinds,
    uint32_t level,
    uint32_t job,
    uint64_t *h)
{
    uint32_t w[BOX_PCG_ENTRY_WORDS] = {0};
    ecs_os_memcpy(&w[BOX_PCG_E_X], &x, ECS_SIZEOF(float));
    ecs_os_memcpy(&w[BOX_PCG_E_Z], &z, ECS_SIZEOF(float));
    w[BOX_PCG_E_KINDS] = (uint32_t)kinds;
    w[BOX_PCG_E_KINDS + 1] = (uint32_t)(kinds >> 32);
    w[BOX_PCG_E_LEVEL] = level;
    *h = box_hash_bytes(*h, w, ECS_SIZEOF(uint32_t) * BOX_PCG_ENTRY_WORDS);
    w[BOX_PCG_E_NEXT] = job;
    if (out) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, out, uint32_t, BOX_PCG_ENTRY_WORDS), w, uint32_t,
            BOX_PCG_ENTRY_WORDS);
    }
}

bool box_pcg_imports(
    const box_pcg_world_t *pw,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *out,
    uint64_t *h)
{
    const box_pcg_gpu_t *g = &p->program;
    const box_pcg_item_t *items = ecs_vec_first_t(&g->items, box_pcg_item_t);
    uint64_t reads = g->reads[t->c];
    double m = box_pcg_class_margin(p, t->c);
    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    int32_t c, x, z, i;
    bool result = true;
    for (c = t->c + 1; reads && c < BOX_PCG_CLASSES && result; c ++) {
        double size = box_pcg_class_size(p, c);
        if (!(g->classes & (1u << c))) {
            continue;
        }

        for (z = (int32_t)floor(r[1] / size); result && z <= (int32_t)floor(r[3] / size); z ++) {
            for (x = (int32_t)floor(r[0] / size); result && x <= (int32_t)floor(r[2] / size);
                x ++)
            {
                const box_pcg_tile_t *o = ecs_map_get_deref(&p->tiles, box_pcg_tile_t,
                    box_pcg_tile_key(c, x, z));
                double e = g->reach[c];
                if (!o && ((x + 1) * size < p->bounds[0] - e || x * size > p->bounds[2] + e ||
                    (z + 1) * size < p->bounds[1] - e || z * size > p->bounds[3] + e))
                {
                    continue;
                }

                result = o && o->inputs;
                const uint32_t *w = result ? ecs_vec_first_t(&o->records, uint32_t) : NULL;
                int32_t n = result ? ecs_vec_count(&o->records) / BOX_PCG_RECORD_WORDS : 0;
                *h = result ? box_pcg_hash(*h, o->key, o->generation) : *h;
                for (i = 0; i < n; i ++) {
                    const uint32_t *rec = &w[i * BOX_PCG_RECORD_WORDS];
                    const box_pcg_item_t *item = &items[rec[BOX_PCG_REC_ITEM]];
                    float px, pz;
                    ecs_os_memcpy(&px, &rec[BOX_PCG_REC_X], ECS_SIZEOF(float));
                    ecs_os_memcpy(&pz, &rec[BOX_PCG_REC_Z], ECS_SIZEOF(float));
                    if (item->node < 0 || !(item->kinds & reads) || px < r[0] || px > r[2] ||
                        pz < r[1] || pz > r[3] || !out)
                    {
                        continue;
                    }

                    uint32_t level = box_pcg_gpu_node(g, item->node)[BOX_PCG_N_STRATUM] + 1;
                    uint64_t ignore = 0;
                    box_pcg_import_add(out, px, pz, item->kinds, level, job, &ignore);
                }
            }
        }
    }

    if (reads && result && ecs_map_count(&pw->hand)) {
        double wr[4] = { r[0] + p->frame[0] - 1.0, r[1] + p->frame[2] - 1.0,
            r[2] + p->frame[0] + 1.0, r[3] + p->frame[2] + 1.0 };
        ecs_vec_t found;
        ecs_vec_init_t(NULL, &found, const box_pcg_hand_t*, 0);
        box_pcg_hand_find(pw, reads, wr, &found);
        const box_pcg_hand_t **o = ecs_vec_first_t(&found, const box_pcg_hand_t*);
        for (i = 0; i < ecs_vec_count(&found); i ++) {
            double x0 = o[i]->x - p->frame[0], z0 = o[i]->z - p->frame[2];
            if (x0 >= r[0] && x0 <= r[2] && z0 >= r[1] && z0 <= r[3]) {
                box_pcg_import_add(out, (float)x0, (float)z0, o[i]->kinds & reads, 0, job, h);
            }
        }

        ecs_vec_fini_t(NULL, &found, const box_pcg_hand_t*);
    }

    return result;
}

/** Check whether a fixed point of an area concerns the job of a tile: its tile records it, or
 * the job imports it for its relations.
 *
 * @param p The placement
 * @param t The tile
 * @param f The fixed point
 * @param r The rectangle the job imports within, in the frame of the terrain
 * @param record Receives whether the tile records it
 * @return Whether it concerns the job
 */
static bool box_pcg_fixed_of(
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    const box_pcg_fixed_t *f,
    const double r[4],
    bool *record)
{
    double x = f->p.x - p->frame[0], z = f->p.z - p->frame[2];
    bool imported = !f->cond && (f->kinds & p->program.reads[t->c]) && x >= r[0] &&
        x <= r[2] && z >= r[1] && z <= r[3];
    *record = t->c == p->fixed_class && x >= t->rect[0] && x < t->rect[2] &&
        z >= t->rect[1] && z < t->rect[3];

    return imported || *record;
}

uint32_t box_pcg_anchor_slot(
    ecs_vec_t *anchors,
    ecs_entity_t e)
{
    const ecs_entity_t *list = ecs_vec_first_t(anchors, ecs_entity_t);
    int32_t i, n = ecs_vec_count(anchors);
    for (i = 0; e && i < n && list[i] != e; i ++) { }
    if (e && i == n) {
        *ecs_vec_append_t(NULL, anchors, ecs_entity_t) = e;
    }

    return e ? (uint32_t)i + 1u : 0u;
}

bool box_pcg_fixed_add(
    const ecs_world_t *world,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *fixed,
    ecs_vec_t *imports,
    ecs_vec_t *anchors,
    uint64_t *h)
{
    const box_pcg_fixed_t *list = ecs_vec_first_t(&p->fixed, box_pcg_fixed_t);
    const int32_t *items = ecs_vec_first_t(&p->fixed_items, int32_t);
    double m = box_pcg_class_margin(p, t->c);
    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    int32_t i;
    bool result = true, record;
    for (i = 0; i < ecs_vec_count(&p->fixed); i ++) {
        const box_pcg_fixed_t *f = &list[i];
        if (!box_pcg_fixed_of(p, t, f, r, &record)) {
            continue;
        }

        const TextureStatus *st = f->anchor ? ecs_get(world, f->anchor, TextureStatus) : NULL;
        if (f->anchor && (!st || st->state != LoadReady || !st->revision)) {
            result = false;
            break;
        }

        *h = box_pcg_hash(*h, f->id, st ? (uint64_t)(uint32_t)st->revision : 0);
        *h = box_hash_bytes(*h, &f->p, ECS_SIZEOF(Position) + ECS_SIZEOF(Rotation) +
            ECS_SIZEOF(Scale) + ECS_SIZEOF(float));
        *h = box_hash_bytes(*h, &f->ground, ECS_SIZEOF(uint32_t) + 2 * ECS_SIZEOF(float));
        *h = box_hash_bytes(*h, &f->cond, ECS_SIZEOF(int32_t) + ECS_SIZEOF(float));
        if (!anchors) {
            continue;
        }

        uint32_t slot = box_pcg_anchor_slot(anchors, f->anchor);
        float x = (float)(f->p.x - p->frame[0]), z = (float)(f->p.z - p->frame[2]);
        if (record) {
            uint32_t *w = ecs_vec_grow_t(NULL, fixed, uint32_t, BOX_PCG_FIXED_WORDS);
            float v[7] = { x, z, (float)f->p.y, f->r.x, f->r.y, f->r.z, f->s.y };
            box_pcg_id_t id = { (uint32_t)f->id, (uint32_t)(f->id >> 32) };
            ecs_os_memcpy_n(w, v, float, 7);
            w[BOX_PCG_F_ITEM] = (uint32_t)items[i];
            w[BOX_PCG_F_ID] = id.lo;
            w[BOX_PCG_F_ID + 1] = id.hi;
            w[BOX_PCG_F_ANCHOR] = slot;
            w[BOX_PCG_F_JOB] = job;
            ecs_os_memcpy(&w[BOX_PCG_F_ALIGN], &f->align, ECS_SIZEOF(float));
            w[BOX_PCG_F_GROUND] = f->ground;
            ecs_os_memcpy(&w[BOX_PCG_F_HALF], &f->half, ECS_SIZEOF(float));
            ecs_os_memcpy(&w[BOX_PCG_F_HEADING], &f->heading, ECS_SIZEOF(float));
            w[BOX_PCG_F_COND] = (uint32_t)f->cond;
            ecs_os_memcpy(&w[BOX_PCG_F_RANDOM], &f->random, ECS_SIZEOF(float));
        }

        if (!f->cond && (f->kinds & p->program.reads[t->c]) && x >= r[0] && x <= r[2] &&
            z >= r[1] && z <= r[3])
        {
            uint64_t ignore = 0;
            box_pcg_import_add(imports, x, z, f->kinds & p->program.reads[t->c], 0, job,
                &ignore);
            uint32_t *e = ecs_vec_get_t(imports, uint32_t,
                ecs_vec_count(imports) - BOX_PCG_ENTRY_WORDS);
            e[BOX_PCG_E_ORIGIN] = slot;
        }
    }

    return result;
}

/** Get the kinds an area reads of another area that places on the GPU on the same ground, which
 * it imports from the records and fixed points of the other area: those the area does not place
 * itself, whose relations see its own instances only.
 *
 * @param p The placement of the area
 * @param o The placement of the other area
 * @param c Class of the tile of the area that reads
 * @return The kinds it reads of the other area
 */
static uint64_t box_pcg_cross_kinds(
    const box_pcg_gpu_area_t *p,
    const box_pcg_gpu_area_t *o,
    int32_t c)
{
    uint64_t result = 0;
    if (o && o != p && o->active && o->program.valid && o->terrain == p->terrain) {
        result = o->kinds & p->program.reads[c] & ~p->kinds;
    }

    return result;
}

/** Check whether an area reads kinds of another area while that area reads kinds of it, which
 * neither imports from the other.
 *
 * @param p The placement of the area
 * @param o The placement of the other area
 * @return Whether they do
 */
static bool box_pcg_cross_mutual(
    const box_pcg_gpu_area_t *p,
    const box_pcg_gpu_area_t *o)
{
    uint64_t reads = 0;
    int32_t c;
    for (c = 0; c < BOX_PCG_CLASSES; c ++) {
        reads |= box_pcg_cross_kinds(o, p, c);
    }

    return reads != 0;
}

void box_pcg_cross_check(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a,
    box_pcg_gpu_area_t *p)
{
    box_pcg_area_t *const *areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, c;
    for (i = 0; i < ecs_vec_count(&pw->areas) && !p->mutual; i ++) {
        const box_pcg_gpu_area_t *o = areas[i]->place;
        uint64_t reads = 0;
        for (c = 0; c < BOX_PCG_CLASSES; c ++) {
            reads |= box_pcg_cross_kinds(p, o, c);
        }

        if (reads && box_pcg_cross_mutual(p, o)) {
            char *path = ecs_get_path(world, a->entity);
            char *other = ecs_get_path(world, areas[i]->entity);
            ecs_err("pcg: %s: its relations read kinds %s places while %s reads kinds it "
                "places, which areas cannot do to each other", path, other, other);
            ecs_os_free(other);
            ecs_os_free(path);
            p->mutual = true;
        }
    }
}

bool box_pcg_cross_imports(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_gpu_area_t *p,
    const box_pcg_tile_t *t,
    uint32_t job,
    ecs_vec_t *out,
    ecs_vec_t *anchors,
    uint64_t *h)
{
    box_pcg_area_t *const *areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    double m = box_pcg_class_margin(p, t->c);
    double r[4] = { t->rect[0] - m, t->rect[1] - m, t->rect[2] + m, t->rect[3] + m };
    int32_t a, c, x, z, i;
    bool result = true;
    for (a = 0; a < ecs_vec_count(&pw->areas) && result; a ++) {
        const box_pcg_gpu_area_t *o = areas[a]->place;
        uint64_t reads = box_pcg_cross_kinds(p, o, t->c);
        if (!reads || box_pcg_cross_mutual(p, o)) {
            continue;
        }

        const box_pcg_item_t *items = ecs_vec_first_t(&o->program.items, box_pcg_item_t);
        for (c = 0; c < BOX_PCG_CLASSES && result; c ++) {
            double size = box_pcg_class_size(o, c);
            if (!(o->program.classes & (1u << c))) {
                continue;
            }

            for (z = (int32_t)floor(r[1] / size); result && z <= (int32_t)floor(r[3] / size);
                z ++)
            {
                for (x = (int32_t)floor(r[0] / size); result && x <= (int32_t)floor(r[2] / size);
                    x ++)
                {
                    const box_pcg_tile_t *ot = ecs_map_get_deref(&o->tiles, box_pcg_tile_t,
                        box_pcg_tile_key(c, x, z));
                    if (!ot || (!ot->inputs && !ot->wanted)) {
                        continue;
                    }

                    result = ot->inputs != 0;
                    const uint32_t *w = ecs_vec_first_t(&ot->records, uint32_t);
                    int32_t n = result ? ecs_vec_count(&ot->records) / BOX_PCG_RECORD_WORDS : 0;
                    *h = result ? box_pcg_hash(*h, ot->key ^ (uint64_t)a, ot->generation) : *h;
                    for (i = 0; i < n && out; i ++) {
                        const uint32_t *rec = &w[i * BOX_PCG_RECORD_WORDS];
                        uint64_t kinds = items[rec[BOX_PCG_REC_ITEM]].kinds & reads;
                        float px, pz;
                        ecs_os_memcpy(&px, &rec[BOX_PCG_REC_X], ECS_SIZEOF(float));
                        ecs_os_memcpy(&pz, &rec[BOX_PCG_REC_Z], ECS_SIZEOF(float));
                        if (kinds && px >= r[0] && px <= r[2] && pz >= r[1] && pz <= r[3]) {
                            uint64_t ignore = 0;
                            box_pcg_import_add(out, px, pz, kinds, 0, job, &ignore);
                        }
                    }
                }
            }
        }

        const box_pcg_fixed_t *list = ecs_vec_first_t(&o->fixed, box_pcg_fixed_t);
        for (i = 0; i < ecs_vec_count(&o->fixed) && result; i ++) {
            const box_pcg_fixed_t *f = &list[i];
            float x0 = (float)(f->p.x - p->frame[0]), z0 = (float)(f->p.z - p->frame[2]);
            if (f->cond || !(f->kinds & reads) || x0 < r[0] || x0 > r[2] || z0 < r[1] ||
                z0 > r[3])
            {
                continue;
            }

            const TextureStatus *st = f->anchor ? ecs_get(world, f->anchor, TextureStatus) : NULL;
            if (f->anchor && (!st || st->state != LoadReady || !st->revision)) {
                result = false;
                break;
            }

            *h = box_pcg_hash(*h, f->id, st ? (uint64_t)(uint32_t)st->revision : 0);
            if (out) {
                uint64_t ignore = 0;
                box_pcg_import_add(out, x0, z0, f->kinds & reads, 0, job, &ignore);
                uint32_t *e = ecs_vec_get_t(out, uint32_t,
                    ecs_vec_count(out) - BOX_PCG_ENTRY_WORDS);
                e[BOX_PCG_E_ORIGIN] = box_pcg_anchor_slot(anchors, f->anchor);
            }
        }
    }

    return result;
}

