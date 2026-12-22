/**
 * @file world/scatter_grid.c
 * @brief The Scatters of the template of a ChunkGrid lowered to one GPU pcg.Area for the whole
 * grid: the rings of its classes replace the cells.
 *
 * The template is instantiated in a disabled copy per level of the grid, and at another cell to
 * check that its Scatters do not depend on the cell. Each Scatter becomes a production of the
 * rule of the area, ranging to the radius of the last level it is in.
 *
 * Prefabs that change with the level draw within the radii of their levels, so a near and a far
 * prefab swap where the levels meet. Avoiding another Scatter relates to a kind its instances
 * get. A template that holds nothing but Scatters streams no cells.
 */

#include "world.h"
#include "../pcg/pcg.h"
#include <math.h>

/** Cell of the second copy of a template, which checks that its Scatters do not depend on the
 * cell */
#define BOX_SCATTER_GRID_PROBE_X (5)
#define BOX_SCATTER_GRID_PROBE_Z (-3)

/** Scatters of a template lowered at most */
#define BOX_SCATTER_GRID_SCATTERS (64)

/** How the Scatters of the template of a ChunkGrid lower, kept on the grid entity */
typedef struct ScatterGridState {
    uint64_t hash;             /**< Hash of what the lowering was made from, 0 for none */
    uint64_t version;          /**< Version of the scripts and grids it was looked at for */
    ecs_entity_t area;         /**< The pcg.Area, 0 when the template does not lower */
    ecs_entity_t holder;       /**< Parent of the rule, its productions, kinds and prefabs */
    bool owned;                /**< The template holds nothing but Scatters: no cells */
} ScatterGridState;

static ECS_COMPONENT_DECLARE(ScatterGridState);

/** A Scatter of a copy of a template */
typedef struct box_scatter_grid_found_t {
    char *path;                /**< Its path below the copy */
    Scatter config;            /**< Its config, avoid replaced by the index of the found */
    int32_t avoid[BOX_WORLD_SCATTER_AVOID]; /**< Found it avoids plus one, 0 for none */
    ecs_entity_t terrain;      /**< Its ground Terrain */
} box_scatter_grid_found_t;

/** What the copies of a template hold */
typedef struct box_scatter_grid_probe_t {
    box_scatter_grid_found_t found[BOX_WORLD_CHUNK_LEVELS + 1][BOX_SCATTER_GRID_SCATTERS]; /**<
                                * Scatters of each copy: a copy per level, then the other cell */
    int32_t count[BOX_WORLD_CHUNK_LEVELS + 1]; /**< Found per copy */
    int32_t levels;            /**< Levels of the grid */
    bool other;                /**< A copy holds more than Scatters */
    bool valid;                /**< Every Scatter lowers */
} box_scatter_grid_probe_t;

/** Versions of the scripts and grids, raised when one changes */
typedef struct box_scatter_grid_ctx_t {
    uint64_t version;          /**< Raised by the observers */
    ecs_entity_t transform;    /**< The box.transform module */
} box_scatter_grid_ctx_t;

/** Raise the version of the scripts and grids.
 *
 * @param it The iterator, its ctx the versions
 */
static void box_scatter_grid_changed(
    ecs_iter_t *it)
{
    box_scatter_grid_ctx_t *ctx = it->ctx;
    ctx->version ++;
}

/** Check whether an id of an entity of a copy of a template needs a cell: anything but a
 * Scatter, a tag, a pair and the components of flecs and box.transform.
 *
 * @param world The world
 * @param ctx The versions
 * @param id The id
 * @return Whether it needs a cell
 */
static bool box_scatter_grid_other(
    const ecs_world_t *world,
    const box_scatter_grid_ctx_t *ctx,
    ecs_id_t id)
{
    ecs_entity_t cur;
    bool result = true;
    if (ECS_IS_PAIR(id) || !ecs_get_typeid(world, id) || box_scatter_component(id)) {
        result = false;
        goto done;
    }

    for (cur = id; cur && result; cur = ecs_get_parent(world, cur)) {
        result = cur != EcsFlecs && cur != ctx->transform;
    }

    result = result && !ecs_has_id(world, id, RuntimeState);
done:
    return result;
}

