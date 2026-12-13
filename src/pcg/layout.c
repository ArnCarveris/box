/**
 * @file pcg/layout.c
 * @brief The layout stage of a pcg.Area: its layout productions evaluated once over the whole
 * region on the authored heights, the terrain modifiers and areas they emit made as named
 * children of the area, and the wait of the chunks until those shaped the ground.
 */

#include "pcg.h"
#include "../terrain/modifier.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/** Meters the authored heights reach beyond the region */
#define BOX_PCG_AUTHORED_MARGIN (2.0)

/** Least meters between the texels of the authored heights */
#define BOX_PCG_AUTHORED_SPACING (0.5)

/** Name an entity a layout emitted after the id of its element.
 *
 * @param id The id
 * @param area Whether it is a TerrainArea, else a TerrainModifier
 * @param out Receives the name
 */
static void box_pcg_emitted_name(
    uint64_t id,
    bool area,
    char out[32])
{
    snprintf(out, 32, "%c%016" PRIx64, area ? 'a' : 'm', id);
}

/** Check whether an entity is below a terrain.
 *
 * @param world The world
 * @param e The entity
 * @param terrain The terrain
 * @return Whether it is
 */
static bool box_pcg_below(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t terrain)
{
    ecs_entity_t cur = e;
    int32_t depth = 0;
    while (cur && cur != terrain && depth ++ < 64) {
        cur = ecs_get_parent(world, cur);
    }

    return terrain && cur == terrain;
}

/** Check whether the program of an area emits terrain modifiers or areas.
 *
 * @param a The area runtime
 * @return Whether it has a grade or a stamp
 */
static bool box_pcg_layout_emits(
    const box_pcg_area_t *a)
{
    const box_pcg_prod_t *prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t);
    int32_t i;
    bool result = false;
    for (i = 0; i < ecs_vec_count(&a->program.prods) && !result; i ++) {
        result = prods[i].op == BoxPcgGrade || prods[i].op == BoxPcgStamp;
    }

    return result;
}

/** Release the entities a layout emitted that are not in a set, all for none.
 *
 * @param world The world
 * @param a The area runtime
 * @param keep The box_pcg_emitted_ent_t that stay, NULL for none
 * @return Entities released
 */
static int32_t box_pcg_emitted_release(
    ecs_world_t *world,
    box_pcg_area_t *a,
    const ecs_vec_t *keep)
{
    const box_pcg_emitted_ent_t *old = ecs_vec_first_t(&a->emitted, box_pcg_emitted_ent_t);
    const box_pcg_emitted_ent_t *k = keep ? ecs_vec_first_t(keep, box_pcg_emitted_ent_t) : NULL;
    int32_t i, j, n = keep ? ecs_vec_count(keep) : 0, result = 0;
    for (i = 0; i < ecs_vec_count(&a->emitted); i ++) {
        bool kept = false;
        for (j = 0; j < n && !kept; j ++) {
            kept = k[j].entity == old[i].entity;
        }

        if (!kept) {
            box_pcg_release(world, old[i].entity, PcgPlaced);
            result ++;
        }
    }

    return result;
}

/** Order emitted terrain modifiers and areas by id.
 *
 * @param a A box_pcg_emitted_t
 * @param b A box_pcg_emitted_t
 * @return Their order
 */
static int box_pcg_emitted_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_emitted_t *ea = a, *eb = b;

    return (ea->id > eb->id) - (ea->id < eb->id);
}

/** Give an emitted entity its place and shape.
 *
 * @param world The world
 * @param a The area runtime
 * @param child The entity
 * @param e The emitted modifier or area
 */
static void box_pcg_emitted_shape(
    ecs_world_t *world,
    const box_pcg_area_t *a,
    ecs_entity_t child,
    const box_pcg_emitted_t *e)
{
    ecs_set(world, child, Position, { e->x - a->anchor[0], 0, e->z - a->anchor[2] });
    ecs_set(world, child, Rotation, { 0, (float)e->yaw, 0 });
    if (e->shape == 0) {
        ecs_remove(world, child, Ellipse);
        ecs_set(world, child, Rectangle, { .size = { (float)e->size[0], (float)e->size[1] } });
    } else if (e->shape == 1) {
        ecs_remove(world, child, Rectangle);
        ecs_set(world, child, Ellipse, { .radius = { (float)e->size[0], (float)e->size[1] } });
    } else {
        ecs_remove(world, child, Rectangle);
        ecs_remove(world, child, Ellipse);
    }
}

