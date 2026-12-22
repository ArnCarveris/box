/**
 * @file pcg/layout.c
 * @brief The layout stage of a pcg.Area: its layout productions evaluated once over the whole
 * region without reading the ground, the terrain modifiers, areas and anchors they emit made as
 * named children of the area, and for an area placed on the GPU the instances of its regions,
 * which the GPU grounds and gates.
 */

#include "pcg.h"
#include "../terrain/modifier.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/** Name an entity a layout emitted after the id of its element.
 *
 * @param id The id
 * @param kind 'a' for a TerrainArea, 'm' for a TerrainModifier, 'g' for a TerrainAnchor
 * @param out Receives the name
 */
static void box_pcg_emitted_name(
    uint64_t id,
    char kind,
    char out[32])
{
    snprintf(out, 32, "%c%016" PRIx64, kind, id);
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

/** Get the node of the coverage of an emitted area that reads the gate of its anchor: 1 where
 * the gate keeps it, else 0.
 *
 * @param world The world
 * @param child The emitted area
 * @param anchor The TerrainAnchor entity of its gate, 0 for none
 * @return The node, 0 for none
 */
static ecs_entity_t box_pcg_gate_mask(
    ecs_world_t *world,
    ecs_entity_t child,
    ecs_entity_t anchor)
{
    ecs_entity_t gate = ecs_lookup_child(world, child, "gate");
    ecs_entity_t keep = ecs_lookup_child(world, child, "keep"), result = 0;
    if (!anchor) {
        if (gate) {
            ecs_delete(world, gate);
        }

        if (keep) {
            ecs_delete(world, keep);
        }

        goto done;
    }

    gate = gate ? gate : ecs_entity(world, { .parent = child, .name = "gate" });
    keep = keep ? keep : ecs_entity(world, { .parent = child, .name = "keep" });
    ecs_set(world, gate, TerrainAnchorNode, { .texture = anchor, .linear = true });
    ecs_set(world, keep, TexSplit, { .input = gate, .channel = ChannelG });
    result = keep;
done:
    return result;
}

/** Make the TerrainModifier or TerrainArea of an emitted entity.
 *
 * @param world The world
 * @param a The area runtime
 * @param child The entity
 * @param e The emitted modifier or area
 * @param anchor The TerrainAnchor entity of its gate, 0 for none
 */
static void box_pcg_emitted_set(
    ecs_world_t *world,
    const box_pcg_area_t *a,
    ecs_entity_t child,
    const box_pcg_emitted_t *e,
    ecs_entity_t anchor)
{
    ecs_entity_t shape = e->shape == 2 ? a->shape_entity : 0;
    box_pcg_emitted_shape(world, a, child, e);
    if (e->prod->op == BoxPcgStamp) {
        const PcgStamp *st = &e->prod->stamp;
        TerrainArea ta = { .shape = shape, .biome = st->biome, .priority = st->priority,
            .falloff = st->falloff, .edge_noise = st->edge_noise, .opacity = st->opacity,
            .mode = st->mode, .keep_all = st->keep_all,
            .mask = box_pcg_gate_mask(world, child, anchor) };
        ecs_set_ptr(world, child, TerrainArea, &ta);
    } else {
        const PcgGrade *gr = &e->prod->grade;
        TerrainModifier m = { .op = gr->op, .shape = shape, .target = gr->target,
            .height = gr->height, .falloff = gr->falloff, .bank = gr->bank, .limit = gr->limit,
            .smooth = gr->smooth, .strength = gr->strength,
            .source = gr->op == ModifierFlatten || gr->op == ModifierAdd ? anchor : 0 };
        ecs_set_ptr(world, child, TerrainModifier, &m);
    }
}

/** Hash what an emitted entity is made from.
 *
 * @param a The area runtime
 * @param e The emitted modifier or area
 * @param anchor The TerrainAnchor entity of its gate, 0 for none
 * @return The hash
 */
static uint64_t box_pcg_emitted_hash(
    const box_pcg_area_t *a,
    const box_pcg_emitted_t *e,
    ecs_entity_t anchor)
{
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &e->shape, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &anchor, ECS_SIZEOF(ecs_entity_t));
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

/** Find an emitted entity by name below an area, made when missing, and whether it holds what
 * a hash was made from.
 *
 * @param world The world
 * @param e The area entity
 * @param a The area runtime
 * @param name Name of the entity
 * @param h Hash of what it holds
 * @param same Receives whether it holds it
 * @return The entity
 */
static ecs_entity_t box_pcg_emitted_child(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_pcg_area_t *a,
    const char *name,
    uint64_t h,
    bool *same)
{
    const box_pcg_emitted_ent_t *old = ecs_vec_first_t(&a->emitted, box_pcg_emitted_ent_t);
    ecs_entity_t child = ecs_lookup_child(world, e, name);
    int32_t k;
    *same = false;
    for (k = 0; child && k < ecs_vec_count(&a->emitted) && !*same; k ++) {
        *same = old[k].entity == child && old[k].hash == h;
    }

    if (!child) {
        child = ecs_entity(world, { .parent = e, .name = name });
    }

    if (!ecs_has_id(world, child, PcgPlaced)) {
        ecs_add_id(world, child, PcgPlaced);
    }

    return child;
}

/** Copy a range of a condition into the words of a range of a TerrainAnchor.
 *
 * @param r The range
 * @param out Receives least, greatest, fade and whether it is set
 */
static void box_pcg_anchor_range(
    const PcgRange *r,
    float out[4])
{
    bool set = r->min != 0 || r->max != 0 || r->fade != 0;
    out[0] = r->min;
    out[1] = r->max < r->min ? 3.0e38f : r->max;
    out[2] = r->fade;
    out[3] = set ? 1.0f : 0.0f;
}

/** Make the anchors of the gates a layout used and the TerrainModifier and TerrainArea entities
 * of what it emitted, keeping those whose id and making stay and releasing the rest.
 *
 * @param world The world
 * @param e The area entity
 * @param a The area runtime
 * @param emits The box_pcg_emitted_t, sorted here
 * @param gates The box_pcg_gate_t
 * @param used Whether each gate is used
 * @param anchors Receives the TerrainAnchor entity of each used gate
 * @return Whether an entity was made, changed or released
 */
static bool box_pcg_layout_apply(
    ecs_world_t *world,
    ecs_entity_t e,
    box_pcg_area_t *a,
    ecs_vec_t *emits,
    const ecs_vec_t *gates,
    const bool *used,
    ecs_entity_t *anchors)
{
    box_pcg_emitted_t *list = ecs_vec_first_t(emits, box_pcg_emitted_t);
    const box_pcg_gate_t *g = ecs_vec_first_t(gates, box_pcg_gate_t);
    int32_t i, n = ecs_vec_count(emits);
    ecs_vec_t next;
    bool result = false, same;
    char name[32];
    if (n > 1) {
        qsort(list, (size_t)n, sizeof(box_pcg_emitted_t), box_pcg_emitted_cmp);
    }

    ecs_vec_init_t(NULL, &next, box_pcg_emitted_ent_t, n);
    a->modifiers = a->areas = 0;
    for (i = 0; i < ecs_vec_count(gates); i ++) {
        anchors[i] = 0;
        if (!used[i]) {
            continue;
        }

        TerrainAnchor v = { .factor = g[i].factor, .random = g[i].random };
        box_pcg_anchor_range(&g[i].height, v.height);
        box_pcg_anchor_range(&g[i].slope, v.slope);
        Position p = { g[i].x - a->anchor[0], 0, g[i].z - a->anchor[2] };
        uint64_t h = box_hash_bytes(BOX_HASH_SEED, &v, ECS_SIZEOF(TerrainAnchor));
        h = box_hash_bytes(h, &p, ECS_SIZEOF(Position));
        box_pcg_emitted_name(g[i].id, 'g', name);
        ecs_entity_t child = box_pcg_emitted_child(world, e, a, name, h, &same);
        if (!same) {
            ecs_set_ptr(world, child, Position, &p);
            ecs_set_ptr(world, child, TerrainAnchor, &v);
            result = true;
        }

        anchors[i] = child;
        *ecs_vec_append_t(NULL, &next, box_pcg_emitted_ent_t) = (box_pcg_emitted_ent_t){
            .id = g[i].id, .entity = child, .anchor = true, .hash = h };
    }

    for (i = 0; i < n; i ++) {
        bool area = list[i].prod->op == BoxPcgStamp;
        ecs_entity_t anchor = list[i].gate >= 0 ? anchors[list[i].gate] : 0;
        uint64_t h = box_pcg_emitted_hash(a, &list[i], anchor);
        if (i && list[i].id == list[i - 1].id) {
            continue;
        }

        box_pcg_emitted_name(list[i].id, area ? 'a' : 'm', name);
        ecs_entity_t child = box_pcg_emitted_child(world, e, a, name, h, &same);
        if (!same) {
            box_pcg_emitted_set(world, a, child, &list[i], anchor);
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

/** Keep the instances of the regions of an area placed on the GPU, by id, raising its revision
 * when they changed.
 *
 * @param a The area runtime
 * @param placements The box_pcg_placement_t of the evaluation
 * @param anchors The TerrainAnchor entity of each gate
 */
static void box_pcg_layout_fixed(
    box_pcg_area_t *a,
    ecs_vec_t *placements,
    const ecs_entity_t *anchors)
{
    ecs_vec_t next;
    int32_t i, k, n;
    box_pcg_placements_sort(placements);
    const box_pcg_placement_t *list = ecs_vec_first_t(placements, box_pcg_placement_t);
    n = ecs_vec_count(placements);
    ecs_vec_init_t(NULL, &next, box_pcg_fixed_t, n);
    for (i = 0; i < n; i ++) {
        if (i && list[i].id == list[i - 1].id) {
            continue;
        }

        box_pcg_fixed_t *f = ecs_vec_append_t(NULL, &next, box_pcg_fixed_t);
        ecs_os_memset_t(f, 0, box_pcg_fixed_t);
        f->id = list[i].id;
        f->prefab = list[i].prefab;
        f->kinds = list[i].kinds;
        f->p = list[i].p;
        f->r = list[i].r;
        f->s = list[i].s;
        f->align = list[i].align;
        f->anchor = list[i].gate >= 0 ? anchors[list[i].gate] : 0;
        f->cond = list[i].cond;
        f->random = list[i].random;
        for (k = 0; list[i].tags && k < BOX_PCG_PLACE_KINDS; k ++) {
            f->tags[k] = list[i].tags[k];
        }
    }

    if (ecs_vec_count(&next) != ecs_vec_count(&a->fixed) ||
        ecs_os_memcmp(ecs_vec_first(&next), ecs_vec_first(&a->fixed),
            ecs_vec_count(&next) * ECS_SIZEOF(box_pcg_fixed_t)))
    {
        a->fixed_revision ++;
    }

    ecs_vec_fini_t(NULL, &a->fixed, box_pcg_fixed_t);
    a->fixed = next;
}

/** Keep the scatters the layout reached on the regions of an area placed on the GPU, raising
 * its revision when they changed.
 *
 * @param a The area runtime
 * @param scatters The box_pcg_scatter_t of the evaluation, their anchors set here
 * @param anchors The TerrainAnchor entity of each gate
 */
static void box_pcg_layout_scatters(
    box_pcg_area_t *a,
    ecs_vec_t *scatters,
    const ecs_entity_t *anchors)
{
    box_pcg_scatter_t *list = ecs_vec_first_t(scatters, box_pcg_scatter_t);
    const box_pcg_scatter_t *old = ecs_vec_first_t(&a->scatters, box_pcg_scatter_t);
    int32_t i, n = ecs_vec_count(scatters);
    bool same = n == ecs_vec_count(&a->scatters);
    for (i = 0; i < n; i ++) {
        const box_pcg_region_t *r = &list[i].region;
        list[i].anchor = list[i].gate >= 0 ? anchors[list[i].gate] : 0;
        same = same && old[i].id == list[i].id && old[i].prod == list[i].prod &&
            old[i].seed == list[i].seed && old[i].anchor == list[i].anchor &&
            old[i].region.kind == r->kind && old[i].region.from == r->from &&
            old[i].region.to == r->to && !ecs_os_memcmp(old[i].region.c, r->c,
                ECS_SIZEOF(double) * 8);
    }

    if (!same) {
        a->fixed_revision ++;
    }

    ecs_vec_fini_t(NULL, &a->scatters, box_pcg_scatter_t);
    a->scatters = *scatters;
    ecs_vec_init_t(NULL, scatters, box_pcg_scatter_t, 0);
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
    if (ecs_vec_count(&a->fixed) || ecs_vec_count(&a->scatters)) {
        ecs_vec_clear(&a->fixed);
        ecs_vec_clear(&a->scatters);
        a->fixed_revision ++;
    }

    return result;
}

bool box_pcg_layout_update(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e,
    box_pcg_area_t *a,
    bool gpu,
    bool *changed)
{
    ecs_vec_t placements, emits, gates, scatters;
    box_pcg_ground_t ground;
    box_pcg_eval_t ev;
    bool result = true, fixed = gpu && a->shape.valid;
    int32_t i;
    *changed = false;
    a->layout_invalid = false;
    if ((!a->program.layout && !fixed) || a->program.invalid) {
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

    uint64_t key = box_hash_bytes(a->inputs, &fixed, ECS_SIZEOF(bool));
    if (a->laid && key == a->layout_key) {
        goto done;
    }

    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
    ecs_vec_init_t(NULL, &emits, box_pcg_emitted_t, 0);
    ecs_vec_init_t(NULL, &gates, box_pcg_gate_t, 0);
    ecs_vec_init_t(NULL, &scatters, box_pcg_scatter_t, 0);
    box_pcg_ground_init(0, &ground);
    double own[4] = { a->shape.bounds[0] - 1.0, a->shape.bounds[1] - 1.0,
        a->shape.bounds[2] + 1.0, a->shape.bounds[3] + 1.0 };
    box_pcg_eval_init(&ev, world, &a->program, &ground, own, &placements);
    ev.shape = &a->shape;
    ev.area = a->entity;
    ev.shape_entity = a->shape_entity;
    ev.pw = pw->active ? pw : NULL;
    ev.stage = fixed ? BOX_PCG_REGIONS : BOX_PCG_LAYOUT;
    ev.emits = &emits;
    ev.gates = &gates;
    ev.scatters = fixed ? &scatters : NULL;
    box_pcg_eval_run(&ev, a->seed);
    result = !ev.failed;
    box_pcg_eval_fini(&ev);
    if (result) {
        int32_t n = ecs_vec_count(&gates);
        bool *used = ecs_os_calloc_n(bool, n ? n : 1);
        ecs_entity_t *anchors = ecs_os_calloc_n(ecs_entity_t, n ? n : 1);
        const box_pcg_emitted_t *em = ecs_vec_first_t(&emits, box_pcg_emitted_t);
        const box_pcg_placement_t *pl = ecs_vec_first_t(&placements, box_pcg_placement_t);
        for (i = 0; i < ecs_vec_count(&emits); i ++) {
            if (em[i].gate >= 0) {
                used[em[i].gate] = true;
            }
        }

        for (i = 0; fixed && i < ecs_vec_count(&placements); i ++) {
            if (pl[i].gate >= 0) {
                used[pl[i].gate] = true;
            }
        }

        box_pcg_scatter_t *sc = ecs_vec_first_t(&scatters, box_pcg_scatter_t);
        for (i = 0; i < ecs_vec_count(&scatters); i ++) {
            if (sc[i].gate >= 0) {
                used[sc[i].gate] = true;
            }
        }

        if (box_pcg_layout_apply(world, e, a, &emits, &gates, used, anchors)) {
            a->laid_frame = pw->frame;
        }

        if (fixed) {
            box_pcg_layout_fixed(a, &placements, anchors);
            box_pcg_layout_scatters(a, &scatters, anchors);
        }

        ecs_os_free(used);
        ecs_os_free(anchors);
        a->laid = true;
        a->layout_key = key;
        *changed = true;
    }

    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
    ecs_vec_fini_t(NULL, &emits, box_pcg_emitted_t);
    ecs_vec_fini_t(NULL, &gates, box_pcg_gate_t);
    ecs_vec_fini_t(NULL, &scatters, box_pcg_scatter_t);
done:
    return result;
}

bool box_pcg_layout_ready(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a)
{
    const box_pcg_emitted_ent_t *list = ecs_vec_first_t(&a->emitted, box_pcg_emitted_ent_t);
    int32_t i;
    bool result = !a->program.layout || a->program.invalid || a->layout_invalid;
    if (result) {
        goto done;
    }

    result = a->laid && (!(a->modifiers + a->areas) || pw->frame > a->laid_frame);
    for (i = 0; result && i < ecs_vec_count(&a->emitted); i ++) {
        const TerrainModifierStatus *s = list[i].area || list[i].anchor ? NULL :
            ecs_get(world, list[i].entity, TerrainModifierStatus);
        result = list[i].area || list[i].anchor || (s && s->resolved);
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
            if (!list[k].area && !list[k].anchor) {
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
    }

    ecs_vec_fini_t(NULL, &a->emitted, box_pcg_emitted_ent_t);
    ecs_vec_fini_t(NULL, &a->fixed, box_pcg_fixed_t);
    ecs_vec_fini_t(NULL, &a->scatters, box_pcg_scatter_t);
    ecs_vec_fini_t(NULL, &a->stations, box_pcg_fixed_t);
}
