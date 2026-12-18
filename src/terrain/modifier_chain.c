/**
 * @file terrain/modifier_chain.c
 * @brief The final heights of the windows of a terrain: per window the modifiers of the stack
 * that reach it, evaluated once over the height node into a texture by a few fixed nodes, and
 * the graphs of the drawn tiles, query tiles, probes and layouts pointed at the node that reads
 * that texture instead of at the steps of the modifiers.
 */

#include "modifier.h"
#include <math.h>

/** Cells of the next coarser level the masks and rule filters of a tile read beyond its rule
 * window at most */
#define BOX_TERRAIN_CHAIN_APRON (4.0)

/** Words of a step before its shape: the op and its counts, strength and falloff, the shape,
 * the edge noise and two octaves of the lattice of its noise */
#define BOX_TERRAIN_STEP_HEAD (7)

/** Ops of the steps of a TerrainModifiersNode, as its shader reads them */
#define BOX_TERRAIN_STEP_FLATTEN (0u)
#define BOX_TERRAIN_STEP_ADD (1u)
#define BOX_TERRAIN_STEP_SMOOTH (2u)
#define BOX_TERRAIN_STEP_IMAGE (3u)
#define BOX_TERRAIN_STEP_SCULPT (4u)

/** Flags of a step: its target follows a path, its image replaces the heights, its edge is
 * noisy, its target is the height its anchor reads, its strength is that of the gate of its
 * anchor */
#define BOX_TERRAIN_STEP_PATH (1u)
#define BOX_TERRAIN_STEP_REPLACE (2u)
#define BOX_TERRAIN_STEP_NOISE (4u)
#define BOX_TERRAIN_STEP_ANCHOR (8u)
#define BOX_TERRAIN_STEP_GATE (16u)

/** What the nodes of a chain are made with */
typedef struct box_terrain_lowering_ctx_t {
    ecs_world_t *world;     /**< The world */
    box_terrain_chain_t *parent; /**< Parent of the nodes */
    double spacing;         /**< Meters between the texels that read the heights */
    double anchor[2];       /**< X and z the positions of the steps are relative to */
    double area[4];         /**< Rectangle the nodes are evaluated over */
    ecs_entity_t height;    /**< Node of the heights below the node being made */
    ecs_entity_t source;    /**< Source of the node being made, 0 for none */
    ecs_vec_t steps;        /**< box_terrain_step_word_t of the node being made */
} box_terrain_lowering_ctx_t;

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

/** Get the slope factor of the bank of a modifier: its falloff per meter of depth, 0 without a
 * bank.
 *
 * @param m The modifier
 * @return The factor
 */
static float box_terrain_chain_bank(
    const box_terrain_modifier_t *m)
{
    float bank = m->value.bank;
    float result = 0.0f;
    if (isfinite(bank) && bank > 0.0f) {
        result = 1.5f / tanf(glm_rad(glm_clamp(bank, 1.0f, 89.0f)));
    }

    return result;
}

/** Write a float into a word.
 *
 * @param out The word
 * @param v The value
 */
static void box_terrain_step_float(
    uint32_t *out,
    float v)
{
    ecs_os_memcpy(out, &v, ECS_SIZEOF(float));
}

/** Pack the line of a path target: per segment within reach of the area (start, end) and (value
 * at the start, value at the end), relative to the anchor.
 *
 * @param l The lowering
 * @param m The modifier
 * @param reach Meters from the area a segment is kept within
 * @param out Receives two words per segment
 * @param max Most words
 * @return Segments written, -1 when they do not fit
 */
static int32_t box_terrain_step_profile(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    double reach,
    box_terrain_step_word_t *out,
    int32_t max)
{
    const vec3 *points = ecs_vec_first(&m->profile);
    int32_t i, n = ecs_vec_count(&m->profile), result = 0;
    for (i = 0; i + 1 < n; i ++) {
        const float *a = points[i], *b = points[i + 1];
        double line[] = {a[0], a[1], b[0], b[1]};
        if (!box_texture_segment_near(l->area, line, reach)) {
            continue;
        }

        if ((result + 1) * 2 > max) {
            result = -1;
            goto done;
        }

        box_terrain_step_word_t *w = &out[result * 2];
        box_terrain_step_float(&w[0].v[0], (float)((double)a[0] - l->anchor[0]));
        box_terrain_step_float(&w[0].v[1], (float)((double)a[1] - l->anchor[1]));
        box_terrain_step_float(&w[0].v[2], (float)((double)b[0] - l->anchor[0]));
        box_terrain_step_float(&w[0].v[3], (float)((double)b[1] - l->anchor[1]));
        box_terrain_step_float(&w[1].v[0], a[2]);
        box_terrain_step_float(&w[1].v[1], b[2]);
        w[1].v[2] = 0;
        w[1].v[3] = 0;
        result ++;
    }

done:
    return result;
}