/** Make the TerrainModifier or TerrainArea of an emitted entity.
 *
 * @param world The world
 * @param a The area runtime
 * @param child The entity
 * @param e The emitted modifier or area
 */
static void box_pcg_emitted_set(
    ecs_world_t *world,
    const box_pcg_area_t *a,
    ecs_entity_t child,
    const box_pcg_emitted_t *e)
{
    ecs_entity_t shape = e->shape == 2 ? a->shape_entity : 0;
    box_pcg_emitted_shape(world, a, child, e);
    if (e->prod->op == BoxPcgStamp) {
        const PcgStamp *st = &e->prod->stamp;
        TerrainArea ta = { .shape = shape, .biome = st->biome, .priority = st->priority,
            .falloff = st->falloff, .edge_noise = st->edge_noise, .opacity = st->opacity,
            .mode = st->mode, .keep_all = st->keep_all };
        ecs_set_ptr(world, child, TerrainArea, &ta);
    } else {
        const PcgGrade *gr = &e->prod->grade;
        TerrainModifier m = { .op = gr->op, .shape = shape, .target = gr->target,
            .height = gr->height, .falloff = gr->falloff, .bank = gr->bank, .limit = gr->limit,
            .smooth = gr->smooth, .strength = gr->strength };
        ecs_set_ptr(world, child, TerrainModifier, &m);
    }
}

/** Hash what an emitted entity is made from.
 *
 * @param a The area runtime
 * @param e The emitted modifier or area
 * @return The hash
 */
static uint64_t box_pcg_emitted_hash(
    const box_pcg_area_t *a,
    const box_pcg_emitted_t *e)
{
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &e->shape, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &e->x, ECS_SIZEOF(double) * 5);
    h = box_hash_bytes(h, a->anchor, ECS_SIZEOF(double) * 3);
    h = box_hash_bytes(h, &a->shape_entity, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &e->prod->op, ECS_SIZEOF(box_pcg_op_t));
    if (e->prod->op == BoxPcgStamp) {
        h = box_hash_bytes(h, &e->prod->stamp, ECS_SIZEOF(PcgStamp));
    } else {
        h = box_hash_bytes(h, &e->prod->grade, ECS_SIZEOF(PcgGrade));
    }

    return h;
}

/** Make the entities of what a layout emitted, keeping those whose id and making stay and
 * releasing the rest.
 *
 * @param world The world
 * @param e The area entity
 * @param a The area runtime
 * @param emits The box_pcg_emitted_t, sorted here
 * @return Whether an entity was made, changed or released
 */
static bool box_pcg_layout_apply(
    ecs_world_t *world,
    ecs_entity_t e,
    box_pcg_area_t *a,
    ecs_vec_t *emits)
{
    box_pcg_emitted_t *list = ecs_vec_first_t(emits, box_pcg_emitted_t);
    int32_t i, k, n = ecs_vec_count(emits);
    ecs_vec_t next;
    bool result = false;
    if (n > 1) {
        qsort(list, (size_t)n, sizeof(box_pcg_emitted_t), box_pcg_emitted_cmp);
    }

    ecs_vec_init_t(NULL, &next, box_pcg_emitted_ent_t, n);
    a->modifiers = a->areas = 0;
    for (i = 0; i < n; i ++) {
        const box_pcg_emitted_ent_t *old = ecs_vec_first_t(&a->emitted, box_pcg_emitted_ent_t);
        bool area = list[i].prod->op == BoxPcgStamp;
        uint64_t h = box_pcg_emitted_hash(a, &list[i]);
        char name[32];
        if (i && list[i].id == list[i - 1].id) {
            continue;
        }

        box_pcg_emitted_name(list[i].id, area, name);
        ecs_entity_t child = ecs_lookup_child(world, e, name);
        bool same = false;
        for (k = 0; child && k < ecs_vec_count(&a->emitted) && !same; k ++) {
            same = old[k].entity == child && old[k].hash == h;
        }

        if (!child) {
            child = ecs_entity(world, { .parent = e, .name = name });
        }

        if (!ecs_has_id(world, child, PcgPlaced)) {
            ecs_add_id(world, child, PcgPlaced);
        }

        if (!same) {
            box_pcg_emitted_set(world, a, child, &list[i]);
            result = true;
        }

        *ecs_vec_append_t(NULL, &next, box_pcg_emitted_ent_t) = (box_pcg_emitted_ent_t){
            .id = list[i].id, .entity = child, .area = area, .hash = h };
        a->areas += area;
        a->modifiers += !area;
    }

    result |= box_pcg_emitted_release(world, a, &next) > 0;
    ecs_vec_fini_t(NULL, &a->emitted, box_pcg_emitted_ent_t);
    a->emitted = next;

    return result;
}

