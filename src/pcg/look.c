/**
 * @file pcg/look.c
 * @brief How the records of the items of an area placed on the GPU exist: drawn from the records
 * without entities (visual), entities near the foci and drawn beyond (hybrid), or entities, and
 * the static meshes that draw them. Picking along a ray finds records whether or not they are
 * entities.
 *
 * Templates do not run on prefabs, so the meshes of a prefab with a template instance are looked
 * for in a copy of it: a disabled instance of the prefab, whose templates run and whose meshes
 * resolve, which nothing else sees.
 */

#include "place_area.h"
#include "../geometry/mesh_cache.h"
#include <box/view.h>
#include <math.h>

/** Entities of a prefab looked at at most */
#define BOX_PCG_LOOK_NODES (256)

/** Meters beyond the entity radius a hybrid or entity record stays an entity */
#define BOX_PCG_ENTITY_MARGIN (4.0)

/** Passes that run the templates of a new copy, for templates that instantiate templates */
#define BOX_PCG_COPY_PASSES (8)

/** What the entities of a prefab hold, while its looks are found */
typedef struct box_pcg_look_walk_t {
    const ecs_world_t *world;  /**< The world */
    const box_mesh_cache_t *cache; /**< The meshes, NULL without */
    ecs_entity_t scopes[9];    /**< Modules whose components draw or place a static mesh */
    int32_t scope_count;       /**< Modules in scopes */
    ecs_vec_t *parts;          /**< box_pcg_part_t, appended */
    box_terrain_watch_t *watch; /**< Watches the entities looked at */
    bool other;                /**< An entity holds a component that needs an entity */
    bool cards;                /**< An entity below the prefab has an Impostor, whose cards
                                *   draw its instances that are entities */
    ecs_entity_t impostor;     /**< The prefab when it has an Impostor, 0 for none */
    bool pending;              /**< A mesh of an entity has not resolved yet */
    bool templated;            /**< An entity is an instance of a template */
    int32_t nodes;             /**< Entities looked at */
    vec3 lo;                   /**< Low corner of the bounds of the parts */
    vec3 hi;                   /**< High corner of the bounds of the parts */
} box_pcg_look_walk_t;

/** Check whether an entity of a prefab or of a copy maps its textures in a frame that an
 * instance drawn from a record does not have: MappingFrame, MappingFit, or MappingObject below a
 * TextureFrame.
 *
 * @param world The world
 * @param e The entity
 * @return Whether its mapping needs an entity
 */
static bool box_pcg_look_framed(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TextureMapping *m = ecs_get(world, e, TextureMapping);
    bool result = m && m->mode == MappingFrame;
    if (m && m->mode == MappingFit) {
        const ShapeSurface *surface = ecs_get(world, e, ShapeSurface);
        result = (surface && surface->surface.p[0][0] != 0.0f) ||
            ecs_has(world, e, WindSway) || ecs_has(world, e, TextureScroll) ||
            ecs_has(world, e, Water) || ecs_has(world, e, Distortion);
    }

    ecs_entity_t cur;
    bool object = m && m->mode == MappingObject;
    for (cur = e; object && cur && !result; cur = ecs_get_parent(world, cur)) {
        result = ecs_id(TextureFrame) && ecs_has_id(world, cur, TextureFrame);
    }

    return result;
}

/** Check whether a component or tag of an entity of a prefab lowers to a static mesh: it belongs
 * to the transform, geometry, mesh graph, material, texture, render or flecs modules, describes
 * the place of the prefab (pcg.Kind, pcg.Instancing), is a template, or is a tag.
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
    if (id == ecs_id(PcgKind) || id == ecs_id(PcgInstancing)) {
        result = true;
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

/** Get a template an entity is an instance of.
 *
 * @param world The world
 * @param e The entity
 * @param index Index of the template among those of the entity
 * @return The template, 0 for none
 */
