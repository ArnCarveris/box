/**
 * @file pcg/compile.c
 * @brief Programs of the placement grammar: rules and their productions compiled from the
 * entities that declare them, with the margin around a chunk their derivations reach from and
 * a hash that changes with any of them.
 */

#include "pcg.h"
#include <math.h>

void box_pcg_program_init(
    box_pcg_program_t *p)
{
    ecs_os_memset_t(p, 0, box_pcg_program_t);
    ecs_vec_init_t(NULL, &p->prods, box_pcg_prod_t, 0);
    ecs_vec_init_t(NULL, &p->rules, box_pcg_rule_t, 0);
    ecs_vec_init_t(NULL, &p->starts, int32_t, 0);
}

void box_pcg_program_fini(
    box_pcg_program_t *p)
{
    ecs_vec_fini_t(NULL, &p->prods, box_pcg_prod_t);
    ecs_vec_fini_t(NULL, &p->rules, box_pcg_rule_t);
    ecs_vec_fini_t(NULL, &p->starts, int32_t);
}

box_pcg_rule_t* box_pcg_program_rule(
    box_pcg_program_t *p,
    ecs_entity_t entity,
    uint64_t key)
{
    box_pcg_rule_t *result = ecs_vec_append_t(NULL, &p->rules, box_pcg_rule_t);
    *result = (box_pcg_rule_t){ .entity = entity, .first = ecs_vec_count(&p->prods),
        .key = key };

    return result;
}

box_pcg_prod_t* box_pcg_program_prod(
    box_pcg_program_t *p,
    box_pcg_op_t op)
{
    box_pcg_rule_t *rule = ecs_vec_last_t(&p->rules, box_pcg_rule_t);
    box_pcg_prod_t *result = ecs_vec_append_t(NULL, &p->prods, box_pcg_prod_t);
    ecs_os_memset_t(result, 0, box_pcg_prod_t);
    result->op = op;
    result->index = rule->count ++;
    result->emit.rule = -1;
    result->group = -1;

    return result;
}

void box_pcg_place_init(
    box_pcg_place_t *out,
    const box_pcg_weight_t *items,
    int32_t count,
    float align,
    float yaw,
    float scale_min,
    float scale_max,
    float sink)
{
    int32_t i;
    ecs_os_memset_t(out, 0, box_pcg_place_t);
    for (i = 0; i < count && i < BOX_PCG_ITEMS; i ++) {
        out->items[i] = items[i];
        if (items[i].prefab && items[i].weight > 0) {
            out->weight += items[i].weight;
        }
    }

    out->align = align;
    out->yaw = yaw;
    out->scale_min = scale_min;
    out->scale_max = scale_max;
    out->sink = sink;
}

/** Get the margin of what a production hands its elements to.
 *
 * @param p The program
 * @param emit What it emits
 * @param depth Depth of the rule of the production
 * @return The margin
 */
static double box_pcg_emit_margin(
    const box_pcg_program_t *p,
    const box_pcg_emit_t *emit,
    int32_t depth);

/** Get the meters a rule moves an element at most before it places it.
 *
 * @param p The program
 * @param rule Index of the rule
 * @param depth Depth of the rule
 * @return The margin
 */
static double box_pcg_rule_margin(
    const box_pcg_program_t *p,
    int32_t rule,
    int32_t depth)
{
    const box_pcg_rule_t *r = ecs_vec_get_t(&p->rules, box_pcg_rule_t, rule);
    const box_pcg_prod_t *prods = ecs_vec_first_t(&p->prods, box_pcg_prod_t);
    double result = 0;
    int32_t i, k;
    for (i = 0; i < r->count && depth < BOX_PCG_DEPTH; i ++) {
        const box_pcg_prod_t *prod = &prods[r->first + i];
        double m = box_pcg_emit_margin(p, &prod->emit, depth);
        if (prod->op == BoxPcgCluster) {
            m += isfinite(prod->radius) && prod->radius > 0 ? (double)prod->radius : 0.0;
        }

        for (k = 0; k < prod->option_count; k ++) {
            double o = box_pcg_emit_margin(p, &prod->options[k], depth);
            m = o > m ? o : m;
        }

        result = m > result ? m : result;
    }

    return result;
}

