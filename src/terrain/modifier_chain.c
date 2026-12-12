/**
 * @file terrain/modifier_chain.c
 * @brief The chains of nodes the height modifiers of a terrain lower to: per window the steps of
 * the modifiers that reach it over the height node, shared by the windows that read the same
 * steps, and the graphs of the drawn tiles and query tiles pointed at them.
 */

#include "modifier.h"
#include <math.h>

/** Cells of the next coarser level the masks and rule filters of a tile read beyond its rule
 * window at most */
#define BOX_TERRAIN_CHAIN_APRON (4.0)

/** What lowering a modifier into a chain reads */
typedef struct box_terrain_lowering_ctx_t {
    ecs_world_t *world;     /**< The world */
    ecs_entity_t parent;    /**< Parent of the nodes, the container of the chain */
    double spacing;         /**< Meters between the texels of the windows of the chain */
} box_terrain_lowering_ctx_t;

/** Make a node of a chain.
 *
 * @param l The lowering
 * @return The node entity
 */
static ecs_entity_t box_terrain_chain_node(
    const box_terrain_lowering_ctx_t *l)
{
    return ecs_new_w_pair(l->world, EcsChildOf, l->parent);
}

/** Get the falloff of a modifier in a chain: at least a texel of its windows, so its edge does
 * not alias.
 *
 * @param m The modifier
 * @param spacing Meters between the texels of the windows
 * @return Meters
 */
static float box_terrain_chain_falloff(
    const box_terrain_modifier_t *m,
    double spacing)
{
    return (float)fmax((double)m->falloff, spacing);
}

/** Get the strength of a modifier, 0 to 1.
 *
 * @param m The modifier
 * @return The strength
 */
static float box_terrain_chain_strength(
    const box_terrain_modifier_t *m)
{
    float s = m->value.strength;

    return isfinite(s) ? glm_clamp(s, 0.0f, 1.0f) : 0.0f;
}

/** Fill a vector with a value.
 *
 * @param v The value
 * @param out Receives the value in each channel
 */
static void box_terrain_chain_splat(
    float v,
    vec4 out)
{
    out[0] = out[1] = out[2] = out[3] = v;
}

/** Lower the distance of a modifier to its shape, shifted by its edge noise.
 *
 * @param l The lowering
 * @param m The modifier
 * @return The node
 */
static ecs_entity_t box_terrain_chain_distance(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m)
{
    const AreaNoise *n = &m->value.edge_noise;
    float amp = isfinite(n->amplitude) ? fabsf(n->amplitude) : 0.0f;
    float scale = isfinite(n->scale) && n->scale > 0.0f ? n->scale : 8.0f;
    ecs_entity_t result = box_terrain_chain_node(l);
    TexAreaDistance d = m->distance;
    d.points = (ecs_vec_t){0};
    ecs_set_ptr(l->world, result, TexAreaDistance, &d);
    TexAreaDistance *dst = ecs_get_mut(l->world, result, TexAreaDistance);
    int32_t count = ecs_vec_count(&m->distance.points);
    ecs_vec_set_count_t(NULL, &dst->points, vec2, count);
    ecs_os_memcpy_n(ecs_vec_first(&dst->points), ecs_vec_first(&m->distance.points), vec2, count);
    ecs_modified(l->world, result, TexAreaDistance);
    if (amp > 0.0f) {
        ecs_entity_t noise = box_terrain_chain_node(l), scaled = box_terrain_chain_node(l);
        ecs_entity_t sum = box_terrain_chain_node(l), noisy = box_terrain_chain_node(l);
        TexMultiply mul = { .a = noise };
        TexSubtract sub = { .a = sum };
        box_terrain_chain_splat(2.0f * amp, mul.b_value);
        box_terrain_chain_splat(amp, sub.b_value);
        ecs_set(l->world, noise, TexNoise, { .frequency = 1.0f / scale, .octaves = 2,
            .lacunarity = 2.0f, .gain = 0.5f, .seed = n->seed, .offset = 1.0f,
            .channels = 1 });
        ecs_set_ptr(l->world, scaled, TexMultiply, &mul);
        ecs_set(l->world, sum, TexAdd, { .a = result, .b = scaled });
        ecs_set_ptr(l->world, noisy, TexSubtract, &sub);
        result = noisy;
    }

    return result;
}

