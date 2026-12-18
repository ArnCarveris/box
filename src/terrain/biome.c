/**
 * @file terrain/biome.c
 * @brief The biome of a Terrain: its materials get stable slices of the palette of the terrain,
 * the weights of its layers are lowered to texture graph nodes, four to a rule node that the
 * tiles evaluate as an image, and the layers become the ops of the stack the resolve composites.
 */

#include "tileset.h"
#include "../texture/texture.h"
#include <math.h>
#include <float.h>

ECS_COMPONENT_DECLARE(TerrainPalette);

/** Radius of the ring of the curvature of a layer in meters */
#define BOX_TERRAIN_CURVATURE_RADIUS (4.0f)

/** Octaves of the noise of a layer */
#define BOX_TERRAIN_NOISE_OCTAVES (3)

/** Steepest slope a range of a layer resolves in degrees, below the vertical */
#define BOX_TERRAIN_SLOPE_MAX (89.9f)

void box_terrain_palette_assign(
    TerrainPalette *palette,
    const ecs_entity_t *materials,
    int32_t count,
    uint8_t *slices)
{
    int32_t i, s;
    for (s = 0; s < BOX_TERRAIN_MATERIALS; s ++) {
        bool listed = false;
        for (i = 0; palette->materials[s] && i < count; i ++) {
            listed |= materials[i] == palette->materials[s];
        }

        if (!listed) {
            palette->materials[s] = 0;
        }
    }

    for (i = 0; i < count && i < BOX_TERRAIN_MATERIALS; i ++) {
        int32_t slot = -1, free = -1;
        for (s = 0; s < BOX_TERRAIN_MATERIALS && slot < 0; s ++) {
            slot = palette->materials[s] == materials[i] ? s : -1;
            free = free < 0 && !palette->materials[s] ? s : free;
        }

        if (slot < 0) {
            slot = free;
            palette->materials[slot] = materials[i];
        }

        slices[i] = (uint8_t)slot;
    }

    palette->count = 0;
    for (s = 0; s < BOX_TERRAIN_MATERIALS; s ++) {
        palette->count = palette->materials[s] ? s + 1 : palette->count;
    }
}

/** Report a problem of the biome of a terrain once while it lasts.
 *
 * @param world The world
 * @param e The terrain
 * @param p The palette, whose reported hash is updated
 * @param problems Hash of the problems found, 0 for none
 * @param layers Layers of the biome
 */
static void box_terrain_biome_report(
    const ecs_world_t *world,
    ecs_entity_t e,
    TerrainPalette *p,
    uint64_t problems,
    int32_t layers)
{
    const Terrain *t = ecs_get(world, e, Terrain);
    if (problems == p->reported) {
        goto done;
    }

    p->reported = problems;
    if (!problems) {
        goto done;
    }

    char *name = ecs_get_path(world, e);
    if (!ecs_is_alive(world, t->biome) || !ecs_has(world, t->biome, Biome)) {
        ecs_err("Terrain '%s': biome is not an entity with a Biome", name);
    }

    if (layers > BOX_TERRAIN_BIOME_LAYERS) {
        ecs_err("Terrain '%s': its biome has %d layers, the first %d draw", name, layers,
            BOX_TERRAIN_BIOME_LAYERS);
    }

    ecs_os_free(name);
done:
    return;
}

ecs_entity_t box_terrain_lower_node(
    box_terrain_lowering_t *l)
{
    return ecs_new_w_pair(l->world, EcsChildOf, l->parent);
}

ecs_entity_t box_terrain_lower_product(
    box_terrain_lowering_t *l,
    ecs_entity_t a,
    ecs_entity_t b)
{
    ecs_entity_t result = a ? a : b;
    if (a && b) {
        result = box_terrain_lower_node(l);
        ecs_set(l->world, result, TexMultiply, { .a = a, .b = b });
    }

    return result;
}

bool box_terrain_range_set(
    const BiomeRange *r)
{
    return r->min != 0.0f || r->max != 0.0f || r->fade != 0.0f;
}

