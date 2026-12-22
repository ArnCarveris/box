/**
 * @file terrain/modifier.c
 * @brief The height modifiers of a Terrain: their place in the stack, their shapes, targets and
 * bounds, the samples of the ground their targets read, and the rectangles an edit dirties.
 */

#include "modifier.h"
#include <float.h>
#include <math.h>

/** Expand changed path windows by the modifier falloff.
 *
 * @param mods Terrain modifiers
 * @param first First index of the range
 * @param margin Extra distance around the path
 * @param falloff Width of the falloff region
 */
static void box_terrain_path_windows(
    box_terrain_modifiers_t *mods,
    int32_t first,
    double margin,
    double falloff)
{
    int32_t end = ecs_vec_count(&mods->dirty) / 4;
    if (first < end) {
        *ecs_vec_append_t(NULL, &mods->path_regions, box_terrain_path_region_t) =
            (box_terrain_path_region_t){ .first = first, .end = end,
                .margin = margin, .falloff = falloff };
    }
}

/** Build the outline of a path with its modifier reach.
 *
 * @param mods Terrain modifiers
 * @param path Path to evaluate
 * @param grow Distance to expand the outline
 * @param falloff Width of the falloff region
 */
static void box_terrain_path_outline(
    box_terrain_modifiers_t *mods,
    const TexAreaDistance *path,
    double grow,
    double falloff)
{
    const vec2 *points = ecs_vec_first(&path->points);
    int32_t first = ecs_vec_count(&mods->dirty) / 4;
    double reach = path->range + 0.5 * path->width;
    for (int32_t i = 1; i < ecs_vec_count(&path->points); i ++) {
        box_terrain_segment_edit(&mods->dirty, points[i - 1], points[i],
            path->x, path->z, reach);
    }

    box_terrain_path_windows(mods, first, path->range - grow, falloff);
}

/** Compare two path outlines.
 *
 * @param a Previous path
 * @param b Updated path
 * @return Whether the outlines agree
 */
static bool box_terrain_same_outline(
    const TexAreaDistance *a,
    const TexAreaDistance *b)
{
    int32_t count = ecs_vec_count(&a->points);

    return a->x == b->x && a->z == b->z && a->width == b->width && a->range == b->range &&
        count == ecs_vec_count(&b->points) && !ecs_os_memcmp(ecs_vec_first(&a->points),
            ecs_vec_first(&b->points), count * ECS_SIZEOF(vec2));
}

ECS_COMPONENT_DECLARE(TerrainModifiers);

/** Ancestors of a modifier below its terrain it is ordered by at most */
#define BOX_TERRAIN_MODIFIER_DEPTH (16)

/** Least falloff of a modifier in meters */
#define BOX_TERRAIN_MODIFIER_FALLOFF (0.01f)

/** Points of the line of a path target at most */
#define BOX_TERRAIN_MODIFIER_POINTS (BOX_TEX_PATH_SEGMENTS)

/** Texels along an edge of the graph of a sample of the ground */
#define BOX_TERRAIN_PROBE_TEXELS (3)

/** A modifier found for a terrain, with the keys of its place in the stack */
typedef struct box_terrain_modifier_src_t {
    ecs_entity_t entity;    /**< The modifier */
    const TerrainModifier *value; /**< Its TerrainModifier */
    int32_t depth;          /**< Entities in chain */
    int32_t emitted;        /**< Place among the modifiers a layout emitted plus one, 0 for an
                             *   authored one */
    ecs_entity_t chain[BOX_TERRAIN_MODIFIER_DEPTH]; /**< From the child of the terrain to it */
    int32_t priorities[BOX_TERRAIN_MODIFIER_DEPTH]; /**< Priority of each, 0 without one */
    const char *names[BOX_TERRAIN_MODIFIER_DEPTH]; /**< Name of each, "" without */
} box_terrain_modifier_src_t;

/** Order two modifiers in the stack: the authored ones depth first, a child above its parent,
 * siblings by priority, then by name, then by id; the emitted ones above them in their order.
 *
 * @param a The first modifier
 * @param b The second modifier
 * @return Negative when a is below b
 */
static int box_terrain_modifier_compare(
    const void *a,
    const void *b)
{
    const box_terrain_modifier_src_t *x = a, *y = b;
    int32_t i, n = x->depth < y->depth ? x->depth : y->depth;
    int result = x->emitted - y->emitted;
    if (x->emitted && y->emitted) {
        goto done;
    }

    result = (x->emitted != 0) - (y->emitted != 0);
    for (i = 0; i < n && !result; i ++) {
        if (x->chain[i] == y->chain[i]) {
            continue;
        }

        result = x->priorities[i] < y->priorities[i] ? -1 :
            x->priorities[i] > y->priorities[i] ? 1 : strcmp(x->names[i], y->names[i]);
        result = result ? result : (x->chain[i] < y->chain[i] ? -1 : 1);
    }

    result = result ? result : x->depth - y->depth;
done:
    return result;
}

/** Find the chain of a modifier up to its terrain.
 *
 * @param world The world
 * @param e The modifier
 * @param terrain The terrain it must belong to
 * @param out Receives the chain and its keys
 * @return Whether the modifier is a descendant of the terrain within the depth
 */
static bool box_terrain_modifier_chain(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t terrain,
    box_terrain_modifier_src_t *out)
{
    ecs_entity_t list[BOX_TERRAIN_MODIFIER_DEPTH];
    ecs_entity_t cur = e;
    int32_t n = 0, i;
    bool result = false;
    while (cur && n < BOX_TERRAIN_MODIFIER_DEPTH && cur != terrain) {
        list[n ++] = cur;
        cur = ecs_get_parent(world, cur);
    }

    result = cur == terrain && n > 0;
    out->depth = n;
    for (i = 0; result && i < n; i ++) {
        ecs_entity_t c = list[n - 1 - i];
        const TerrainModifier *m = ecs_get(world, c, TerrainModifier);
        const char *name = ecs_get_name(world, c);
        out->chain[i] = c;
        out->priorities[i] = m ? m->priority : 0;
        out->names[i] = name ? name : "";
    }

    return result;
}

/** Collect the modifiers of a terrain in stack order.
 *
 * @param world The world
 * @param mods The modifiers, whose sources are written
 */