/** Get the meters an emit reaches beyond the point it starts at.
 *
 * @param p The program
 * @param emit The emit
 * @param depth Depth of the rule that emits it
 * @return The meters
 */
static double box_pcg_emit_margin(
    const box_pcg_program_t *p,
    const box_pcg_emit_t *emit,
    int32_t depth)
{
    return emit->rule >= 0 ? box_pcg_rule_margin(p, emit->rule, depth + 1) : 0.0;
}

void box_pcg_program_finish(
    box_pcg_program_t *p)
{
    const box_pcg_prod_t *prods = ecs_vec_first_t(&p->prods, box_pcg_prod_t);
    const int32_t *starts = ecs_vec_first_t(&p->starts, int32_t);
    int32_t i;
    uint64_t h = BOX_HASH_SEED;
    p->margin = 0;
    p->materials = false;
    for (i = 0; i < ecs_vec_count(&p->starts); i ++) {
        double m = box_pcg_rule_margin(p, starts[i], 0);
        p->margin = m > p->margin ? m : p->margin;
    }

    for (i = 0; i < ecs_vec_count(&p->prods); i ++) {
        p->materials |= prods[i].material != 0 || prods[i].when.material_count > 0;
        h = box_hash_bytes(h, &prods[i], ECS_SIZEOF(box_pcg_prod_t));
    }

    h = box_hash_bytes(h, ecs_vec_first(&p->rules),
        ecs_vec_count(&p->rules) * ECS_SIZEOF(box_pcg_rule_t));
    h = box_hash_bytes(h, starts, ecs_vec_count(&p->starts) * ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &p->invalid, ECS_SIZEOF(bool));
    p->hash = h;
}

bool box_pcg_program_changed(
    const box_pcg_program_t *p,
    const ecs_map_t *changed)
{
    const box_pcg_rule_t *rules = ecs_vec_first(&p->rules);
    const box_pcg_prod_t *prods = ecs_vec_first(&p->prods);
    bool result = p->invalid;
    int32_t i, k;
    for (i = 0; !result && i < ecs_vec_count(&p->rules); i ++) {
        result = ecs_map_get(changed, rules[i].entity) != NULL;
    }

    for (i = 0; !result && i < ecs_vec_count(&p->prods); i ++) {
        const box_pcg_prod_t *prod = &prods[i];
        result = ecs_map_get(changed, prod->entity) ||
            (prod->emit.prefab && ecs_map_get(changed, prod->emit.prefab));
        for (k = 0; !result && k < BOX_PCG_ITEMS && prod->place.items[k].prefab; k ++) {
            result = ecs_map_get(changed, prod->place.items[k].prefab) != NULL;
        }

        for (k = 0; !result && k < prod->option_count; k ++) {
            ecs_entity_t e = prod->options[k].prefab;
            result = e && ecs_map_get(changed, e);
        }
    }

    return result;
}

/** Check whether an entity declares a production.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it does
 */
static bool box_pcg_is_production(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_has(world, e, PcgScatter) || ecs_has(world, e, PcgCluster) ||
        ecs_has(world, e, PcgPlace) || ecs_has(world, e, PcgChoice) ||
        ecs_has(world, e, PcgBand) || ecs_has(world, e, PcgAlong) ||
        ecs_has(world, e, PcgLots) || ecs_has(world, e, PcgSplit) ||
        ecs_has(world, e, PcgInset) || ecs_has(world, e, PcgStamp) ||
        ecs_has(world, e, PcgGrade);
}

/** Get the productions of a rule entity in order: the entity itself when it declares one, then
 * its children that do.
 *
 * @param world The world
 * @param rule The rule entity
 * @param out Receives the ecs_entity_t, initialized
 */