/** Gather the Scatters below an entity of a copy of a template, and whether anything else
 * needs a cell.
 *
 * @param world The world
 * @param ctx The versions
 * @param root The copy
 * @param e The entity
 * @param out The probe
 * @param copy Index of the copy
 */
static void box_scatter_grid_walk(
    ecs_world_t *world,
    const box_scatter_grid_ctx_t *ctx,
    ecs_entity_t root,
    ecs_entity_t e,
    box_scatter_grid_probe_t *out,
    int32_t copy)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i;
    for (i = 0; e != root && type && i < type->count; i ++) {
        out->other = out->other || box_scatter_grid_other(world, ctx, type->array[i]);
    }

    const Scatter *sc = e != root ? ecs_get(world, e, Scatter) : NULL;
    if (sc && out->count[copy] < BOX_SCATTER_GRID_SCATTERS) {
        box_scatter_grid_found_t *f = &out->found[copy][out->count[copy] ++];
        f->path = ecs_get_path_w_sep(world, root, e, ".", NULL);
        f->config = *sc;
        f->terrain = box_pcg_terrain(world, sc->ground);
        out->valid = out->valid && f->terrain && sc->extent[0] <= 0;
    } else if (sc) {
        out->valid = false;
    }

    ecs_vec_t children;
    ecs_vec_init_t(NULL, &children, ecs_entity_t, 0);
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            *ecs_vec_append_t(NULL, &children, ecs_entity_t) = it.entities[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&children); i ++) {
        box_scatter_grid_walk(world, ctx, root, *ecs_vec_get_t(&children, ecs_entity_t, i),
            out, copy);
    }

    ecs_vec_fini_t(NULL, &children, ecs_entity_t);
}

/** Make a copy of the template of a grid at a cell and level, gather its Scatters and delete
 * it. The avoid of a Scatter is replaced by the index of the Scatter of the copy it names.
 *
 * @param world The world
 * @param ctx The versions
 * @param config The grid
 * @param cell The cell
 * @param level The level
 * @param out The probe
 * @param copy Index of the copy
 */
static void box_scatter_grid_copy(
    ecs_world_t *world,
    const box_scatter_grid_ctx_t *ctx,
    const ChunkGrid *config,
    const int32_t cell[3],
    int32_t level,
    box_scatter_grid_probe_t *out,
    int32_t copy)
{
    ecs_entity_t root = ecs_new(world);
    int32_t i, k, j;
    ecs_add_id(world, root, EcsDisabled);
    box_chunk_instance(world, root, config, cell, level);
    box_scatter_grid_walk(world, ctx, root, root, out, copy);
    for (i = 0; i < out->count[copy]; i ++) {
        box_scatter_grid_found_t *f = &out->found[copy][i];
        for (k = 0; k < BOX_WORLD_SCATTER_AVOID; k ++) {
            ecs_entity_t avoid = f->config.avoid[k];
            f->config.avoid[k] = 0;
            if (!avoid || f->config.avoid_radius <= 0) {
                continue;
            }

            char *path = ecs_get_path_w_sep(world, root, avoid, ".", NULL);
            for (j = 0; j < out->count[copy] && !f->avoid[k]; j ++) {
                f->avoid[k] = path && !ecs_os_strcmp(path, out->found[copy][j].path) ?
                    j + 1 : 0;
            }

            out->valid = out->valid && f->avoid[k];
            ecs_os_free(path);
        }
    }

    ecs_delete(world, root);
}

/** Free the paths of a probe.
 *
 * @param p The probe
 */
static void box_scatter_grid_probe_fini(
    box_scatter_grid_probe_t *p)
{
    int32_t c, i;
    for (c = 0; c <= BOX_WORLD_CHUNK_LEVELS; c ++) {
        for (i = 0; i < p->count[c]; i ++) {
            ecs_os_free(p->found[c][i].path);
        }
    }
}

