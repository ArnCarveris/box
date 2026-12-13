/**
 * @file pcg/look.c
 * @brief How the records of the items of an area placed on the GPU exist: drawn from the records
 * without entities (visual), entities near the foci and drawn beyond (hybrid), or entities, and
 * the static meshes that draw them. Picking along a ray finds records whether or not they are
 * entities.
 */

#include "place_area.h"
#include "../geometry/mesh_cache.h"
#include <math.h>

/** Frames after which the looks of an area are found again */
#define BOX_PCG_LOOK_FRAMES (30)

/** Entities of a prefab looked at at most */
#define BOX_PCG_LOOK_NODES (256)

/** Meters beyond the entity radius a hybrid record stays an entity */
#define BOX_PCG_ENTITY_MARGIN (4.0)

/** What the entities of a prefab hold, while its looks are found */
typedef struct box_pcg_look_walk_t {
    const ecs_world_t *world;  /**< The world */
    const box_mesh_cache_t *cache; /**< The meshes, NULL without */
    ecs_entity_t scopes[8];    /**< Modules whose components draw or place a static mesh */
    int32_t scope_count;       /**< Modules in scopes */
    ecs_vec_t *parts;          /**< box_pcg_part_t, appended */
    bool other;                /**< An entity holds a component that needs an entity */
    bool cards;                /**< An entity below the prefab has an Impostor, whose cards
                                *   draw its instances that are entities */
    ecs_entity_t impostor;     /**< The prefab when it has an Impostor, 0 for none */
    int32_t nodes;             /**< Entities looked at */
    vec3 lo;                   /**< Low corner of the bounds of the parts */
    vec3 hi;                   /**< High corner of the bounds of the parts */
} box_pcg_look_walk_t;

/** Check whether a component or tag of an entity of a prefab lowers to a static mesh: it belongs
 * to the transform, geometry, material, texture, render or flecs modules, is a template, or is a
 * tag.
 *
 * @param w The walk
 * @param id The id
 * @return Whether it needs no entity
 */
static bool box_pcg_look_lowers(
    const box_pcg_look_walk_t *w,
    ecs_id_t id)
{
    const ecs_world_t *world = w->world;
    ecs_entity_t e = ECS_IS_PAIR(id) ? ecs_pair_first(world, id) : id;
    bool result = false;
    int32_t i;
    if (ecs_id(TextureMapping) && id == ecs_id(TextureMapping)) {
        goto done;
    }

    if (!ECS_IS_PAIR(id) && !ecs_get_typeid(world, id)) {
        result = true;
        goto done;
    }

    if (ecs_id(EcsScript) && ecs_has(world, e, EcsScript)) {
        result = true;
        goto done;
    }

    for (ecs_entity_t cur = e; cur && !result; cur = ecs_get_parent(world, cur)) {
        for (i = 0; i < w->scope_count && !result; i ++) {
            result = cur == w->scopes[i];
        }
    }

done:
    return result;
}

/** Look at an entity of a prefab and its children: its mesh becomes a part, and whatever else it
 * holds that needs an entity marks the prefab.
 *
 * @param w The walk
 * @param e The entity
 * @param parent Transform of its parent relative to the prefab
 * @param root Whether it is the prefab, whose own transform the instance replaces
 */