static void box_pcg_productions(
    const ecs_world_t *world,
    ecs_entity_t rule,
    ecs_vec_t *out)
{
    int32_t i;
    ecs_vec_init_t(NULL, out, ecs_entity_t, 0);
    if (box_pcg_is_production(world, rule)) {
        *ecs_vec_append_t(NULL, out, ecs_entity_t) = rule;
    }

    bool ordered = ecs_has_id(world, rule, EcsOrderedChildren);
    int32_t first = ecs_vec_count(out);
    ecs_iter_t it = ecs_children(world, rule);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_is_production(world, it.entities[i])) {
                *ecs_vec_append_t(NULL, out, ecs_entity_t) = it.entities[i];
            }
        }
    }

    if (!ordered && ecs_vec_count(out) - first > 1) {
        qsort(ecs_vec_get_t(out, ecs_entity_t, first), (size_t)(ecs_vec_count(out) - first),
            sizeof(ecs_entity_t), box_entity_compare);
    }
}

/** Compile the condition of a production.
 *
 * @param world The world
 * @param p The program, which numbers the relations
 * @param e The production entity
 * @param prod The production
 */
static void box_pcg_compile_when(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_entity_t e,
    box_pcg_prod_t *prod)
{
    const PcgWhen *w = ecs_get(world, e, PcgWhen);
    const ecs_entity_t *m = w ? ecs_vec_first_t(&w->materials, ecs_entity_t) : NULL;
    const PcgRelation *rel = w ? ecs_vec_first_t(&w->relations, PcgRelation) : NULL;
    int32_t i, n = w ? ecs_vec_count(&w->materials) : 0;
    int32_t nr = w ? ecs_vec_count(&w->relations) : 0;
    if (!w) {
        goto done;
    }

    prod->has_when = true;
    prod->when = (box_pcg_when_t){
        .check_water = w->water.min > 0 || w->water.max >= 0,
        .within = w->within, .water = w->water, .claims = w->claims,
        .slope = w->slope, .height = w->height, .edge = w->edge,
        .field_range = w->field_range, .field = w->field, .material_min = w->material_min,
        .chance = w->chance, .tiles = w->tiles, .kind_edge = w->kind_edge
    };
    ecs_os_memcpy_n(prod->when.kinds, w->kinds, ecs_entity_t, 8);
    ecs_os_memcpy_n(prod->when.exclude_kinds, w->exclude_kinds, ecs_entity_t, 8);
    for (i = 0; i < n && prod->when.material_count < BOX_PCG_MATERIALS; i ++) {
        if (m[i]) {
            prod->when.materials[prod->when.material_count ++] = m[i];
        }
    }

    for (i = 0; i < nr && prod->when.relation_count < BOX_PCG_RELATIONS; i ++) {
        bool limited = (rel[i].min > 0 && isfinite(rel[i].min)) ||
            (rel[i].max > 0 && isfinite(rel[i].max));
        if (rel[i].kind && limited) {
            prod->when.relations[prod->when.relation_count ++] = (box_pcg_relation_t){
                .kind = rel[i].kind,
                .min = rel[i].min > 0 && isfinite(rel[i].min) ? rel[i].min : 0,
                .max = rel[i].max > 0 && isfinite(rel[i].max) ? rel[i].max : 0,
                .fade = rel[i].fade > 0 && isfinite(rel[i].fade) ? rel[i].fade : 0,
                .slot = p->relation_count ++,
                .index = -1
            };
        }
    }

done:
    return;
}

static int32_t box_pcg_compile_rule(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_map_t *rules,
    ecs_entity_t rule,
    uint64_t key,
    ecs_entity_t material);

/** Resolve what a production emits: a rule, compiled when it is not yet, or a prefab.
 *
 * @param world The world
 * @param p The program
 * @param rules Rule entity to its index
 * @param e The emitted entity, 0 for none
 * @param out Receives what it emits
 */
static void box_pcg_compile_emit(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_map_t *rules,
    ecs_entity_t e,
    box_pcg_emit_t *out)
{
    *out = (box_pcg_emit_t){ .rule = -1 };
    if (!e) {
        goto done;
    }

    if (!ecs_is_alive(world, e)) {
        p->invalid = true;
    } else if (ecs_has_id(world, e, PcgRule)) {
        out->rule = box_pcg_compile_rule(world, p, rules, e, 0, 0);
    } else if (ecs_has_id(world, e, EcsPrefab) || ecs_has(world, e, EcsScript) ||
        ecs_has(world, e, PcgVariants))
    {
        out->prefab = e;
    } else {
        p->invalid = true;
    }

done:
    return;
}

