/**
 * @file pcg/relation.c
 * @brief Relations of the placement grammar: the kinds they measure, the strata that order the
 * productions of all areas so a relation only reads lower strata, the groups that thin cycles of
 * min relations together, the index of objects placed by hand and the invalidation of what reads
 * objects that changed.
 */

#include "pcg.h"
#include "../terrain/terrain.h"
#include "../terrain/tileset.h"
#include <math.h>
#include <stdlib.h>

/** Edge of the buckets of the index of objects placed by hand */
#define BOX_PCG_BUCKET (32.0)

/** Cells of the grid of the objects a relation gathered at most */
#define BOX_PCG_GATHER_CELLS (65536)

/** Meters that stand for no limit in a rectangle */
#define BOX_PCG_FAR (1e300)

/** An object a relation gathered for an evaluation */
typedef struct box_pcg_near_t {
    double x;                  /**< Absolute X */
    double z;                  /**< Absolute Z */
    uint64_t origin;           /**< Id of the candidate of the group it derives from */
    int32_t rank;              /**< Rank in its group of the production of the origin */
    bool group;                /**< Placed by the group of the production that measures it */
} box_pcg_near_t;

/** The objects a relation measures around the rectangle of an evaluation, in a grid */
typedef struct box_pcg_gather_t {
    bool done;                 /**< Whether it was gathered */
    double rect[4];            /**< Absolute rectangle of the grid */
    double cell;               /**< Edge of a cell */
    double reach;              /**< Greatest distance that matters, radius included */
    int32_t nx;                /**< Cells along X */
    int32_t nz;                /**< Cells along Z */
    int32_t *start;            /**< First object of each cell, nx * nz + 1 */
    box_pcg_near_t *objects;   /**< The objects by cell */
} box_pcg_gather_t;

/** A node of the graph of the productions of all areas */
typedef struct box_pcg_node_t {
    box_pcg_area_t *area;      /**< Its area */
    box_pcg_prod_t *prod;      /**< Its production */
    int32_t index;             /**< Order of the visit of Tarjan, -1 before it */
    int32_t low;               /**< Lowest index it reaches */
    int32_t scc;               /**< Its strongly connected component, -1 before it */
    bool stacked;              /**< On the stack of Tarjan */
} box_pcg_node_t;

/** An edge of the graph: from depends on to */
typedef struct box_pcg_edge_t {
    int32_t from;              /**< The node that depends */
    int32_t to;                /**< The node it depends on */
    bool relation;             /**< A relation, else from is emitted by to */
    bool max;                  /**< A relation with a max */
} box_pcg_edge_t;

/** The graph of the productions of all areas */
typedef struct box_pcg_graph_t {
    box_pcg_node_t *nodes;     /**< The nodes */
    int32_t count;             /**< Number of nodes */
    ecs_vec_t edges;           /**< box_pcg_edge_t, by from */
    int32_t *first;            /**< First edge of each node, count + 1 */
    int32_t *stack;            /**< Stack of Tarjan */
    int32_t top;               /**< Height of the stack */
    int32_t visits;            /**< Nodes visited */
    int32_t sccs;              /**< Components found */
    int32_t *strata;           /**< Stratum of each component */
    int32_t groups;            /**< Groups made */
    ecs_world_t *world;        /**< The world */
} box_pcg_graph_t;

/** Get the key of the bucket of a point.
 *
 * @param x Absolute X
 * @param z Absolute Z
 * @return The key
 */
static int64_t box_pcg_bucket_key(
    double x,
    double z)
{
    int64_t bx = (int64_t)floor(x / BOX_PCG_BUCKET), bz = (int64_t)floor(z / BOX_PCG_BUCKET);

    return (int64_t)(((uint64_t)(uint32_t)(int32_t)bx << 32) | (uint64_t)(uint32_t)(int32_t)bz);
}

void box_pcg_world_init(
    box_pcg_world_t *pw)
{
    ecs_os_memset_t(pw, 0, box_pcg_world_t);
    ecs_vec_init_t(NULL, &pw->producers, box_pcg_producer_t, 0);
    ecs_vec_init_t(NULL, &pw->next_producers, box_pcg_producer_t, 0);
    ecs_map_init(&pw->changed_rules, NULL);
    ecs_vec_init_t(NULL, &pw->areas, box_pcg_area_t*, 0);
    ecs_map_init(&pw->observers, NULL);
    ecs_map_init(&pw->hand, NULL);
    ecs_map_init(&pw->buckets, NULL);
    ecs_map_init(&pw->pending, NULL);
    ecs_map_init(&pw->emitted, NULL);
    ecs_map_init(&pw->copies, NULL);
    ecs_map_init(&pw->copy_hashes, NULL);
}

void box_pcg_world_areas_clear(
    box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&pw->areas); i ++) {
        areas[i]->pw = NULL;
    }

    ecs_vec_clear(&pw->areas);
}

void box_pcg_world_area_add(
    box_pcg_world_t *pw,
    box_pcg_area_t *a)
{
    a->pw = pw;
    *ecs_vec_append_t(NULL, &pw->areas, box_pcg_area_t*) = a;
}

void box_pcg_world_area_remove(
    box_pcg_area_t *a)
{
    box_pcg_world_t *pw = a->pw;
    int32_t i, count = pw ? ecs_vec_count(&pw->areas) : 0;
    box_pcg_area_t **areas = pw ? ecs_vec_first_t(&pw->areas, box_pcg_area_t*) : NULL;
    for (i = 0; i < count && areas[i] != a; i ++) { }
    if (i < count) {
        ecs_vec_remove_t(&pw->areas, box_pcg_area_t*, i);
    }

    a->pw = NULL;
}

/** Free the shapes of the kinds.
 *
 * @param pw The relations
 */
static void box_pcg_kinds_fini(
    box_pcg_world_t *pw)
{
    int32_t i, k;
    for (i = 0; i < pw->kind_count; i ++) {
        box_pcg_kind_t *kind = &pw->kinds[i];
        box_pcg_shape_t *s = ecs_vec_first_t(&kind->shapes, box_pcg_shape_t);
        for (k = 0; k < ecs_vec_count(&kind->shapes); k ++) {
            box_pcg_shape_fini(&s[k]);
        }

        box_pcg_kind_clear(kind);
        ecs_vec_fini_t(NULL, &kind->shapes, box_pcg_shape_t);
    }

    ecs_os_memset_n(pw->kinds, 0, box_pcg_kind_t, BOX_PCG_KINDS);
    pw->kind_count = 0;
}

/** Empty the index of objects placed by hand.
 *
 * @param pw The relations
 */
static void box_pcg_hand_clear(
    box_pcg_world_t *pw)
{
    ecs_map_iter_t it = ecs_map_iter(&pw->hand);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&pw->buckets);
    while (ecs_map_next(&it)) {
        ecs_vec_t *v = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, v, ecs_entity_t);
        ecs_os_free(v);
    }

    ecs_map_clear(&pw->hand);
    ecs_map_clear(&pw->buckets);
}