/** Pack the step of a modifier: its op, strength, falloff, target, shape relative to the anchor
 * and within reach of the area, edge noise and the line of a path target.
 *
 * @param l The lowering
 * @param m The modifier
 * @param out Receives the words, cleared first
 * @return Whether the step fits in a node
 */
static bool box_terrain_step_pack(
    const box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m,
    ecs_vec_t *out)
{
    const TerrainModifier *v = &m->value;
    TexAreaDistance window = m->distance;
    const TexAreaDistance *d = &window;
    const AreaNoise *n = &v->edge_noise;
    float amp = isfinite(n->amplitude) ? fabsf(n->amplitude) : 0.0f;
    float scale = isfinite(n->scale) && n->scale > 0.0f ? n->scale : 8.0f;
    float falloff = box_terrain_chain_falloff(m, l->spacing);
    float value = 0.0f, bank = 0.0f, blend = 0.0f;
    uint32_t op = 0, flags = amp > 0.0f ? BOX_TERRAIN_STEP_NOISE : 0u;
    int32_t shape = 0, segments = 0, max = BOX_TERRAIN_STEP_WORDS;
    bool result = false;
    ecs_vec_clear(out);
    ecs_vec_set_count_t(NULL, out, box_terrain_step_word_t, max);
    box_terrain_step_word_t *w = ecs_vec_first(out);
    ecs_os_memset_n(w, 0, box_terrain_step_word_t, BOX_TERRAIN_STEP_HEAD);
    switch (v->op) {
    case ModifierFlatten:
        op = BOX_TERRAIN_STEP_FLATTEN;
        value = m->target + (isfinite(v->height) ? v->height : 0.0f);
        bank = box_terrain_chain_bank(m);
        flags |= m->anchor && v->target == TargetGround ? BOX_TERRAIN_STEP_ANCHOR : 0u;
        if (v->target == TargetPath || v->target == TargetPathGround) {
            if (m->level_profile) {
                const vec3 *points = ecs_vec_first(&m->profile);
                value = points[0][2];
            } else {
                float width = isfinite(v->width) && v->width > 0.0f ? v->width : 0.0f;
                flags |= BOX_TERRAIN_STEP_PATH;
                blend = fmaxf(0.5f * width, 1.0f);
            }
        }

        break;
    case ModifierAdd:
        op = BOX_TERRAIN_STEP_ADD;
        value = v->height;
        if (box_terrain_chain_bank(m) > 0.0f) {
            falloff = glm_clamp(fabsf(v->height) * box_terrain_chain_bank(m), falloff,
                falloff + BOX_TERRAIN_BANK_REACH);
        }

        break;
    case ModifierSmooth:
        op = BOX_TERRAIN_STEP_SMOOTH;
        break;
    case ModifierImage:
        op = BOX_TERRAIN_STEP_IMAGE;
        value = isfinite(v->height) && v->height != 0.0f ? v->height : 1.0f;
        flags |= v->replace ? BOX_TERRAIN_STEP_REPLACE : 0u;
        break;
    case ModifierSculpt:
        op = BOX_TERRAIN_STEP_SCULPT;
        flags = 0;
        break;
    default:
        goto done;
    }

    flags |= m->anchor ? BOX_TERRAIN_STEP_GATE : 0u;
    if (op != BOX_TERRAIN_STEP_SCULPT) {
        float extent = falloff + amp + (bank > 0.0f ? BOX_TERRAIN_BANK_REACH : 0.0f);
        window.range = fminf(window.range, extent + 1e-3f);
        char *problem = box_texture_area_pack(d, l->anchor, l->area,
            max - BOX_TERRAIN_STEP_HEAD, w[BOX_TERRAIN_STEP_HEAD].v, &shape);
        if (problem) {
            ecs_os_free(problem);
            goto done;
        }
    }

    if (flags & BOX_TERRAIN_STEP_PATH) {
        double reach = (double)d->range + 0.5 * (double)d->width + (double)blend;
        segments = box_terrain_step_profile(l, m, reach, &w[BOX_TERRAIN_STEP_HEAD + shape],
            max - BOX_TERRAIN_STEP_HEAD - shape);
        if (segments < 0) {
            goto done;
        }
    }

    w[0].v[0] = op | ((uint32_t)v->limit << 4) | ((uint32_t)d->kind << 8) | (flags << 12);
    w[0].v[1] = (uint32_t)(BOX_TERRAIN_STEP_HEAD + shape + 2 * segments);
    w[0].v[2] = (uint32_t)shape;
    w[0].v[3] = (uint32_t)segments;
    box_terrain_step_float(&w[1].v[0], box_terrain_chain_strength(m));
    box_terrain_step_float(&w[1].v[1], value);
    box_terrain_step_float(&w[1].v[2], falloff);
    box_terrain_step_float(&w[1].v[3], bank);
    box_terrain_step_float(&w[2].v[0], d->width);
    box_terrain_step_float(&w[2].v[1], d->range);
    box_terrain_step_float(&w[2].v[2], d->angle);
    box_terrain_step_float(&w[2].v[3], blend);
    box_terrain_step_float(&w[3].v[0], d->half[0]);
    box_terrain_step_float(&w[3].v[1], d->half[1]);
    box_terrain_step_float(&w[3].v[2], amp);
    box_terrain_step_float(&w[3].v[3], 1.0f / scale);
    w[4].v[0] = (uint32_t)n->seed;
    box_terrain_step_float(&w[4].v[1], BOX_TERRAIN_BANK_REACH);
    box_texture_window_lattice(l->anchor, 1.0f / scale, 2.0f, 2, w[5].v);
    ecs_vec_set_count_t(NULL, out, box_terrain_step_word_t, (int32_t)w[0].v[1]);
    result = true;
done:
    return result;
}