/** Fill a production from the components of its entity, without what it emits.
 *
 * @param world The world
 * @param p The program
 * @param e The production entity
 * @param prod The production, its op set
 */
static void box_pcg_compile_prod(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_entity_t e,
    box_pcg_prod_t *prod)
{
    const PcgScatter *sc = ecs_get(world, e, PcgScatter);
    const PcgCluster *cl = sc ? NULL : ecs_get(world, e, PcgCluster);
    const PcgPlace *pl = sc || cl ? NULL : ecs_get(world, e, PcgPlace);
    const PcgChoice *ch = sc || cl || pl ? NULL : ecs_get(world, e, PcgChoice);
    bool found = sc || cl || pl || ch;
    const PcgBand *band = found ? NULL : ecs_get(world, e, PcgBand);
    const PcgAlong *along = found || band ? NULL : ecs_get(world, e, PcgAlong);
    const PcgLots *lots = found || band || along ? NULL : ecs_get(world, e, PcgLots);
    found |= band || along || lots;
    const PcgSplit *split = found ? NULL : ecs_get(world, e, PcgSplit);
    const PcgInset *inset = found || split ? NULL : ecs_get(world, e, PcgInset);
    const PcgStamp *stamp = found || split || inset ? NULL : ecs_get(world, e, PcgStamp);
    found |= split || inset || stamp;
    const PcgGrade *grade = found ? NULL : ecs_get(world, e, PcgGrade);
    box_pcg_weight_t items[BOX_PCG_ITEMS];
    int32_t i;
    prod->entity = e;
    prod->placement = sc ? sc->placement : cl ? cl->placement : pl ? pl->placement :
        along ? along->placement : (PcgPlacement){0};
    if (band) {
        prod->op = BoxPcgBand;
        prod->band[0] = isfinite(band->from) && band->from > 0 ? (double)band->from : 0.0;
        prod->band[1] = isfinite(band->to) && band->to > 0 ? (double)band->to : 0.0;
    } else if (along) {
        prod->op = BoxPcgAlong;
        for (i = 0; i < BOX_PCG_ITEMS; i ++) {
            items[i] = (box_pcg_weight_t){0};
            if (i < BOX_PCG_ALONG_ITEMS) {
                items[i].prefab = pcg_target(along->items[i].emit);
                items[i].weight = along->items[i].weight > 0 ? along->items[i].weight : 1.0f;
                prod->lengths[i] = along->items[i].length;
            }
        }

        box_pcg_place_init(&prod->place, items, BOX_PCG_ITEMS, 0, 0, 1, 1, along->placement.sink);
        prod->along_mode = along->mode;
        prod->joint = pcg_target(along->joint);
        prod->along_spacing = along->spacing;
        prod->along_inset = isfinite(along->inset) ? along->inset : 0.0f;
        prod->along_inside = along->inside;
        prod->open_front = along->open_front;
    } else if (lots) {
        const ecs_entity_t *roads = ecs_vec_first_t(&lots->along, ecs_entity_t);
        prod->op = BoxPcgLots;
        for (i = 0; i < ecs_vec_count(&lots->along) && prod->road_count < BOX_PCG_ROADS; i ++) {
            if (roads[i]) {
                prod->roads[prod->road_count ++] = roads[i];
            }
        }

        prod->lot_width = lots->width;
        prod->lot_depth = lots->depth;
        prod->lot_width.max = prod->lot_width.max < prod->lot_width.min ?
            prod->lot_width.min : prod->lot_width.max;
        prod->lot_depth.max = prod->lot_depth.max < prod->lot_depth.min ?
            prod->lot_depth.min : prod->lot_depth.max;
        prod->setback = isfinite(lots->setback) ? lots->setback : 0.0f;
        prod->gap = lots->gap;
    } else if (split) {
        prod->op = BoxPcgSplit;
        prod->axis = split->axis;
    } else if (inset) {
        prod->op = BoxPcgInset;
        prod->inset[0] = isfinite(inset->margin) ? (double)inset->margin : 0.0;
        prod->inset[1] = isfinite(inset->front) ? (double)inset->front : 0.0;
        prod->inset[2] = isfinite(inset->back) ? (double)inset->back : 0.0;
        prod->inset[3] = isfinite(inset->sides) ? (double)inset->sides : 0.0;
    } else if (stamp) {
        prod->op = BoxPcgStamp;
        prod->stamp = *stamp;
    } else if (grade) {
        prod->op = BoxPcgGrade;
        prod->grade = *grade;
    } else if (sc) {
        prod->op = BoxPcgScatter;
        prod->density = sc->density;
        prod->spacing = sc->spacing;
        prod->mode = sc->mode;
        prod->seed = sc->seed;
        prod->range = isfinite(sc->range) && sc->range > 0 ? sc->range : 0;
    } else if (cl) {
        prod->op = BoxPcgCluster;
        prod->count_min = cl->count.min > 0 ? cl->count.min : 0;
        prod->count_max = cl->count.max;
        prod->radius = cl->radius;
    } else if (pl) {
        prod->op = BoxPcgPlace;
        for (i = 0; i < BOX_PCG_ITEMS; i ++) {
            items[i].prefab = pcg_target(pl->items[i].emit);
            items[i].weight = pl->items[i].weight;
            items[i].weight = items[i].weight == 0 ? 1.0f : items[i].weight;
        }

        box_pcg_place_init(&prod->place, items, BOX_PCG_ITEMS, pl->placement.align,
            pl->placement.yaw.max - pl->placement.yaw.min,
            pl->placement.scale.min, pl->placement.scale.max, pl->placement.sink);
        prod->place.kinds[0] = ecs_get_target(world, e, ecs_id(PcgKind), 0);
        prod->fit = pl->fit;
    } else {
        prod->op = BoxPcgChoice;
    }

    box_pcg_compile_when(world, p, e, prod);
}