/** Find a Scatter of a copy by its path.
 *
 * @param p The probe
 * @param copy The copy
 * @param path The path
 * @return The found, NULL when the copy has none at the path
 */
static const box_scatter_grid_found_t* box_scatter_grid_find(
    const box_scatter_grid_probe_t *p,
    int32_t copy,
    const char *path)
{
    const box_scatter_grid_found_t *result = NULL;
    int32_t i;
    for (i = 0; i < p->count[copy] && !result; i ++) {
        result = !ecs_os_strcmp(p->found[copy][i].path, path) ? &p->found[copy][i] : NULL;
    }

    return result;
}

/** Check whether two Scatters place at the same points: equal but for their prefabs.
 *
 * @param a A Scatter
 * @param b Another
 * @return Whether they do
 */
static bool box_scatter_grid_same_points(
    const box_scatter_grid_found_t *a,
    const box_scatter_grid_found_t *b)
{
    Scatter ca = a->config, cb = b->config;
    int32_t i;
    for (i = 0; i < BOX_WORLD_SCATTER_ITEMS; i ++) {
        ca.items[i].prefab = cb.items[i].prefab = 0;
    }

    return !ecs_os_memcmp_t(&ca, &cb, Scatter) && a->terrain == b->terrain;
}

/** Copy the template of a grid at every level and at a second cell, and check that it lowers:
 * every Scatter places on a ground Terrain without an extent or kinds, avoids only Scatters of
 * the template, and the second cell holds what the first does.
 *
 * @param world The world
 * @param ctx The versions
 * @param config The grid
 * @param out Receives the probe
 */
static void box_scatter_grid_probe(
    ecs_world_t *world,
    const box_scatter_grid_ctx_t *ctx,
    const ChunkGrid *config,
    box_scatter_grid_probe_t *out)
{
    int32_t cell[3] = {0, 0, 0}, other[3] = { BOX_SCATTER_GRID_PROBE_X, 0,
        BOX_SCATTER_GRID_PROBE_Z };
    int32_t l, i;
    ecs_os_memset_t(out, 0, box_scatter_grid_probe_t);
    out->valid = true;
    for (l = 0; l < BOX_WORLD_CHUNK_LEVELS && config->levels[l] > 0; l ++) {
        box_scatter_grid_copy(world, ctx, config, cell, l, out, l);
    }

    out->levels = l;
    box_scatter_grid_copy(world, ctx, config, other, 0, out, BOX_WORLD_CHUNK_LEVELS);
    out->valid = out->valid && l > 0 &&
        out->count[BOX_WORLD_CHUNK_LEVELS] == out->count[0];
    for (i = 0; out->valid && i < out->count[0]; i ++) {
        const box_scatter_grid_found_t *a = &out->found[0][i];
        const box_scatter_grid_found_t *b = box_scatter_grid_find(out, BOX_WORLD_CHUNK_LEVELS,
            a->path);
        out->valid = b && box_scatter_grid_same_points(a, b) &&
            !ecs_os_memcmp(a->config.items, b->config.items, ECS_SIZEOF(a->config.items));
    }

    for (l = 0; out->valid && l < out->levels; l ++) {
        out->valid = out->count[l] > 0 || l > 0;
        for (i = 0; out->valid && i < out->count[l]; i ++) {
            out->valid = out->found[l][i].terrain == out->found[0][0].terrain;
        }
    }

    out->valid = out->valid && out->count[0] > 0;
}

/** A production of the rule of a lowered grid: the levels of a Scatter at which it places at
 * the same points */
typedef struct box_scatter_grid_prod_t {
    const box_scatter_grid_found_t *found; /**< The Scatter at its first level */
    int32_t first;             /**< First level */
    int32_t last;              /**< Last level */
    ecs_entity_t prefabs[BOX_WORLD_SCATTER_ITEMS][BOX_WORLD_CHUNK_LEVELS]; /**< Prefab of each
                                *   item at each level */
} box_scatter_grid_prod_t;