/** Reuse or allocate the next node of a modifier chain.
 *
 * @param l Context for lowering the graph
 * @param type Component type
 * @return Node entity
 */
static ecs_entity_t box_terrain_chain_node(
    box_terrain_lowering_ctx_t *l,
    ecs_entity_t type)
{
    ecs_vec_t *nodes = &l->parent->nodes;
    ecs_entity_t *slot;
    int32_t index = l->parent->used ++;
    if (index < ecs_vec_count(nodes)) {
        slot = ecs_vec_get_t(nodes, ecs_entity_t, index);
        if (ecs_is_alive(l->world, *slot)) {
            if (ecs_has_id(l->world, *slot, type)) {
                goto done;
            }

            ecs_delete(l->world, *slot);
        }
    } else {
        slot = ecs_vec_append_t(NULL, nodes, ecs_entity_t);
    }

    *slot = ecs_new_w_pair(l->world, EcsChildOf, l->parent->container);
done:
    return *slot;
}

/** Remove obsolete nodes at the end of a modifier chain.
 *
 * @param l Context for lowering the graph
 */
static void box_terrain_chain_trim(
    box_terrain_lowering_ctx_t *l)
{
    ecs_vec_t *nodes = &l->parent->nodes;
    if (ecs_vec_count(nodes) == l->parent->used) {
        goto done;
    }

    const ecs_entity_t *ids = ecs_vec_first(nodes);
    for (int32_t i = l->parent->used; i < ecs_vec_count(nodes); i ++) {
        if (ecs_is_alive(l->world, ids[i])) {
            ecs_delete(l->world, ids[i]);
        }
    }

    ecs_vec_set_count_t(NULL, nodes, ecs_entity_t, l->parent->used);
done:
    return;
}

/** Publish a changed node in the modifier chain.
 *
 * @param l Context for lowering the graph
 * @param e Entity to inspect
 */