/** Lower a range of a value to the weight that is 1 between its ends and fades beyond them.
 *
 * @param l The lowering
 * @param input Scalar node of the value
 * @param lo0 Value where the weight starts to rise
 * @param lo1 Value where it reaches 1
 * @param hi0 Value where it starts to fall
 * @param hi1 Value where it reaches 0
 * @return The node of the weight
 */
static ecs_entity_t box_terrain_lower_band(
    box_terrain_lowering_t *l,
    ecs_entity_t input,
    float lo0,
    float lo1,
    float hi0,
    float hi1)
{
    ecs_entity_t rise = box_terrain_lower_node(l);
    ecs_entity_t fall = box_terrain_lower_node(l);
    ecs_entity_t below = box_terrain_lower_node(l);
    ecs_set(l->world, rise, TexSmoothstep, { .input = input,
        .edge0_value = { lo0, lo0, lo0, lo0 }, .edge1_value = { lo1, lo1, lo1, lo1 } });
    ecs_set(l->world, fall, TexSmoothstep, { .input = input,
        .edge0_value = { hi0, hi0, hi0, hi0 }, .edge1_value = { hi1, hi1, hi1, hi1 } });
    ecs_set(l->world, below, TexSubtract, { .a_value = { 1, 1, 1, 1 }, .b = fall });

    return box_terrain_lower_product(l, rise, below);
}

/** Lower a range of a layer over a value.
 *
 * @param l The lowering
 * @param input Scalar node of the value
 * @param r The range
 * @return The node of the weight
 */
static ecs_entity_t box_terrain_lower_range(
    box_terrain_lowering_t *l,
    ecs_entity_t input,
    const BiomeRange *r)
{
    float fade = isfinite(r->fade) && r->fade > 0.0f ? r->fade : 0.0f;

    return box_terrain_lower_band(l, input, r->min - fade, r->min, r->max, r->max + fade);
}

/** Get the tangent of a slope in degrees, limited to the slopes a range resolves.
 *
 * @param degrees The slope
 * @return Its tangent
 */
static float box_terrain_slope_tangent(
    float degrees)
{
    float d = isfinite(degrees) ? degrees : 0.0f;
    d = d < 0.0f ? 0.0f : d > BOX_TERRAIN_SLOPE_MAX ? BOX_TERRAIN_SLOPE_MAX : d;

    return tanf(d * (float)GLM_PI / 180.0f);
}

/** Lower the slope range of a layer: a band of the tangent of the slope of the height.
 *
 * @param l The lowering
 * @param r The range in degrees
 * @return The node of the weight
 */
static ecs_entity_t box_terrain_lower_slope(
    box_terrain_lowering_t *l,
    const BiomeRange *r)
{
    float fade = isfinite(r->fade) && r->fade > 0.0f ? r->fade : 0.0f;
    if (!l->slope) {
        l->slope = box_terrain_lower_node(l);
        ecs_set(l->world, l->slope, TexSlope, { .height = l->height, .strength = 1.0f });
    }

    return box_terrain_lower_band(l, l->slope, box_terrain_slope_tangent(r->min - fade),
        box_terrain_slope_tangent(r->min), box_terrain_slope_tangent(r->max),
        box_terrain_slope_tangent(r->max + fade));
}

/** Lower the curvature range of a layer: a band of the laplacian of the height, clamped to -1..1
 * and negated so ridges are positive.
 *
 * @param l The lowering
 * @param r The range
 * @return The node of the weight
 */
static ecs_entity_t box_terrain_lower_curvature(
    box_terrain_lowering_t *l,
    const BiomeRange *r)
{
    if (!l->ridges) {
        ecs_entity_t curvature = box_terrain_lower_node(l);
        ecs_entity_t pits = box_terrain_lower_node(l);
        ecs_entity_t twice = box_terrain_lower_node(l);
        l->ridges = box_terrain_lower_node(l);
        ecs_set(l->world, curvature, TexCurvature, { .height = l->height, .strength = 1.0f,
            .radius = BOX_TERRAIN_CURVATURE_RADIUS });
        ecs_set(l->world, pits, TexSplit, { .input = curvature, .channel = ChannelB });
        ecs_set(l->world, twice, TexMultiply, { .a = pits, .b_value = { 2, 2, 2, 2 } });
        ecs_set(l->world, l->ridges, TexSubtract, { .a_value = { 1, 1, 1, 1 }, .b = twice });
    }

    return box_terrain_lower_range(l, l->ridges, r);
}