/** Find the productions of a probe: per Scatter by path in the order of the first copy that
 * has it, a production per run of levels at which it places at the same points.
 *
 * @param p The probe
 * @param out Receives the productions, BOX_SCATTER_GRID_SCATTERS * levels at most
 * @return Number of productions
 */
static int32_t box_scatter_grid_prods(
    const box_scatter_grid_probe_t *p,
    box_scatter_grid_prod_t *out)
{
    const char *paths[BOX_SCATTER_GRID_SCATTERS];
    int32_t path_count = 0, count = 0, l, i, k, j;
    for (l = 0; l < p->levels; l ++) {
        for (i = 0; i < p->count[l]; i ++) {
            for (k = 0; k < path_count; k ++) {
                if (!ecs_os_strcmp(paths[k], p->found[l][i].path)) {
                    break;
                }
            }

            if (k == path_count && path_count < BOX_SCATTER_GRID_SCATTERS) {
                paths[path_count ++] = p->found[l][i].path;
            }
        }
    }

    for (k = 0; k < path_count; k ++) {
        box_scatter_grid_prod_t *cur = NULL;
        for (l = 0; l < p->levels; l ++) {
            const box_scatter_grid_found_t *f = box_scatter_grid_find(p, l, paths[k]);
            if (!f) {
                cur = NULL;
                continue;
            }

            if (!cur || cur->last != l - 1 || !box_scatter_grid_same_points(cur->found, f)) {
                cur = &out[count ++];
                ecs_os_memset_t(cur, 0, box_scatter_grid_prod_t);
                cur->found = f;
                cur->first = l;
            }

            cur->last = l;
            for (j = 0; j < BOX_WORLD_SCATTER_ITEMS; j ++) {
                cur->prefabs[j][l] = f->config.items[j].prefab;
            }
        }
    }

    return count;
}

/** Hash what the lowering of a grid is made from.
 *
 * @param world The world
 * @param grid The grid entity
 * @param config The grid
 * @param p The probe
 * @param prods The productions
 * @param count Number of productions
 * @return The hash
 */
static uint64_t box_scatter_grid_hash(
    const ecs_world_t *world,
    ecs_entity_t grid,
    const ChunkGrid *config,
    const box_scatter_grid_probe_t *p,
    const box_scatter_grid_prod_t *prods,
    int32_t count)
{
    dvec3 anchor = {0, 0, 0};
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, config, ECS_SIZEOF(ChunkGrid));
    int32_t i;
    box_world_position(world, grid, anchor);
    h = box_hash_bytes(h, anchor, ECS_SIZEOF(dvec3));
    h = box_hash_bytes(h, &p->other, ECS_SIZEOF(bool));
    for (i = 0; i < count; i ++) {
        const box_scatter_grid_found_t *f = prods[i].found;
        h = box_hash_bytes(h, f->path, ecs_os_strlen(f->path));
        h = box_hash_bytes(h, &f->config, ECS_SIZEOF(Scatter));
        h = box_hash_bytes(h, f->avoid, ECS_SIZEOF(f->avoid));
        h = box_hash_bytes(h, &prods[i].first, ECS_SIZEOF(int32_t) * 2);
        h = box_hash_bytes(h, prods[i].prefabs, ECS_SIZEOF(prods[i].prefabs));
    }

    return h + !h;
}

/** Get the prefab an item of a production places: the prefab of its levels, or a prefab whose
 * children are the prefabs of its levels, each drawn within the radii of its levels.
 *
 * @param world The world
 * @param holder Parent of the prefabs made
 * @param config The grid
 * @param prod The production
 * @param item The item
 * @return The prefab, 0 for none
 */