static ecs_entity_t box_pcg_look_template_at(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t index)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    ecs_entity_t result = 0;
    int32_t i;
    for (i = 0; type && i < type->count && !result; i ++) {
        ecs_id_t id = type->array[i];
        bool is = !ECS_IS_PAIR(id) && ecs_get_typeid(world, id) &&
            ecs_has(world, id, EcsScript);
        result = is && !index ? id : 0;
        index -= is;
    }

    return result;
}

/** Get the first template an entity is an instance of.
 *
 * @param world The world
 * @param e The entity
 * @return The template, 0 for none
 */
static ecs_entity_t box_pcg_look_template(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return box_pcg_look_template_at(world, e, 0);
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
    box_terrain_watch_add(world, w->watch, e);
    if (w->nodes ++ >= BOX_PCG_LOOK_NODES) {
        w->other = true;
        goto done;
    }

    for (i = 0; type && i < type->count && !w->other; i ++) {
        w->other = !box_pcg_look_lowers(w, type->array[i]);
    }

    w->other |= box_pcg_look_framed(world, e);
    w->templated |= box_pcg_look_template(world, e) != 0;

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
    w->pending |= shape && !shape->mesh;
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
        "box.texture", "box.render", "box.atmosphere", "box.spatial", "box.mesh" };
    int32_t i;
    w->scope_count = 0;
    for (i = 0; i < (int32_t)(sizeof(names) / sizeof(names[0])); i ++) {
        ecs_entity_t e = ecs_lookup(w->world, names[i]);
        if (e) {
            w->scopes[w->scope_count ++] = e;
        }
    }
}

/** Add an entity and the entities below it to a list.
 *
 * @param world The world
 * @param e The entity
 * @param out ecs_entity_t, appended
 */
static void box_pcg_copy_collect(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_vec_t *out)
{
    int32_t i;
    *ecs_vec_append_t(NULL, out, ecs_entity_t) = e;
    if (ecs_vec_count(out) < BOX_PCG_LOOK_NODES * 4) {
        ecs_iter_t it = ecs_children(world, e);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                box_pcg_copy_collect(world, it.entities[i], out);
            }
        }
    }
}

/** Disable the entities of a copy, and for a new copy run the templates of its entities, again
 * for the entities those templates make, until no template is left to run.
 *
 * @param world The world
 * @param root The root of the copy
 * @param run Whether the templates run
 */
static void box_pcg_copy_settle(
    ecs_world_t *world,
    ecs_entity_t root,
    bool run)
{
    ecs_vec_t v;
    ecs_map_t ran;
    int32_t i, k, pass;
    ecs_vec_init_t(NULL, &v, ecs_entity_t, 0);
    ecs_map_init(&ran, NULL);
    for (pass = 0; ; pass ++) {
        bool again = false;
        ecs_vec_clear(&v);
        box_pcg_copy_collect(world, root, &v);
        const ecs_entity_t *ents = ecs_vec_first_t(&v, ecs_entity_t);
        for (i = 0; i < ecs_vec_count(&v); i ++) {
            if (!ecs_has_id(world, ents[i], EcsDisabled)) {
                ecs_add_id(world, ents[i], EcsDisabled);
            }
        }

        if (!run || pass == BOX_PCG_COPY_PASSES) {
            break;
        }

        for (i = 0; i < ecs_vec_count(&v); i ++) {
            ecs_entity_t t;
            for (k = 0; (t = box_pcg_look_template_at(world, ents[i], k)) != 0; k ++) {
                ecs_entity_t ids[2] = { ents[i], t };
                uint64_t key = box_hash_bytes(BOX_HASH_SEED, ids, ECS_SIZEOF(ids));
                if (!ecs_map_get(&ran, key)) {
                    ecs_map_ensure(&ran, key);
                    ecs_script_template_update(world, ents[i], t);
                    again = true;
                }
            }
        }

        if (!again) {
            break;
        }
    }

    ecs_map_fini(&ran);
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

/** Hash what a prefab and the entities below it hold, without what the engine writes.
 *
 * @param world The world
 * @param watch Watches the entities hashed
 * @param e The entity
 * @param h The hash so far
 * @param nodes Entities hashed, updated
 * @return The hash
 */
static uint64_t box_pcg_copy_hash(
    const ecs_world_t *world,
    box_terrain_watch_t *watch,
    ecs_entity_t e,
    uint64_t h,
    int32_t *nodes)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i;
    box_terrain_watch_add(world, watch, e);
    h = box_hash_bytes(h, &e, ECS_SIZEOF(ecs_entity_t));
    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        const ecs_type_info_t *ti = ecs_get_type_info(world, id);
        bool engine = id == ecs_id(ShapeMesh) || id == ecs_id(ShapeSurface) ||
            id == ecs_id(WorldTransform) ||
            ecs_has_id(world, ECS_IS_PAIR(id) ? ecs_pair_first(world, id) : id, RuntimeState);
        const void *ptr = ti && ti->size && !engine ? ecs_get_id(world, e, id) : NULL;
        h = box_hash_bytes(h, &id, ECS_SIZEOF(ecs_id_t));
        if (ptr) {
            h = box_hash_bytes(h, ptr, ti->size);
        }
    }

    if ((*nodes) ++ < BOX_PCG_LOOK_NODES) {
        ecs_iter_t it = ecs_children(ECS_CONST_CAST(ecs_world_t*, world), e);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                h = box_pcg_copy_hash(world, watch, it.entities[i], h, nodes);
            }
        }
    }

    return h;
}