/** Parameters of a biome weight texture node */
typedef struct TerrainWeightNode {
    ecs_entity_t weight;        /**< Weight function to evaluate */
    float value;                /**< Reference value of the weight function */
    float amount;               /**< Scale of the contribution */
    float frequency;            /**< Spatial frequency of the noise */
    int32_t seed;               /**< Seed of the noise */
    float edges[2];             /**< Transition limits */
    int32_t octaves;            /**< Number of noise octaves */
} TerrainWeightNode;

static ECS_COMPONENT_DECLARE(TerrainWeightNode);

/** Translate a terrain weight input into the current window.
 *
 * @param ptr Terrain weight parameters
 * @param origin Origin of the terrain window
 * @param out Destination
 */
static void box_terrain_weight_window(
    const void *ptr,
    const double origin[2],
    uint32_t *out)
{
    const TerrainWeightNode *n = ptr;
    if (n->frequency > 0) {
        box_texture_window_lattice(origin, n->frequency, 2.0f, n->octaves, out);
    }
}

void box_terrain_weight_node_kind(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainWeightNode),
        .output = TexScalar,
        .inputs = {
            { "weight", offsetof(TerrainWeightNode, weight), TexScalar, "value",
                offsetof(TerrainWeightNode, value) }
        },
        .params = {
            { "frequency", offsetof(TerrainWeightNode, frequency), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TerrainWeightNode, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "edges", offsetof(TerrainWeightNode, edges), 8, BOX_TEXTURE_PARAM_F32 },
            { "amount", offsetof(TerrainWeightNode, amount), 4, BOX_TEXTURE_PARAM_F32 },
            { "octaves", offsetof(TerrainWeightNode, octaves), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_noise_weight",
        .file = "etc/shaders/texture_nodes/noise.wgsl",
        .window = box_terrain_weight_window,
        .window_size = BOX_TERRAIN_NOISE_OCTAVES
    });
}

/** Lower a weight rule into texture graph nodes.
 *
 * @param l Graph lowering state
 * @param weight Weight rule entity
 * @param amount Scale of the weight
 * @param n Noise settings
 * @return Output node
 */
static ecs_entity_t box_terrain_lower_weight(
    box_terrain_lowering_t *l,
    ecs_entity_t weight,
    float amount,
    const BiomeNoise *n)
{
    TerrainWeightNode node = { .weight = weight, .value = 1.0f, .amount = amount };
    if (isfinite(n->scale) && n->scale > 0.0f) {
        float fade = isfinite(n->fade) && n->fade > 0.0f ? n->fade : 0.0f;
        float threshold = isfinite(n->threshold) ? n->threshold : 0.5f;
        node.frequency = 1.0f / n->scale;
        node.seed = n->seed;
        node.octaves = BOX_TERRAIN_NOISE_OCTAVES;
        node.edges[0] = threshold - fade;
        node.edges[1] = threshold + fade;
    }

    ecs_entity_t result = box_terrain_lower_node(l);
    ecs_set_ptr(l->world, result, TerrainWeightNode, &node);

    return result;
}

ecs_entity_t box_terrain_lower_layer(
    box_terrain_lowering_t *l,
    const BiomeLayer *layer)
{
    ecs_entity_t result = layer->weight && ecs_is_alive(l->world, layer->weight)
        ? layer->weight : 0;
    float amount = isfinite(layer->amount) && layer->amount != 0.0f ? layer->amount : 1.0f;
    if (box_terrain_range_set(&layer->slope) && l->height) {
        result = box_terrain_lower_product(l, result, box_terrain_lower_slope(l, &layer->slope));
    }

    if (box_terrain_range_set(&layer->height) && l->height) {
        result = box_terrain_lower_product(l, result,
            box_terrain_lower_range(l, l->height, &layer->height));
    }

    if (box_terrain_range_set(&layer->curvature) && l->height) {
        result = box_terrain_lower_product(l, result,
            box_terrain_lower_curvature(l, &layer->curvature));
    }

    if (box_terrain_range_set(&layer->edge) && l->edge) {
        result = box_terrain_lower_product(l, result,
            box_terrain_lower_range(l, l->edge, &layer->edge));
    }

    return box_terrain_lower_weight(l, result, amount, &layer->noise);
}

