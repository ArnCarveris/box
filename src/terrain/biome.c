/**
 * @file terrain/biome.c
 * @brief The biome of a Terrain: its materials get stable slices of the palette of the terrain,
 * and the weights of its layers are lowered to texture graph nodes that the tiles of the
 * terrain evaluate as their masks.
 */

#include "tileset.h"
#include "../texture/texture.h"
#include <math.h>

ECS_COMPONENT_DECLARE(TerrainPalette);

/** Node indices of the lowered weights */
typedef enum box_terrain_biome_node_t {
    BoxBiomeRaw,        /**< The weight of each layer */
    BoxBiomeClamped,    /**< Limited to 0..1 */
    BoxBiomeOpen,       /**< One minus each */
    BoxBiomeOpen0,      /**< What layer 0 leaves open */
    BoxBiomeOpen1,      /**< What layer 1 leaves open */
    BoxBiomeOpen2,      /**< What layer 2 leaves open */
    BoxBiomeOpen3,      /**< What layer 3 leaves open */
    BoxBiomeAbove1,     /**< What the layers above layer 1 leave open */
    BoxBiomeAbove0,     /**< What the layers above layer 0 leave open */
    BoxBiomeAbove,      /**< What the layers above each leave open */
    BoxBiomeComposite,  /**< Each layer over the ones before it */
    BoxBiomeCovered,    /**< What no layer covers */
    BoxBiomeSum,        /**< Sum of the composite */
    BoxBiomeWeights     /**< The composite normalized */
} box_terrain_biome_node_t;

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

    if (t->masks) {
        ecs_err("Terrain '%s': masks and biome cannot be combined, the layer weights of the "
            "biome are the masks", name);
    }

    if (layers > BOX_TERRAIN_BIOME_LAYERS) {
        ecs_err("Terrain '%s': its biome has %d layers, the first %d draw", name, layers,
            BOX_TERRAIN_BIOME_LAYERS);
    }

    ecs_os_free(name);
done:
    return;
}

/** Make the nodes of the weights of a palette, children of its container in a scene.
 *
 * @param world The world
 * @param p The palette
 * @param scene The scene of the terrain
 */
static void box_terrain_biome_nodes(
    ecs_world_t *world,
    TerrainPalette *p,
    ecs_entity_t scene)
{
    int32_t i;
    if (p->container && ecs_is_alive(world, p->container)) {
        goto done;
    }

    p->container = scene ? ecs_new_w_pair(world, EcsChildOf, scene) : ecs_new(world);
    for (i = 0; i < BOX_TERRAIN_BIOME_NODES; i ++) {
        p->nodes[i] = ecs_new_w_pair(world, EcsChildOf, p->container);
    }

    ecs_entity_t *n = p->nodes;
    ecs_set(world, n[BoxBiomeClamped], TexClamp, { .input = n[BoxBiomeRaw],
        .min_value = { 0, 0, 0, 0 }, .max_value = { 1, 1, 1, 1 } });
    ecs_set(world, n[BoxBiomeOpen], TexSubtract, { .a_value = { 1, 1, 1, 1 },
        .b = n[BoxBiomeClamped] });
    ecs_set(world, n[BoxBiomeOpen0], TexSplit, { .input = n[BoxBiomeOpen],
        .channel = ChannelR });
    ecs_set(world, n[BoxBiomeOpen1], TexSplit, { .input = n[BoxBiomeOpen],
        .channel = ChannelG });
    ecs_set(world, n[BoxBiomeOpen2], TexSplit, { .input = n[BoxBiomeOpen],
        .channel = ChannelB });
    ecs_set(world, n[BoxBiomeOpen3], TexSplit, { .input = n[BoxBiomeOpen],
        .channel = ChannelA });
    ecs_set(world, n[BoxBiomeAbove1], TexMultiply, { .a = n[BoxBiomeOpen2],
        .b = n[BoxBiomeOpen3] });
    ecs_set(world, n[BoxBiomeAbove0], TexMultiply, { .a = n[BoxBiomeOpen1],
        .b = n[BoxBiomeAbove1] });
    ecs_set(world, n[BoxBiomeAbove], TexCombine, { .r = n[BoxBiomeAbove0],
        .g = n[BoxBiomeAbove1], .b = n[BoxBiomeOpen3], .a_value = 1.0f });
    ecs_set(world, n[BoxBiomeComposite], TexMultiply, { .a = n[BoxBiomeClamped],
        .b = n[BoxBiomeAbove] });
    ecs_set(world, n[BoxBiomeCovered], TexMultiply, { .a = n[BoxBiomeOpen0],
        .b = n[BoxBiomeAbove0] });
    ecs_set(world, n[BoxBiomeSum], TexSubtract, { .a_value = { 1, 1, 1, 1 },
        .b = n[BoxBiomeCovered] });
    ecs_set(world, n[BoxBiomeWeights], TexDivide, { .a = n[BoxBiomeComposite],
        .b = n[BoxBiomeSum] });
    p->weights = n[BoxBiomeWeights];
    ecs_os_memset_n(p->inputs, 0xFF, ecs_entity_t, BOX_TERRAIN_BIOME_LAYERS);
    p->layers = -1;
done:
    return;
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

    p->container = 0;
    p->weights = 0;
    ecs_os_memset_n(p->nodes, 0, ecs_entity_t, BOX_TERRAIN_BIOME_NODES);
}