/** Lower the weight of a modifier: its coverage, 1 in its shape fading to 0 over a falloff
 * outside it, times its strength.
 *
 * @param l The lowering
 * @param m The modifier
 * @param falloff Node of the falloff, 0 for falloff_value
 * @param falloff_value Meters of the falloff without a node
 * @return The node
 */
static ecs_entity_t box_terrain_chain_weight(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t falloff,
    float falloff_value)
{
    ecs_entity_t step = box_terrain_chain_node(l), result = box_terrain_chain_node(l);
    float strength = box_terrain_chain_strength(m);
    TexSmoothstep s = { .input = box_terrain_chain_distance(l, m), .edge1 = falloff };
    TexSubtract sub = { .b = step };
    box_terrain_chain_splat(0.0f, s.edge0_value);
    box_terrain_chain_splat(falloff_value, s.edge1_value);
    box_terrain_chain_splat(strength, sub.a_value);
    ecs_set_ptr(l->world, step, TexSmoothstep, &s);
    if (strength != 1.0f) {
        ecs_entity_t scaled = box_terrain_chain_node(l);
        TexMultiply mul = { .a = step };
        box_terrain_chain_splat(strength, mul.b_value);
        ecs_set_ptr(l->world, scaled, TexMultiply, &mul);
        sub.b = scaled;
    }

    ecs_set_ptr(l->world, result, TexSubtract, &sub);

    return result;
}

/** Lower the target of a ModifierFlatten with its height: a constant, or the profile of its path
 * interpolated at the nearest point of the line.
 *
 * @param l The lowering
 * @param m The modifier
 * @param value Receives the target without a node
 * @return The node, 0 for value
 */
static ecs_entity_t box_terrain_chain_target(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    float *value)
{
    const TerrainModifier *v = &m->value;
    const vec3 *points = ecs_vec_first(&m->profile);
    int32_t i, count = ecs_vec_count(&m->profile);
    ecs_entity_t result = 0;
    *value = m->target + (isfinite(v->height) ? v->height : 0.0f);
    if (v->target != TargetPath && v->target != TargetPathGround) {
        goto done;
    }

    float width = isfinite(v->width) && v->width > 0.0f ? v->width : 0.0f;
    result = box_terrain_chain_node(l);
    ecs_set(l->world, result, TexPathValue, {
        .range = (float)(m->bounds[2] - m->bounds[0] + m->bounds[3] - m->bounds[1]),
        .blend = fmaxf(0.5f * width, 1.0f),
        .x = points[0][0],
        .z = points[0][1]
    });
    TexPathValue *pv = ecs_get_mut(l->world, result, TexPathValue);
    ecs_vec_set_count_t(NULL, &pv->points, vec3, count);
    vec3 *dst = ecs_vec_first(&pv->points);
    for (i = 0; i < count; i ++) {
        dst[i][0] = points[i][0] - points[0][0];
        dst[i][1] = points[i][1] - points[0][1];
        dst[i][2] = points[i][2];
    }

    ecs_modified(l->world, result, TexPathValue);
done:
    return result;
}

/** Lower a ModifierFlatten: the heights below mixed toward the target, or the lower or higher
 * of the two for a cut or fill, by the weight; a bank widens the falloff with the depth.
 *
 * @param l The lowering
 * @param m The modifier
 * @param h Node of the heights below
 * @return Node of the heights after it
 */
static ecs_entity_t box_terrain_chain_flatten(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t h)
{
    const TerrainModifier *v = &m->value;
    float value, w = box_terrain_chain_falloff(m, l->spacing);
    ecs_entity_t target = box_terrain_chain_target(l, m, &value), lim = target;
    ecs_entity_t falloff = 0, result = box_terrain_chain_node(l);
    if (v->limit == LimitCut || v->limit == LimitFill) {
        lim = box_terrain_chain_node(l);
        vec4 b;
        box_terrain_chain_splat(value, b);
        if (v->limit == LimitCut) {
            ecs_set(l->world, lim, TexMin, { .a = h, .b = target,
                .b_value = { b[0], b[1], b[2], b[3] } });
        } else {
            ecs_set(l->world, lim, TexMax, { .a = h, .b = target,
                .b_value = { b[0], b[1], b[2], b[3] } });
        }
    }

    if (isfinite(v->bank) && v->bank > 0.0f) {
        float slope = tanf(glm_rad(glm_clamp(v->bank, 1.0f, 89.0f)));
        ecs_entity_t diff = box_terrain_chain_node(l), depth = box_terrain_chain_node(l);
        ecs_entity_t wide = box_terrain_chain_node(l);
        falloff = box_terrain_chain_node(l);
        TexSubtract sub = { .a = lim, .b = h };
        TexMultiply mul = { .a = depth };
        TexClamp clamp = { .input = wide };
        box_terrain_chain_splat(value, sub.a_value);
        box_terrain_chain_splat(1.5f / slope, mul.b_value);
        box_terrain_chain_splat(w, clamp.min_value);
        box_terrain_chain_splat(w + BOX_TERRAIN_BANK_REACH, clamp.max_value);
        ecs_set_ptr(l->world, diff, TexSubtract, &sub);
        ecs_set(l->world, depth, TexAbs, { .input = diff });
        ecs_set_ptr(l->world, wide, TexMultiply, &mul);
        ecs_set_ptr(l->world, falloff, TexClamp, &clamp);
    }

    TexMix mix = { .a = h, .b = lim, .factor = box_terrain_chain_weight(l, m, falloff, w) };
    box_terrain_chain_splat(value, mix.b_value);
    ecs_set_ptr(l->world, result, TexMix, &mix);

    return result;
}