static void box_terrain_modifiers_gather(
    const ecs_world_t *world,
    box_terrain_modifiers_t *mods)
{
    ecs_vec_t *out = &mods->sources;
    const ecs_entity_t *emitted = ecs_vec_first(&mods->emitted);
    int32_t i, k, emitted_count = ecs_vec_count(&mods->emitted);
    box_terrain_watch_t *watch = box_terrain_derived_watch(world);
    ecs_vec_clear(out);
    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainModifier));
    while (ecs_each_next(&it)) {
        const TerrainModifier *values = ecs_field(&it, TerrainModifier, 0);
        bool skip = ecs_table_has_id(world, it.table, EcsPrefab) ||
            ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; watch && i < it.count; i ++) {
            box_terrain_watch_add(world, watch, it.entities[i]);
            box_terrain_watch_add(world, watch, skip ? 0 : values[i].shape);
            box_terrain_watch_add(world, watch, skip ? 0 : values[i].source);
        }

        for (i = 0; !skip && i < it.count; i ++) {
            box_terrain_modifier_src_t src = { .entity = it.entities[i], .value = &values[i] };
            for (k = 0; k < emitted_count && !src.emitted; k ++) {
                src.emitted = emitted[k] == src.entity ? k + 1 : 0;
            }

            if (box_terrain_modifier_chain(world, it.entities[i], mods->terrain, &src)) {
                *ecs_vec_append_t(NULL, out, box_terrain_modifier_src_t) = src;
            }
        }
    }

    if (ecs_vec_count(out) > 1) {
        qsort(ecs_vec_first(out), (size_t)ecs_vec_count(out), sizeof(box_terrain_modifier_src_t),
            box_terrain_modifier_compare);
    }
}

/** Get the coarsest spacing a window of the heights of a terrain reads them at: the rough
 * heights of its coarsest level or its coarse query tiles.
 *
 * @param t The terrain
 * @return Meters
 */
static double box_terrain_modifiers_spacing(
    const Terrain *t)
{
    double size = isfinite(t->tile_size) && t->tile_size > 0.0f ? t->tile_size : 32.0;
    int32_t levels = t->levels > 0 ? t->levels : 6;
    int32_t intervals = box_terrain_vertices(t->resolution) - 1;
    double query = isfinite(t->query_spacing) && t->query_spacing > 0.0f ? t->query_spacing : 0.5;
    levels = levels > BOX_TERRAIN_LEVELS ? BOX_TERRAIN_LEVELS : levels;
    double rough = 2.0 * ldexp(size, levels - 1) / (double)intervals;

    return fmax(rough, query * pow((double)BOX_TERRAIN_QUERY_SCALE, BOX_TERRAIN_QUERY_LEVELS - 1));
}

/** Check whether the source of a ModifierImage is a texture entity rather than a graph node.
 *
 * @param world The world
 * @param e The source
 * @return Whether it has the components of a texture
 */
static bool box_terrain_source_texture(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return e && ecs_is_alive(world, e) && (ecs_has(world, e, TextureGraph) ||
        ecs_has(world, e, TexturePath) || ecs_has(world, e, TextureGen) ||
        ecs_has(world, e, TexturePixels));
}

/** Hash what a modifier is measured from: its TerrainModifier, its shape, the transform of its
 * entity, the frame and the height node of its terrain and its place in the hierarchy.
 *
 * @param world The world
 * @param mods The modifiers
 * @param src The modifier found
 * @param sculpt Its sculpt, NULL for none
 * @return The hash
 */
static uint64_t box_terrain_modifier_inputs(
    const ecs_world_t *world,
    const box_terrain_modifiers_t *mods,
    const box_terrain_modifier_src_t *src,
    const box_terrain_sculpt_t *sculpt)
{
    const TerrainModifier *v = src->value;
    ecs_entity_t shape = v->shape && ecs_is_alive(world, v->shape) ? v->shape : src->entity;
    bool texture = box_terrain_source_texture(world, v->source);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, v, ECS_SIZEOF(TerrainModifier));
    int32_t i;
    h = box_hash_bytes(h, &shape, ECS_SIZEOF(ecs_entity_t));
    bool anchored = v->source && ecs_is_alive(world, v->source) &&
        ecs_has(world, v->source, TerrainAnchor);
    h = box_hash_bytes(h, &texture, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &anchored, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &sculpt, ECS_SIZEOF(void*));
    h = box_hash_bytes(h, mods->local, ECS_SIZEOF(double) * 3);
    h = box_hash_bytes(h, &mods->height, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &mods->spacing, ECS_SIZEOF(double));
    h = box_hash_bytes(h, &src->emitted, ECS_SIZEOF(int32_t));
    h = box_terrain_shape_hash(world, shape, h);
    h = box_terrain_shape_hash(world, src->entity, h);
    for (i = 0; i < src->depth; i ++) {
        h = box_hash_bytes(h, &src->chain[i], ECS_SIZEOF(ecs_entity_t));
        h = box_hash_bytes(h, &src->priorities[i], ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, src->names[i], ecs_os_strlen(src->names[i]));
    }

    if (sculpt) {
        h = box_hash_bytes(h, &sculpt->serial, ECS_SIZEOF(int32_t));
    }

    return h;
}

/** Add a rectangle to the rectangles the update of the modifiers dirties.
 *
 * @param mods The modifiers
 * @param bounds The rectangle
 */
static void box_terrain_modifiers_dirty_add(
    box_terrain_modifiers_t *mods,
    const double bounds[4])
{
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &mods->dirty, double, 4), bounds, double, 4);
}

/** Set the probes of a modifier to points, keeping those that stay where they are.
 *
 * @param world The world
 * @param mods The modifiers
 * @param m The modifier
 * @param points x and z of each point
 * @param count Points
 */
static void box_terrain_probes_set(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m,
    const double *points,
    int32_t count)
{
    box_terrain_probe_t *list = ecs_vec_first(&m->probes);
    int32_t i, old = ecs_vec_count(&m->probes);
    for (i = count; i < old; i ++) {
        if (list[i].texture && ecs_is_alive(world, list[i].texture) && !ecs_is_fini(world)) {
            ecs_delete(world, list[i].texture);
        }

        box_terrain_chain_release(world, mods, list[i].chain);
    }

    ecs_vec_set_count_t(NULL, &m->probes, box_terrain_probe_t, count);
    list = ecs_vec_first(&m->probes);
    for (i = old; i < count; i ++) {
        ecs_os_memset_t(&list[i], 0, box_terrain_probe_t);
    }

    for (i = 0; i < count; i ++) {
        if (i >= old || list[i].x != points[i * 2] || list[i].z != points[i * 2 + 1]) {
            list[i].x = points[i * 2];
            list[i].z = points[i * 2 + 1];
            list[i].known = false;
            list[i].key = UINT64_MAX;
        }
    }
}

/** Measure the target of a modifier: a fixed height, the line of a path, or the points its
 * samples of the ground take.
 *
 * @param world The world
 * @param mods The modifiers
 * @param m The modifier
 * @param src The modifier found
 * @param shape The entity with its shape
 */