static void box_terrain_chain_write(
    box_terrain_lowering_ctx_t *l,
    ecs_entity_t e)
{
    TerrainModifiersNode *node = ecs_ensure(l->world, e, TerrainModifiersNode);
    node->height = l->height;
    node->source = l->source;
    node->x = l->anchor[0];
    node->z = l->anchor[1];
    ecs_vec_set_count_t(NULL, &node->steps, box_terrain_step_word_t, ecs_vec_count(&l->steps));
    ecs_os_memcpy_n(ecs_vec_first(&node->steps), ecs_vec_first(&l->steps),
        box_terrain_step_word_t, ecs_vec_count(&l->steps));
    ecs_modified(l->world, e, TerrainModifiersNode);
    l->height = e;
    l->source = 0;
    ecs_vec_clear(&l->steps);
}

/** Expand a horizontal rectangle by a sampling radius.
 *
 * @param rect Horizontal rectangle
 * @param reach Maximum distance to consider
 */
static void box_terrain_chain_grow(
    double rect[4],
    double reach)
{
    rect[0] -= reach;
    rect[1] -= reach;
    rect[2] += reach;
    rect[3] += reach;
}

/** Check the reach of a path modifier against a tile.
 *
 * @param m Path modifier
 * @param rect Horizontal rectangle
 * @param spacing Distance between terrain samples
 * @return Whether it can affect the tile
 */
static bool box_terrain_path_reaches(
    const box_terrain_modifier_t *m,
    const double rect[4],
    double spacing)
{
    bool result = true;
    const TexAreaDistance *d = &m->distance;
    if (d->kind != ShapePolyline) {
        goto done;
    }

    double reach = 0.5 * d->width + box_terrain_chain_falloff(m, spacing) + m->grow + 1e-3;
    double local[] = {rect[0] - d->x, rect[1] - d->z, rect[2] - d->x, rect[3] - d->z};
    const vec2 *p = ecs_vec_first(&d->points);
    for (int32_t i = 1; i < ecs_vec_count(&d->points); i ++) {
        double line[] = {p[i - 1][0], p[i - 1][1], p[i][0], p[i][1]};
        if (box_texture_segment_near(local, line, reach)) {
            goto done;
        }
    }

    result = false;
done:
    return result;
}

/** Make the node of the steps gathered so far over the heights below them, which the next
 * steps read.
 *
 * @param l The lowering
 */
static void box_terrain_chain_flush(
    box_terrain_lowering_ctx_t *l)
{
    ecs_entity_t e;
    if (!ecs_vec_count(&l->steps)) {
        goto done;
    }

    e = box_terrain_chain_node(l, ecs_id(TerrainModifiersNode));
    box_terrain_chain_write(l, e);
done:
    return;
}

/** Make the source of a ModifierImage: the red of a texture spanning its shape, or its scalar
 * node.
 *
 * @param l The lowering
 * @param m The modifier
 * @return The node
 */
static ecs_entity_t box_terrain_chain_image(
    box_terrain_lowering_ctx_t *l,
    const box_terrain_modifier_t *m)
{
    const TerrainModifier *v = &m->value;
    const TexAreaDistance *d = &m->distance;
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
        result = box_terrain_chain_node(l, ecs_id(TerrainStampNode));
        ecs_set(l->world, result, TerrainStampNode, {
            .texture = v->source,
            .axes = { (float)(c / (2.0 * hx)), (float)(s / (2.0 * hx)),
                (float)(-s / (2.0 * hz)), (float)(c / (2.0 * hz)) },
            .x = cx,
            .z = cz,
            .linear = true
        });
    }

    return result;
}

/** Make the source of a ModifierSculpt: the sum of the deltas of the images its windows read.
 *
 * @param l The lowering
 * @param nodes The nodes of the images
 * @param count Nodes
 * @return The node
 */
static ecs_entity_t box_terrain_chain_sculpt(
    box_terrain_lowering_ctx_t *l,
    const ecs_entity_t *nodes,
    int32_t count)
{
    ecs_entity_t sum = nodes[0];
    int32_t i;
    for (i = 1; i < count; i ++) {
        ecs_entity_t next = box_terrain_chain_node(l, ecs_id(TexAdd));
        ecs_set(l->world, next, TexAdd, { .a = sum, .b = nodes[i] });
        sum = next;
    }

    return sum;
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
    double reach;           /**< Meters the smooths of the chain read beyond its window */
    uint64_t key;           /**< Key of the chain */
} box_terrain_chain_plan_t;