/** Point the texture of the authored heights of an area at the authored modifiers of its
 * terrain over its region, and take the copy of the heights once it is of the last image.
 *
 * @param world The world
 * @param a The area runtime
 * @return Whether the copy is of the authored heights as they are
 */
static bool box_pcg_layout_heights(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    const Terrain *t = ecs_get(world, a->ground, Terrain);
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, a->ground);
    double frame[3], w[4], step[2];
    int32_t size[2], i;
    bool result = false;
    if (!t || !a->shape.valid) {
        goto done;
    }

    box_terrain_origin(world, a->ground, frame);
    w[0] = a->shape.bounds[0] - BOX_PCG_AUTHORED_MARGIN - frame[0];
    w[1] = a->shape.bounds[1] - BOX_PCG_AUTHORED_MARGIN - frame[2];
    w[2] = a->shape.bounds[2] + BOX_PCG_AUTHORED_MARGIN - frame[0];
    w[3] = a->shape.bounds[3] + BOX_PCG_AUTHORED_MARGIN - frame[2];
    for (i = 0; i < 2; i ++) {
        double extent = w[i + 2] - w[i];
        int32_t n = (int32_t)ceil(extent / BOX_PCG_AUTHORED_SPACING) + 1;
        size[i] = n < 2 ? 2 : n > BOX_PCG_AUTHORED_TEXELS ? BOX_PCG_AUTHORED_TEXELS : n;
        step[i] = extent / (double)(size[i] - 1);
    }

    box_terrain_chain_desc_t desc = {
        .rect = { w[0], w[1], w[2], w[3] },
        .spacing = step[0] > step[1] ? step[0] : step[1],
        .below = box_terrain_modifiers_authored(mods),
        .origin = { w[0], w[1] },
        .width = size[0],
        .height = size[1],
        .step = { step[0], step[1] },
        .priority = 1e5f
    };
    if (mods) {
        box_terrain_chain_update(world, mods, &a->chain, &desc);
    }

    uint64_t key = a->chain ? a->chain->key : 0;
    bool moved = ecs_os_memcmp(w, a->heights_rect, ECS_SIZEOF(w)) ||
        size[0] != a->heights_size[0] || size[1] != a->heights_size[1];
    if (!(a->heights && ecs_is_alive(world, a->heights) && key == a->chain_key && !moved)) {
        ecs_entity_t parent = mods && mods->container && ecs_is_alive(world, mods->container) ?
            mods->container : 0;
        if (!a->heights || !ecs_is_alive(world, a->heights)) {
            a->heights = parent ? ecs_new_w_pair(world, EcsChildOf, parent) : ecs_new(world);
        }

        ecs_set(world, a->heights, TextureGraph, {
            .output = a->chain ? a->chain->output : mods ? mods->height : t->height,
            .width = size[0],
            .height = size[1],
            .domain = DomainWorld,
            .window = { .x = w[0], .z = w[1], .width = (float)(w[2] - w[0]),
                .depth = (float)(w[3] - w[1]) },
            .format = GraphFloat,
            .priority = 1e5f
        });
        ecs_set(world, a->heights, TextureReadback, { .keep = true });
        const TextureStatus *prev = ecs_get(world, a->heights, TextureStatus);
        a->heights_revision = prev ? prev->revision : 0;
        a->chain_key = key;
        ecs_os_memcpy_n(a->heights_rect, w, double, 4);
        a->heights_size[0] = size[0];
        a->heights_size[1] = size[1];
    }

    const TextureStatus *status = ecs_get(world, a->heights, TextureStatus);
    box_texture_copy_t copy;
    if (!status || status->state != LoadReady || status->revision <= a->heights_revision ||
        !box_texture_readback(world, a->heights, &copy) || copy.revision < status->revision ||
        copy.format != ReadbackR32Float || copy.width != size[0] || copy.height != size[1])
    {
        goto done;
    }

    if (!a->grid || copy.revision != a->grid_revision) {
        ecs_os_free(a->grid);
        a->grid = ecs_os_malloc_n(float, size[0] * size[1]);
        ecs_os_memcpy_n(a->grid, copy.data, float, size[0] * size[1]);
        a->grid_revision = copy.revision;
    }

    result = true;
done:
    return result;
}