/** Resolve what the productions of a rule emit, compiling the rules they name after it.
 *
 * @param world The world
 * @param p The program
 * @param rules Rule entity to its index
 * @param first Index of the first production of the rule
 * @param count Productions of the rule
 */
static void box_pcg_compile_emits(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_map_t *rules,
    int32_t first,
    int32_t count)
{
    int32_t i, k;
    for (i = first; i < first + count; i ++) {
        box_pcg_emit_t emit, options[BOX_PCG_OPTIONS];
        float weights[BOX_PCG_OPTIONS];
        int32_t n = 0;
        box_pcg_prod_t *cur = ecs_vec_get_t(&p->prods, box_pcg_prod_t, i);
        ecs_entity_t e = cur->entity, target = 0;
        box_pcg_op_t op = cur->op;
        float sizes[BOX_PCG_PARTS], flexes[BOX_PCG_PARTS];
        const PcgChoice *ch = op == BoxPcgChoice ? ecs_get(world, e, PcgChoice) : NULL;
        const PcgSplit *split = op == BoxPcgSplit ? ecs_get(world, e, PcgSplit) : NULL;
        if (op == BoxPcgScatter) {
            target = pcg_target(ecs_get(world, e, PcgScatter)->emit);
        } else if (op == BoxPcgCluster) {
            target = pcg_target(ecs_get(world, e, PcgCluster)->emit);
        } else if (op == BoxPcgBand) {
            target = ecs_get(world, e, PcgBand)->emit;
        } else if (op == BoxPcgLots) {
            target = ecs_get(world, e, PcgLots)->emit;
        } else if (op == BoxPcgInset) {
            target = ecs_get(world, e, PcgInset)->emit;
        }

        box_pcg_compile_emit(world, p, rules, target, &emit);
        for (k = 0; ch && k < BOX_PCG_OPTIONS; k ++) {
            float w = ch->options[k].weight == 0 ? 1.0f : ch->options[k].weight;
            if (ch->options[k].emit && w > 0) {
                box_pcg_compile_emit(world, p, rules, ch->options[k].emit, &options[n]);
                weights[n ++] = w;
            }
        }

        for (k = 0; split && k < BOX_PCG_PARTS; k ++) {
            const PcgSplitPart *part = &split->parts[k];
            float size = isfinite(part->size) && part->size > 0 ? part->size : 0.0f;
            float flex = isfinite(part->flex) && part->flex > 0 ? part->flex : 0.0f;
            if (part->emit || size > 0 || flex > 0) {
                box_pcg_compile_emit(world, p, rules, part->emit, &options[n]);
                sizes[n] = size;
                flexes[n] = size > 0 ? 0.0f : flex > 0 ? flex : 1.0f;
                weights[n ++] = 0;
            }
        }

        box_pcg_prod_t *prod = ecs_vec_get_t(&p->prods, box_pcg_prod_t, i);
        for (k = 0; split && k < n; k ++) {
            prod->sizes[k] = sizes[k];
            prod->flexes[k] = flexes[k];
        }

        prod->emit = emit;
        for (k = 0; k < n; k ++) {
            prod->options[k] = options[k];
            prod->weights[k] = weights[k];
            prod->option_weight += weights[k];
        }

        prod->option_count = n;
    }
}