/** Get the copy of a prefab in a scene, made when missing or when the prefab changed since it was
 * made, its entities disabled.
 *
 * @param world The world
 * @param pw The relations
 * @param prefab The prefab
 * @param scene The scene, 0 for the default scene
 * @return The root of the copy
 */
static ecs_entity_t box_pcg_copy_get(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t prefab,
    ecs_entity_t scene)
{
    ecs_entity_t ids[2] = { prefab, scene };
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, ids, ECS_SIZEOF(ids));
    int32_t nodes = 0;
    uint64_t hash = box_pcg_copy_hash(world, &pw->looks, prefab, BOX_HASH_SEED, &nodes);
    ecs_map_val_t *copy = ecs_map_ensure(&pw->copies, key);
    ecs_map_val_t *was = ecs_map_ensure(&pw->copy_hashes, key);
    ecs_entity_t result = (ecs_entity_t)*copy;
    if (result && ecs_is_alive(world, result) && *was == hash) {
        box_pcg_copy_settle(world, result, false);
        goto done;
    }

    if (result && ecs_is_alive(world, result)) {
        ecs_delete(world, result);
    }

    ecs_entity_t parent = scene ? scene : ecs_lookup(world, "box.world.pcg");
    result = ecs_new_w_id(world, EcsDisabled);
    if (parent) {
        ecs_add_pair(world, result, EcsChildOf, parent);
    }

    ecs_add_pair(world, result, EcsIsA, prefab);
    box_pcg_copy_settle(world, result, true);
    *copy = (ecs_map_val_t)result;
    *was = hash;
done:
    return result;
}

/** Look at a prefab, or at its copy when it has a template instance, from a cleared walk.
 *
 * @param w The walk
 * @param pw The relations
 * @param prefab The prefab
 * @param scene The scene of the area
 * @param first First part of the look
 */
static void box_pcg_look_prefab(
    box_pcg_look_walk_t *w,
    box_pcg_world_t *pw,
    ecs_entity_t prefab,
    ecs_entity_t scene,
    int32_t first)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, w->world);
    WorldTransform identity = { .basis = GLM_MAT3_IDENTITY_INIT };
    ecs_entity_t root = prefab;
    int32_t pass;
    for (pass = 0; pass < 2; pass ++) {
        w->other = false;
        w->cards = false;
        w->impostor = 0;
        w->pending = false;
        w->templated = false;
        w->nodes = 0;
        glm_vec3_fill(w->lo, 1e30f);
        glm_vec3_fill(w->hi, -1e30f);
        ecs_vec_set_count_t(NULL, w->parts, box_pcg_part_t, first);
        box_pcg_look_node(w, root, &identity, true);
        if (pass || !w->templated) {
            break;
        }

        root = box_pcg_copy_get(world, pw, prefab, scene);
    }

    w->impostor = w->impostor == root ? prefab : w->impostor;
}