uint64_t box_terrain_biome_hash(
    ecs_entity_t height,
    const BiomeLayer *layers,
    int32_t count)
{
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, &height, ECS_SIZEOF(height));
    int32_t i;
    for (i = 0; i < count; i ++) {
        const BiomeLayer *l = &layers[i];
        const BiomeRange *ranges[4] = { &l->slope, &l->height, &l->curvature, &l->edge };
        int32_t k;
        h = box_hash_bytes(h, &l->material, ECS_SIZEOF(ecs_entity_t));
        h = box_hash_bytes(h, &l->weight, ECS_SIZEOF(ecs_entity_t));
        for (k = 0; k < 4; k ++) {
            h = box_hash_bytes(h, &ranges[k]->min, ECS_SIZEOF(float));
            h = box_hash_bytes(h, &ranges[k]->max, ECS_SIZEOF(float));
            h = box_hash_bytes(h, &ranges[k]->fade, ECS_SIZEOF(float));
        }

        h = box_hash_bytes(h, &l->noise.scale, ECS_SIZEOF(float));
        h = box_hash_bytes(h, &l->noise.threshold, ECS_SIZEOF(float));
        h = box_hash_bytes(h, &l->noise.fade, ECS_SIZEOF(float));
        h = box_hash_bytes(h, &l->noise.seed, ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, &l->amount, ECS_SIZEOF(float));
        h = box_hash_bytes(h, &l->blend, ECS_SIZEOF(BiomeBlend));
    }

    return h;
}

/** Lower the layers drawn into the rule nodes of a palette: the nodes of the layers again
 * under a new parent, and each rule node the combine of the weights of four layers.
 *
 * @param world The world
 * @param p The palette, with its container
 * @param height Height node of the terrain
 * @param layers The layers drawn
 * @param count Layers drawn
 */
static void box_terrain_biome_lower(
    ecs_world_t *world,
    TerrainPalette *p,
    ecs_entity_t height,
    const BiomeLayer *layers,
    int32_t count)
{
    if (!p->lowered || !ecs_is_alive(world, p->lowered)) {
        p->lowered = ecs_new_w_pair(world, EcsChildOf, p->container);
        ecs_os_memset_n(p->groups, 0, ecs_entity_t, BOX_TERRAIN_RULES);
    }

    p->rules = (count + 3) / 4;
    for (int32_t i = 0; i < BOX_TERRAIN_RULES; i ++) {
        bool exists = p->groups[i] && ecs_is_alive(world, p->groups[i]);
        if (i >= p->rules) {
            if (exists) {
                ecs_delete(world, p->groups[i]);
                p->groups[i] = 0;
            }

            continue;
        }

        BiomeLayer input[4] = {0};
        int32_t n = count - 4 * i < 4 ? count - 4 * i : 4;
        bool heights = false;
        for (int32_t j = 0; j < n; j ++) {
            input[j] = layers[4 * i + j];
            input[j].material = 0;
            input[j].blend = BlendOver;
            heights |= box_terrain_range_set(&input[j].slope) ||
                box_terrain_range_set(&input[j].height) ||
                box_terrain_range_set(&input[j].curvature);
        }

        uint64_t key = box_terrain_biome_hash(heights ? height : 0, input, n);
        if (exists && key == p->rule_hashes[i] && ecs_is_alive(world, p->outputs[i])) {
            continue;
        }

        if (exists) {
            ecs_delete(world, p->groups[i]);
        }

        p->groups[i] = ecs_new_w_pair(world, EcsChildOf, p->lowered);
        p->rule_hashes[i] = key;
        box_terrain_lowering_t l = { .world = world, .parent = p->groups[i], .height = height };
        ecs_entity_t nodes[4] = {0};
        for (int32_t j = 0; j < n; j ++) {
            nodes[j] = box_terrain_lower_layer(&l, &input[j]);
        }

        if (!p->outputs[i] || !ecs_is_alive(world, p->outputs[i])) {
            p->outputs[i] = ecs_new_w_pair(world, EcsChildOf, p->container);
        }

        ecs_set(world, p->outputs[i], TexCombine, {
            .r = nodes[0], .g = nodes[1], .b = nodes[2], .a = nodes[3] });
    }
}