/** Lower a ModifierAdd: height added by the weight, whose falloff a bank widens to keep the slope
 * of the step.
 *
 * @param l The lowering
 * @param m The modifier
 * @param h Node of the heights below
 * @return Node of the heights after it
 */
static ecs_entity_t box_terrain_chain_add(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t h)
{
    const TerrainModifier *v = &m->value;
    float w = box_terrain_chain_falloff(m, l->spacing);
    ecs_entity_t scaled = box_terrain_chain_node(l), result = box_terrain_chain_node(l);
    if (isfinite(v->bank) && v->bank > 0.0f) {
        float slope = tanf(glm_rad(glm_clamp(v->bank, 1.0f, 89.0f)));
        w = glm_clamp(1.5f * fabsf(v->height) / slope, w, w + BOX_TERRAIN_BANK_REACH);
    }

    TexMultiply mul = { .a = box_terrain_chain_weight(l, m, 0, w) };
    box_terrain_chain_splat(v->height, mul.b_value);
    ecs_set_ptr(l->world, scaled, TexMultiply, &mul);
    ecs_set(l->world, result, TexAdd, { .a = h, .b = scaled });

    return result;
}

/** Lower a ModifierSmooth: the heights below mixed toward their blur by the weight.
 *
 * @param l The lowering
 * @param m The modifier
 * @param h Node of the heights below
 * @return Node of the heights after it
 */
static ecs_entity_t box_terrain_chain_smooth(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t h)
{
    ecs_entity_t blur = box_terrain_chain_node(l), result = box_terrain_chain_node(l);
    float w = box_terrain_chain_falloff(m, l->spacing);
    ecs_set(l->world, blur, TexBlur, { .input = h, .radius = m->reach });
    ecs_set(l->world, result, TexMix, { .a = h, .b = blur,
        .factor = box_terrain_chain_weight(l, m, 0, w) });

    return result;
}

/** Lower the source of a ModifierImage: the red of a texture spanning its shape, or a scalar
 * node, times its height.
 *
 * @param l The lowering
 * @param m The modifier
 * @return The node
 */
static ecs_entity_t box_terrain_chain_source(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m)
{
    const TerrainModifier *v = &m->value;
    const TexAreaDistance *d = &m->distance;
    float factor = isfinite(v->height) && v->height != 0.0f ? v->height : 1.0f;
    ecs_entity_t result = v->source;
    if (m->texture) {
        bool oriented = d->kind == ShapeEllipse || d->kind == ShapeRectangle;
        double angle = oriented ? glm_rad(d->angle) : 0.0;
        double hx = oriented ? d->half[0] : 0.5 * (m->core[2] - m->core[0]);
        double hz = oriented ? d->half[1] : 0.5 * (m->core[3] - m->core[1]);
        double cx = oriented ? d->x + d->center[0] : 0.5 * (m->core[0] + m->core[2]);
        double cz = oriented ? d->z + d->center[1] : 0.5 * (m->core[1] + m->core[3]);
        double c = cos(angle), s = sin(angle);
        hx = hx > 1e-3 ? hx : 1e-3;
        hz = hz > 1e-3 ? hz : 1e-3;
        result = box_terrain_chain_node(l);
        ecs_set(l->world, result, TerrainStampNode, {
            .texture = v->source,
            .axes = { (float)(c / (2.0 * hx)), (float)(s / (2.0 * hx)),
                (float)(-s / (2.0 * hz)), (float)(c / (2.0 * hz)) },
            .x = cx,
            .z = cz,
            .linear = true
        });
    }

    if (factor != 1.0f) {
        ecs_entity_t scaled = box_terrain_chain_node(l);
        TexMultiply mul = { .a = result };
        box_terrain_chain_splat(factor, mul.b_value);
        ecs_set_ptr(l->world, scaled, TexMultiply, &mul);
        result = scaled;
    }

    return result;
}