/** Find the modifiers of the stack below an index whose effect reaches a window, top first,
 * growing the window by the reach of each smooth found, and the images of the sculpts.
 *
 * @param world The world
 * @param mods The modifiers
 * @param desc The window of the chain
 * @param below Modifiers of the stack to take from the bottom
 * @param out Receives the plan
 */
static void box_terrain_chain_plan(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    const box_terrain_chain_desc_t *desc,
    int32_t below,
    box_terrain_chain_plan_t *out)
{
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    double spacing = desc->spacing;
    double rect[4] = { desc->rect[0], desc->rect[1], desc->rect[2], desc->rect[3] };
    int32_t i, k, n = 0, level = box_terrain_sculpt_level(spacing);
    box_terrain_modifier_t *found[BOX_TERRAIN_TILE_MODIFIERS];
    double rects[BOX_TERRAIN_TILE_MODIFIERS][4];
    out->reach = 0.0;
    for (i = below - 1; i >= 0 && n < BOX_TERRAIN_TILE_MODIFIERS; i --) {
        box_terrain_modifier_t *m = list[i];
        if (!m->drawn || !box_terrain_chain_touch(m->bounds, rect) ||
            !box_terrain_path_reaches(m, rect, spacing))
        {
            continue;
        }

        found[n] = m;
        ecs_os_memcpy_n(rects[n], rect, double, 4);
        n ++;
        if (m->reach > 0.0f) {
            double reach = m->reach + spacing;
            out->reach += reach;
            box_terrain_chain_grow(rect, reach);
        }
    }

    out->count = 0;
    out->key = box_hash_bytes(BOX_HASH_SEED, &mods->height, ECS_SIZEOF(ecs_entity_t));
    out->key = box_hash_bytes(out->key, desc->origin, ECS_SIZEOF(double) * 2);
    out->key = box_hash_bytes(out->key, desc->step, ECS_SIZEOF(double) * 2);
    out->key = box_hash_bytes(out->key, &desc->width, ECS_SIZEOF(int32_t));
    out->key = box_hash_bytes(out->key, &desc->height, ECS_SIZEOF(int32_t));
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

/** Make the nodes of the steps of a chain from its plan: a TerrainModifiersNode per run of steps,
 * a new one before a smooth, which reads the blur of the heights below it, before a step that
 * reads a source when the node has one, and when the steps fill a node.
 *
 * @param world The world
 * @param mods The modifiers
 * @param chain The chain
 * @param plan The plan
 * @param desc The window of the chain
 * @return The last node
 */
static ecs_entity_t box_terrain_chain_build(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t *chain,
    const box_terrain_chain_plan_t *plan,
    const box_terrain_chain_desc_t *desc)
{
    double grow = plan->reach + 2.0 * fmax(fmax(desc->step[0], desc->step[1]), desc->spacing);
    box_terrain_lowering_ctx_t l = {
        .world = world,
        .parent = chain,
        .spacing = desc->spacing,
        .anchor = { desc->origin[0], desc->origin[1] },
        .area = {
            desc->origin[0] - grow,
            desc->origin[1] - grow,
            desc->origin[0] + desc->step[0] * (double)(desc->width - 1) + grow,
            desc->origin[1] + desc->step[1] * (double)(desc->height - 1) + grow
        },
        .height = mods->height
    };
    ecs_vec_t step;
    int32_t i;
    ecs_vec_init_t(NULL, &l.steps, box_terrain_step_word_t, 0);
    ecs_vec_init_t(NULL, &step, box_terrain_step_word_t, 0);
    chain->count = 0;
    chain->used = 0;
    for (i = 0; i < plan->count; i ++) {
        box_terrain_modifier_t *m = plan->mods[i];
        TerrainModifierOp op = m->value.op;
        bool smooth = op == ModifierSmooth;
        bool sourced = op == ModifierImage || op == ModifierSculpt || m->anchor;
        chain->modifiers[chain->count ++] = m->entity;
        if (!box_terrain_step_pack(&l, m, &step)) {
            char *name = ecs_get_path(world, m->entity);
            ecs_err("terrain modifier '%s': its shape has too many segments in a window",
                name);
            ecs_os_free(name);
            continue;
        }

        if ((smooth && (ecs_vec_count(&l.steps) || l.source)) || (sourced && l.source) ||
            ecs_vec_count(&l.steps) + ecs_vec_count(&step) > BOX_TERRAIN_STEP_WORDS)
        {
            box_terrain_chain_flush(&l);
        }

        if (smooth) {
            l.source = box_terrain_chain_node(&l, ecs_id(TexBlur));
            ecs_set(world, l.source, TexBlur, { .input = l.height, .radius = m->reach });
        } else if (op == ModifierImage) {
            l.source = box_terrain_chain_image(&l, m);
        } else if (op == ModifierSculpt) {
            l.source = box_terrain_chain_sculpt(&l, plan->sculpt[i], plan->sculpt_count[i]);
        } else if (m->anchor) {
            l.source = box_terrain_chain_node(&l, ecs_id(TerrainAnchorNode));
            ecs_set(world, l.source, TerrainAnchorNode, { .texture = m->anchor, .linear = true });
        }

        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &l.steps, box_terrain_step_word_t,
            ecs_vec_count(&step)), ecs_vec_first(&step), box_terrain_step_word_t,
            ecs_vec_count(&step));
    }

    bool direct = !l.source && l.height == mods->height && ecs_vec_count(&l.steps) &&
        (desc->single_use || (desc->tile && ecs_has(world, mods->height, TexConstant)));
    if (direct != chain->direct) {
        if (direct) {
            ecs_remove(world, chain->texture, TextureGraph);
            ecs_remove(world, chain->output, TerrainHeightsNode);
        } else {
            ecs_remove(world, chain->output, TerrainModifiersNode);
        }

        chain->direct = direct;
    }

    if (direct) {
        box_terrain_chain_write(&l, chain->output);
    } else {
        box_terrain_chain_flush(&l);
    }

    box_terrain_chain_trim(&l);
    ecs_vec_fini_t(NULL, &step, box_terrain_step_word_t);
    ecs_vec_fini_t(NULL, &l.steps, box_terrain_step_word_t);

    return l.height;
}