static void box_terrain_modifier_target(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m,
    const box_terrain_modifier_src_t *src,
    ecs_entity_t shape)
{
    const TerrainModifier *v = src->value;
    double points[BOX_TERRAIN_MODIFIER_PROBES * 2];
    int32_t i, count = 0, probes = 0;
    WorldTransform t;
    ecs_vec_clear(&m->line);
    m->resolved = true;
    if (v->op != ModifierFlatten) {
        goto done;
    }

    if (v->target == TargetFixed || v->target == TargetGround) {
        box_terrain_transform(world, src->entity, &t);
        m->target = (float)(t.position[1] - mods->local[1]);
        points[0] = t.position[0] - mods->local[0];
        points[1] = t.position[2] - mods->local[2];
        probes = v->target == TargetGround && !m->anchor ? 1 : 0;
        m->target = v->target == TargetGround && m->anchor ? 0.0f : m->target;
        goto done;
    }

    ecs_vec_t line;
    ecs_vec_init_t(NULL, &line, double, 0);
    count = box_terrain_shape_profile(world, shape, mods->local, BOX_TERRAIN_MODIFIER_POINTS,
        &line);
    const double *p = ecs_vec_first(&line);
    for (i = 0; i < count; i ++) {
        float *q = *ecs_vec_append_t(NULL, &m->line, vec3);
        q[0] = (float)p[i * 3];
        q[1] = (float)p[i * 3 + 1];
        q[2] = (float)p[i * 3 + 2];
    }

    if (v->target == TargetPathGround) {
        probes = count < BOX_TERRAIN_MODIFIER_PROBES ? count : BOX_TERRAIN_MODIFIER_PROBES;
        for (i = 0; i < probes; i ++) {
            int32_t k = probes > 1 ? (int32_t)((int64_t)i * (count - 1) / (probes - 1)) : 0;
            points[i * 2] = p[k * 3];
            points[i * 2 + 1] = p[k * 3 + 1];
        }
    }

    ecs_vec_fini_t(NULL, &line, double);
    m->resolved = count > 1;
done:
    box_terrain_probes_set(world, mods, m, points, probes);
    m->resolved = m->resolved && !probes;
}

/** Get the distance of each point of a line from its first point along it.
 *
 * @param points x, z and a value of each point
 * @param count Points
 * @param out Receives the distance of each point
 */
static void box_terrain_profile_lengths(
    const vec3 *points,
    int32_t count,
    double *out)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        out[i] = i ? out[i - 1] + hypot(points[i][0] - points[i - 1][0],
            points[i][1] - points[i - 1][1]) : 0.0;
    }
}

/** Write the profile of a path target: the y of the points of its line, or the samples of the
 * ground at its probes interpolated along the line, smoothed over smooth meters, plus height.
 *
 * @param m The modifier, with its line and the values of its samples
 * @param v Its TerrainModifier
 */
static void box_terrain_profile_targets(
    box_terrain_modifier_t *m,
    const TerrainModifier *v)
{
    const vec3 *line = ecs_vec_first(&m->line);
    const float *samples = ecs_vec_first(&m->samples);
    int32_t i, k, count = ecs_vec_count(&m->line), n = ecs_vec_count(&m->samples);
    ecs_vec_set_count_t(NULL, &m->profile, vec3, count);
    vec3 *points = ecs_vec_first(&m->profile);
    double *len = ecs_os_malloc_n(double, count), *raw = ecs_os_malloc_n(double, count);
    float smooth = isfinite(v->smooth) && v->smooth > 0.0f ? v->smooth : 0.0f;
    box_terrain_profile_lengths(line, count, len);
    for (i = 0; i < count; i ++) {
        points[i][0] = line[i][0];
        points[i][1] = line[i][1];
        raw[i] = line[i][2];
        if (v->target == TargetPathGround && n > 1) {
            double f = count > 1 ? (double)i * (double)(n - 1) / (double)(count - 1) : 0.0;
            int32_t a = (int32_t)floor(f), b = a + 1 < n ? a + 1 : a;
            raw[i] = samples[a] + (samples[b] - samples[a]) * (f - (double)a);
        } else if (v->target == TargetPathGround && n == 1) {
            raw[i] = samples[0];
        }
    }

    m->level_profile = count >= 2;
    for (i = 0; i < count; i ++) {
        double sum = 0.0, weight = 0.0, sigma = smooth / 3.0;
        for (k = 0; k < count && sigma > 0.0; k ++) {
            double d = (len[k] - len[i]) / sigma;
            double w = exp(-0.5 * d * d) * (count > 1 ? (len[k < count - 1 ? k + 1 : k] -
                len[k > 0 ? k - 1 : k]) * 0.5 + 1e-6 : 1.0);
            sum += w * raw[k];
            weight += w;
        }

        points[i][2] = (float)((weight > 0.0 ? sum / weight : raw[i]) + v->height);
        m->level_profile &= points[i][2] == points[0][2];
    }

    ecs_os_free(len);
    ecs_os_free(raw);
}

/** Measure a modifier found in this frame when what it is measured from changed: its shape and
 * bounds, the falloff, reach and growth of its effect, and its target.
 *
 * @param world The world
 * @param mods The modifiers
 * @param m The modifier
 * @param src The modifier found
 */