void box_pcg_world_fini(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    ecs_map_iter_t it = ecs_map_iter(&pw->observers);
    while (world && ecs_map_next(&it)) {
        ecs_entity_t o = (ecs_entity_t)ecs_map_value(&it);
        if (ecs_is_alive(world, o)) {
            ecs_delete(world, o);
        }
    }

    if (pw->watching) {
        box_terrain_watch_fini(world, &pw->inputs);
        box_terrain_watch_fini(world, &pw->looks);
        box_terrain_watch_fini(world, &pw->anchors);
        box_terrain_watch_fini(world, &pw->link);
    }

    box_pcg_kinds_fini(pw);
    box_pcg_hand_clear(pw);
    box_pcg_place_world_fini(pw);
    box_pcg_world_areas_clear(pw);
    ecs_vec_fini_t(NULL, &pw->producers, box_pcg_producer_t);
    ecs_vec_fini_t(NULL, &pw->next_producers, box_pcg_producer_t);
    ecs_map_fini(&pw->changed_rules);
    ecs_map_fini(&pw->observers);
    ecs_map_fini(&pw->hand);
    ecs_map_fini(&pw->buckets);
    ecs_map_fini(&pw->pending);
    ecs_map_fini(&pw->emitted);
    ecs_map_fini(&pw->copies);
    ecs_map_fini(&pw->copy_hashes);
    ecs_vec_fini_t(NULL, &pw->areas, box_pcg_area_t*);
}

/** Get the index of a kind entity in the link.
 *
 * @param pw The relations
 * @param e The kind entity
 * @return The index, -1 for none
 */
static int32_t box_pcg_kind_find(
    const box_pcg_world_t *pw,
    ecs_entity_t e)
{
    int32_t result = -1, i;
    for (i = 0; i < pw->kind_count && result < 0; i ++) {
        result = pw->kinds[i].entity == e ? i : -1;
    }

    return result;
}

/** Get the kinds of the tags an entity has.
 *
 * @param world The world
 * @param pw The relations
 * @param e The entity
 * @return The kinds
 */
static uint64_t box_pcg_entity_kinds(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    ecs_entity_t e)
{
    uint64_t result = 0;
    int32_t i;
    for (i = 0; e && i < pw->kind_count; i ++) {
        if (pw->kinds[i].tag && ecs_has_id(world, e, pw->kinds[i].entity)) {
            result |= 1ull << i;
        }
    }

    return result;
}

void box_pcg_link_watch(
    const ecs_world_t *world,
    box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, k, j, count = ecs_vec_count(&pw->areas);
    box_terrain_watch_t *w = &pw->link;
    for (i = 0; i < count; i ++) {
        const box_pcg_program_t *p = &areas[i]->program;
        const box_pcg_prod_t *prods = ecs_vec_first_t(&p->prods, box_pcg_prod_t);
        for (k = 0; k < ecs_vec_count(&p->prods); k ++) {
            box_terrain_watch_add(world, w, prods[k].emit.prefab);
            for (j = 0; j < BOX_PCG_ITEMS; j ++) {
                box_terrain_watch_add(world, w, prods[k].place.items[j].prefab);
            }

            for (j = 0; j < prods[k].option_count; j ++) {
                box_terrain_watch_add(world, w, prods[k].options[j].prefab);
            }

            for (j = 0; j < prods[k].when.relation_count; j ++) {
                box_terrain_watch_add(world, w, prods[k].when.relations[j].kind);
            }
        }
    }
}

uint64_t box_pcg_link_inputs(
    const ecs_world_t *world,
    const box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, k, j, count = ecs_vec_count(&pw->areas);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &pw->revision, ECS_SIZEOF(uint64_t));
    for (i = 0; i < count; i ++) {
        const box_pcg_program_t *p = &areas[i]->program;
        const box_pcg_prod_t *prods = ecs_vec_first_t(&p->prods, box_pcg_prod_t);
        h = box_hash_bytes(h, &areas[i]->entity, ECS_SIZEOF(ecs_entity_t));
        h = box_hash_bytes(h, &p->hash, ECS_SIZEOF(uint64_t));
        for (k = 0; k < ecs_vec_count(&p->prods) && pw->kind_count; k ++) {
            uint64_t m = box_pcg_entity_kinds(world, pw, prods[k].emit.prefab);
            for (j = 0; j < BOX_PCG_ITEMS; j ++) {
                m ^= box_pcg_entity_kinds(world, pw, prods[k].place.items[j].prefab) << 1;
            }

            for (j = 0; j < prods[k].option_count; j ++) {
                m ^= box_pcg_entity_kinds(world, pw, prods[k].options[j].prefab) << 2;
            }

            h = box_hash_bytes(h, &m, ECS_SIZEOF(uint64_t));
        }

        for (k = 0; k < ecs_vec_count(&p->prods); k ++) {
            for (j = 0; j < prods[k].when.relation_count; j ++) {
                ecs_entity_t e = prods[k].when.relations[j].kind;
                bool alive = e && ecs_is_alive(world, e);
                int32_t bits = alive ? ((ecs_has(world, e, PcgKind) ? 1 : 0) |
                    (ecs_id(TerrainArea) && ecs_has(world, e, TerrainArea) ? 2 : 0) |
                    (ecs_id(Biome) && ecs_has(world, e, Biome) ? 4 : 0)) : 0;
                h = box_hash_bytes(h, &bits, ECS_SIZEOF(int32_t));
            }
        }
    }

    return h;
}

/** Add a kind to the link.
 *
 * @param world The world
 * @param pw The relations
 * @param e The kind entity
 * @return Its index, -1 when the entity is not a kind or there are too many
 */
static int32_t box_pcg_kind_add(
    const ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e)
{
    int32_t result = box_pcg_kind_find(pw, e);
    const PcgKind *pk = NULL;
    bool alive = e && ecs_is_alive(world, e), area = false;
    if (result >= 0 || !alive) {
        goto done;
    }

    pk = ecs_get(world, e, PcgKind);
    area = (ecs_id(TerrainArea) && ecs_has(world, e, TerrainArea)) ||
        (ecs_id(Biome) && ecs_has(world, e, Biome));
    if (!pk && !area && !ecs_has(world, e, EcsScript)) {
        goto done;
    }

    if (pw->kind_count >= BOX_PCG_KINDS) {
        ecs_err("pcg: more than %d kinds", BOX_PCG_KINDS);
        goto done;
    }

    result = pw->kind_count ++;
    box_pcg_kind_t *kind = &pw->kinds[result];
    ecs_os_memset_t(kind, 0, box_pcg_kind_t);
    kind->entity = e;
    kind->tag = pk != NULL;
    kind->model = !pk && !area;
    kind->radius = pk && pk->radius > 0 && isfinite(pk->radius) ? pk->radius : 0;
    ecs_vec_init_t(NULL, &kind->shapes, box_pcg_shape_t, 0);
    box_pcg_kind_clear(kind);
    pw->shapes |= !kind->tag;

done:
    return result;
}

/** Get the meters a relation measures at most, the radius of its kind included.
 *
 * @param r The relation
 * @param kind Its kind
 * @return The meters
 */
static double box_pcg_relation_reach(
    const box_pcg_relation_t *r,
    const box_pcg_kind_t *kind)
{
    double d = r->max > 0 ? (double)r->max : (double)r->min;
    double f = r->fade > 0 && isfinite(r->fade) ? (double)r->fade : 0.0;
    d = isfinite(d) && d > 0 ? d : 0.0;

    return d + f + (double)kind->radius;
}

/** Resolve the kinds of the relations and of the instances of the productions of an area.
 *
 * @param world The world
 * @param pw The relations
 * @param a The area
 */