/** Make a chain without nodes: its container, the texture of its final heights and the node
 * that reads them.
 *
 * @param world The world
 * @param mods The modifiers
 * @return The chain
 */
static box_terrain_chain_t* box_terrain_chain_make(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods)
{
    box_terrain_chain_t *result = ecs_os_calloc_t(box_terrain_chain_t);
    ecs_vec_init_t(NULL, &result->nodes, ecs_entity_t, 0);
    result->container = ecs_new_w_pair(world, EcsChildOf, mods->container);
    result->texture = ecs_new_w_pair(world, EcsChildOf, result->container);
    result->output = ecs_new_w_pair(world, EcsChildOf, result->container);
    ecs_map_insert_ptr(&mods->chains, (uint64_t)(uintptr_t)result, result);

    return result;
}

/** Point the heights node of a chain at the window of its texture and its key.
 *
 * @param world The world
 * @param chain The chain
 * @param desc The window of the chain
 * @param key The key of the chain
 */
static void box_terrain_chain_window(
    ecs_world_t *world,
    box_terrain_chain_t *chain,
    const box_terrain_chain_desc_t *desc,
    uint64_t key)
{
    ecs_set(world, chain->output, TerrainHeightsNode, {
        .texture = chain->texture,
        .x = desc->origin[0],
        .z = desc->origin[1],
        .extent = {
            (float)(desc->step[0] * (double)(desc->width - 1)),
            (float)(desc->step[1] * (double)(desc->height - 1))
        },
        .serial = { (uint32_t)key, (uint32_t)(key >> 32) },
        .linear = true
    });
}

bool box_terrain_chain_update(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t **chain,
    const box_terrain_chain_desc_t *desc)
{
    box_terrain_chain_t *c = *chain;
    box_terrain_chain_plan_t plan = {0};
    int32_t below = 0;
    bool result = false;
    if (mods && mods->height && ecs_vec_count(&mods->list) && desc->width > 1 &&
        desc->height > 1)
    {
        below = desc->below < 0 || desc->below > ecs_vec_count(&mods->list)
            ? ecs_vec_count(&mods->list) : desc->below;
        box_terrain_chain_plan(world, mods, desc, below, &plan);
    }

    if (!plan.count) {
        result = c != NULL;
        box_terrain_chain_release(world, mods, c);
        *chain = NULL;
        goto done;
    }

    if (c && c->key == plan.key) {
        goto done;
    }

    if (!c) {
        c = *chain = box_terrain_chain_make(world, mods);
        result = true;
    }

    c->key = plan.key;
    c->reach = plan.reach;
    ecs_entity_t output = box_terrain_chain_build(world, mods, c, &plan, desc);
    if (c->direct) {
        goto done;
    }

    box_terrain_chain_window(world, c, desc, plan.key);
    ecs_set(world, c->texture, TextureGraph, {
        .output = output,
        .width = desc->width,
        .height = desc->height,
        .domain = DomainWorld,
        .window = {
            .x = desc->origin[0],
            .z = desc->origin[1],
            .width = (float)(desc->step[0] * (double)(desc->width - 1)),
            .depth = (float)(desc->step[1] * (double)(desc->height - 1))
        },
        .format = GraphFloat,
        .priority = desc->priority
    });
done:
    return result;
}