static void box_terrain_modifier_measure(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m,
    const box_terrain_modifier_src_t *src)
{
    const TerrainModifier *v = src->value;
    ecs_entity_t shape = v->shape && ecs_is_alive(world, v->shape) ? v->shape : src->entity;
    box_terrain_sculpt_t *sculpt = v->op == ModifierSculpt
        ? box_terrain_sculpt_get(world, src->entity) : NULL;
    uint64_t inputs = box_terrain_modifier_inputs(world, mods, src, sculpt);
    float amp = isfinite(v->edge_noise.amplitude) ? fabsf(v->edge_noise.amplitude) : 0.0f;
    bool bank = isfinite(v->bank) && v->bank > 0.0f &&
        (v->op == ModifierFlatten || v->op == ModifierAdd);
    m->local_edit = false;
    m->emitted = src->emitted != 0;
    if (inputs == m->inputs) {
        goto done;
    }

    TexAreaDistance old = m->distance;
    float grow = m->grow, falloff = m->falloff;
    ecs_vec_t profile = {0};
    bool level = m->level_profile;
    bool compare = m->last_drawn && old.kind == ShapePolyline &&
        !ecs_os_memcmp(v, &m->value, ECS_SIZEOF(TerrainModifier)) &&
        v->op == ModifierFlatten && v->target == TargetPath && !v->source;
    if (compare) {
        profile = m->profile;
        m->profile = (ecs_vec_t){0};
    }

    m->inputs = inputs;
    m->value = *v;
    m->sculpt = sculpt;
    m->texture = box_terrain_source_texture(world, v->source);
    m->source = v->source && ecs_is_alive(world, v->source);
    m->falloff = isfinite(v->falloff) && v->falloff > BOX_TERRAIN_MODIFIER_FALLOFF
        ? v->falloff : BOX_TERRAIN_MODIFIER_FALLOFF;
    m->grow = amp + (bank ? BOX_TERRAIN_BANK_REACH : 0.0f);
    m->reach = v->op == ModifierSmooth && isfinite(v->smooth) && v->smooth > 0.0f
        ? v->smooth : 0.0f;
    if (sculpt) {
        ecs_os_memset_t(&m->distance, 0, TexAreaDistance);
        m->shaped = box_terrain_sculpt_bounds(sculpt, m->core);
        m->sculpt_serial = sculpt->serial;
    } else {
        m->shaped = box_terrain_shape_distance(world, shape, mods->local, v->width,
            v->section, &m->distance, m->core);
        if (m->shaped && v->core_fraction > 0 && v->core_fraction <= 1) {
            m->distance.width *= v->core_fraction;
        }
    }

    double edge = fmax((double)m->falloff, mods->spacing) + (double)m->grow;
    m->distance.range = (float)edge + 2.0f;
    m->bounds[0] = m->core[0] - edge;
    m->bounds[1] = m->core[1] - edge;
    m->bounds[2] = m->core[2] + edge;
    m->bounds[3] = m->core[3] + edge;
    m->anchor = (v->op == ModifierFlatten || v->op == ModifierAdd) && v->source &&
        ecs_is_alive(world, v->source) && ecs_has(world, v->source, TerrainAnchor)
        ? v->source : 0;
    box_terrain_modifier_target(world, mods, m, src, shape);
    if (v->op == ModifierFlatten && v->target == TargetPath) {
        box_terrain_profile_targets(m, v);
    }

    if (compare && m->shaped && m->distance.kind == ShapePolyline &&
        old.width == m->distance.width && old.range == m->distance.range)
    {
        double blend = level && m->level_profile ? 0.0 : fmax(1.0, 0.5 * v->width);
        double reach = old.range + 0.5 * old.width + blend;
        int32_t begin = ecs_vec_count(&mods->dirty) / 4;
        box_terrain_path_edits(&mods->dirty, &old, &m->distance, reach);
        const vec3 *a = ecs_vec_first(&profile), *b = ecs_vec_first(&m->profile);
        int32_t n = ecs_vec_count(&profile), count = ecs_vec_count(&m->profile);
        int32_t first = 0, last = 0;
        while (first < n && first < count &&
            !ecs_os_memcmp(a[first], b[first], ECS_SIZEOF(vec3)))
        {
            first ++;
        }

        while (last < n - first && last < count - first &&
            !ecs_os_memcmp(a[n - last - 1], b[count - last - 1], ECS_SIZEOF(vec3)))
        {
            last ++;
        }

        for (int k = 0; k < 2; k ++) {
            const vec3 *points = k ? b : a;
            int end = k ? count : n;
            for (int i = first ? first - 1 : 0; i + 1 < end && i < end - last; i ++) {
                box_terrain_segment_edit(&mods->dirty, points[i], points[i + 1], 0, 0, reach);
            }
        }

        box_terrain_path_windows(mods, begin, old.range - m->grow, m->falloff);
        m->local_edit = true;
    } else if (m->last_drawn && m->shaped && old.kind == ShapePolyline &&
        m->distance.kind == ShapePolyline)
    {
        if (grow != m->grow || falloff != m->falloff ||
            !box_terrain_same_outline(&old, &m->distance))
        {
            box_terrain_path_outline(mods, &old, grow, falloff);
        }

        box_terrain_path_outline(mods, &m->distance, m->grow, m->falloff);
        m->local_edit = true;
    }

    ecs_vec_fini_t(NULL, &profile, vec3);
    ecs_vec_fini_t(NULL, &old.points, vec2);
    ecs_vec_fini_t(NULL, &old.scales, float);
done:
    return;
}

/** Hash what the steps of a modifier are made from.
 *
 * @param m The modifier
 * @return The hash
 */
static uint64_t box_terrain_modifier_version(
    const box_terrain_modifier_t *m)
{
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &m->value, ECS_SIZEOF(TerrainModifier));
    h = box_terrain_distance_hash(&m->distance, h);
    h = box_hash_bytes(h, &m->falloff, ECS_SIZEOF(float) * 3);
    h = box_hash_bytes(h, &m->target, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &m->texture, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &m->sculpt, ECS_SIZEOF(void*));
    if (!m->sculpt) {
        h = box_hash_bytes(h, m->core, ECS_SIZEOF(double) * 4);
    }

    return box_hash_bytes(h, ecs_vec_first(&m->profile),
        ecs_vec_count(&m->profile) * ECS_SIZEOF(vec3));
}

/** Read the ground at a probe from the copy of its graph once it was evaluated after its chain
 * last changed.
 *
 * @param world The world
 * @param p The probe
 * @return Whether its value changed
 */
static bool box_terrain_probe_read(
    ecs_world_t *world,
    box_terrain_probe_t *p)
{
    const TextureStatus *status = ecs_get(world, p->texture, TextureStatus);
    box_texture_copy_t copy;
    bool result = false;
    if (!status || status->state != LoadReady ||
        (p->known && status->revision <= p->revision))
    {
        goto done;
    }

    if (!box_texture_readback(world, p->texture, &copy) || copy.revision < status->revision ||
        copy.format != ReadbackR32Float || !copy.data ||
        copy.width < BOX_TERRAIN_PROBE_TEXELS || copy.height < BOX_TERRAIN_PROBE_TEXELS)
    {
        goto done;
    }

    float value = ((const float*)copy.data)[(copy.height / 2) * copy.width + copy.width / 2];
    result = !p->known || value != p->value;
    p->value = isfinite(value) ? value : 0.0f;
    p->revision = status->revision;
    p->known = true;
done:
    return result;
}

/** Point the graph of a probe at the stack below its modifier around its point, made on first
 * use, when the chain of the stack there changed.
 *
 * @param world The world
 * @param mods The modifiers
 * @param p The probe
 * @param below Index of its modifier in the stack
 */