static void box_pcg_link_area_kinds(
    const ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a)
{
    box_pcg_prod_t *prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t);
    int32_t i, k, j;
    for (i = 0; i < ecs_vec_count(&a->program.prods); i ++) {
        box_pcg_prod_t *prod = &prods[i];
        uint64_t extra = 0;
        prod->stratum = 0;
        prod->group = -1;
        prod->rank = 0;
        prod->group_relation = false;
        prod->broken = false;
        for (k = 0; k < BOX_PCG_PLACE_KINDS; k ++) {
            int32_t idx = box_pcg_kind_find(pw, prod->place.kinds[k]);
            extra |= idx >= 0 && pw->kinds[idx].tag ? 1ull << idx : 0;
        }

        prod->emit.kinds = box_pcg_entity_kinds(world, pw, prod->emit.prefab);
        prod->places = prod->emit.prefab ? prod->emit.kinds : 0;
        prod->joint_kinds = prod->joint ? box_pcg_entity_kinds(world, pw, prod->joint) : 0;
        prod->places |= prod->joint_kinds;
        for (k = 0; k < BOX_PCG_ITEMS; k ++) {
            ecs_entity_t prefab = prod->place.items[k].prefab;
            prod->place.item_kinds[k] = prefab ?
                box_pcg_entity_kinds(world, pw, prefab) | extra : 0;
            prod->places |= prod->place.weight > 0 ? prod->place.item_kinds[k] : 0;
        }

        for (k = 0; k < prod->option_count; k ++) {
            prod->options[k].kinds = box_pcg_entity_kinds(world, pw, prod->options[k].prefab);
            prod->places |= prod->options[k].kinds;
        }

        for (j = 0; j < prod->when.relation_count; j ++) {
            box_pcg_relation_t *r = &prod->when.relations[j];
            r->index = box_pcg_kind_add(world, pw, r->kind);
            r->group = false;
            if (r->index < 0) {
                char *path = ecs_get_path(world, prod->entity);
                char *kind = r->kind && ecs_is_alive(world, r->kind) ?
                    ecs_get_path(world, r->kind) : NULL;
                ecs_err("pcg: a relation of %s names %s, which is not a pcg.Kind, TerrainArea "
                    "or Biome", path, kind ? kind : "nothing");
                ecs_os_free(path);
                ecs_os_free(kind);
                prod->broken = true;
                a->cyclic = true;
            }
        }
    }
}

/** Add the edges of a production that emits a rule: each production of the rule depends on it.
 *
 * @param g The graph
 * @param base Index of the first node of the area
 * @param a The area
 * @param node The node of the production
 * @param rule Index of the rule, -1 for none
 */
static void box_pcg_graph_emit(
    box_pcg_graph_t *g,
    int32_t base,
    const box_pcg_area_t *a,
    int32_t node,
    int32_t rule)
{
    int32_t i;
    if (rule >= 0) {
        const box_pcg_rule_t *r = ecs_vec_get_t(&a->program.rules, box_pcg_rule_t, rule);
        for (i = 0; i < r->count; i ++) {
            box_pcg_edge_t *e = ecs_vec_append_t(NULL, &g->edges, box_pcg_edge_t);
            *e = (box_pcg_edge_t){ .from = base + r->first + i, .to = node };
        }
    }
}

/** Order edges by the node that depends.
 *
 * @param a A box_pcg_edge_t
 * @param b A box_pcg_edge_t
 * @return Their order
 */
static int box_pcg_edge_cmp(
    const void *a,
    const void *b)
{
    const box_pcg_edge_t *ea = a, *eb = b;
    int result = (ea->from > eb->from) - (ea->from < eb->from);

    return result ? result : (ea->to > eb->to) - (ea->to < eb->to);
}

/** Build the graph of the productions of all areas.
 *
 * @param pw The relations
 * @param g Receives the graph
 */
static void box_pcg_graph_build(
    box_pcg_world_t *pw,
    box_pcg_graph_t *g)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, k, j, n = 0, count = ecs_vec_count(&pw->areas), base = 0;
    for (i = 0; i < count; i ++) {
        n += ecs_vec_count(&areas[i]->program.prods);
    }

    g->count = n;
    g->nodes = ecs_os_calloc_n(box_pcg_node_t, n ? n : 1);
    g->first = ecs_os_calloc_n(int32_t, n + 1);
    g->stack = ecs_os_calloc_n(int32_t, n ? n : 1);
    g->strata = ecs_os_calloc_n(int32_t, n ? n : 1);
    ecs_vec_init_t(NULL, &g->edges, box_pcg_edge_t, 0);
    for (i = 0; i < count; i ++) {
        box_pcg_prod_t *prods = ecs_vec_first_t(&areas[i]->program.prods, box_pcg_prod_t);
        for (k = 0; k < ecs_vec_count(&areas[i]->program.prods); k ++) {
            g->nodes[base + k] = (box_pcg_node_t){ .area = areas[i], .prod = &prods[k],
                .index = -1, .scc = -1 };
            box_pcg_graph_emit(g, base, areas[i], base + k, prods[k].emit.rule);
            for (j = 0; j < prods[k].option_count; j ++) {
                box_pcg_graph_emit(g, base, areas[i], base + k, prods[k].options[j].rule);
            }
        }

        base += ecs_vec_count(&areas[i]->program.prods);
    }

    for (i = 0; i < n; i ++) {
        const box_pcg_when_t *w = &g->nodes[i].prod->when;
        for (j = 0; j < w->relation_count; j ++) {
            int32_t idx = w->relations[j].index;
            uint64_t bit = idx >= 0 && pw->kinds[idx].tag ? 1ull << idx : 0;
            for (k = 0; k < n && bit; k ++) {
                if (g->nodes[k].prod->places & bit) {
                    box_pcg_edge_t *e = ecs_vec_append_t(NULL, &g->edges, box_pcg_edge_t);
                    *e = (box_pcg_edge_t){ .from = i, .to = k, .relation = true,
                        .max = w->relations[j].max > 0 };
                }
            }
        }
    }

    box_pcg_edge_t *edges = ecs_vec_first_t(&g->edges, box_pcg_edge_t);
    int32_t edge_count = ecs_vec_count(&g->edges);
    if (edge_count > 1) {
        qsort(edges, (size_t)edge_count, sizeof(box_pcg_edge_t), box_pcg_edge_cmp);
    }

    for (i = 0; i < edge_count; i ++) {
        g->first[edges[i].from + 1] ++;
    }

    for (i = 0; i < n; i ++) {
        g->first[i + 1] += g->first[i];
    }
}

/** Free a graph.
 *
 * @param g The graph
 */
static void box_pcg_graph_fini(
    box_pcg_graph_t *g)
{
    ecs_os_free(g->nodes);
    ecs_os_free(g->first);
    ecs_os_free(g->stack);
    ecs_os_free(g->strata);
    ecs_vec_fini_t(NULL, &g->edges, box_pcg_edge_t);
}

/** Order the nodes of a group by the path of their production, then of their area.
 *
 * @param g The graph
 * @param members Indices of the nodes, sorted
 * @param count Number of them
 */
static void box_pcg_group_rank(
    box_pcg_graph_t *g,
    int32_t *members,
    int32_t count)
{
    char **paths = ecs_os_calloc_n(char*, count);
    int32_t i, k;
    for (i = 0; i < count; i ++) {
        box_pcg_node_t *node = &g->nodes[members[i]];
        char *prod = ecs_get_path(g->world, node->prod->entity);
        char *area = ecs_get_path(g->world, node->area->entity);
        paths[i] = flecs_asprintf("%s %s", prod, area);
        ecs_os_free(prod);
        ecs_os_free(area);
    }

    for (i = 1; i < count; i ++) {
        for (k = i; k > 0 && ecs_os_strcmp(paths[k - 1], paths[k]) > 0; k --) {
            char *tp = paths[k];
            int32_t tm = members[k];
            paths[k] = paths[k - 1];
            members[k] = members[k - 1];
            paths[k - 1] = tp;
            members[k - 1] = tm;
        }
    }

    for (i = 0; i < count; i ++) {
        g->nodes[members[i]].prod->rank = i;
        ecs_os_free(paths[i]);
    }

    ecs_os_free(paths);
}

/** Report the productions of a component that cannot be ordered and stop them placing.
 *
 * @param g The graph
 * @param members Indices of the nodes
 * @param count Number of them
 * @param why What is wrong with them
 */