void box_terrain_chain_release(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t *chain)
{
    if (!chain) {
        goto done;
    }

    if (mods) {
        ecs_map_remove(&mods->chains, (uint64_t)(uintptr_t)chain);
    }

    if (chain->container && !ecs_is_fini(world) && ecs_is_alive(world, chain->container)) {
        ecs_delete(world, chain->container);
    }

    ecs_vec_fini_t(NULL, &chain->nodes, ecs_entity_t);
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
 * @param chain Node of the final heights of the chain, 0 for the height node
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
 * final heights of its level, its rough heights, coarse masks and coarse rule images at those of
 * the next coarser level.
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

/** Bring the chains of a drawn tile up to date, over its reach at the spacing of its level and
 * of the next coarser level, and point its graphs at them when they were made or given back.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 * @param mods The modifiers
 * @return Whether a chain was made or given back
 */
static bool box_terrain_tile_aim(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    box_terrain_modifiers_t *mods)
{
    const box_terrain_settings_t *s = &tiles->settings;
    double cell = box_terrain_size(s, t->shape.level) / (double)(s->resolution - 1);
    bool result = false;
    int32_t k;
    if (t->lean && t->chains[1]) {
        box_terrain_chain_release(world, mods, t->chains[1]);
        t->chains[1] = NULL;
        result = true;
    }

    for (k = 0; k < (t->lean ? 1 : 2); k ++) {
        double spacing = cell * (double)(k + 1);
        box_terrain_chain_desc_t desc = { .tile = true, .spacing = spacing, .below = -1,
            .step = { spacing, spacing }, .priority = (float)-t->distance };
        box_terrain_tile_reach(s, t->shape.level, t->shape.ix, t->shape.iz, desc.rect);
        desc.origin[0] = desc.rect[0];
        desc.origin[1] = desc.rect[1];
        desc.width = (int32_t)round((desc.rect[2] - desc.rect[0]) / spacing) + 1;
        desc.height = (int32_t)round((desc.rect[3] - desc.rect[1]) / spacing) + 1;
        result |= box_terrain_chain_update(world, mods, &t->chains[k], &desc);
    }

    if (result) {
        box_terrain_tile_point(world, tiles, t);
    }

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
    box_terrain_tile_t *t,
    bool submit)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, tiles->entity);
    double reach[4];
    bool changed = false;
    if (mods && ecs_vec_count(&mods->dirty)) {
        box_terrain_tile_reach(&tiles->settings, t->shape.level, t->shape.ix, t->shape.iz, reach);
        double width = box_terrain_size(&tiles->settings, t->shape.level);
        double spacing = 2.0 * width / (double)(tiles->settings.resolution - 1);
        box_terrain_chain_grow(reach, fmax(t->chains[0] ? t->chains[0]->reach : 0.0,
            t->chains[1] ? t->chains[1]->reach : 0.0));
        if (box_terrain_modifiers_touch_at(mods, reach, spacing)) {
            t->reshape_pending = true;
            box_terrain_track_edit(tiles, t);
        }
    }

    if (t->reshape_pending && submit) {
        t->reshape_pending = false;
        t->reshapes ++;
        changed = box_terrain_tile_aim(world, tiles, t, mods);
    }

    return changed;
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

/** Get the rectangle the modifiers of a query tile are found for, and the window of the texture
 * of its final heights: its heights and the rule images of its control, grown by the apron of
 * the nodes that read them.
 *
 * @param t The query tile
 * @param desc Receives the window
 */