void box_terrain_biome_update(
    ecs_world_t *world,
    box_terrain_frame_t *frame)
{
    ecs_entity_t e = frame->entity, biome = frame->value.biome;
    const Biome *b = biome && ecs_is_alive(world, biome) ? ecs_get(world, biome, Biome) : NULL;
    TerrainPalette *p = (biome || ecs_has(world, e, TerrainPalette))
        ? ecs_ensure(world, e, TerrainPalette) : NULL;
    ecs_entity_t materials[BOX_TERRAIN_BIOME_LAYERS], inputs[BOX_TERRAIN_BIOME_LAYERS] = {0};
    ecs_entity_t layer_materials[BOX_TERRAIN_BIOME_LAYERS] = {0};
    uint8_t slices[BOX_TERRAIN_BIOME_LAYERS] = {0};
    int32_t i, j, layers = 0, unique = 0, total = b ? ecs_vec_count(&b->layers) : 0;
    uint64_t problems = 0;
    if (!p) {
        goto done;
    }

    p->biome = biome;
    problems = (biome && !b ? 1u : 0u) | (biome && frame->value.masks ? 2u : 0u) |
        (total > BOX_TERRAIN_BIOME_LAYERS ? 4u : 0u);
    box_terrain_biome_report(world, e, p, problems ? problems ^ biome : 0, total);
    const BiomeLayer *list = b ? ecs_vec_first(&b->layers) : NULL;
    for (i = 0; i < total && layers < BOX_TERRAIN_BIOME_LAYERS; i ++) {
        ecs_entity_t m = list[i].material, w = list[i].weight;
        if (!m || !ecs_is_alive(world, m)) {
            continue;
        }

        layer_materials[layers] = m;
        inputs[layers] = w && ecs_is_alive(world, w) ? w : 0;
        layers ++;
        bool seen = false;
        for (j = 0; j < unique; j ++) {
            seen |= materials[j] == m;
        }

        if (!seen) {
            materials[unique ++] = m;
        }
    }

    box_terrain_palette_assign(p, materials, unique, slices);
    p->ids = 0;
    for (i = 0; i < BOX_TERRAIN_BIOME_LAYERS; i ++) {
        ecs_entity_t m = layer_materials[i < layers ? i : 0];
        uint32_t slice = 0;
        for (j = 0; j < unique; j ++) {
            slice = materials[j] == m ? slices[j] : slice;
        }

        p->ids |= slice << (8 * i);
    }

    if (!layers) {
        box_terrain_biome_clear(world, p);
        p->layers = 0;
        goto done;
    }

    box_terrain_biome_nodes(world, p, frame->scene);
    if (layers != p->layers || ecs_os_memcmp(inputs, p->inputs,
        ECS_SIZEOF(ecs_entity_t) * BOX_TERRAIN_BIOME_LAYERS))
    {
        float values[BOX_TERRAIN_BIOME_LAYERS];
        for (i = 0; i < BOX_TERRAIN_BIOME_LAYERS; i ++) {
            values[i] = i < layers && !inputs[i] ? 1.0f : 0.0f;
        }

        ecs_set(world, p->nodes[BoxBiomeRaw], TexCombine, {
            .r = inputs[0], .g = inputs[1], .b = inputs[2], .a = inputs[3],
            .r_value = values[0], .g_value = values[1], .b_value = values[2],
            .a_value = values[3] });
        ecs_os_memcpy_n(p->inputs, inputs, ecs_entity_t, BOX_TERRAIN_BIOME_LAYERS);
        p->layers = layers;
    }

    frame->value.masks = p->weights;
    frame->ids = p->ids;
    frame->palette = true;
done:
    if (p && !frame->palette) {
        frame->value.masks = biome ? 0 : frame->value.masks;
    }

    return;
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
    ECS_COMPONENT_DEFINE(world, TerrainPalette);
    ecs_add_pair(world, ecs_id(TerrainPalette), EcsOnInstantiate, EcsDontInherit);
}