static void box_pcg_scc_fail(
    box_pcg_graph_t *g,
    const int32_t *members,
    int32_t count,
    const char *why)
{
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_pcg_node_t *node = &g->nodes[members[i]];
        char *path = ecs_get_path(g->world, node->prod->entity);
        if (i) {
            ecs_strbuf_appendlit(&buf, ", ");
        }

        ecs_strbuf_appendstr(&buf, path);
        ecs_os_free(path);
        node->prod->broken = true;
        node->area->cyclic = true;
    }

    char *list = ecs_strbuf_get(&buf);
    ecs_err("pcg: the relations of %s %s", list, why);
    ecs_os_free(list);
}

/** Give a strongly connected component its stratum and group, or fail it.
 *
 * @param g The graph
 * @param scc The component
 * @param members Indices of its nodes
 * @param count Number of them
 */
static void box_pcg_scc_done(
    box_pcg_graph_t *g,
    int32_t scc,
    int32_t *members,
    int32_t count)
{
    const box_pcg_edge_t *edges = ecs_vec_first_t(&g->edges, box_pcg_edge_t);
    int32_t stratum = 0, i, k;
    bool grouped = false, max = false;
    for (i = 0; i < count; i ++) {
        int32_t n = members[i];
        for (k = g->first[n]; k < g->first[n + 1]; k ++) {
            int32_t to = g->nodes[edges[k].to].scc;
            if (to == scc) {
                grouped |= edges[k].relation;
                max |= edges[k].relation && edges[k].max;
            } else {
                int32_t s = g->strata[to] + (edges[k].relation ? 1 : 0);
                stratum = s > stratum ? s : stratum;
            }
        }
    }

    g->strata[scc] = stratum;
    if (max) {
        box_pcg_scc_fail(g, members, count, "form a cycle with a max distance");
    } else if (stratum >= BOX_PCG_STRATA) {
        box_pcg_scc_fail(g, members, count, "are more than 8 strata deep");
    }

    int32_t group = grouped ? g->groups ++ : -1;
    for (i = 0; i < count; i ++) {
        box_pcg_prod_t *prod = g->nodes[members[i]].prod;
        prod->stratum = stratum;
        prod->group = group;
    }

    if (grouped) {
        box_pcg_group_rank(g, members, count);
    }
}

/** Visit a node with the algorithm of Tarjan.
 *
 * @param g The graph
 * @param v The node
 */
static void box_pcg_tarjan(
    box_pcg_graph_t *g,
    int32_t v)
{
    const box_pcg_edge_t *edges = ecs_vec_first_t(&g->edges, box_pcg_edge_t);
    box_pcg_node_t *node = &g->nodes[v];
    int32_t k;
    node->index = node->low = g->visits ++;
    g->stack[g->top ++] = v;
    node->stacked = true;
    for (k = g->first[v]; k < g->first[v + 1]; k ++) {
        box_pcg_node_t *w = &g->nodes[edges[k].to];
        if (w->index < 0) {
            box_pcg_tarjan(g, edges[k].to);
            node->low = w->low < node->low ? w->low : node->low;
        } else if (w->stacked) {
            node->low = w->index < node->low ? w->index : node->low;
        }
    }

    if (node->low == node->index) {
        int32_t scc = g->sccs ++, end = g->top, w;
        do {
            w = g->stack[-- g->top];
            g->nodes[w].stacked = false;
            g->nodes[w].scc = scc;
        } while (w != v);

        int32_t count = end - g->top;
        int32_t *members = ecs_os_malloc_n(int32_t, count);
        ecs_os_memcpy_n(members, &g->stack[g->top], int32_t, count);
        box_pcg_scc_done(g, scc, members, count);
        ecs_os_free(members);
    }
}

/** Mark the relations that measure a kind placed in the group of their production.
 *
 * @param pw The relations
 * @param g The graph, its components found
 */
static void box_pcg_group_relations(
    const box_pcg_world_t *pw,
    box_pcg_graph_t *g)
{
    int32_t i, j, k;
    for (i = 0; i < g->count; i ++) {
        box_pcg_prod_t *prod = g->nodes[i].prod;
        for (j = 0; j < prod->when.relation_count && prod->group >= 0; j ++) {
            box_pcg_relation_t *r = &prod->when.relations[j];
            uint64_t bit = r->index >= 0 && pw->kinds[r->index].tag ? 1ull << r->index : 0;
            for (k = 0; k < g->count && bit && !r->group; k ++) {
                r->group = g->nodes[k].scc == g->nodes[i].scc &&
                    (g->nodes[k].prod->places & bit) != 0;
            }

            prod->group_relation |= r->group;
        }
    }
}

/** Sum up the link of an area: what it places and measures, its strata and its hash.
 *
 * @param pw The relations
 * @param a The area
 */
static void box_pcg_link_area_done(
    box_pcg_world_t *pw,
    box_pcg_area_t *a)
{
    const box_pcg_prod_t *prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t);
    int32_t i, j;
    uint64_t h = BOX_HASH_SEED;
    for (i = 0; i < ecs_vec_count(&a->program.prods); i ++) {
        const box_pcg_prod_t *prod = &prods[i];
        a->places |= prod->broken ? 0 : prod->places;
        a->strata = prod->stratum > a->strata ? prod->stratum : a->strata;
        for (j = 0; j < prod->when.relation_count; j ++) {
            const box_pcg_relation_t *r = &prod->when.relations[j];
            double reach;
            if (r->index < 0) {
                continue;
            }

            a->relates |= 1ull << r->index;
            reach = box_pcg_relation_reach(r, &pw->kinds[r->index]);
            a->reach = reach > a->reach ? reach : a->reach;
            pw->kinds[r->index].reach = reach > pw->kinds[r->index].reach ?
                reach : pw->kinds[r->index].reach;
            const box_pcg_kind_t *kind = &pw->kinds[r->index];
            h = box_hash_bytes(h, r, ECS_SIZEOF(box_pcg_relation_t));
            h = box_hash_bytes(h, &kind->tag, ECS_SIZEOF(bool));
            h = box_hash_bytes(h, &kind->model, ECS_SIZEOF(bool));
            h = box_hash_bytes(h, &kind->radius, ECS_SIZEOF(float));
        }

        h = box_hash_bytes(h, &prod->stratum, ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, &prod->group, ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, &prod->rank, ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, &prod->broken, ECS_SIZEOF(bool));
        h = box_hash_bytes(h, &prod->places, ECS_SIZEOF(uint64_t));
        h = box_hash_bytes(h, prod->place.item_kinds, ECS_SIZEOF(prod->place.item_kinds));
        h = box_hash_bytes(h, &prod->emit.kinds, ECS_SIZEOF(uint64_t));
    }

    a->link = h;
}

/** Push the entities of a kind tag to the pending entities of the index.
 *
 * @param world The world
 * @param pw The relations
 * @param tag The kind tag
 */
static void box_pcg_hand_scan(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t tag)
{
    int32_t i;
    ecs_iter_t it = ecs_each_id(world, tag);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_map_ensure(&pw->pending, it.entities[i]);
        }
    }
}

/** Remember the entities whose kinds or place may have changed.
 *
 * @param it The iterator, its ctx the relations
 */
static void box_pcg_hand_event(
    ecs_iter_t *it)
{
    box_pcg_world_t *pw = it->ctx;
    int32_t i;
    if (!ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            ecs_map_ensure(&pw->pending, it->entities[i]);
        }
    }
}

/** Make the observers of the kind tags that have none and delete those of tags that are no
 * longer kinds.
 *
 * @param world The world
 * @param pw The relations
 */