/** Compile a rule entity and the rules its productions emit.
 *
 * @param world The world
 * @param p The program
 * @param rules Rule entity to its index
 * @param rule The rule entity
 * @param key Mixed into the id of the region the rule starts on
 * @param material The material the productions are bound to, 0 for none
 * @return Index of the rule
 */
static int32_t box_pcg_compile_rule(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_map_t *rules,
    ecs_entity_t rule,
    uint64_t key,
    ecs_entity_t material)
{
    ecs_map_val_t *found = material ? NULL : ecs_map_get(rules, rule);
    int32_t result = found ? (int32_t)*found : ecs_vec_count(&p->rules), i, first;
    ecs_vec_t entities;
    if (found) {
        goto done;
    }

    if (!material) {
        ecs_map_insert(rules, rule, (ecs_map_val_t)result);
    }

    box_pcg_productions(world, rule, &entities);
    first = box_pcg_program_rule(p, rule, key)->first;
    const ecs_entity_t *e = ecs_vec_first_t(&entities, ecs_entity_t);
    for (i = 0; i < ecs_vec_count(&entities); i ++) {
        box_pcg_prod_t *prod = box_pcg_program_prod(p, BoxPcgPlace);
        box_pcg_compile_prod(world, p, e[i], prod);
        prod->material = material;
    }

    box_pcg_compile_emits(world, p, rules, first, ecs_vec_count(&entities));
    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);

done:
    return result;
}

/** Hash the path of an entity, which stays when the entity is made again.
 *
 * @param world The world
 * @param e The entity
 * @return The hash
 */
static uint64_t box_pcg_path_hash(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    char *path = ecs_get_path(world, e);
    uint64_t result = box_hash_bytes(BOX_HASH_SEED, path, ecs_os_strlen(path));
    ecs_os_free(path);

    return result;
}

/** Compile the productions bound to the TerrainMaterials, each material a rule of its own.
 *
 * @param world The world
 * @param p The program
 * @param rules Rule entity to its index
 */
static void box_pcg_compile_materials(
    const ecs_world_t *world,
    box_pcg_program_t *p,
    ecs_map_t *rules)
{
    ecs_vec_t materials;
    int32_t i;
    ecs_vec_init_t(NULL, &materials, ecs_entity_t, 0);
    ecs_iter_t it = ecs_each(ECS_CONST_CAST(ecs_world_t*, world), TerrainMaterial);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_vec_t prods;
            box_pcg_productions(world, it.entities[i], &prods);
            if (ecs_vec_count(&prods) && !ecs_has_id(world, it.entities[i], EcsPrefab)) {
                *ecs_vec_append_t(NULL, &materials, ecs_entity_t) = it.entities[i];
            }

            ecs_vec_fini_t(NULL, &prods, ecs_entity_t);
        }
    }

    if (ecs_vec_count(&materials) > 1) {
        qsort(ecs_vec_first(&materials), (size_t)ecs_vec_count(&materials),
            sizeof(ecs_entity_t), box_entity_compare);
    }

    const ecs_entity_t *m = ecs_vec_first_t(&materials, ecs_entity_t);
    for (i = 0; i < ecs_vec_count(&materials); i ++) {
        int32_t rule = box_pcg_compile_rule(world, p, rules, m[i],
            box_pcg_path_hash(world, m[i]), m[i]);
        *ecs_vec_append_t(NULL, &p->starts, int32_t) = rule;
    }

    ecs_vec_fini_t(NULL, &materials, ecs_entity_t);
}