static void box_terrain_query_reach(
    const box_terrain_query_tile_t *t,
    box_terrain_chain_desc_t *desc)
{
    double spacing = t->window[2] / (double)(t->texels > 1 ? t->texels - 1 : 1);
    double corner[2] = {
        t->window[0] + BOX_TERRAIN_QUERY_BORDER * spacing,
        t->window[1] + BOX_TERRAIN_QUERY_BORDER * spacing
    };
    int32_t rules = box_terrain_resolve_texels(BOX_TERRAIN_QUERY_CONTROL_CELLS,
        BOX_TERRAIN_QUERY_CELL);
    double before = (double)(BOX_TERRAIN_QUERY_CELL + 1) * spacing;
    double after = (double)(rules - 1) * spacing - before;
    double apron = 2.0 * BOX_TERRAIN_CHAIN_APRON * spacing;
    int32_t i;
    desc->rect[0] = t->window[0] - spacing;
    desc->rect[1] = t->window[1] - spacing;
    desc->rect[2] = t->window[0] + t->window[2] + spacing;
    desc->rect[3] = t->window[1] + t->window[2] + spacing;
    desc->spacing = spacing;
    desc->tile = false;
    desc->single_use = !t->masks && !t->control;
    desc->below = -1;
    desc->step[0] = desc->step[1] = spacing;
    desc->priority = (float)-t->distance;
    for (i = 0; i < 2; i ++) {
        double lo = fmin(t->window[i], corner[i] - before) - apron;
        double hi = fmax(t->window[i] + t->window[2], corner[i] + after) + apron;
        desc->origin[i] = lo;
        if (i) {
            desc->height = (int32_t)round((hi - lo) / spacing) + 1;
        } else {
            desc->width = (int32_t)round((hi - lo) / spacing) + 1;
        }
    }
}

/** Point the graphs of a query tile at its chain.
 *
 * @param world The world
 * @param height Height node of the terrain
 * @param t The query tile
 */
static void box_terrain_query_point(
    ecs_world_t *world,
    ecs_entity_t height,
    box_terrain_query_tile_t *t)
{
    ecs_entity_t out = t->chain ? t->chain->output : 0;
    int32_t i;
    box_terrain_chain_point(world, t->heights, height, out, true);
    box_terrain_chain_point(world, t->masks, height, out, false);
    for (i = 0; t->control && i < t->control->rule_count; i ++) {
        box_terrain_chain_point(world, t->control->rules[i], height, out, false);
    }
}

/** Bring the chain of a query tile up to date and point its graphs at it when it was made or
 * given back.
 *
 * @param world The world
 * @param mods The modifiers
 * @param height Height node of the terrain
 * @param t The query tile
 * @return Whether its chain was made or given back
 */
static bool box_terrain_query_aim(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    ecs_entity_t height,
    box_terrain_query_tile_t *t)
{
    box_terrain_chain_desc_t desc;
    box_terrain_query_reach(t, &desc);
    bool result = box_terrain_chain_update(world, mods, &t->chain, &desc);
    if (result) {
        box_terrain_query_point(world, height, t);
    }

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
    box_terrain_tileset_t *set,
    int32_t budget,
    uint64_t deadline,
    int32_t *cursor,
    bool *pending)
{
    box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    bool edited = mods && ecs_vec_count(&mods->dirty);
    if (!edited && !*pending) {
        goto done;
    }

    int32_t count = box_terrain_tileset_count(set), start = *cursor, submitted = 0;
    *pending = false;
    for (int32_t i = 0; i < count; i ++) {
        int32_t index = (start + i) % count;
        box_terrain_query_tile_t *t = box_terrain_tileset_get(set, index);
        if (edited) {
            box_terrain_chain_desc_t desc;
            box_terrain_query_reach(t, &desc);
            if (t->chain) {
                box_terrain_chain_grow(desc.rect, t->chain->reach);
            }

            t->reshape_pending |= box_terrain_modifiers_touch_at(mods, desc.rect, desc.spacing);
        }

        if (t->reshape_pending && submitted < budget) {
            t->reshape_pending = false;
            t->reshapes ++;
            box_terrain_query_aim(world, mods, height, t);
            *cursor = index + 1;
            submitted ++;
            if (deadline && ecs_os_now() >= deadline) {
                budget = submitted;
            }
        }

        *pending |= t->reshape_pending;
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