static void box_pcg_link_observers(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    ecs_vec_t stale;
    int32_t i;
    ecs_vec_init_t(NULL, &stale, ecs_entity_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&pw->observers);
    while (ecs_map_next(&it)) {
        int32_t idx = box_pcg_kind_find(pw, (ecs_entity_t)ecs_map_key(&it));
        if (idx < 0 || !pw->kinds[idx].tag) {
            *ecs_vec_append_t(NULL, &stale, ecs_entity_t) = (ecs_entity_t)ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&stale); i ++) {
        ecs_entity_t tag = *ecs_vec_get_t(&stale, ecs_entity_t, i);
        ecs_entity_t o = (ecs_entity_t)ecs_map_get_deref(&pw->observers, ecs_entity_t, tag);
        if (o && ecs_is_alive(world, o)) {
            ecs_delete(world, o);
        }

        ecs_map_remove(&pw->observers, tag);
    }

    ecs_vec_fini_t(NULL, &stale, ecs_entity_t);
    for (i = 0; i < pw->kind_count && pw->active; i ++) {
        ecs_entity_t tag = pw->kinds[i].entity;
        if (!pw->kinds[i].tag || ecs_map_get(&pw->observers, tag)) {
            continue;
        }

        ecs_entity_t o = ecs_observer(world, {
            .query.terms = {{ .id = tag }, { .id = ecs_id(Position) }},
            .events = { EcsOnAdd, EcsOnRemove, EcsOnSet },
            .callback = box_pcg_hand_event,
            .ctx = pw
        });
        ecs_map_insert(&pw->observers, tag, (ecs_map_val_t)o);
    }
}

void box_pcg_link(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    box_pcg_graph_t g = { .world = world };
    box_pcg_kind_t carried[BOX_PCG_KINDS];
    int32_t i, k, carried_count = pw->kind_count, count = ecs_vec_count(&pw->areas);
    ecs_os_memcpy_n(carried, pw->kinds, box_pcg_kind_t, carried_count);
    for (i = 0; i < carried_count; i ++) {
        pw->kinds[i].instances = (ecs_vec_t){0};
    }

    box_pcg_kinds_fini(pw);
    pw->active = false;
    pw->shapes = false;
    ecs_iter_t it = ecs_each(world, PcgKind);
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (!ecs_has_id(world, it.entities[i], EcsPrefab) &&
                !ecs_has_id(world, it.entities[i], EcsDisabled))
            {
                box_pcg_kind_add(world, pw, it.entities[i]);
            }
        }
    }

    for (i = 0; i < count; i ++) {
        areas[i]->places = areas[i]->relates = 0;
        areas[i]->reach = 0;
        areas[i]->strata = 0;
        areas[i]->cyclic = false;
        pw->active |= areas[i]->program.relation_count > 0;
        box_pcg_link_area_kinds(world, pw, areas[i]);
    }

    box_pcg_graph_build(pw, &g);
    for (i = 0; i < g.count; i ++) {
        if (g.nodes[i].index < 0) {
            box_pcg_tarjan(&g, i);
        }
    }

    box_pcg_group_relations(pw, &g);
    box_pcg_graph_fini(&g);
    for (i = 0; i < pw->kind_count; i ++) {
        for (k = 0; k < carried_count && !pw->kinds[i].tag; k ++) {
            if (carried[k].entity == pw->kinds[i].entity && !carried[k].tag) {
                if (pw->kinds[i].model && carried[k].model) {
                    pw->kinds[i].instances = carried[k].instances;
                    carried[k].instances = (ecs_vec_t){0};
                }

                pw->kinds[i].shape_hash = carried[k].shape_hash;
                ecs_os_memcpy_n(pw->kinds[i].bounds, carried[k].bounds, double, 4);
            }
        }
    }

    for (i = 0; i < count; i ++) {
        box_pcg_link_area_done(pw, areas[i]);
    }

    for (i = 0; i < carried_count; i ++) {
        box_pcg_kind_clear(&carried[i]);
    }

    bool same_tags = true;
    for (i = 0; i < carried_count || i < pw->kind_count; i ++) {
        ecs_entity_t old = i < carried_count && carried[i].tag ? carried[i].entity : 0;
        ecs_entity_t now = i < pw->kind_count && pw->kinds[i].tag ? pw->kinds[i].entity : 0;
        if (old != now) {
            same_tags = false;
            break;
        }
    }

    box_pcg_link_observers(world, pw);
    for (i = 0; i < pw->kind_count && pw->active; i ++) {
        if (pw->kinds[i].tag) {
            box_pcg_hand_scan(world, pw, pw->kinds[i].entity);
        }
    }

    if (!same_tags) {
        double all[4] = { -BOX_PCG_FAR, -BOX_PCG_FAR, BOX_PCG_FAR, BOX_PCG_FAR };
        ecs_vec_t keep = pw->areas;
        box_pcg_hand_clear(pw);
        ecs_vec_init_t(NULL, &pw->areas, box_pcg_area_t*, 0);
        box_pcg_hand_update(world, pw);
        ecs_vec_fini_t(NULL, &pw->areas, box_pcg_area_t*);
        pw->areas = keep;
        for (i = 0; i < count; i ++) {
            box_pcg_area_touch(areas[i], all);
        }
    }

    if (!pw->active) {
        box_pcg_hand_clear(pw);
        ecs_map_clear(&pw->pending);
    }
}

/** Take an object out of the bucket it is in.
 *
 * @param pw The relations
 * @param e The entity
 * @param h Its entry
 */
static void box_pcg_bucket_remove(
    box_pcg_world_t *pw,
    ecs_entity_t e,
    const box_pcg_hand_t *h)
{
    ecs_vec_t *v = ecs_map_get_deref(&pw->buckets, ecs_vec_t, h->bucket);
    int32_t i;
    for (i = 0; v && i < ecs_vec_count(v); i ++) {
        if (*ecs_vec_get_t(v, ecs_entity_t, i) == e) {
            ecs_vec_remove_t(v, ecs_entity_t, i);
            break;
        }
    }

    if (v && !ecs_vec_count(v)) {
        ecs_vec_fini_t(NULL, v, ecs_entity_t);
        ecs_os_free(v);
        ecs_map_remove(&pw->buckets, h->bucket);
    }
}

/** Put an object in its bucket.
 *
 * @param pw The relations
 * @param e The entity
 * @param h Its entry
 */
static void box_pcg_bucket_add(
    box_pcg_world_t *pw,
    ecs_entity_t e,
    const box_pcg_hand_t *h)
{
    ecs_vec_t *v = ecs_map_get_deref(&pw->buckets, ecs_vec_t, h->bucket);
    if (!v) {
        v = ecs_os_calloc_t(ecs_vec_t);
        ecs_vec_init_t(NULL, v, ecs_entity_t, 0);
        ecs_map_insert_ptr(&pw->buckets, h->bucket, v);
    }

    *ecs_vec_append_t(NULL, v, ecs_entity_t) = e;
}

/** Bring the entry of an entity in the index up to date.
 *
 * @param world The world
 * @param pw The relations
 * @param e The entity
 */