void box_pcg_layout_ground(
    const box_pcg_area_t *a,
    const box_pcg_ground_t *ground,
    box_pcg_ground_t *out)
{
    *out = (box_pcg_ground_t){ .world = ground->world, .plane = ground->plane };
    if (a->grid && ground->terrain && a->program.layout_ground) {
        ecs_os_memcpy_n(out->frame, ground->frame, double, 3);
        out->grid = a->grid;
        out->grid_size[0] = a->heights_size[0];
        out->grid_size[1] = a->heights_size[1];
        out->grid_origin[0] = a->heights_rect[0];
        out->grid_origin[1] = a->heights_rect[1];
        out->grid_step[0] = (a->heights_rect[2] - a->heights_rect[0]) /
            (double)(a->heights_size[0] - 1);
        out->grid_step[1] = (a->heights_rect[3] - a->heights_rect[1]) /
            (double)(a->heights_size[1] - 1);
    }
}

/** Forget what the layout of an area emitted and that it was evaluated.
 *
 * @param world The world
 * @param a The area runtime
 * @return Whether it had emitted anything
 */
static bool box_pcg_layout_clear(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    bool result = box_pcg_emitted_release(world, a, NULL) > 0;
    ecs_vec_clear(&a->emitted);
    a->modifiers = a->areas = 0;

    return result;
}

bool box_pcg_layout_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e,
    box_pcg_area_t *a,
    bool *changed)
{
    ecs_vec_t placements, emits;
    box_pcg_ground_t ground;
    box_pcg_eval_t ev;
    bool result = true;
    *changed = false;
    a->layout_invalid = false;
    if (!a->program.layout || a->program.invalid) {
        *changed = box_pcg_layout_clear(world, a);
        a->laid = true;
        goto done;
    }

    a->layout_invalid = !a->shape.valid ||
        (box_pcg_layout_emits(a) && !box_pcg_below(world, e, a->ground));
    if (a->layout_invalid) {
        *changed = box_pcg_layout_clear(world, a);
        a->laid = true;
        goto done;
    }

    bool heights = a->program.layout_ground && a->ground;
    if (heights && !box_pcg_layout_heights(world, a)) {
        result = a->laid;
        goto done;
    }

    uint64_t key = box_hash_bytes(a->inputs, &a->grid_revision, ECS_SIZEOF(int32_t));
    if (a->laid && key == a->layout_key) {
        goto done;
    }

    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
    ecs_vec_init_t(NULL, &emits, box_pcg_emitted_t, 0);
    box_pcg_ground_init(world, a->ground, a->anchor[1], &ground);
    double own[4] = { a->shape.bounds[0] - 1.0, a->shape.bounds[1] - 1.0,
        a->shape.bounds[2] + 1.0, a->shape.bounds[3] + 1.0 };
    box_pcg_eval_init(&ev, world, &a->program, &ground, own, &placements);
    ev.shape = &a->shape;
    ev.shape_entity = a->shape_entity;
    ev.pw = pw->active ? pw : NULL;
    ev.stage = BOX_PCG_LAYOUT;
    ev.emits = &emits;
    box_pcg_layout_ground(a, &ground, &ev.authored);
    box_pcg_eval_run(&ev, a->seed);
    result = !ev.failed;
    box_pcg_eval_fini(&ev);
    if (result) {
        if (box_pcg_layout_apply(world, e, a, &emits)) {
            a->laid_frame = pw->frame;
        }

        a->laid = true;
        a->layout_key = key;
        *changed = true;
    }

    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
    ecs_vec_fini_t(NULL, &emits, box_pcg_emitted_t);
done:
    return result;
}

bool box_pcg_layout_ready(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a,
    const double rect[4])
{
    const box_pcg_emitted_ent_t *list = ecs_vec_first_t(&a->emitted, box_pcg_emitted_ent_t);
    double frame[3], m = a->program.margin + 1.0;
    int32_t i;
    bool result = !a->program.layout || a->program.invalid || a->layout_invalid;
    if (result) {
        goto done;
    }

    result = a->laid && (!(a->modifiers + a->areas) || pw->frame > a->laid_frame);
    for (i = 0; result && i < ecs_vec_count(&a->emitted); i ++) {
        const TerrainModifierStatus *s = list[i].area ? NULL :
            ecs_get(world, list[i].entity, TerrainModifierStatus);
        result = list[i].area || (s && s->resolved);
    }

    if (result && rect && a->ground && (a->modifiers + a->areas)) {
        box_terrain_origin(world, a->ground, frame);
        result = box_terrain_settled(world, a->ground, rect[0] - m - frame[0],
            rect[1] - m - frame[2], rect[2] + m - frame[0], rect[3] + m - frame[2]);
    }

done:
    return result;
}