static ecs_entity_t box_scatter_grid_prefab(
    ecs_world_t *world,
    ecs_entity_t holder,
    const ChunkGrid *config,
    const box_scatter_grid_prod_t *prod,
    int32_t item)
{
    const ecs_entity_t *levels = prod->prefabs[item];
    ecs_entity_t result = levels[prod->first];
    int32_t l, first;
    bool same = true;
    for (l = prod->first; l <= prod->last; l ++) {
        same = same && levels[l] == result;
    }

    if ((same && prod->first == 0) || !prod->found->config.items[item].weight) {
        goto done;
    }

    result = ecs_new_w_pair(world, EcsChildOf, holder);
    ecs_add_id(world, result, EcsPrefab);
    for (first = prod->first; first <= prod->last; first = l) {
        for (l = first; l <= prod->last && levels[l] == levels[first]; l ++) { }
        if (!levels[first]) {
            continue;
        }

        const DrawRange *own = ecs_get(world, levels[first], DrawRange);
        DrawRange range = own ? *own : (DrawRange){0};
        float lo = first > 0 ? config->levels[first - 1] : 0;
        float hi = l <= prod->last ? config->levels[l - 1] : 0;
        range.near_ = lo > range.near_ ? lo : range.near_;
        range.far_ = hi > 0 && (range.far_ <= 0 || hi < range.far_) ? hi : range.far_;
        range.fade = range.fade > 0 ? range.fade : config->hysteresis;
        const PcgInstancing *mode = ecs_get(world, levels[first], PcgInstancing);
        if (mode && !ecs_has(world, result, PcgInstancing)) {
            ecs_set_ptr(world, result, PcgInstancing, mode);
        }

        ecs_entity_t part = ecs_new_w_pair(world, EcsChildOf, result);
        ecs_add_id(world, part, EcsPrefab);
        ecs_add_pair(world, part, EcsIsA, levels[first]);
        ecs_set_ptr(world, part, DrawRange, &range);
    }

done:
    return result;
}

/** Delete the lowering of a grid.
 *
 * @param world The world
 * @param s The state of the grid
 */
static void box_scatter_grid_clear(
    ecs_world_t *world,
    ScatterGridState *s)
{
    if (s->area && ecs_is_alive(world, s->area)) {
        ecs_delete(world, s->area);
    }

    if (s->holder && ecs_is_alive(world, s->holder)) {
        ecs_delete(world, s->holder);
    }

    s->area = s->holder = 0;
    s->hash = 0;
    s->owned = false;
}

/** Make the pcg.Area, rule, productions, kinds and prefabs of a lowered grid.
 *
 * @param world The world
 * @param grid The grid entity
 * @param config The grid
 * @param p The probe
 * @param prods The productions
 * @param count Number of productions
 * @param s The state of the grid
 */