static void box_pcg_hand_check(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    ecs_entity_t e)
{
    box_pcg_hand_t *old = ecs_map_get_deref(&pw->hand, box_pcg_hand_t, e);
    box_pcg_hand_t now = {0};
    bool alive = ecs_is_alive(world, e) && !ecs_has_id(world, e, EcsPrefab) &&
        !ecs_has_id(world, e, EcsDisabled) && !ecs_has_id(world, e, PcgPlaced) &&
        ecs_has(world, e, Position);
    if (alive) {
        WorldTransform t;
        box_terrain_transform(world, e, &t);
        now.x = t.position[0];
        now.z = t.position[2];
        now.kinds = box_pcg_entity_kinds(world, pw, e);
        now.bucket = box_pcg_bucket_key(now.x, now.z);
    }

    if (old && old->x == now.x && old->z == now.z && old->kinds == now.kinds) {
        goto done;
    }

    if (old) {
        double r[4] = { old->x, old->z, old->x, old->z };
        box_pcg_changed(pw, old->kinds, r);
        box_pcg_bucket_remove(pw, e, old);
        ecs_os_free(old);
        ecs_map_remove(&pw->hand, e);
    }

    if (now.kinds) {
        double r[4] = { now.x, now.z, now.x, now.z };
        box_pcg_hand_t *h = ecs_os_malloc_t(box_pcg_hand_t);
        *h = now;
        ecs_map_insert_ptr(&pw->hand, e, h);
        box_pcg_bucket_add(pw, e, h);
        box_pcg_changed(pw, now.kinds, r);
    }

done:
    return;
}

void box_pcg_hand_update(
    ecs_world_t *world,
    box_pcg_world_t *pw)
{
    ecs_vec_t entities;
    int32_t i;
    if (!ecs_map_count(&pw->pending)) {
        goto done;
    }

    ecs_vec_init_t(NULL, &entities, ecs_entity_t, (int32_t)ecs_map_count(&pw->pending));
    ecs_map_iter_t it = ecs_map_iter(&pw->pending);
    while (ecs_map_next(&it)) {
        *ecs_vec_append_t(NULL, &entities, ecs_entity_t) = (ecs_entity_t)ecs_map_key(&it);
    }

    ecs_map_clear(&pw->pending);
    for (i = 0; i < ecs_vec_count(&entities); i ++) {
        box_pcg_hand_check(world, pw, *ecs_vec_get_t(&entities, ecs_entity_t, i));
    }

    ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
done:
    return;
}

/** Add the shape of a TerrainArea to an area kind.
 *
 * @param world The world
 * @param kind The kind
 * @param e The TerrainArea entity
 */
static void box_pcg_kind_shape(
    const ecs_world_t *world,
    box_pcg_kind_t *kind,
    ecs_entity_t e)
{
    const TerrainArea *ta = ecs_get(world, e, TerrainArea);
    box_pcg_shape_t *s = ecs_vec_append_t(NULL, &kind->shapes, box_pcg_shape_t);
    if (!box_pcg_shape_init(world, ta->shape ? ta->shape : e, ta->width, s)) {
        box_pcg_shape_fini(s);
        ecs_vec_remove_last(&kind->shapes);
    } else {
        kind->bounds[0] = s->bounds[0] < kind->bounds[0] ? s->bounds[0] : kind->bounds[0];
        kind->bounds[1] = s->bounds[1] < kind->bounds[1] ? s->bounds[1] : kind->bounds[1];
        kind->bounds[2] = s->bounds[2] > kind->bounds[2] ? s->bounds[2] : kind->bounds[2];
        kind->bounds[3] = s->bounds[3] > kind->bounds[3] ? s->bounds[3] : kind->bounds[3];
    }
}

/** Get the TerrainArea entities of an area kind in order.
 *
 * @param world The world
 * @param kind The kind
 * @param out Receives the ecs_entity_t, initialized
 */
static void box_pcg_kind_areas(
    const ecs_world_t *world,
    const box_pcg_kind_t *kind,
    ecs_vec_t *out)
{
    int32_t i;
    ecs_vec_init_t(NULL, out, ecs_entity_t, 0);
    if (ecs_has(world, kind->entity, TerrainArea)) {
        *ecs_vec_append_t(NULL, out, ecs_entity_t) = kind->entity;
    } else {
        ecs_iter_t it = ecs_each(ECS_CONST_CAST(ecs_world_t*, world), TerrainArea);
        while (ecs_each_next(&it)) {
            const TerrainArea *ta = ecs_field(&it, TerrainArea, 0);
            for (i = 0; i < it.count; i ++) {
                if (ta[i].biome == kind->entity) {
                    *ecs_vec_append_t(NULL, out, ecs_entity_t) = it.entities[i];
                }
            }
        }

        if (ecs_vec_count(out) > 1) {
            qsort(ecs_vec_first(out), (size_t)ecs_vec_count(out), sizeof(ecs_entity_t),
                box_entity_compare);
        }
    }
}

void box_pcg_kinds_refresh(
    const ecs_world_t *world,
    box_pcg_world_t *pw)
{
    int32_t i, k;
    for (i = 0; i < pw->kind_count && pw->shapes && pw->active; i ++) {
        box_pcg_kind_t *kind = &pw->kinds[i];
        ecs_vec_t areas;
        uint64_t h = BOX_HASH_SEED + 1;
        if (kind->tag || !ecs_is_alive(world, kind->entity)) {
            continue;
        }

        if (kind->model) {
            box_pcg_kind_refresh(world, pw, i);
            continue;
        }

        box_pcg_kind_areas(world, kind, &areas);
        const ecs_entity_t *e = ecs_vec_first_t(&areas, ecs_entity_t);
        for (k = 0; k < ecs_vec_count(&areas); k ++) {
            const TerrainArea *ta = ecs_get(world, e[k], TerrainArea);
            ecs_entity_t shape = ta->shape ? ta->shape : e[k];
            h = box_hash_bytes(h, &e[k], ECS_SIZEOF(ecs_entity_t));
            h = box_hash_bytes(h, &ta->width, ECS_SIZEOF(float));
            h = ecs_is_alive(world, shape) ? box_terrain_shape_hash(world, shape, h) : h;
        }

        if (h != kind->shape_hash || !kind->measured) {
            double before[4] = { kind->bounds[0], kind->bounds[1], kind->bounds[2],
                kind->bounds[3] };
            bool moved = kind->shape_hash && h != kind->shape_hash;
            box_pcg_shape_t *s = ecs_vec_first_t(&kind->shapes, box_pcg_shape_t);
            for (k = 0; k < ecs_vec_count(&kind->shapes); k ++) {
                box_pcg_shape_fini(&s[k]);
            }

            ecs_vec_clear(&kind->shapes);
            kind->bounds[0] = kind->bounds[1] = BOX_PCG_FAR;
            kind->bounds[2] = kind->bounds[3] = -BOX_PCG_FAR;
            for (k = 0; k < ecs_vec_count(&areas); k ++) {
                box_pcg_kind_shape(world, kind, e[k]);
            }

            if (moved) {
                double r[4] = {
                    before[0] < kind->bounds[0] ? before[0] : kind->bounds[0],
                    before[1] < kind->bounds[1] ? before[1] : kind->bounds[1],
                    before[2] > kind->bounds[2] ? before[2] : kind->bounds[2],
                    before[3] > kind->bounds[3] ? before[3] : kind->bounds[3]
                };
                box_pcg_changed(pw, 1ull << i, r);
            }

            kind->shape_hash = h;
            kind->measured = true;
        }

        ecs_vec_fini_t(NULL, &areas, ecs_entity_t);
    }
}

/** Check whether two rectangles overlap.
 *
 * @param a The first rectangle
 * @param b The second rectangle
 * @return Whether they do
 */
static bool box_pcg_rect_overlap(
    const double a[4],
    const double b[4])
{
    return a[0] <= b[2] && b[0] <= a[2] && a[1] <= b[3] && b[1] <= a[3];
}