bool box_pcg_looks_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t area,
    box_pcg_gpu_area_t *p)
{
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    int32_t i, n = ecs_vec_count(&p->program.items);
    bool result = false;
    if (p->looked && p->looked_items == p->items && p->looked == pw->looks_epoch) {
        goto done;
    }

    p->looked = pw->looks_epoch;
    p->looked_items = p->items;
    p->walks ++;
    p->look_reach = 0;
    box_pcg_look_walk_t w = { .world = world, .cache = box_mesh_cache_of(world),
        .parts = &p->parts, .watch = &pw->looks };
    ecs_entity_t scene = box_view_scene_of(world, area);
    box_pcg_look_scopes(&w);
    ecs_vec_clear(&p->parts);
    ecs_vec_set_count_t(NULL, &p->looks, box_pcg_look_t, n);
    box_pcg_look_t *looks = ecs_vec_first_t(&p->looks, box_pcg_look_t);
    for (i = 0; i < n; i ++) {
        box_pcg_look_t *l = &looks[i];
        ecs_os_memset_t(l, 0, box_pcg_look_t);
        l->mode = BOX_PCG_ENTITY;
        l->part = ecs_vec_count(&p->parts);
        if (!items[i].prefab || !ecs_is_alive(world, items[i].prefab)) {
            continue;
        }

        box_pcg_look_prefab(&w, pw, items[i].prefab, scene, l->part);
        l->parts = ecs_vec_count(&p->parts) - l->part;
        l->impostor = w.impostor;
        l->mode = w.cards || (!l->parts && !w.pending) ? BOX_PCG_ENTITY :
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
            p->look_reach = fmaxf(p->look_reach, glm_vec3_norm(l->center) + l->radius);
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
    if (!l || ecs_map_get(&a->promoted, id)) {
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
    if (l->mode == BOX_PCG_HYBRID || l->mode == BOX_PCG_ENTITY) {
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
        if (!p || (!p->active && !p->from_chunks) || !ecs_vec_count(&p->parts)) {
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
                .parts = ecs_vec_first_t(&p->parts, box_pcg_part_t),
                .fixed = ecs_vec_first_t(&p->fixed, box_pcg_fixed_t),
                .fixed_ids = &p->fixed_ids };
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
    return box_pcg_pick_instance_except(world, origin, dir, max_distance, 0, area, id, distance);
}

bool box_pcg_pick_instance_except(
    const ecs_world_t *world,
    const double origin[3],
    const float dir[3],
    double max_distance,
    ecs_entity_t ignore,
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
        if (ignore) {
            ecs_entity_t e = areas[i]->entity;
            while (e && e != ignore) {
                e = ecs_get_parent(world, e);
            }

            if (e) {
                continue;
            }
        }

        const box_pcg_gpu_area_t *p = areas[i]->place;
        if (!p || (!p->active && !p->from_chunks)) {
            continue;
        }

        const box_pcg_look_t *looks = ecs_vec_first_t(&p->looks, box_pcg_look_t);
        int32_t look_count = ecs_vec_count(&p->looks);
        ecs_map_iter_t it = ecs_map_iter(&p->tiles);
        while (ecs_map_next(&it)) {
            const box_pcg_tile_t *t = ecs_map_ptr(&it);
            const uint32_t *w = ecs_vec_first_t(&t->records, uint32_t);
            int32_t n = ecs_vec_count(&t->records) / BOX_PCG_RECORD_WORDS;
            if (!t->wanted || !n) {
                continue;
            }

            dvec3 center;
            for (k = 0; k < 3; k ++) {
                center[k] = p->frame[k] + t->record_center[k];
            }

            double reach = t->record_radius + (double)t->max_scale * p->look_reach;
            if (box_pcg_ray_sphere(origin, dir, center, reach * (1 + 16 * FLT_EPSILON)) < 0) {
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