/** Lower a ModifierImage: its source added by the weight, or replacing the heights below.
 *
 * @param l The lowering
 * @param m The modifier
 * @param h Node of the heights below
 * @return Node of the heights after it
 */
static ecs_entity_t box_terrain_chain_image(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t h)
{
    ecs_entity_t source = box_terrain_chain_source(l, m), result = box_terrain_chain_node(l);
    ecs_entity_t k = box_terrain_chain_weight(l, m, 0, box_terrain_chain_falloff(m, l->spacing));
    if (m->value.replace) {
        ecs_set(l->world, result, TexMix, { .a = h, .b = source, .factor = k });
    } else {
        ecs_entity_t scaled = box_terrain_chain_node(l);
        ecs_set(l->world, scaled, TexMultiply, { .a = source, .b = k });
        ecs_set(l->world, result, TexAdd, { .a = h, .b = scaled });
    }

    return result;
}

/** Lower a ModifierSculpt: the deltas of the images of its sculpt the windows read, times its
 * strength, added to the heights below.
 *
 * @param l The lowering
 * @param m The modifier
 * @param h Node of the heights below
 * @param nodes The nodes of the images
 * @param count Nodes
 * @return Node of the heights after it
 */
static ecs_entity_t box_terrain_chain_sculpt(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_entity_t h,
    const ecs_entity_t *nodes,
    int32_t count)
{
    float strength = box_terrain_chain_strength(m);
    ecs_entity_t sum = nodes[0], result = box_terrain_chain_node(l);
    int32_t i;
    for (i = 1; i < count; i ++) {
        ecs_entity_t next = box_terrain_chain_node(l);
        ecs_set(l->world, next, TexAdd, { .a = sum, .b = nodes[i] });
        sum = next;
    }

    if (strength != 1.0f) {
        ecs_entity_t scaled = box_terrain_chain_node(l);
        TexMultiply mul = { .a = sum };
        box_terrain_chain_splat(strength, mul.b_value);
        ecs_set_ptr(l->world, scaled, TexMultiply, &mul);
        sum = scaled;
    }

    ecs_set(l->world, result, TexAdd, { .a = h, .b = sum });

    return result;
}

/** Check whether two rectangles touch.
 *
 * @param a The first, least x and z and greatest x and z
 * @param b The second
 * @return Whether they do
 */
static bool box_terrain_chain_touch(
    const double a[4],
    const double b[4])
{
    return !(a[0] > b[2] || a[2] < b[0] || a[1] > b[3] || a[3] < b[1]);
}

/** The modifiers of a chain and what the key of the chain hashes, before it is made */
typedef struct box_terrain_chain_plan_t {
    box_terrain_modifier_t *mods[BOX_TERRAIN_TILE_MODIFIERS]; /**< Bottom first */
    ecs_entity_t sculpt[BOX_TERRAIN_TILE_MODIFIERS][BOX_TERRAIN_SCULPT_NODES]; /**< Images of
                             *   each ModifierSculpt */
    int32_t sculpt_count[BOX_TERRAIN_TILE_MODIFIERS]; /**< Images of each */
    int32_t count;          /**< Modifiers */
    uint64_t key;           /**< Key of the chain */
} box_terrain_chain_plan_t;

/** Find the modifiers of the stack below an index whose effect reaches a window, top first,
 * growing the window by the reach of each smooth found, and the images of the sculpts.
 *
 * @param world The world
 * @param mods The modifiers
 * @param window The window
 * @param spacing Meters between its texels
 * @param below Modifiers of the stack to take from the bottom
 * @param out Receives the plan
 */