static void box_pcg_look_node(
    box_pcg_look_walk_t *w,
    ecs_entity_t e,
    const WorldTransform *parent,
    bool root)
{
    const ecs_world_t *world = w->world;
    const ecs_type_t *type = ecs_get_type(world, e);
    WorldTransform local, here;
    int32_t i;
    if (w->nodes ++ >= BOX_PCG_LOOK_NODES) {
        w->other = true;
        goto done;
    }

    for (i = 0; type && i < type->count && !w->other; i ++) {
        w->other = !box_pcg_look_lowers(w, type->array[i]);
    }

    if (ecs_id(Impostor) && ecs_has(world, e, Impostor)) {
        w->cards |= !root;
        w->impostor = root ? e : w->impostor;
    }

    if (root) {
        here = *parent;
    } else {
        const Position *p = ecs_get(world, e, Position);
        box_transform_local(p ? p : &(Position){0, 0, 0}, ecs_get(world, e, Rotation),
            ecs_get(world, e, Scale), &local);
        box_transform_mul(parent, &local, &here);
    }

    const ShapeMesh *shape = ecs_id(ShapeMesh) ? ecs_get(world, e, ShapeMesh) : NULL;
    if (shape && shape->mesh) {
        box_pcg_part_t *part = ecs_vec_append_t(NULL, w->parts, box_pcg_part_t);
        ecs_os_memset_t(part, 0, box_pcg_part_t);
        part->entity = e;
        part->local = here;
        part->mesh = shape->mesh;
        const box_mesh_t *mesh = w->cache ? box_mesh_cache_get(w->cache, shape->mesh) : NULL;
        if (mesh) {
            vec3 lo, hi, mn, mx;
            int32_t k;
            for (k = 0; k < 3; k ++) {
                mn[k] = mesh->min[k] * shape->scale[k];
                mx[k] = mesh->max[k] * shape->scale[k];
            }

            box_transform_bounds(&here, mn, mx, lo, hi);
            glm_vec3_minv(w->lo, lo, w->lo);
            glm_vec3_maxv(w->hi, hi, w->hi);
        }
    }

    ecs_iter_t it = ecs_children(ECS_CONST_CAST(ecs_world_t*, world), e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            box_pcg_look_node(w, it.entities[i], &here, false);
        }
    }

done:
    return;
}

/** Find the modules whose components lower to a static mesh.
 *
 * @param w The walk
 */
static void box_pcg_look_scopes(
    box_pcg_look_walk_t *w)
{
    const char *names[] = { "flecs", "box.transform", "box.geometry", "box.material",
        "box.texture", "box.render", "box.atmosphere", "box.spatial" };
    int32_t i;
    w->scope_count = 0;
    for (i = 0; i < (int32_t)(sizeof(names) / sizeof(names[0])); i ++) {
        ecs_entity_t e = ecs_lookup(w->world, names[i]);
        if (e) {
            w->scopes[w->scope_count ++] = e;
        }
    }
}

bool box_pcg_looks_update(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    box_pcg_gpu_area_t *p)
{
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    int32_t i, n = ecs_vec_count(&p->program.items);
    bool result = false;
    if (p->looked && p->looked_items == p->items &&
        pw->frame < p->looked + BOX_PCG_LOOK_FRAMES)
    {
        goto done;
    }

    p->looked = pw->frame ? pw->frame : 1;
    p->looked_items = p->items;
    box_pcg_look_walk_t w = { .world = world, .cache = box_mesh_cache_of(world),
        .parts = &p->parts };
    box_pcg_look_scopes(&w);
    ecs_vec_clear(&p->parts);
    ecs_vec_set_count_t(NULL, &p->looks, box_pcg_look_t, n);
    box_pcg_look_t *looks = ecs_vec_first_t(&p->looks, box_pcg_look_t);
    for (i = 0; i < n; i ++) {
        box_pcg_look_t *l = &looks[i];
        WorldTransform identity = { .basis = GLM_MAT3_IDENTITY_INIT };
        ecs_os_memset_t(l, 0, box_pcg_look_t);
        l->mode = BOX_PCG_ENTITY;
        l->part = ecs_vec_count(&p->parts);
        if (!items[i].prefab || !ecs_is_alive(world, items[i].prefab)) {
            continue;
        }

        w.other = false;
        w.cards = false;
        w.impostor = 0;
        w.nodes = 0;
        glm_vec3_fill(w.lo, 1e30f);
        glm_vec3_fill(w.hi, -1e30f);
        box_pcg_look_node(&w, items[i].prefab, &identity, true);
        l->parts = ecs_vec_count(&p->parts) - l->part;
        l->impostor = w.impostor;
        l->mode = !l->parts || w.cards ? BOX_PCG_ENTITY :
            w.other ? BOX_PCG_HYBRID : BOX_PCG_VISUAL;
        const PcgInstancing *inst = ecs_get(world, items[i].prefab, PcgInstancing);
        if (inst && inst->mode != InstanceAuto) {
            l->mode = inst->mode == InstanceVisual ? BOX_PCG_VISUAL :
                inst->mode == InstanceHybrid ? BOX_PCG_HYBRID : BOX_PCG_ENTITY;
        }

        if (l->mode == BOX_PCG_ENTITY) {
            ecs_vec_set_count_t(NULL, &p->parts, box_pcg_part_t, l->part);
            l->parts = 0;
            l->impostor = 0;
        }

        if (w.lo[0] <= w.hi[0]) {
            vec3 half;
            glm_vec3_add(w.lo, w.hi, l->center);
            glm_vec3_scale(l->center, 0.5f, l->center);
            glm_vec3_sub(w.hi, l->center, half);
            l->radius = glm_vec3_norm(half);
        }
    }

    uint64_t h = box_hash_bytes(p->items, ecs_vec_first(&p->looks),
        ECS_SIZEOF(box_pcg_look_t) * n);
    if (ecs_vec_count(&p->parts)) {
        h = box_hash_bytes(h, ecs_vec_first(&p->parts),
            ECS_SIZEOF(box_pcg_part_t) * ecs_vec_count(&p->parts));
    }

    result = h != p->looks_hash;
    p->looks_hash = h;
done:
    return result;
}