void box_pcg_changed(
    box_pcg_world_t *pw,
    uint64_t kinds,
    const double rect[4])
{
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    int32_t i, k, round, count = ecs_vec_count(&pw->areas);
    uint64_t *masks = ecs_os_calloc_n(uint64_t, count + 1);
    uint64_t *next_masks = ecs_os_calloc_n(uint64_t, count + 1);
    double *rects = ecs_os_calloc_n(double, 4 * (count + 1));
    double *next_rects = ecs_os_calloc_n(double, 4 * (count + 1));
    int32_t sources = 1;
    pw->epoch ++;
    masks[0] = kinds;
    ecs_os_memcpy_n(rects, rect, double, 4);
    for (round = 0; round < BOX_PCG_STRATA && sources && kinds; round ++) {
        int32_t next = 0;
        for (i = 0; i < count; i ++) {
            box_pcg_area_t *a = areas[i];
            double r[4] = { BOX_PCG_FAR, BOX_PCG_FAR, -BOX_PCG_FAR, -BOX_PCG_FAR };
            bool hit = false;
            for (k = 0; k < sources; k ++) {
                const double *src = &rects[4 * k];
                if (a->relates & masks[k]) {
                    r[0] = src[0] < r[0] ? src[0] : r[0];
                    r[1] = src[1] < r[1] ? src[1] : r[1];
                    r[2] = src[2] > r[2] ? src[2] : r[2];
                    r[3] = src[3] > r[3] ? src[3] : r[3];
                    hit = true;
                }
            }

            if (!hit) {
                continue;
            }

            double grow = a->reach + a->program.margin;
            r[0] -= grow;
            r[1] -= grow;
            r[2] += grow;
            r[3] += grow;
            box_pcg_area_touch(a, r);
            if (a->places) {
                next_masks[next] = a->places;
                ecs_os_memcpy_n(&next_rects[4 * next], r, double, 4);
                next ++;
            }
        }

        uint64_t *tm = masks;
        double *tr = rects;
        masks = next_masks;
        rects = next_rects;
        next_masks = tm;
        next_rects = tr;
        sources = next;
    }

    ecs_os_free(masks);
    ecs_os_free(next_masks);
    ecs_os_free(rects);
    ecs_os_free(next_rects);
}

void box_pcg_eval_fini(
    box_pcg_eval_t *ev)
{
    int32_t i;
    for (i = 0; ev->gathered && i < ev->program->relation_count; i ++) {
        ecs_os_free(ev->gathered[i].start);
        ecs_os_free(ev->gathered[i].objects);
    }

    box_pcg_model_cache_fini(ev);
    ecs_os_free(ev->gathered);
    ev->gathered = NULL;
}

void box_pcg_hand_find(
    const box_pcg_world_t *pw,
    uint64_t kinds,
    const double r[4],
    ecs_vec_t *out)
{
    int64_t bx0 = (int64_t)floor(r[0] / BOX_PCG_BUCKET);
    int64_t bx1 = (int64_t)floor(r[2] / BOX_PCG_BUCKET);
    int64_t bz0 = (int64_t)floor(r[1] / BOX_PCG_BUCKET);
    int64_t bz1 = (int64_t)floor(r[3] / BOX_PCG_BUCKET);
    int64_t bx, bz;
    int32_t i;
    bool scan = (double)(bx1 - bx0 + 1) * (double)(bz1 - bz0 + 1) >
        (double)ecs_map_count(&pw->buckets);
    if (scan) {
        ecs_map_iter_t it = ecs_map_iter(&pw->hand);
        while (ecs_map_next(&it)) {
            const box_pcg_hand_t *h = ecs_map_ptr(&it);
            if (h->kinds & kinds) {
                *ecs_vec_append_t(NULL, out, const box_pcg_hand_t*) = h;
            }
        }

        goto done;
    }

    for (bz = bz0; bz <= bz1; bz ++) {
        for (bx = bx0; bx <= bx1; bx ++) {
            int64_t key = box_pcg_bucket_key(((double)bx + 0.5) * BOX_PCG_BUCKET,
                ((double)bz + 0.5) * BOX_PCG_BUCKET);
            const ecs_vec_t *v = ecs_map_get_deref(&pw->buckets, ecs_vec_t, key);
            const ecs_entity_t *e = v ? ecs_vec_first_t(v, ecs_entity_t) : NULL;
            for (i = 0; v && i < ecs_vec_count(v); i ++) {
                const box_pcg_hand_t *h = ecs_map_get_deref(&pw->hand, box_pcg_hand_t, e[i]);
                if (h && (h->kinds & kinds)) {
                    *ecs_vec_append_t(NULL, out, const box_pcg_hand_t*) = h;
                }
            }
        }
    }

done:
    return;
}

/** Add the objects placed by hand of a kind within a rectangle.
 *
 * @param pw The relations
 * @param bit The bit of the kind
 * @param r The rectangle
 * @param out Receives box_pcg_near_t, appended
 */
static void box_pcg_gather_hand(
    const box_pcg_world_t *pw,
    uint64_t bit,
    const double r[4],
    ecs_vec_t *out)
{
    ecs_vec_t found;
    int32_t i;
    ecs_vec_init_t(NULL, &found, const box_pcg_hand_t*, 0);
    box_pcg_hand_find(pw, bit, r, &found);
    const box_pcg_hand_t **h = ecs_vec_first_t(&found, const box_pcg_hand_t*);
    for (i = 0; i < ecs_vec_count(&found); i ++) {
        if (h[i]->x >= r[0] && h[i]->x <= r[2] && h[i]->z >= r[1] && h[i]->z <= r[3]) {
            *ecs_vec_append_t(NULL, out, box_pcg_near_t) = (box_pcg_near_t){ h[i]->x, h[i]->z };
        }
    }

    ecs_vec_fini_t(NULL, &found, const box_pcg_hand_t*);
}

/** Sort gathered objects into the cells of a grid.
 *
 * @param gt The gathered objects, its rect and reach set
 * @param objects The box_pcg_near_t
 */
static void box_pcg_gather_grid(
    box_pcg_gather_t *gt,
    const ecs_vec_t *objects)
{
    const box_pcg_near_t *o = ecs_vec_first_t(objects, box_pcg_near_t);
    int32_t n = ecs_vec_count(objects), i, cells;
    double w = gt->rect[2] - gt->rect[0], d = gt->rect[3] - gt->rect[1];
    gt->cell = gt->reach > 1.0 ? gt->reach : 1.0;
    while ((w / gt->cell + 1.0) * (d / gt->cell + 1.0) > BOX_PCG_GATHER_CELLS) {
        gt->cell *= 2.0;
    }

    gt->nx = (int32_t)(w / gt->cell) + 1;
    gt->nz = (int32_t)(d / gt->cell) + 1;
    cells = gt->nx * gt->nz;
    gt->start = ecs_os_calloc_n(int32_t, cells + 1);
    gt->objects = ecs_os_malloc_n(box_pcg_near_t, n ? n : 1);
    int32_t *cell_of = ecs_os_malloc_n(int32_t, n ? n : 1);
    for (i = 0; i < n; i ++) {
        int32_t cx = (int32_t)((o[i].x - gt->rect[0]) / gt->cell);
        int32_t cz = (int32_t)((o[i].z - gt->rect[1]) / gt->cell);
        cx = cx < 0 ? 0 : cx >= gt->nx ? gt->nx - 1 : cx;
        cz = cz < 0 ? 0 : cz >= gt->nz ? gt->nz - 1 : cz;
        cell_of[i] = cz * gt->nx + cx;
        gt->start[cell_of[i] + 1] ++;
    }

    for (i = 0; i < cells; i ++) {
        gt->start[i + 1] += gt->start[i];
    }

    int32_t *fill = ecs_os_malloc_n(int32_t, cells);
    ecs_os_memcpy_n(fill, gt->start, int32_t, cells);
    for (i = 0; i < n; i ++) {
        gt->objects[fill[cell_of[i]] ++] = o[i];
    }

    ecs_os_free(fill);
    ecs_os_free(cell_of);
}