/** Check whether a production tests what only the dressing may read: the materials or a field
 * of the ground, or the material it is bound to.
 *
 * @param prod The production
 * @return Whether it does
 */
static bool box_pcg_reads_dressing(
    const box_pcg_prod_t *prod)
{
    return prod->material || (prod->has_when && (prod->when.material_count > 0 ||
        (prod->when.field >= 0 && prod->when.field < 4)));
}

/** Find the productions of the layout: the grades and stamps and every production whose rules
 * lead to one, and fail a production of the layout that reads what only the dressing may.
 *
 * @param world The world
 * @param p The program
 */
static void box_pcg_program_stages(
    const ecs_world_t *world,
    box_pcg_program_t *p)
{
    box_pcg_prod_t *prods = ecs_vec_first_t(&p->prods, box_pcg_prod_t);
    const box_pcg_rule_t *rules = ecs_vec_first_t(&p->rules, box_pcg_rule_t);
    int32_t i, k, n = ecs_vec_count(&p->prods), nr = ecs_vec_count(&p->rules);
    bool *layout = ecs_os_calloc_n(bool, nr ? nr : 1), changed = true;
    while (changed) {
        changed = false;
        for (i = 0; i < nr; i ++) {
            for (k = 0; k < rules[i].count && !layout[i]; k ++) {
                const box_pcg_prod_t *prod = &prods[rules[i].first + k];
                bool l = prod->op == BoxPcgGrade || prod->op == BoxPcgStamp ||
                    (prod->emit.rule >= 0 && layout[prod->emit.rule]);
                int32_t j;
                for (j = 0; j < prod->option_count && !l; j ++) {
                    l = prod->options[j].rule >= 0 && layout[prod->options[j].rule];
                }

                layout[i] = l;
                changed |= l;
            }
        }
    }

    for (i = 0; i < n; i ++) {
        box_pcg_prod_t *prod = &prods[i];
        prod->layout = prod->op == BoxPcgGrade || prod->op == BoxPcgStamp ||
            (prod->emit.rule >= 0 && layout[prod->emit.rule]);
        for (k = 0; k < prod->option_count && !prod->layout; k ++) {
            prod->layout = prod->options[k].rule >= 0 && layout[prod->options[k].rule];
        }

        p->layout |= prod->layout;
        if (prod->layout && box_pcg_reads_dressing(prod)) {
            char *path = ecs_get_path(world, prod->entity);
            ecs_err("pcg: %s emits terrain modifiers or areas and reads the materials or a "
                "field of the ground, which those change", path);
            ecs_os_free(path);
            p->invalid = true;
        }
    }

    ecs_os_free(layout);
}

/** Hash a typed emission value.
 *
 * @param w The world
 * @param h Running hash
 * @param v Typed value to hash
 * @return Updated hash
 */
static uint64_t pcg_value_hash(
    const ecs_world_t *w,
    uint64_t h,
    ecs_value_t v)
{
    ecs_entity_t t = pcg_target(v);
    h = box_hash_bytes(h, &t, sizeof(t));
    if (v.ptr && v.type != ecs_id(ecs_entity_t) && t && ecs_is_alive(w, t)) {
        char *text = ecs_ptr_to_expr(w, t, v.ptr);
        if (text) {
            h = box_hash_bytes(h, text, ecs_os_strlen(text));
            ecs_os_free(text);
        }
    }

    return h;
}

/** Hash the variants of an emitted prefab.
 *
 * @param w The world
 * @param p Compiled generation rules
 * @param h Running hash
 * @param e Entity to inspect
 * @return Updated hash
 */
