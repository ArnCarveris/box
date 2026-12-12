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
    const PcgItem *items,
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

        for (k = 0; prod->op == BoxPcgChoice && k < prod->option_count; k ++) {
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
        ecs_has(world, e, PcgPlace) || ecs_has(world, e, PcgChoice);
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
        .slope = w->slope, .height = w->height, .edge = w->edge,
        .field_range = w->field_range, .field = w->field, .material_min = w->material_min,
        .chance = w->chance
    };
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
    } else if (ecs_has_id(world, e, EcsPrefab)) {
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
    PcgItem items[BOX_PCG_ITEMS];
    int32_t i;
    prod->entity = e;
    if (sc) {
        prod->op = BoxPcgScatter;
        prod->density = sc->density;
        prod->spacing = sc->spacing;
        prod->mode = sc->mode;
        prod->seed = sc->seed;
    } else if (cl) {
        prod->op = BoxPcgCluster;
        prod->count_min = cl->count.min > 0 ? cl->count.min : 0;
        prod->count_max = cl->count.max;
        prod->radius = cl->radius;
    } else if (pl) {
        prod->op = BoxPcgPlace;
        for (i = 0; i < BOX_PCG_ITEMS; i ++) {
            items[i] = pl->items[i];
            items[i].weight = items[i].weight == 0 ? 1.0f : items[i].weight;
        }

        box_pcg_place_init(&prod->place, items, BOX_PCG_ITEMS, pl->align, pl->yaw,
            pl->scale.min, pl->scale.max, pl->sink);
        ecs_os_memcpy_n(prod->place.kinds, pl->kinds, ecs_entity_t, BOX_PCG_PLACE_KINDS);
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
        ecs_entity_t e = ecs_vec_get_t(&p->prods, box_pcg_prod_t, i)->entity;
        const PcgScatter *sc = ecs_get(world, e, PcgScatter);
        const PcgCluster *cl = sc ? NULL : ecs_get(world, e, PcgCluster);
        const PcgChoice *ch = ecs_get(world, e, PcgChoice);
        box_pcg_compile_emit(world, p, rules, sc ? sc->emit : cl ? cl->emit : 0, &emit);
        for (k = 0; ch && !sc && !cl && k < BOX_PCG_OPTIONS; k ++) {
            float w = ch->options[k].weight == 0 ? 1.0f : ch->options[k].weight;
            if (ch->options[k].emit && w > 0) {
                box_pcg_compile_emit(world, p, rules, ch->options[k].emit, &options[n]);
                weights[n ++] = w;
            }
        }

        box_pcg_prod_t *prod = ecs_vec_get_t(&p->prods, box_pcg_prod_t, i);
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
    box_pcg_program_finish(out);
}