/** Order the modifiers a layout emitted by the id of their element, then by entity.
 *
 * @param a A box_pcg_emitted_ent_t
 * @param b A box_pcg_emitted_ent_t
 * @return Their order
 */
static int box_pcg_emitted_ent_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_emitted_ent_t *ea = a, *eb = b;
    int result = (ea->id > eb->id) - (ea->id < eb->id);

    return result ? result : (ea->entity > eb->entity) - (ea->entity < eb->entity);
}

void box_pcg_layout_register(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, k, count = ecs_vec_count(&pw->areas);
    ecs_map_t lists;
    ecs_vec_t gone;
    ecs_map_init(&lists, NULL);
    ecs_vec_init_t(NULL, &gone, ecs_entity_t, 0);
    for (i = 0; i < count; i ++) {
        const box_pcg_emitted_ent_t *list = ecs_vec_first_t(&areas[i]->emitted,
            box_pcg_emitted_ent_t);
        ecs_entity_t terrain = areas[i]->ground;
        if (!terrain || (!areas[i]->modifiers && !ecs_map_get(&pw->emitted, terrain))) {
            continue;
        }

        ecs_vec_t *v = ecs_map_get_deref(&lists, ecs_vec_t, terrain);
        if (!v) {
            v = ecs_os_calloc_t(ecs_vec_t);
            ecs_vec_init_t(NULL, v, box_pcg_emitted_ent_t, 0);
            ecs_map_insert_ptr(&lists, terrain, v);
        }

        for (k = 0; k < ecs_vec_count(&areas[i]->emitted); k ++) {
            if (!list[k].area) {
                *ecs_vec_append_t(NULL, v, box_pcg_emitted_ent_t) = list[k];
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&pw->emitted);
    while (ecs_map_next(&it)) {
        ecs_entity_t terrain = ecs_map_key(&it);
        if (!ecs_map_get(&lists, terrain)) {
            *ecs_vec_append_t(NULL, &gone, ecs_entity_t) = terrain;
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        ecs_entity_t terrain = *ecs_vec_get_t(&gone, ecs_entity_t, i);
        if (ecs_is_alive(world, terrain) && ecs_has(world, terrain, Terrain)) {
            box_terrain_modifiers_emit(world, terrain, NULL, 0);
        }

        ecs_map_remove(&pw->emitted, terrain);
    }

    it = ecs_map_iter(&lists);
    while (ecs_map_next(&it)) {
        ecs_entity_t terrain = ecs_map_key(&it);
        ecs_vec_t *v = ecs_map_ptr(&it);
        box_pcg_emitted_ent_t *list = ecs_vec_first_t(v, box_pcg_emitted_ent_t);
        int32_t n = ecs_vec_count(v);
        uint64_t h = BOX_HASH_SEED;
        if (n > 1) {
            qsort(list, (size_t)n, sizeof(box_pcg_emitted_ent_t), box_pcg_emitted_ent_cmp);
        }

        ecs_entity_t *ents = ecs_os_malloc_n(ecs_entity_t, n ? n : 1);
        for (k = 0; k < n; k ++) {
            ents[k] = list[k].entity;
        }

        h = box_hash_bytes(h, ents, n * ECS_SIZEOF(ecs_entity_t)) | 1u;
        ecs_map_val_t *prev = ecs_map_get(&pw->emitted, terrain);
        if ((!prev || *prev != h) && ecs_is_alive(world, terrain) &&
            ecs_has(world, terrain, Terrain))
        {
            box_terrain_modifiers_emit(world, terrain, ents, n);
            ecs_map_ensure(&pw->emitted, terrain)[0] = h;
        }

        if (!n) {
            ecs_map_remove(&pw->emitted, terrain);
        }

        ecs_os_free(ents);
        ecs_vec_fini_t(NULL, v, box_pcg_emitted_ent_t);
        ecs_os_free(v);
    }

    ecs_map_fini(&lists);
    ecs_vec_fini_t(NULL, &gone, ecs_entity_t);
}

void box_pcg_layout_free(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    if (world && !ecs_is_fini(world)) {
        box_pcg_emitted_release(world, a, NULL);
        bool ground = a->ground && ecs_is_alive(world, a->ground);
        box_terrain_chain_release(world, ground ? box_terrain_modifiers_get(world, a->ground) :
            NULL, a->chain);
        if (a->heights && ecs_is_alive(world, a->heights)) {
            ecs_delete(world, a->heights);
        }
    }

    a->chain = NULL;
    a->heights = 0;
    ecs_vec_fini_t(NULL, &a->emitted, box_pcg_emitted_ent_t);
    ecs_os_free(a->grid);
    a->grid = NULL;
}