static void box_terrain_chain_plan(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    const double window[4],
    double spacing,
    int32_t below,
    box_terrain_chain_plan_t *out)
{
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    double rect[4] = { window[0], window[1], window[2], window[3] };
    int32_t i, k, n = 0, level = box_terrain_sculpt_level(spacing);
    box_terrain_modifier_t *found[BOX_TERRAIN_TILE_MODIFIERS];
    double rects[BOX_TERRAIN_TILE_MODIFIERS][4];
    for (i = below - 1; i >= 0 && n < BOX_TERRAIN_TILE_MODIFIERS; i --) {
        box_terrain_modifier_t *m = list[i];
        if (!m->drawn || !box_terrain_chain_touch(m->bounds, rect)) {
            continue;
        }

        found[n] = m;
        ecs_os_memcpy_n(rects[n], rect, double, 4);
        n ++;
        rect[0] -= m->reach;
        rect[1] -= m->reach;
        rect[2] += m->reach;
        rect[3] += m->reach;
    }

    out->count = 0;
    out->key = box_hash_bytes(BOX_HASH_SEED, &mods->height, ECS_SIZEOF(ecs_entity_t));
    for (i = n - 1; i >= 0; i --) {
        box_terrain_modifier_t *m = found[i];
        int32_t c = out->count;
        float falloff = box_terrain_chain_falloff(m, spacing);
        out->mods[c] = m;
        out->sculpt_count[c] = 0;
        if (m->sculpt) {
            uint64_t keys[BOX_TERRAIN_SCULPT_NODES];
            double grown[4] = { rects[i][0] - spacing, rects[i][1] - spacing,
                rects[i][2] + spacing, rects[i][3] + spacing };
            out->sculpt_count[c] = box_terrain_sculpt_nodes(world, m->sculpt, level, grown,
                out->sculpt[c], keys);
            if (!out->sculpt_count[c]) {
                continue;
            }

            for (k = 0; k < out->sculpt_count[c]; k ++) {
                out->key = box_hash_bytes(out->key, &keys[k], ECS_SIZEOF(uint64_t));
            }

            out->key = box_hash_bytes(out->key, &level, ECS_SIZEOF(int32_t));
        }

        out->key = box_hash_bytes(out->key, &m->entity, ECS_SIZEOF(ecs_entity_t));
        out->key = box_hash_bytes(out->key, &m->version, ECS_SIZEOF(uint64_t));
        out->key = box_hash_bytes(out->key, &falloff, ECS_SIZEOF(float));
        out->count ++;
    }

    out->key = out->count ? out->key : 0;
}

/** Make the nodes of a chain from its plan.
 *
 * @param world The world
 * @param mods The modifiers
 * @param plan The plan
 * @param spacing Meters between the texels of its windows
 * @return The chain
 */
static box_terrain_chain_t* box_terrain_chain_make(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    const box_terrain_chain_plan_t *plan,
    double spacing)
{
    box_terrain_chain_t *result = ecs_os_calloc_t(box_terrain_chain_t);
    ecs_entity_t h = mods->height;
    int32_t i;
    result->key = plan->key;
    result->container = ecs_new_w_pair(world, EcsChildOf, mods->container);
    for (i = 0; i < plan->count; i ++) {
        box_terrain_modifier_t *m = plan->mods[i];
        box_terrain_lowering_ctx_t l = { .world = world, .parent = result->container,
            .spacing = spacing };
        result->modifiers[result->count ++] = m->entity;
        switch (m->value.op) {
        case ModifierFlatten:
            h = box_terrain_chain_flatten(&l, m, h);
            break;
        case ModifierAdd:
            h = box_terrain_chain_add(&l, m, h);
            break;
        case ModifierSmooth:
            h = box_terrain_chain_smooth(&l, m, h);
            break;
        case ModifierImage:
            h = box_terrain_chain_image(&l, m, h);
            break;
        case ModifierSculpt:
            h = box_terrain_chain_sculpt(&l, m, h, plan->sculpt[i], plan->sculpt_count[i]);
            break;
        default:
            break;
        }
    }

    result->output = h;
    ecs_map_insert_ptr(&mods->chains, result->key, result);

    return result;
}

box_terrain_chain_t* box_terrain_chain_acquire(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    const double window[4],
    double spacing,
    int32_t below)
{
    box_terrain_chain_t *result = NULL;
    box_terrain_chain_plan_t plan;
    if (!mods || !mods->height || !ecs_vec_count(&mods->list)) {
        goto done;
    }

    below = below < 0 || below > ecs_vec_count(&mods->list)
        ? ecs_vec_count(&mods->list) : below;
    box_terrain_chain_plan(world, mods, window, spacing, below, &plan);
    if (!plan.count) {
        goto done;
    }

    result = ecs_map_get_deref(&mods->chains, box_terrain_chain_t, plan.key);
    if (!result) {
        result = box_terrain_chain_make(world, mods, &plan, spacing);
    }

    result->refs ++;
done:
    return result;
}