static void box_terrain_probe_aim(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_probe_t *p,
    int32_t below)
{
    double h = 0.5 * BOX_TERRAIN_SCULPT_SPACING * (BOX_TERRAIN_PROBE_TEXELS - 1);
    box_terrain_chain_desc_t desc = {
        .single_use = true,
        .rect = { p->x - h, p->z - h, p->x + h, p->z + h },
        .spacing = BOX_TERRAIN_SCULPT_SPACING,
        .below = below,
        .origin = { p->x - h, p->z - h },
        .width = BOX_TERRAIN_PROBE_TEXELS,
        .height = BOX_TERRAIN_PROBE_TEXELS,
        .step = { BOX_TERRAIN_SCULPT_SPACING, BOX_TERRAIN_SCULPT_SPACING },
        .priority = 1e6f
    };
    box_terrain_chain_update(world, mods, &p->chain, &desc);
    uint64_t key = p->chain ? p->chain->key : 0;
    if (p->texture && ecs_is_alive(world, p->texture) && key == p->key) {
        goto done;
    }

    if (!p->texture || !ecs_is_alive(world, p->texture)) {
        p->texture = ecs_new_w_pair(world, EcsChildOf, mods->container);
    }

    ecs_set(world, p->texture, TextureGraph, {
        .output = box_terrain_chain_output(mods, p->chain),
        .width = BOX_TERRAIN_PROBE_TEXELS,
        .height = BOX_TERRAIN_PROBE_TEXELS,
        .domain = DomainWorld,
        .window = { .x = desc.origin[0], .z = desc.origin[1], .width = (float)(2.0 * h),
            .depth = (float)(2.0 * h) },
        .format = GraphFloat,
        .priority = 1e6f
    });
    ecs_set(world, p->texture, TextureReadback, { .keep = true });
    p->revision = 0;
    p->key = key;
    p->known = false;
done:
    return;
}

/** Update the samples of the ground of a modifier and resolve its target once every one is
 * known: the ground at its entity, or the profile of its path.
 *
 * @param world The world
 * @param mods The modifiers
 * @param m The modifier
 * @param below Its index in the stack
 * @param aim Whether the stack below may have changed, so the probes find their chains again
 * @return Whether a probe that did not fail is not read yet
 */
static bool box_terrain_modifier_probe(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m,
    int32_t below,
    bool aim)
{
    box_terrain_probe_t *list = ecs_vec_first(&m->probes);
    int32_t i, count = ecs_vec_count(&m->probes), known = 0;
    bool changed = false, waiting = false;
    for (i = 0; i < count; i ++) {
        if (aim || list[i].key == UINT64_MAX) {
            box_terrain_probe_aim(world, mods, &list[i], below);
        }

        changed |= box_terrain_probe_read(world, &list[i]);
        known += list[i].known;
        if (box_terrain_derived_watch(world)) {
            box_terrain_watch_add(world, box_terrain_derived_watch(world), list[i].texture);
        }

        const TextureStatus *status = list[i].known ? NULL :
            ecs_get(world, list[i].texture, TextureStatus);
        waiting |= !list[i].known && (!status || status->state != LoadFailed);
    }

    if (count && known == count && (changed || !m->resolved)) {
        ecs_vec_set_count_t(NULL, &m->samples, float, count);
        float *samples = ecs_vec_first(&m->samples);
        for (i = 0; i < count; i ++) {
            samples[i] = list[i].value;
        }

        m->resolved = true;
        if (m->value.target == TargetGround) {
            m->target = samples[0];
        } else if (m->value.target == TargetPathGround) {
            box_terrain_profile_targets(m, &m->value);
        }
    }

    return waiting;
}

/** Check whether a modifier changes the heights.
 *
 * @param m The modifier, measured and probed
 */
static void box_terrain_modifier_settle(
    box_terrain_modifier_t *m)
{
    const TerrainModifier *v = &m->value;
    float strength = isfinite(v->strength) ? glm_clamp(v->strength, 0.0f, 1.0f) : 0.0f;
    bool effect = strength > 0.0f;
    if (v->op == ModifierAdd) {
        effect = effect && v->height != 0.0f && isfinite(v->height);
    } else if (v->op == ModifierSmooth) {
        effect = effect && m->reach > 0.0f;
    } else if (v->op == ModifierImage) {
        effect = effect && v->source && m->source;
    }

    m->drawn = m->shaped && m->resolved && effect &&
        (v->op != ModifierFlatten || isfinite(m->target));
}

/** Write the TerrainModifierStatus of a modifier when it changed.
 *
 * @param world The world
 * @param m The modifier
 */
static void box_terrain_modifier_status(
    ecs_world_t *world,
    box_terrain_modifier_t *m)
{
    const TerrainModifier *v = &m->value;
    bool path = v->target == TargetPath || v->target == TargetPathGround;
    float target = v->target == TargetGround || v->target == TargetFixed ? m->target : 0.0f;
    const float *samples = ecs_vec_first(&m->samples);
    int32_t i, n = ecs_vec_count(&m->samples);
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &m->resolved, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &target, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &path, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, samples, n * ECS_SIZEOF(float));
    h = box_hash_bytes(h, ecs_vec_first(&m->line), ecs_vec_count(&m->line) * ECS_SIZEOF(vec3));
    if (h == m->status && ecs_has(world, m->entity, TerrainModifierStatus)) {
        goto done;
    }

    m->status = h;
    TerrainModifierStatus *s = ecs_ensure(world, m->entity, TerrainModifierStatus);
    s->resolved = m->resolved;
    s->target = target;
    ecs_vec_clear(&s->heights);
    for (i = 0; path && m->resolved && i < n; i ++) {
        *ecs_vec_append_t(NULL, &s->heights, float) = samples[i];
    }

    if (path && m->resolved && v->target == TargetPath) {
        const vec3 *points = ecs_vec_first(&m->line);
        for (i = 0; i < ecs_vec_count(&m->line); i ++) {
            *ecs_vec_append_t(NULL, &s->heights, float) = points[i][2];
        }
    }

    ecs_modified(world, m->entity, TerrainModifierStatus);
done:
    return;
}

/** Free a modifier, its probes and its shape.
 *
 * @param world The world or a stage
 * @param mods The modifiers
 * @param m The modifier
 */
static void box_terrain_modifier_free(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m)
{
    box_terrain_probes_set(world, mods, m, NULL, 0);
    ecs_vec_fini_t(NULL, &m->probes, box_terrain_probe_t);
    ecs_vec_fini_t(NULL, &m->samples, float);
    ecs_vec_fini_t(NULL, &m->profile, vec3);
    ecs_vec_fini_t(NULL, &m->line, vec3);
    ecs_vec_fini_t(NULL, &m->distance.points, vec2);
    ecs_vec_fini_t(NULL, &m->distance.scales, float);
    ecs_os_free(m);
}

/** Get the modifiers of a terrain, made on first use.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return The modifiers
 */