static void box_scatter_grid_make(
    ecs_world_t *world,
    ecs_entity_t grid,
    const ChunkGrid *config,
    const box_scatter_grid_probe_t *p,
    const box_scatter_grid_prod_t *prods,
    int32_t count)
{
    ScatterGridState *s = ecs_ensure(world, grid, ScatterGridState);
    ecs_entity_t kinds[BOX_SCATTER_GRID_SCATTERS] = {0};
    ecs_entity_t holder = ecs_new_w_pair(world, EcsChildOf, grid);
    ecs_entity_t rule = ecs_new_w_pair(world, EcsChildOf, holder);
    ecs_entity_t area = ecs_new_w_pair(world, EcsChildOf, grid);
    dvec3 anchor = {0, 0, 0};
    int32_t i, k, j;
    s->holder = holder;
    s->area = area;
    ecs_add_id(world, rule, PcgRule);
    ecs_add_id(world, rule, EcsOrderedChildren);
    for (i = 0; i < count; i ++) {
        const box_scatter_grid_found_t *f = prods[i].found;
        for (k = 0; k < BOX_WORLD_SCATTER_AVOID; k ++) {
            if (!f->avoid[k]) {
                continue;
            }

            const char *path = p->found[prods[i].first][f->avoid[k] - 1].path;
            for (j = 0; j < count; j ++) {
                if (!ecs_os_strcmp(prods[j].found->path, path) && !kinds[j]) {
                    kinds[j] = ecs_new_w_pair(world, EcsChildOf, holder);
                    ecs_set(world, kinds[j], PcgKind, { 0 });
                }
            }
        }
    }

    for (i = 0; i < count; i ++) {
        for (j = 0; j < count; j ++) {
            if (kinds[j] && !ecs_os_strcmp(prods[j].found->path, prods[i].found->path)) {
                kinds[i] = kinds[j];
            }
        }
    }

    for (i = 0; i < count; i ++) {
        const box_scatter_grid_found_t *f = prods[i].found;
        ecs_entity_t items[BOX_WORLD_SCATTER_ITEMS], avoid[BOX_WORLD_SCATTER_AVOID];
        int32_t avoid_count = 0;
        for (k = 0; k < BOX_WORLD_SCATTER_ITEMS; k ++) {
            items[k] = box_scatter_grid_prefab(world, holder, config, &prods[i], k);
        }

        for (k = 0; k < BOX_WORLD_SCATTER_AVOID; k ++) {
            const char *path = f->avoid[k] ? p->found[prods[i].first][f->avoid[k] - 1].path :
                NULL;
            for (j = 0; path && j < count; j ++) {
                if (!ecs_os_strcmp(prods[j].found->path, path)) {
                    avoid[avoid_count ++] = kinds[j];
                    break;
                }
            }
        }

        ecs_entity_t prod = ecs_new_w_pair(world, EcsChildOf, rule);
        ecs_entity_t place = ecs_new_w_pair(world, EcsChildOf, holder);
        box_scatter_lower_prod(world, prod, place, &f->config, items,
            config->levels[prods[i].last], kinds[i], avoid, avoid_count);
    }

    box_world_position(world, grid, anchor);
    ecs_set(world, area, Position, { (float)-anchor[0], 0, (float)-anchor[2] });
    if (config->extent[0] > 0 || config->extent[2] > 0) {
        float w = config->extent[0] > 0 ? 2.0f * config->extent[0] * config->cell_size[0] : 1e7f;
        float d = config->extent[2] > 0 ? 2.0f * config->extent[2] * config->cell_size[2] : 1e7f;
        ecs_set(world, area, Rectangle, {{ w, d }});
    }

    ecs_set(world, area, PcgArea, { .rule = rule, .seed = config->seed,
        .ground = prods[0].found->terrain, .gpu = true });
}

/** Look at the template of a grid again: lower its Scatters when they changed, or stop
 * lowering them when they no longer lower.
 *
 * @param world The world
 * @param ctx The versions
 * @param grid The grid entity
 */
static void box_scatter_grid_update(
    ecs_world_t *world,
    box_scatter_grid_ctx_t *ctx,
    ecs_entity_t grid)
{
    ChunkGrid config = *ecs_get(world, grid, ChunkGrid);
    const EcsScript *script = config.template && ecs_is_alive(world, config.template) ?
        ecs_get(world, config.template, EcsScript) : NULL;
    bool templated = script && script->template_ &&
        ecs_get_type_info(world, config.template);
    ScatterGridState *s = ecs_ensure(world, grid, ScatterGridState);
    box_scatter_grid_prod_t *prods = NULL;
    box_scatter_grid_probe_t *probe = NULL;
    int32_t count = 0;
    bool owned = s->owned;
    s->version = ctx->version;
    if (!templated) {
        box_scatter_grid_clear(world, s);
        goto done;
    }

    probe = ecs_os_malloc_t(box_scatter_grid_probe_t);
    box_scatter_grid_probe(world, ctx, &config, probe);
    s = ecs_ensure(world, grid, ScatterGridState);
    if (!probe->valid) {
        box_scatter_grid_clear(world, s);
        goto done;
    }

    prods = ecs_os_malloc_n(box_scatter_grid_prod_t,
        BOX_SCATTER_GRID_SCATTERS * BOX_WORLD_CHUNK_LEVELS);
    count = box_scatter_grid_prods(probe, prods);
    uint64_t h = box_scatter_grid_hash(world, grid, &config, probe, prods, count);
    if (h == s->hash && s->area && ecs_is_alive(world, s->area)) {
        goto done;
    }

    box_scatter_grid_clear(world, s);
    box_scatter_grid_make(world, grid, &config, probe, prods, count);
    s = ecs_ensure(world, grid, ScatterGridState);
    s->hash = h;
    s->owned = !probe->other;
done:
    s = ecs_ensure(world, grid, ScatterGridState);
    if (s->owned != owned || !s->area) {
        box_chunk_stream_touch(world);
    }

    if (probe) {
        box_scatter_grid_probe_fini(probe);
    }

    ecs_os_free(probe);
    ecs_os_free(prods);
}