/** Delete the nodes of a palette.
 *
 * @param world The world or a stage
 * @param p The palette
 */
static void box_terrain_biome_clear(
    ecs_world_t *world,
    TerrainPalette *p)
{
    if (p->container && ecs_is_alive(world, p->container)) {
        ecs_delete(world, p->container);
    }

    box_terrain_areas_release(world, p);
    p->container = 0;
    p->lowered = 0;
    p->rules = 0;
    p->hash = 0;
    ecs_os_memset_n(p->outputs, 0, ecs_entity_t, BOX_TERRAIN_RULES);
}

/** Collect the layers of a biome a terrain draws, those with a material that exists, and give
 * their materials and those of the biomes of its areas the slices of the palette.
 *
 * @param world The world
 * @param e The terrain
 * @param p The palette
 * @param b The biome, NULL for none
 * @param out Receives the layers drawn
 * @param slices Receives the slice of the material of each layer drawn
 * @return Layers drawn
 */
static int32_t box_terrain_biome_layers(
    const ecs_world_t *world,
    ecs_entity_t e,
    TerrainPalette *p,
    const Biome *b,
    BiomeLayer *out,
    uint8_t *slices)
{
    ecs_entity_t materials[BOX_TERRAIN_MATERIALS];
    uint8_t unique_slices[BOX_TERRAIN_MATERIALS] = {0};
    int32_t i, j, layers = 0, unique = 0, total = b ? ecs_vec_count(&b->layers) : 0;
    const BiomeLayer *list = b ? ecs_vec_first(&b->layers) : NULL;
    box_terrain_watch_t *watch = box_terrain_derived_watch(world);
    for (i = 0; i < total && layers < BOX_TERRAIN_BIOME_LAYERS; i ++) {
        ecs_entity_t m = list[i].material;
        if (watch) {
            box_terrain_watch_add(world, watch, m);
            box_terrain_watch_add(world, watch, list[i].weight);
        }

        if (!m || !ecs_is_alive(world, m)) {
            continue;
        }

        out[layers] = list[i];
        out[layers].weight = list[i].weight && ecs_is_alive(world, list[i].weight)
            ? list[i].weight : 0;
        layers ++;
        bool seen = false;
        for (j = 0; j < unique; j ++) {
            seen |= materials[j] == m;
        }

        if (!seen && unique < BOX_TERRAIN_MATERIALS) {
            materials[unique ++] = m;
        }
    }

    if (layers) {
        box_terrain_areas_materials(world, p, e, materials, &unique, BOX_TERRAIN_MATERIALS);
    }

    box_terrain_palette_assign(p, materials, unique, unique_slices);
    for (i = 0; i < layers; i ++) {
        slices[i] = 0;
        for (j = 0; j < unique; j ++) {
            slices[i] = materials[j] == out[i].material ? unique_slices[j] : slices[i];
        }
    }

    return layers;
}

/** Write the ops of the stack of a palette, an op per layer drawn, and the hash of the stack of
 * a tile without areas.
 *
 * @param p The palette
 * @param layers The layers drawn
 * @param slices Slice of the material of each
 * @param count Layers drawn
 */