static box_terrain_modifiers_t* box_terrain_modifiers_ensure(
    ecs_world_t *world,
    ecs_entity_t terrain)
{
    TerrainModifiers *c = ecs_ensure(world, terrain, TerrainModifiers);
    if (!c->mods) {
        c->mods = ecs_os_calloc_t(box_terrain_modifiers_t);
        c->mods->terrain = terrain;
        ecs_map_init(&c->mods->chains, NULL);
        ecs_map_init(&c->mods->anchors, NULL);
        ecs_vec_init_t(NULL, &c->mods->list, box_terrain_modifier_t*, 0);
        ecs_vec_init_t(NULL, &c->mods->sources, box_terrain_modifier_src_t, 0);
        ecs_vec_init_t(NULL, &c->mods->dirty, double, 0);
        ecs_vec_init_t(NULL, &c->mods->path_regions, box_terrain_path_region_t, 0);
        ecs_vec_init_t(NULL, &c->mods->emitted, ecs_entity_t, 0);
        ecs_modified(world, terrain, TerrainModifiers);
    }

    return c->mods;
}

/** Get the modifiers of a terrain, made with a container in its scene on first use.
 *
 * @param world The world
 * @param frame The terrain in this frame
 * @return The modifiers, NULL when the world has no TerrainModifier and the terrain had none
 */
static box_terrain_modifiers_t* box_terrain_modifiers_of(
    ecs_world_t *world,
    const box_terrain_frame_t *frame)
{
    const TerrainModifiers *c = ecs_get(world, frame->entity, TerrainModifiers);
    box_terrain_modifiers_t *result = c ? c->mods : NULL;
    if (!result && !ecs_count_id(world, ecs_id(TerrainModifier)) &&
        !ecs_count_id(world, ecs_id(TerrainAnchor)))
    {
        goto done;
    }

    if (!result) {
        result = box_terrain_modifiers_ensure(world, frame->entity);
    }

    if (!result->container || !ecs_is_alive(world, result->container)) {
        result->container = frame->scene
            ? ecs_new_w_pair(world, EcsChildOf, frame->scene) : ecs_new(world);
    }

done:
    return result;
}

/** Match the modifiers found in this frame to those kept, measure them, and dirty the bounds of
 * those that are gone.
 *
 * @param world The world
 * @param mods The modifiers, with their sources
 */
static void box_terrain_modifiers_match(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods)
{
    ecs_vec_t list;
    box_terrain_modifier_t **prev = ecs_vec_first(&mods->list);
    int32_t i, k, prev_count = ecs_vec_count(&mods->list);
    const box_terrain_modifier_src_t *src = ecs_vec_first(&mods->sources);
    ecs_vec_init_t(NULL, &list, box_terrain_modifier_t*, 0);
    for (i = 0; i < ecs_vec_count(&mods->sources); i ++) {
        box_terrain_modifier_t *m = NULL;
        for (k = 0; k < prev_count && !m; k ++) {
            if (prev[k] && prev[k]->entity == src[i].entity) {
                m = prev[k];
                prev[k] = NULL;
            }
        }

        if (!m) {
            m = ecs_os_calloc_t(box_terrain_modifier_t);
            ecs_vec_init_t(NULL, &m->line, vec3, 0);
            ecs_vec_init_t(NULL, &m->profile, vec3, 0);
            ecs_vec_init_t(NULL, &m->probes, box_terrain_probe_t, 0);
            ecs_vec_init_t(NULL, &m->samples, float, 0);
            m->entity = src[i].entity;
        }

        box_terrain_modifier_measure(world, mods, m, &src[i]);
        *ecs_vec_append_t(NULL, &list, box_terrain_modifier_t*) = m;
    }

    for (k = 0; k < prev_count; k ++) {
        if (prev[k]) {
            if (prev[k]->last_drawn) {
                box_terrain_modifiers_dirty_add(mods, prev[k]->last);
            }

            box_terrain_modifier_free(world, mods, prev[k]);
        }
    }

    ecs_vec_fini_t(NULL, &mods->list, box_terrain_modifier_t*);
    mods->list = list;
}

/** Check whether an entity is below a terrain.
 *
 * @param world The world
 * @param e The entity
 * @param terrain The terrain
 * @return Whether it is
 */
static bool box_terrain_anchor_below(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t terrain)
{
    ecs_entity_t cur = ecs_get_parent(world, e);
    int32_t depth = 0;
    while (cur && cur != terrain && depth ++ < 64) {
        cur = ecs_get_parent(world, cur);
    }

    return cur == terrain;
}

/** Free the gate texture of an anchor and give back its chain.
 *
 * @param world The world or a stage
 * @param mods The modifiers
 * @param a The anchor
 */
static void box_terrain_anchor_free(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_anchor_t *a)
{
    if (!ecs_is_fini(world)) {
        if (a->heights && ecs_is_alive(world, a->heights)) {
            ecs_delete(world, a->heights);
        }

        if (a->node && ecs_is_alive(world, a->node)) {
            ecs_delete(world, a->node);
        }

        if (ecs_is_alive(world, a->entity)) {
            ecs_remove(world, a->entity, TextureGraph);
        }

        box_terrain_chain_release(world, mods, a->chain);
    }

    ecs_os_free(a);
}

/** Point the gate texture of an anchor at the authored stack around its point and its gate: the
 * heights of the 3 by 3 texels around the point, and on the anchor entity the gate on them.
 *
 * @param world The world
 * @param mods The modifiers
 * @param a The anchor, its point set
 * @param value Its TerrainAnchor
 * @param below Modifiers of the authored stack
 * @param aim Whether the stack may have changed or the point moved
 */
static void box_terrain_anchor_aim(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_anchor_t *a,
    const TerrainAnchor *value,
    int32_t below,
    bool aim)
{
    double s = BOX_TERRAIN_SCULPT_SPACING, h = 0.5 * s * (BOX_TERRAIN_PROBE_TEXELS - 1);
    TextureGraphWindow window = { .x = a->x - h, .z = a->z - h,
        .width = (float)(2.0 * h), .depth = (float)(2.0 * h) };
    uint64_t gate = box_hash_bytes(BOX_HASH_SEED, value, ECS_SIZEOF(TerrainAnchor));
    bool made = a->heights && ecs_is_alive(world, a->heights) && a->node &&
        ecs_is_alive(world, a->node);
    if (!made) {
        a->heights = ecs_new_w_pair(world, EcsChildOf, mods->container);
        a->node = ecs_new_w_pair(world, EcsChildOf, mods->container);
        aim = true;
        a->gate = 0;
    }

    if (aim) {
        box_terrain_chain_desc_t desc = {
            .single_use = true,
            .rect = { a->x - h, a->z - h, a->x + h, a->z + h },
            .spacing = s,
            .below = below,
            .origin = { a->x - h, a->z - h },
            .width = BOX_TERRAIN_PROBE_TEXELS,
            .height = BOX_TERRAIN_PROBE_TEXELS,
            .step = { s, s },
            .priority = 1e6f
        };
        box_terrain_chain_update(world, mods, &a->chain, &desc);
    }

    uint64_t key = a->chain ? a->chain->key : 0;
    if (aim && (key != a->key || !made)) {
        ecs_set(world, a->heights, TextureGraph, {
            .output = box_terrain_chain_output(mods, a->chain),
            .width = BOX_TERRAIN_PROBE_TEXELS,
            .height = BOX_TERRAIN_PROBE_TEXELS,
            .domain = DomainWorld,
            .window = window,
            .format = GraphFloat,
            .priority = 1e6f
        });
        a->key = key;
    }

    if (gate != a->gate) {
        TerrainGateNode node = { .texture = a->heights, .gate = { value->factor, value->random,
            (float)s, 0 }, .linear = true };
        glm_vec4_copy((float*)value->height, node.height);
        glm_vec4_copy((float*)value->slope, node.slope);
        ecs_set_ptr(world, a->node, TerrainGateNode, &node);
        a->gate = gate;
    }

    if (!made || aim) {
        ecs_set(world, a->entity, TextureGraph, {
            .output = a->node,
            .width = BOX_TERRAIN_PROBE_TEXELS,
            .height = BOX_TERRAIN_PROBE_TEXELS,
            .domain = DomainWorld,
            .window = window,
            .format = GraphFloat4,
            .priority = 1e6f
        });
    }
}