/** Gather the objects a relation of a production measures around the rectangle of an
 * evaluation, once per evaluation.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param r The relation
 * @return The gathered objects
 */
static box_pcg_gather_t* box_pcg_gather(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_relation_t *r)
{
    box_pcg_world_t *pw = ev->pw;
    box_pcg_area_t **areas = ecs_vec_first_t(&pw->areas, box_pcg_area_t*);
    const box_pcg_kind_t *kind = &pw->kinds[r->index];
    uint64_t bit = 1ull << r->index;
    int32_t i, k, limit = r->group ? prod->stratum + 1 : prod->stratum;
    int32_t group = r->group ? prod->group : -1;
    ecs_vec_t objects, found;
    if (!ev->gathered) {
        ev->gathered = ecs_os_calloc_n(box_pcg_gather_t, ev->program->relation_count);
    }

    box_pcg_gather_t *gt = &ev->gathered[r->slot];
    if (gt->done) {
        goto done;
    }

    gt->done = true;
    gt->reach = box_pcg_relation_reach(r, kind);
    gt->rect[0] = ev->rect[0] - gt->reach;
    gt->rect[1] = ev->rect[1] - gt->reach;
    gt->rect[2] = ev->rect[2] + gt->reach;
    gt->rect[3] = ev->rect[3] + gt->reach;
    ecs_vec_init_t(NULL, &objects, box_pcg_near_t, 0);
    ecs_vec_init_t(NULL, &found, box_pcg_object_t, 0);
    box_pcg_gather_hand(pw, bit, gt->rect, &objects);
    for (i = 0; i < ecs_vec_count(&pw->areas); i ++) {
        if (!(areas[i]->places & bit)) {
            continue;
        }

        ecs_vec_clear(&found);
        if (!box_pcg_area_objects(pw, areas[i], gt->rect, limit, group, &found)) {
            ev->failed = true;
        }

        const box_pcg_object_t *o = ecs_vec_first_t(&found, box_pcg_object_t);
        for (k = 0; k < ecs_vec_count(&found); k ++) {
            if ((o[k].kinds & bit) && o[k].stratum < limit && o[k].x >= gt->rect[0] &&
                o[k].x <= gt->rect[2] && o[k].z >= gt->rect[1] && o[k].z <= gt->rect[3])
            {
                *ecs_vec_append_t(NULL, &objects, box_pcg_near_t) = (box_pcg_near_t){
                    .x = o[k].x, .z = o[k].z, .origin = o[k].origin, .rank = o[k].rank,
                    .group = r->group && o[k].group == prod->group
                };
            }
        }
    }

    box_pcg_gather_grid(gt, &objects);
    ecs_vec_fini_t(NULL, &objects, box_pcg_near_t);
    ecs_vec_fini_t(NULL, &found, box_pcg_object_t);
done:
    return gt;
}

/** Check whether an object of a group thins a candidate: it has a higher priority, the lower
 * rank first, then the higher hash of the origin.
 *
 * @param o The object
 * @param origin Origin of the candidate
 * @param rank Rank of the candidate
 * @return Whether it does
 */
static bool box_pcg_higher(
    const box_pcg_near_t *o,
    uint64_t origin,
    int32_t rank)
{
    bool result = o->rank < rank;
    if (o->rank == rank) {
        uint64_t a = box_pcg_hash(o->origin, BOX_PCG_SALT_RANK, 0);
        uint64_t b = box_pcg_hash(origin, BOX_PCG_SALT_RANK, 0);
        result = a != b ? a > b : o->origin > origin;
    }

    return result;
}

/** Get the weight of a relation to a kind of objects at a point.
 *
 * @param ev The evaluation
 * @param prod The production
 * @param r The relation
 * @param elem The point
 * @return The weight, negative while a lower stratum waits for the ground
 */
static float box_pcg_relation_objects(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_relation_t *r,
    const box_pcg_elem_t *elem)
{
    const box_pcg_kind_t *kind = &ev->pw->kinds[r->index];
    box_pcg_gather_t *gt = box_pcg_gather(ev, prod, r);
    PcgRange range = { r->min, r->max > 0 ? r->max : -1.0f, r->fade };
    PcgRange least = { r->min, -1.0f, r->fade };
    uint64_t origin = elem->origin ? elem->origin : elem->id;
    int32_t rank = elem->origin ? elem->rank : prod->rank, cx, cz;
    double nearest = 1e30;
    float group = 1.0f, result = -1.0f;
    if (ev->failed) {
        goto done;
    }

    int32_t x0 = (int32_t)floor((elem->x - gt->reach - gt->rect[0]) / gt->cell);
    int32_t x1 = (int32_t)floor((elem->x + gt->reach - gt->rect[0]) / gt->cell);
    int32_t z0 = (int32_t)floor((elem->z - gt->reach - gt->rect[1]) / gt->cell);
    int32_t z1 = (int32_t)floor((elem->z + gt->reach - gt->rect[1]) / gt->cell);
    x0 = x0 < 0 ? 0 : x0;
    z0 = z0 < 0 ? 0 : z0;
    x1 = x1 >= gt->nx ? gt->nx - 1 : x1;
    z1 = z1 >= gt->nz ? gt->nz - 1 : z1;
    for (cz = z0; cz <= z1; cz ++) {
        for (cx = x0; cx <= x1; cx ++) {
            int32_t c = cz * gt->nx + cx, k;
            for (k = gt->start[c]; k < gt->start[c + 1]; k ++) {
                const box_pcg_near_t *o = &gt->objects[k];
                double dx = o->x - elem->x, dz = o->z - elem->z;
                double d = sqrt(dx * dx + dz * dz) - (double)kind->radius;
                d = d > 0 ? d : 0;
                if (d > gt->reach) {
                    continue;
                }

                if (!o->group) {
                    nearest = d < nearest ? d : nearest;
                } else if (o->origin != origin && box_pcg_higher(o, origin, rank)) {
                    float w = box_pcg_range_weight(&least, (float)d);
                    group = w < group ? w : group;
                }
            }
        }
    }

    result = box_pcg_range_weight(&range, (float)nearest) * group;
done:
    return result;
}

float box_pcg_relations_weight(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    const box_pcg_when_t *w = &prod->when;
    float result = 1.0f;
    int32_t i, k;
    for (i = 0; i < w->relation_count && result > 0; i ++) {
        const box_pcg_relation_t *r = &w->relations[i];
        const box_pcg_kind_t *kind;
        if (r->index < 0 || (ev->group >= 0 && r->group && prod->group == ev->group)) {
            continue;
        }

        kind = &ev->pw->kinds[r->index];
        if (kind->tag) {
            float o = box_pcg_relation_objects(ev, prod, r, elem);
            result = o < 0 ? -1.0f : result * o;
        } else {
            PcgRange range = { r->min, r->max > 0 ? r->max : -1.0f, r->fade };
            const box_pcg_shape_t *s = ecs_vec_first_t(&kind->shapes, box_pcg_shape_t);
            float limit = fmaxf(0, fmaxf(range.min, range.max)) + fmaxf(0, range.fade);
            double nearest = kind->model ? box_pcg_kind_distance(ev->world, kind,
                ev->shape_entity, elem->x, elem->z, limit) : 1e30;
            for (k = 0; k < ecs_vec_count(&kind->shapes); k ++) {
                double d = box_pcg_shape_distance(&s[k], elem->x, elem->z) -
                    (double)kind->radius;
                nearest = d < nearest ? d : nearest;
            }

            nearest = nearest > 0 ? nearest : 0;
            result *= box_pcg_range_weight(&range, (float)nearest);
        }
    }

    return result;
}