bool box_pcg_record_entity(
    const ecs_world_t *world,
    const box_pcg_area_t *a,
    const box_pcg_gpu_area_t *p,
    const uint32_t *r,
    bool was)
{
    int32_t item = (int32_t)r[BOX_PCG_REC_ITEM], i;
    const box_pcg_look_t *l = item >= 0 && item < ecs_vec_count(&p->looks)
        ? ecs_vec_get_t(&p->looks, box_pcg_look_t, item) : NULL;
    uint64_t id = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID], r[BOX_PCG_REC_ID + 1] });
    bool result = true;
    char name[32];
    if (!l || l->mode == BOX_PCG_ENTITY || ecs_map_get(&p->promoted, id)) {
        goto done;
    }

    if (a->declared) {
        box_pcg_slot_name(id, name);
        ecs_entity_t child = ecs_lookup_child(world, a->entity, name);
        if (child && box_pcg_declared(world, child)) {
            goto done;
        }
    }

    result = false;
    if (l->mode == BOX_PCG_HYBRID) {
        float f[3];
        double reach = p->entity_radius + (was ? BOX_PCG_ENTITY_MARGIN : 0.0);
        ecs_os_memcpy_n(f, r, float, 3);
        for (i = 0; i < p->focus_count && !result; i ++) {
            double dx = (double)f[0] - p->foci[2 * i], dz = (double)f[2] - p->foci[2 * i + 1];
            result = dx * dx + dz * dz < reach * reach;
        }
    }

done:
    return result;
}

void box_pcg_looks_fini(
    box_pcg_gpu_area_t *p)
{
    ecs_vec_fini_t(NULL, &p->looks, box_pcg_look_t);
    ecs_vec_fini_t(NULL, &p->parts, box_pcg_part_t);
    ecs_map_fini(&p->promoted);
}

void box_pcg_visuals(
    const ecs_world_t *world,
    ecs_vec_t *out)
{
    const box_pcg_world_t *pw = box_pcg_world_get(world);
    box_pcg_area_t *const *areas = pw ? ecs_vec_first_t(&pw->areas, box_pcg_area_t*) : NULL;
    int32_t i, count = pw ? ecs_vec_count(&pw->areas) : 0;
    ecs_vec_clear(out);
    for (i = 0; i < count; i ++) {
        const box_pcg_gpu_area_t *p = areas[i]->place;
        if (!p || !p->active || !ecs_vec_count(&p->parts)) {
            continue;
        }

        ecs_map_iter_t it = ecs_map_iter(&p->tiles);
        while (ecs_map_next(&it)) {
            const box_pcg_tile_t *t = ecs_map_ptr(&it);
            if (!t->wanted || !t->visible) {
                continue;
            }

            *ecs_vec_append_t(NULL, out, box_pcg_visual_t) = (box_pcg_visual_t){
                .area = areas[i]->entity, .tile = t->key, .generation = t->generation,
                .shown_revision = t->shown_revision, .looks = p->looks_hash,
                .records = ecs_vec_first_t(&t->records, uint32_t),
                .shown = ecs_vec_first_t(&t->shown, uint8_t),
                .count = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS,
                .frame = p->frame, .items = ecs_vec_first_t(&p->looks, box_pcg_look_t),
                .item_count = ecs_vec_count(&p->looks),
                .parts = ecs_vec_first_t(&p->parts, box_pcg_part_t) };
        }
    }
}