/** Keep the gate textures of the anchors below a terrain pointed at the authored stack around
 * their points, and free those of anchors that are gone.
 *
 * @param world The world
 * @param mods The modifiers
 * @param aim Whether the stack may have changed
 */
static void box_terrain_anchors_update(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    bool aim)
{
    int32_t i, below = box_terrain_modifiers_authored(mods);
    ecs_vec_t gone;
    ecs_vec_init_t(NULL, &gone, ecs_entity_t, 0);
    ecs_map_iter_t mit = ecs_map_iter(&mods->anchors);
    while (ecs_map_next(&mit)) {
        ((box_terrain_anchor_t*)ecs_map_ptr(&mit))->seen = false;
    }

    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainAnchor));
    while (ecs_each_next(&it)) {
        const TerrainAnchor *values = ecs_field(&it, TerrainAnchor, 0);
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            WorldTransform t;
            if (box_terrain_derived_watch(world)) {
                box_terrain_watch_add(world, box_terrain_derived_watch(world), e);
            }

            if (!box_terrain_anchor_below(world, e, mods->terrain)) {
                continue;
            }

            box_terrain_anchor_t *a = ecs_map_get_deref(&mods->anchors, box_terrain_anchor_t, e);
            if (!a) {
                a = ecs_os_calloc_t(box_terrain_anchor_t);
                a->entity = e;
                ecs_map_insert_ptr(&mods->anchors, e, a);
            }

            box_terrain_transform(world, e, &t);
            double x = t.position[0] - mods->local[0], z = t.position[2] - mods->local[2];
            bool moved = x != a->x || z != a->z;
            a->x = x;
            a->z = z;
            a->seen = true;
            box_terrain_anchor_aim(world, mods, a, &values[i], below, aim || moved);
        }
    }

    mit = ecs_map_iter(&mods->anchors);
    while (ecs_map_next(&mit)) {
        box_terrain_anchor_t *a = ecs_map_ptr(&mit);
        if (!a->seen) {
            *ecs_vec_append_t(NULL, &gone, ecs_entity_t) = a->entity;
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        ecs_entity_t e = ecs_vec_get_t(&gone, ecs_entity_t, i)[0];
        box_terrain_anchor_free(world, mods,
            ecs_map_get_deref(&mods->anchors, box_terrain_anchor_t, e));
        ecs_map_remove(&mods->anchors, e);
    }

    ecs_vec_fini_t(NULL, &gone, ecs_entity_t);
}

/** Dirty the bounds before and after of a modifier whose state changed. A sculpt that keeps
 * drawing dirties the tiles it added instead (box_terrain_sculpt_flush).
 *
 * @param mods The modifiers
 * @param m The modifier, measured, probed and settled
 * @param below The modifier below it in the stack, 0 for none, so a change of the order dirties
 * the modifiers that moved
 */
static void box_terrain_modifier_mark(
    box_terrain_modifiers_t *mods,
    box_terrain_modifier_t *m,
    ecs_entity_t below)
{
    uint64_t state = box_hash_bytes(m->version, &m->drawn, ECS_SIZEOF(bool));
    state = box_hash_bytes(state, &below, ECS_SIZEOF(ecs_entity_t));
    bool kept = m->sculpt && m->drawn && m->last_drawn;
    if (!m->sculpt) {
        state = box_hash_bytes(state, m->bounds, ECS_SIZEOF(double) * 4);
    }

    bool localized = m->local_edit && m->drawn && m->last_drawn && below == m->below;
    m->below = below;
    if (state != m->state && !kept && !localized) {
        if (m->last_drawn) {
            box_terrain_modifiers_dirty_add(mods, m->last);
        }

        if (m->drawn) {
            box_terrain_modifiers_dirty_add(mods, m->bounds);
        }
    }

    ecs_os_memcpy_n(m->last, m->bounds, double, 4);
    m->last_drawn = m->drawn;
    m->state = state;
}

void box_terrain_modifiers_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_of(world, frame);
    int32_t i, count;
    if (!mods) {
        goto done;
    }

    ecs_vec_clear(&mods->dirty);
    ecs_vec_clear(&mods->path_regions);
    box_terrain_position(world, frame->entity, mods->local);
    mods->height = frame->value.height;
    mods->spacing = box_terrain_modifiers_spacing(&frame->value);
    box_terrain_modifiers_gather(world, mods);
    box_terrain_modifiers_match(world, mods);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    count = ecs_vec_count(&mods->list);
    for (i = 0; i < count; i ++) {
        box_terrain_modifier_t *m = list[i];
        if (m->sculpt) {
            box_terrain_sculpt_flush(world, m->sculpt, frame->scene, &mods->dirty);
        }
    }

    bool aim = ecs_vec_count(&mods->dirty) > 0;
    int32_t authored = box_terrain_modifiers_authored(mods);
    mods->probing = 0;
    for (i = 0; i < count; i ++) {
        box_terrain_modifier_t *m = list[i];
        mods->probing += box_terrain_modifier_probe(world, mods, m,
            m->emitted ? authored : i, aim) && m->shaped;
        box_terrain_modifier_settle(m);
        m->version = box_terrain_modifier_version(m);
        box_terrain_modifier_mark(mods, m, i ? list[i - 1]->entity : 0);
        aim |= ecs_vec_count(&mods->dirty) > 0;
        box_terrain_modifier_status(world, m);
    }

    box_terrain_anchors_update(world, mods, aim);
    mods->updates ++;
done:
    return;
}

bool box_terrain_modifiers_touch(
    const box_terrain_modifiers_t *mods,
    const double window[4])
{
    return box_terrain_modifiers_touch_at(mods, window, DBL_MAX);
}