void box_terrain_chain_release(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t *chain)
{
    if (!chain || -- chain->refs > 0) {
        goto done;
    }

    if (mods) {
        ecs_map_remove(&mods->chains, chain->key);
    }

    if (chain->container && !ecs_is_fini(world) && ecs_is_alive(world, chain->container)) {
        ecs_delete(world, chain->container);
    }

    ecs_os_free(chain);
done:
    return;
}

ecs_entity_t box_terrain_chain_output(
    const box_terrain_modifiers_t *mods,
    const box_terrain_chain_t *chain)
{
    return chain ? chain->output : mods->height;
}

/** Point a texture graph at the heights of a chain.
 *
 * @param world The world
 * @param texture The texture entity, 0 for none
 * @param height Height node of the terrain
 * @param chain Output of the chain, 0 for the height node
 * @param output Whether the graph is of the heights, else of a node that reads them
 */
static void box_terrain_chain_point(
    ecs_world_t *world,
    ecs_entity_t texture,
    ecs_entity_t height,
    ecs_entity_t chain,
    bool output)
{
    TextureGraph *g = texture && ecs_is_alive(world, texture)
        ? ecs_get_mut(world, texture, TextureGraph) : NULL;
    ecs_entity_t out = chain ? chain : height;
    ecs_entity_t substitute = chain ? height : 0;
    if (!g) {
        goto done;
    }

    if (output && g->output != out) {
        g->output = out;
        ecs_modified(world, texture, TextureGraph);
    } else if (!output && (g->substitute != substitute || g->substitute_with != chain)) {
        g->substitute = substitute;
        g->substitute_with = chain;
        ecs_modified(world, texture, TextureGraph);
    }

done:
    return;
}

void box_terrain_graph_heights(
    ecs_world_t *world,
    ecs_entity_t texture,
    ecs_entity_t height,
    ecs_entity_t chain)
{
    box_terrain_chain_point(world, texture, height, chain, false);
}

void box_terrain_tile_reach(
    const box_terrain_settings_t *s,
    int32_t level,
    int32_t ix,
    int32_t iz,
    double out[4])
{
    double size = box_terrain_size(s, level);
    double cell = size / (double)(s->resolution - 1);
    int32_t intervals = box_terrain_cell_intervals(s->resolution);
    double margin = 2.0 * cell * ((double)(intervals + 1) + BOX_TERRAIN_CHAIN_APRON);
    out[0] = (double)ix * size - margin;
    out[1] = (double)iz * size - margin;
    out[2] = (double)(ix + 1) * size + margin;
    out[3] = (double)(iz + 1) * size + margin;
}

/** Point the graphs of a drawn tile at its chains: its heights, masks and rule images at the
 * chain of its level, its rough heights, coarse masks and coarse rule images at the chain of the
 * next coarser level.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 */
static void box_terrain_tile_point(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    ecs_entity_t height = tiles->settings.height;
    ecs_entity_t fine = t->chains[0] ? t->chains[0]->output : 0;
    ecs_entity_t coarse = t->chains[1] ? t->chains[1]->output : 0;
    int32_t i;
    box_terrain_chain_point(world, t->shape.texture, height, fine, true);
    box_terrain_chain_point(world, t->shape.rough, height, coarse, true);
    box_terrain_chain_point(world, t->shape.masks, height, fine, false);
    box_terrain_chain_point(world, t->shape.coarse, height, coarse, false);
    for (i = 0; i < t->shape.rule_count; i ++) {
        box_terrain_chain_point(world, t->shape.rules[i], height, fine, false);
        box_terrain_chain_point(world, t->shape.coarse_rules[i], height, coarse, false);
    }
}

/** Get the chains of a drawn tile and point its graphs at them, giving back those it had.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 * @param mods The modifiers
 * @return Whether its chains changed
 */