/** Get the distance along a ray to a sphere.
 *
 * @param o Origin of the ray
 * @param d Direction of the ray, normalized
 * @param c Center of the sphere
 * @param r Radius of the sphere
 * @return The distance, negative for a miss
 */
static double box_pcg_ray_sphere(
    const double o[3],
    const float d[3],
    const double c[3],
    double r)
{
    double oc[3] = { o[0] - c[0], o[1] - c[1], o[2] - c[2] };
    double b = oc[0] * d[0] + oc[1] * d[1] + oc[2] * d[2];
    double q = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - r * r;
    double disc = b * b - q, result = -1.0;
    if (disc >= 0.0) {
        double s = sqrt(disc);
        result = -b - s >= 0.0 ? -b - s : -b + s;
    }

    return result;
}

bool box_pcg_pick_instance(
    const ecs_world_t *world,
    const double origin[3],
    const float dir[3],
    double max_distance,
    ecs_entity_t *area,
    uint64_t *id,
    double *distance)
{
    const box_pcg_world_t *pw = box_pcg_world_get(world);
    box_pcg_area_t *const *areas = pw ? ecs_vec_first_t(&pw->areas, box_pcg_area_t*) : NULL;
    int32_t i, k, count = pw ? ecs_vec_count(&pw->areas) : 0;
    double best = max_distance;
    *area = 0;
    *id = 0;
    for (i = 0; i < count; i ++) {
        const box_pcg_gpu_area_t *p = areas[i]->place;
        const box_pcg_look_t *looks = p ? ecs_vec_first_t(&p->looks, box_pcg_look_t) : NULL;
        int32_t look_count = p ? ecs_vec_count(&p->looks) : 0;
        ecs_map_iter_t it = p && p->active ? ecs_map_iter(&p->tiles) : (ecs_map_iter_t){0};
        while (p && p->active && ecs_map_next(&it)) {
            const box_pcg_tile_t *t = ecs_map_ptr(&it);
            const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
            int32_t n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
            if (!t->wanted || !n) {
                continue;
            }

            for (k = 0; k < n; k ++) {
                const uint32_t *r = &w[k * BOX_PCG_RECORD_WORDS];
                int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
                const box_pcg_look_t *l = item >= 0 && item < look_count ? &looks[item] : NULL;
                float f[7];
                if (!l || l->radius <= 0.0f) {
                    continue;
                }

                ecs_os_memcpy_n(f, r, float, 7);
                WorldTransform rt;
                box_transform_local(&(Position){0, 0, 0}, &(Rotation){ f[3], f[4], f[5] },
                    &(Scale){ f[6], f[6], f[6] }, &rt);
                rt.position[0] = p->frame[0] + (double)f[0];
                rt.position[1] = p->frame[1] + (double)f[1];
                rt.position[2] = p->frame[2] + (double)f[2];
                dvec3 c;
                box_transform_point(&rt, l->center, c);
                double d = box_pcg_ray_sphere(origin, dir, c, (double)(l->radius * f[6]));
                if (d >= 0.0 && d < best) {
                    best = d;
                    *area = areas[i]->entity;
                    *id = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID],
                        r[BOX_PCG_REC_ID + 1] });
                }
            }
        }
    }

    if (distance) {
        *distance = best;
    }

    return *area != 0;
}