bool box_terrain_modifiers_touch_at(
    const box_terrain_modifiers_t *mods,
    const double window[4],
    double spacing)
{
    const double *r = mods ? ecs_vec_first(&mods->dirty) : NULL;
    int32_t n = mods ? ecs_vec_count(&mods->dirty) / 4 : 0;
    const box_terrain_path_region_t *regions = mods ? ecs_vec_first(&mods->path_regions) : NULL;
    int32_t count = mods ? ecs_vec_count(&mods->path_regions) : 0;
    bool result = false;
    int32_t index = 0;
    for (int32_t i = 0; i < n && !result; ) {
        int32_t end = index < count ? regions[index].first : n;
        double inset = 0.0;
        if (i == end) {
            const box_terrain_path_region_t *region = &regions[index ++];
            end = region->end;
            inset = fmax(0.0, region->margin - fmax(spacing, region->falloff) - 1e-3);
        }

        for (; i < end && !result; i ++) {
            const double *b = &r[i * 4];
            result = b[0] + inset <= window[2] && b[2] - inset >= window[0] &&
                b[1] + inset <= window[3] && b[3] - inset >= window[1];
        }
    }

    return result;
}

int32_t box_terrain_modifiers_authored(
    const box_terrain_modifiers_t *mods)
{
    box_terrain_modifier_t *const *list = mods ? ecs_vec_first(&mods->list) : NULL;
    int32_t i, count = mods ? ecs_vec_count(&mods->list) : 0, result = 0;
    for (i = 0; i < count; i ++) {
        result += !list[i]->emitted;
    }

    return result;
}

box_terrain_modifiers_t* box_terrain_modifiers_get(
    const ecs_world_t *world,
    ecs_entity_t terrain)
{
    const TerrainModifiers *c = terrain && ecs_id(TerrainModifiers)
        ? ecs_get(world, terrain, TerrainModifiers) : NULL;

    return c ? c->mods : NULL;
}

void box_terrain_modifiers_emit(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const ecs_entity_t *modifiers,
    int32_t count)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_ensure(world, terrain);
    if (ecs_vec_count(&mods->emitted) != count || (count &&
        ecs_os_memcmp(ecs_vec_first(&mods->emitted), modifiers,
            count * ECS_SIZEOF(ecs_entity_t))))
    {
        box_terrain_watch_touch(world);
    }

    ecs_vec_set_count_t(NULL, &mods->emitted, ecs_entity_t, count);
    ecs_os_memcpy_n(ecs_vec_first(&mods->emitted), modifiers, ecs_entity_t, count);
}

const double* box_terrain_modifier_dirty(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count)
{
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    *count = mods ? ecs_vec_count(&mods->dirty) / 4 : 0;

    return *count ? ecs_vec_first(&mods->dirty) : NULL;
}

/** Free the modifiers of a terrain and their chains, without deleting entities.
 *
 * @param mods The modifiers, NULL for none
 */
static void box_terrain_modifiers_free(
    box_terrain_modifiers_t *mods)
{
    int32_t i;
    if (!mods) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&mods->list); i ++) {
        box_terrain_modifier_t *m = ecs_vec_get_t(&mods->list, box_terrain_modifier_t*, i)[0];
        ecs_vec_fini_t(NULL, &m->probes, box_terrain_probe_t);
        ecs_vec_fini_t(NULL, &m->samples, float);
        ecs_vec_fini_t(NULL, &m->profile, vec3);
        ecs_vec_fini_t(NULL, &m->line, vec3);
        ecs_vec_fini_t(NULL, &m->distance.points, vec2);
        ecs_vec_fini_t(NULL, &m->distance.scales, float);
        ecs_os_free(m);
    }

    ecs_map_iter_t it = ecs_map_iter(&mods->chains);
    while (ecs_map_next(&it)) {
        box_terrain_chain_t *chain = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &chain->nodes, ecs_entity_t);
        ecs_os_free(chain);
    }

    ecs_map_fini(&mods->chains);
    it = ecs_map_iter(&mods->anchors);
    while (ecs_map_next(&it)) {
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&mods->anchors);
    ecs_vec_fini_t(NULL, &mods->list, box_terrain_modifier_t*);
    ecs_vec_fini_t(NULL, &mods->dirty, double);
    ecs_vec_fini_t(NULL, &mods->path_regions, box_terrain_path_region_t);
    ecs_vec_fini_t(NULL, &mods->emitted, ecs_entity_t);
    ecs_vec_fini(NULL, &mods->sources, ECS_SIZEOF(box_terrain_modifier_src_t));
    ecs_os_free(mods);
done:
    return;
}

void box_terrain_modifiers_release(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainModifiers *c = ecs_get(world, e, TerrainModifiers);
    if (c && c->mods && c->mods->container && ecs_is_alive(world, c->mods->container) &&
        !ecs_is_fini(world))
    {
        ecs_delete(world, c->mods->container);
    }

    ecs_remove(world, e, TerrainModifiers);
}

/** Free the modifiers of TerrainModifiers values, without deleting entities.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_modifiers_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainModifiers *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_modifiers_free(values[i].mods);
        values[i].mods = NULL;
    }
}

/** Move TerrainModifiers values with their modifiers.
 *
 * @param dst The values moved to
 * @param src The values moved from, left without modifiers
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_modifiers_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainModifiers *to = dst, *from = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_modifiers_free(to[i].mods);
        to[i].mods = from[i].mods;
        from[i].mods = NULL;
    }
}

/** Copy TerrainModifiers: a copy keeps modifiers of its own, made by its first update.
 *
 * @param dst The values copied to
 * @param src The values copied from
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_modifiers_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)dst;
    (void)src;
    (void)count;
    (void)ti;
}

void box_terrain_modifier_import(
    ecs_world_t *world)
{
    box_types_default(world, TerrainModifier, {
        .strength = 1.0f
    });
    box_owned_hooks(world, TerrainModifierStatus,
        BOX_OWNED_VEC(TerrainModifierStatus, heights, float));
    ecs_add_id(world, ecs_id(TerrainModifierStatus), RuntimeState);
    ecs_add_pair(world, ecs_id(TerrainModifierStatus), EcsOnInstantiate, EcsDontInherit);
    ECS_COMPONENT_DEFINE(world, TerrainModifiers);
    ecs_set_hooks(world, TerrainModifiers, {
        .ctor = flecs_default_ctor,
        .dtor = box_terrain_modifiers_dtor,
        .move = box_terrain_modifiers_move,
        .copy = box_terrain_modifiers_copy
    });
    ecs_add_pair(world, ecs_id(TerrainModifiers), EcsOnInstantiate, EcsDontInherit);
    box_terrain_sculpt_import(world);
}