static void box_terrain_biome_ops(
    TerrainPalette *p,
    const BiomeLayer *layers,
    const uint8_t *slices,
    int32_t count)
{
    int32_t i;
    ecs_os_memset_n(p->ops, 0, uint32_t, BOX_TERRAIN_BIOME_LAYERS);
    for (i = 0; i < count; i ++) {
        uint32_t blend = layers[i].blend >= BlendOver && layers[i].blend <= BlendMax
            ? (uint32_t)layers[i].blend : (uint32_t)BlendOver;
        p->ops[i] = box_terrain_op((uint32_t)i, slices[i], blend);
    }

    p->layers = count;
    p->fallback = count ? slices[0] : 0;
    p->rules = (count + 3) / 4;
    box_terrain_stack_t stack;
    box_terrain_tile_compose(p, (double[4]){ DBL_MAX, DBL_MAX, -DBL_MAX, -DBL_MAX }, &stack,
        NULL);
    p->stack = stack.hash;
}

void box_terrain_biome_update(
    ecs_world_t *world,
    box_terrain_frame_t *frame)
{
    ecs_entity_t e = frame->entity, biome = frame->value.biome;
    const Biome *b = biome && ecs_is_alive(world, biome) ? ecs_get(world, biome, Biome) : NULL;
    TerrainPalette *p = (biome || ecs_has(world, e, TerrainPalette))
        ? ecs_ensure(world, e, TerrainPalette) : NULL;
    BiomeLayer layers[BOX_TERRAIN_BIOME_LAYERS];
    uint8_t slices[BOX_TERRAIN_BIOME_LAYERS] = {0};
    int32_t count, total = b ? ecs_vec_count(&b->layers) : 0;
    if (!p) {
        goto done;
    }

    p->biome = biome;
    if (box_terrain_derived_watch(world)) {
        box_terrain_watch_add(world, box_terrain_derived_watch(world), biome);
        box_terrain_watch_add(world, box_terrain_derived_watch(world), frame->value.height);
    }

    uint64_t problems = (biome && !b ? 1u : 0u) | (total > BOX_TERRAIN_BIOME_LAYERS ? 4u : 0u);
    box_terrain_biome_report(world, e, p, problems ? problems ^ biome : 0, total);
    count = box_terrain_biome_layers(world, e, p, b, layers, slices);
    box_terrain_biome_ops(p, layers, slices, count);
    if (!count) {
        box_terrain_biome_clear(world, p);
        goto done;
    }

    if (!p->container || !ecs_is_alive(world, p->container)) {
        p->container = frame->scene
            ? ecs_new_w_pair(world, EcsChildOf, frame->scene) : ecs_new(world);
        p->hash = 0;
        ecs_os_memset_n(p->outputs, 0, ecs_entity_t, BOX_TERRAIN_RULES);
    }

    uint64_t hash = box_terrain_biome_hash(frame->value.height, layers, count);
    if (hash != p->hash) {
        box_terrain_biome_lower(world, p, frame->value.height, layers, count);
        p->hash = hash;
    }

    box_terrain_areas_update(world, frame, p);
    if (box_terrain_derived_watch(world)) {
        box_terrain_watch_add(world, box_terrain_derived_watch(world), p->container);
    }

    frame->rules = p->rules;
    frame->stack = p->stack;
    frame->palette = true;
done:
    return;
}

void box_terrain_match_rules(
    ecs_world_t *world,
    ecs_map_t *textures,
    ecs_entity_t *graphs,
    int32_t previous,
    const ecs_entity_t *nodes,
    int32_t count)
{
    ecs_entity_t old[BOX_TERRAIN_TILE_RULES];
    ecs_os_memcpy_n(old, graphs, ecs_entity_t, previous);
    ecs_os_memset_n(graphs, 0, ecs_entity_t, BOX_TERRAIN_TILE_RULES);
    for (int32_t i = 0; i < previous; i ++) {
        ecs_entity_t e = old[i];
        if (!e) {
            continue;
        }

        bool alive = ecs_is_alive(world, e);
        const TextureGraph *g = alive ? ecs_get(world, e, TextureGraph) : NULL;
        int32_t j = 0;
        while (j < count && (!g || graphs[j] || g->output != nodes[j])) {
            j ++;
        }

        if (j < count) {
            graphs[j] = e;
        } else {
            if (textures) {
                ecs_map_remove(textures, e);
            }

            if (alive) {
                ecs_delete(world, e);
            }
        }
    }
}