/** Lower the Scatters of the templates of the grids again when a script or grid changed.
 *
 * @param it The iterator of the system
 */
static void BoxWorldScatterGrid(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_scatter_grid_ctx_t *ctx = it->ctx;
    ecs_vec_t grids;
    int32_t i;
    ecs_vec_init_t(NULL, &grids, ecs_entity_t, 0);
    ecs_iter_t qit = ecs_each(world, ChunkGrid);
    while (ecs_each_next(&qit)) {
        for (i = 0; i < qit.count; i ++) {
            const ScatterGridState *s = ecs_get(world, qit.entities[i], ScatterGridState);
            if (!s || s->version != ctx->version) {
                *ecs_vec_append_t(NULL, &grids, ecs_entity_t) = qit.entities[i];
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&grids); i ++) {
        ecs_entity_t grid = *ecs_vec_get_t(&grids, ecs_entity_t, i);
        if (ecs_is_alive(world, grid) && !ecs_has_id(world, grid, EcsDisabled) &&
            !ecs_has_id(world, grid, EcsPrefab))
        {
            box_scatter_grid_update(world, ctx, grid);
        }
    }

    ecs_vec_fini_t(NULL, &grids, ecs_entity_t);
}

/** Delete the lowering of a grid whose state is removed.
 *
 * @param it The iterator
 */
static void box_scatter_grid_on_remove(
    ecs_iter_t *it)
{
    ScatterGridState *s = ecs_field(it, ScatterGridState, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_scatter_grid_clear(it->world, &s[i]);
    }
}

/** Free the versions.
 *
 * @param ptr The versions
 */
static void box_scatter_grid_ctx_free(
    void *ptr)
{
    ecs_os_free(ptr);
}

bool box_scatter_grid_owns(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t cur;
    bool result = false;
    for (cur = e; cur && !result; cur = ecs_get_parent(world, cur)) {
        if (ecs_has(world, cur, ChunkGridCell)) {
            ecs_entity_t grid = ecs_get_parent(world, cur);
            const ScatterGridState *s = grid ? ecs_get(world, grid, ScatterGridState) : NULL;
            result = s && s->area;
            break;
        }
    }

    return result;
}

bool box_scatter_grid_holds(
    const ecs_world_t *world,
    ecs_entity_t grid)
{
    const ScatterGridState *s = ecs_id(ScatterGridState) ?
        ecs_get(world, grid, ScatterGridState) : NULL;

    return s && s->area && s->owned;
}

void box_world_scatter_grid_import(
    ecs_world_t *world)
{
    box_scatter_grid_ctx_t *ctx = ecs_os_calloc_t(box_scatter_grid_ctx_t);
    ctx->version = 1;
    ctx->transform = ecs_lookup(world, "box.transform");
    ECS_COMPONENT_DEFINE(world, ScatterGridState);
    ecs_set_hooks(world, ScatterGridState, { .ctor = flecs_default_ctor });
    ecs_set_hooks(world, ScatterGridState, {
        .on_remove = box_scatter_grid_on_remove
    });

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(EcsScript) }},
        .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
        .callback = box_scatter_grid_changed,
        .ctx = ctx
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGrid) }},
        .events = { EcsOnAdd, EcsOnSet },
        .callback = box_scatter_grid_changed,
        .ctx = ctx
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGrid) }, { .id = EcsDisabled }},
        .events = { EcsOnRemove },
        .callback = box_scatter_grid_changed,
        .ctx = ctx
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "ScatterGridLower" }),
        .phase = EcsPostUpdate,
        .run = BoxWorldScatterGrid,
        .ctx = ctx,
        .ctx_free = box_scatter_grid_ctx_free,
        .immediate = true
    });
}