static uint64_t pcg_variants_hash(
    const ecs_world_t *w,
    box_pcg_program_t *p,
    uint64_t h,
    ecs_entity_t e)
{
    uint64_t result;
    const PcgVariants *v = e && ecs_is_alive(w, e) ? ecs_get(w, e, PcgVariants) : NULL;
    if (!v) {
        result = h;
        goto done;
    }

    p->variants = true;
    int32_t count = ecs_vec_count(&v->models);
    const ecs_entity_t *models = ecs_vec_first(&v->models);
    p->invalid |= !count || ecs_get_typeid(w, e) != 0;
    for (int32_t i = 0; i < count; i++) {
        p->invalid |= !models[i] || !ecs_is_alive(w, models[i]) ||
            !ecs_has_id(w, models[i], EcsPrefab);
    }

    h = box_hash_bytes(h, &count, sizeof(count));
    result = box_hash_bytes(h, models, count * ECS_SIZEOF(ecs_entity_t));
done:
    return result;
}

/** Compute the identity of the emissions of a program.
 *
 * @param w The world
 * @param out Compiled generation rules
 * @return Emission hash
 */
static uint64_t pcg_emissions_hash(
    const ecs_world_t *w,
    box_pcg_program_t *out)
{
    uint64_t h = out->hash;
    const box_pcg_prod_t *prod = ecs_vec_first(&out->prods);
    for (int i = 0; i < ecs_vec_count(&out->prods); i++) {
        ecs_entity_t e = prod[i].entity;
        if (!e) {
            continue;
        }

        h = pcg_variants_hash(w, out, h, prod[i].emit.prefab);
        for (int j = 0; j < prod[i].option_count; j++) {
            h = pcg_variants_hash(w, out, h, prod[i].options[j].prefab);
        }

        for (int j = 0; j < BOX_PCG_ITEMS && prod[i].place.items[j].prefab; j++) {
            h = pcg_variants_hash(w, out, h, prod[i].place.items[j].prefab);
        }

        const PcgScatter *s = ecs_get(w, e, PcgScatter);
        const PcgCluster *c = ecs_get(w, e, PcgCluster);
        const PcgPlace *p = ecs_get(w, e, PcgPlace);
        const PcgAlong *a = ecs_get(w, e, PcgAlong);
        if (s || c) {
            h = pcg_value_hash(w, h, s ? s->emit : c->emit);
        } else if (p) {
            for (int j = 0; j < BOX_PCG_ITEMS; j++) {
                h = pcg_value_hash(w, h, p->items[j].emit);
            }
        } else if (a) {
            for (int j = 0; j < BOX_PCG_ALONG_ITEMS; j++) {
                h = pcg_value_hash(w, h, a->items[j].emit);
            }

            h = pcg_value_hash(w, h, a->segment);
            h = pcg_value_hash(w, h, a->joint);
            h = box_hash_bytes(h, &a->offset, sizeof(a->offset));
            h = box_hash_bytes(h, &a->jitter, sizeof(a->jitter));
            h = box_hash_bytes(h, &a->chance, sizeof(a->chance));
            h = box_hash_bytes(h, &a->caps, sizeof(a->caps));
        }
    }

    return h;
}

void box_pcg_compile(
    const ecs_world_t *world,
    const PcgArea *area,
    box_pcg_program_t *out)
{
    ecs_map_t rules;
    ecs_map_init(&rules, NULL);
    box_pcg_program_init(out);
    if (area->rule) {
        if (ecs_is_alive(world, area->rule) && ecs_has_id(world, area->rule, PcgRule)) {
            int32_t rule = box_pcg_compile_rule(world, out, &rules, area->rule, 0, 0);
            *ecs_vec_append_t(NULL, &out->starts, int32_t) = rule;
        } else {
            out->invalid = true;
        }
    }

    if (area->materials && ecs_id(TerrainMaterial)) {
        box_pcg_compile_materials(world, out, &rules);
    }

    ecs_map_fini(&rules);
    box_pcg_program_stages(world, out);
    box_pcg_program_finish(out);
    out->hash = pcg_emissions_hash(world, out);
}