void box_terrain_rule_graphs(
    ecs_world_t *world,
    const box_terrain_rule_desc_t *desc,
    TerrainTile *shape)
{
    double cell = desc->size / (double)(desc->resolution - 1);
    int32_t intervals = box_terrain_cell_intervals(desc->resolution), i, k;
    int32_t cells = (desc->resolution - 1) / intervals;
    shape->rule_count = desc->count;
    for (i = 0; i < desc->count; i ++) {
        for (k = 0; k < (desc->lean ? 1 : 2); k ++) {
            if (k ? shape->coarse_rules[i] : shape->rules[i]) {
                continue;
            }

            double spacing = cell * (double)(k + 1);
            int32_t texels = box_terrain_resolve_texels(cells >> k, intervals);
            double margin = spacing * (double)(intervals + 1);
            ecs_entity_t g = ecs_new_w_pair(world, EcsChildOf, desc->container);
            ecs_set(world, g, TextureGraph, {
                .output = k ? desc->coarse[i] : desc->fine[i],
                .width = texels,
                .height = texels,
                .domain = DomainWorld,
                .window = {
                    .x = (double)desc->ix * desc->size - margin,
                    .z = (double)desc->iz * desc->size - margin,
                    .width = (float)(spacing * (double)(texels - 1)),
                    .depth = (float)(spacing * (double)(texels - 1))
                },
                .format = GraphLinear,
                .priority = desc->priority
            });
            ecs_get(world, g, TextureEntry)->texture->base_only = true;
            if (k) {
                shape->coarse_rules[i] = g;
            } else {
                shape->rules[i] = g;
            }
        }
    }
}

void box_terrain_biome_release(
    ecs_world_t *world,
    ecs_entity_t e)
{
    TerrainPalette *p = ecs_has(world, e, TerrainPalette)
        ? ecs_get_mut(world, e, TerrainPalette) : NULL;
    if (p) {
        box_terrain_biome_clear(world, p);
    }

    ecs_remove(world, e, TerrainPalette);
}

/** Free the areas of TerrainPalette values, without deleting their nodes.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_palette_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainPalette *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_areas_free(values[i].areas);
        values[i].areas = NULL;
    }
}

/** Move TerrainPalette values with their areas.
 *
 * @param dst The values moved to
 * @param src The values moved from, left without areas
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_palette_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainPalette *to = dst, *from = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_areas_free(to[i].areas);
        to[i] = from[i];
        from[i].areas = NULL;
    }
}

/** Copy TerrainPalette values: a copy starts empty, made by the first update of its terrain.
 *
 * @param dst The values copied to
 * @param src The values copied from
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_palette_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainPalette *to = dst;
    int32_t i;
    (void)src;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_areas_free(to[i].areas);
        ecs_os_memset_t(&to[i], 0, TerrainPalette);
    }
}

void box_terrain_biome_import(
    ecs_world_t *world)
{
    box_types_default(world, TerrainMaterial, {
        .size = 2.0f,
        .sharpness = 4.0f,
        .variation = {
            .tiling = BOX_MATERIAL_VARIATION_TILING,
            .rotation = BOX_MATERIAL_VARIATION_ROTATION,
            .macro = BOX_MATERIAL_VARIATION_MACRO,
            .macro_scale = BOX_MATERIAL_VARIATION_MACRO_SCALE
        }
    });
    box_owned_hooks(world, Biome, BOX_OWNED_VEC(Biome, layers, BiomeLayer));
    box_owned_hooks(world, TerrainArea, BOX_OWNED_VEC(TerrainArea, keep, ecs_entity_t));
    box_types_default(world, TerrainArea, {
        .falloff = 1.0f,
        .opacity = 1.0f
    });
    ECS_COMPONENT_DEFINE(world, TerrainWeightNode);
    ECS_COMPONENT_DEFINE(world, TerrainPalette);
    ecs_set_hooks(world, TerrainPalette, {
        .ctor = flecs_default_ctor,
        .dtor = box_terrain_palette_dtor,
        .move = box_terrain_palette_move,
        .copy = box_terrain_palette_copy
    });
    ecs_add_pair(world, ecs_id(TerrainPalette), EcsOnInstantiate, EcsDontInherit);
}