static bool box_terrain_tile_aim(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    box_terrain_modifiers_t *mods)
{
    const box_terrain_settings_t *s = &tiles->settings;
    double reach[4];
    double cell = box_terrain_size(s, t->shape.level) / (double)(s->resolution - 1);
    box_terrain_chain_t *old[2] = { t->chains[0], t->chains[1] };
    box_terrain_tile_reach(s, t->shape.level, t->shape.ix, t->shape.iz, reach);
    t->chains[0] = box_terrain_chain_acquire(world, mods, reach, cell, -1);
    t->chains[1] = box_terrain_chain_acquire(world, mods, reach, 2.0 * cell, -1);
    bool result = t->chains[0] != old[0] || t->chains[1] != old[1];
    if (result) {
        box_terrain_tile_point(world, tiles, t);
    }

    box_terrain_chain_release(world, mods, old[0]);
    box_terrain_chain_release(world, mods, old[1]);

    return result;
}

void box_terrain_tile_chain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, tiles->entity);
    if (mods) {
        box_terrain_tile_aim(world, tiles, t, mods);
    }
}

void box_terrain_tile_repoint(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    if (t->chains[0] || t->chains[1]) {
        box_terrain_tile_point(world, tiles, t);
    }
}

bool box_terrain_tile_rechain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, tiles->entity);
    const box_terrain_settings_t *s = &tiles->settings;
    double reach[4];
    bool result = false;
    if (!mods || !ecs_vec_count(&mods->dirty)) {
        goto done;
    }

    box_terrain_tile_reach(s, t->shape.level, t->shape.ix, t->shape.iz, reach);
    if (box_terrain_modifiers_touch(mods, reach)) {
        t->reshapes ++;
        result = box_terrain_tile_aim(world, tiles, t, mods);
    }

done:
    return result;
}

void box_terrain_tile_unchain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, tiles->entity);
    box_terrain_chain_release(world, mods, t->chains[0]);
    box_terrain_chain_release(world, mods, t->chains[1]);
    t->chains[0] = NULL;
    t->chains[1] = NULL;
}

/** Get the rectangle the graphs of a query tile read the heights over.
 *
 * @param t The query tile
 * @param out Receives the least x and z and greatest x and z
 * @return Meters between its texels
 */
static double box_terrain_query_reach(
    const box_terrain_query_tile_t *t,
    double out[4])
{
    double spacing = t->window[2] / (double)(t->texels > 1 ? t->texels - 1 : 1);
    out[0] = t->window[0] - spacing;
    out[1] = t->window[1] - spacing;
    out[2] = t->window[0] + t->window[2] + spacing;
    out[3] = t->window[1] + t->window[2] + spacing;

    return spacing;
}

/** Get the chain of a query tile and point its graphs at it, giving back the one it had.
 *
 * @param world The world
 * @param mods The modifiers
 * @param height Height node of the terrain
 * @param t The query tile
 * @return Whether its chain changed
 */
static bool box_terrain_query_aim(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    ecs_entity_t height,
    box_terrain_query_tile_t *t)
{
    double reach[4];
    double spacing = box_terrain_query_reach(t, reach);
    box_terrain_chain_t *old = t->chain;
    t->chain = box_terrain_chain_acquire(world, mods, reach, spacing, -1);
    bool result = t->chain != old;
    if (result) {
        ecs_entity_t out = t->chain ? t->chain->output : 0;
        box_terrain_chain_point(world, t->heights, height, out, true);
        box_terrain_chain_point(world, t->masks, height, out, false);
        for (int32_t i = 0; t->control && i < t->control->rule_count; i ++) {
            box_terrain_chain_point(world, t->control->rules[i], height, out, false);
        }
    }

    box_terrain_chain_release(world, mods, old);

    return result;
}

void box_terrain_query_chain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    ecs_entity_t height,
    box_terrain_query_tile_t *t)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    if (mods) {
        box_terrain_query_aim(world, mods, height, t);
    }
}

void box_terrain_query_rechain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    ecs_entity_t height,
    box_terrain_tileset_t *set)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    int32_t i, count = box_terrain_tileset_count(set);
    double reach[4];
    if (!mods || !ecs_vec_count(&mods->dirty)) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        box_terrain_query_tile_t *t = box_terrain_tileset_get(set, i);
        box_terrain_query_reach(t, reach);
        if (box_terrain_modifiers_touch(mods, reach)) {
            t->reshapes ++;
            box_terrain_query_aim(world, mods, height, t);
        }
    }

done:
    return;
}

void box_terrain_query_unchain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_query_tile_t *t)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    box_terrain_chain_release(world, mods, t->chain);
    t->chain = NULL;
}
