/**
 * @file terrain/tile_rules.c
 * @brief The rule images of the tiles of a Terrain with a biome: the stack of each tile, composed
 * of the biome and the areas that touch it, and the TextureGraph of the images it reads; and the
 * coarse graphs a lean tile makes once it is to draw.
 */

#include "modifier.h"
#include "../texture/texture.h"
#include <math.h>

ecs_entity_t box_terrain_blur(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    int32_t level,
    ecs_entity_t input,
    ecs_entity_t *filter,
    ecs_entity_t parent)
{
    const box_terrain_settings_t *s = &tiles->settings;
    ecs_entity_t result = input;
    if (!input || level <= 0 || level > BOX_TERRAIN_LEVELS) {
        goto done;
    }

    double cell = box_terrain_size(s, level) / (double)(s->resolution - 1);
    float radius = (float)(BOX_TERRAIN_MASK_BLUR * cell);
    result = *filter;
    if (!result || !ecs_is_alive(world, result)) {
        result = *filter = parent ? ecs_new_w_pair(world, EcsChildOf, parent) : ecs_new(world);
    }

    const TexBlur *blur = ecs_get(world, result, TexBlur);
    if (!blur || blur->input != input || blur->radius != radius) {
        ecs_set(world, result, TexBlur, { .input = input, .radius = radius });
    }

done:
    return result;
}

/** Get the rectangle the rule images of a tile cover at both levels, in the frame of the
 * terrain: the tile grown by a cell of the coarser level and a texel.
 *
 * @param s The settings
 * @param t The tile
 * @param out Receives the least x and z and the greatest x and z
 */
static void box_terrain_tile_window(
    const box_terrain_settings_t *s,
    const box_terrain_tile_t *t,
    double out[4])
{
    double size = box_terrain_size(s, t->shape.level);
    int32_t intervals = box_terrain_cell_intervals(s->resolution);
    double margin = 2.0 * size / (double)(s->resolution - 1) * (double)(intervals + 1);
    out[0] = (double)t->shape.ix * size - margin;
    out[1] = (double)t->shape.iz * size - margin;
    out[2] = (double)(t->shape.ix + 1) * size + margin;
    out[3] = (double)(t->shape.iz + 1) * size + margin;
}

/** Get the node the rule images of a tile read at both levels: the rule nodes of the biome, then
 * the outputs of each area of its stack, through a TexBlur above level 0.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile, with its stack and areas
 * @param areas The areas of its stack
 * @param nodes Receives the node of each image at the level of the tile and the next coarser
 * @return Rule images
 */
static int32_t box_terrain_tile_nodes(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    box_terrain_area_t **areas,
    ecs_entity_t nodes[2][BOX_TERRAIN_TILE_RULES])
{
    const box_terrain_settings_t *s = &tiles->settings;
    int32_t i, j, k, count = 0, level = t->shape.level;
    for (k = 0; k < 2; k ++) {
        int32_t l = level + k > BOX_TERRAIN_LEVELS ? BOX_TERRAIN_LEVELS : level + k;
        count = 0;
        for (i = 0; i < s->rule_count && count < BOX_TERRAIN_TILE_RULES; i ++) {
            nodes[k][count ++] = box_terrain_blur(world, tiles, level + k, s->rules[i],
                &tiles->rule_filters[l][i], tiles->set.container);
        }

        for (i = 0; i < t->area_count; i ++) {
            box_terrain_area_t *a = areas[i];
            for (j = 0; j < a->images && count < BOX_TERRAIN_TILE_RULES; j ++) {
                nodes[k][count ++] = box_terrain_blur(world, tiles, level + k, a->outputs[j],
                    &a->filters[l][j], a->container);
            }
        }
    }

    return count;
}

void box_terrain_prepare_rules(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_areas_t *areas)
{
    const box_terrain_settings_t *s = &tiles->settings;
    for (int32_t i = 0; i < ecs_vec_count(&areas->list); i ++) {
        box_terrain_area_t *a = *ecs_vec_get_t(&areas->list, box_terrain_area_t*, i);
        if (a->drawn || !a->count) {
            continue;
        }

        for (int32_t k = 0; k < 2; k ++) {
            float size = (float)box_terrain_size(s, k);
            for (int32_t j = 0; j < a->images; j ++) {
                ecs_entity_t output = box_terrain_blur(world, tiles, k, a->outputs[j],
                    &a->filters[k][j], a->container);
                box_texture_graph_prepare(world, &(TextureGraph){
                    .output = output, .domain = DomainWorld, .format = GraphLinear,
                    .width = s->resolution, .height = s->resolution,
                    .window = { .width = size, .depth = size }
                });
            }
        }
    }
}

bool box_terrain_tile_rules(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    float priority)
{
    const box_terrain_settings_t *s = &tiles->settings;
    const TerrainPalette *p = s->rule_count ? ecs_get(world, tiles->entity, TerrainPalette) : NULL;
    ecs_entity_t nodes[2][BOX_TERRAIN_TILE_RULES];
    box_terrain_area_t *areas[BOX_TERRAIN_TILE_AREAS];
    int32_t i, k, count = 0, level = t->shape.level;
    uint32_t before = t->stack.hash;
    bool same;
    ecs_os_memset_t(&t->stack, 0, box_terrain_stack_t);
    t->area_count = 0;
    if (p) {
        double window[4];
        box_terrain_tile_window(s, t, window);
        t->area_count = box_terrain_tile_compose(p, window, &t->stack, areas);
        for (i = 0; i < t->area_count; i ++) {
            t->areas[i] = areas[i]->entity;
        }

        count = box_terrain_tile_nodes(world, tiles, t, areas, nodes);
    }

    same = count == t->shape.rule_count;
    for (i = 0; i < count && same; i ++) {
        for (k = 0; k < (t->lean ? 1 : 2) && same; k ++) {
            ecs_entity_t g = k ? t->shape.coarse_rules[i] : t->shape.rules[i];
            const TextureGraph *graph = g && ecs_is_alive(world, g)
                ? ecs_get(world, g, TextureGraph) : NULL;
            same = graph && graph->output == nodes[k][i];
        }
    }

    if (!same) {
        box_terrain_match_rules(world, &tiles->ctx->textures, t->shape.rules,
            t->shape.rule_count, nodes[0], count);
        box_terrain_match_rules(world, &tiles->ctx->textures, t->shape.coarse_rules,
            t->shape.rule_count, nodes[1], t->lean ? 0 : count);
        box_terrain_rule_graphs(world, &(box_terrain_rule_desc_t){
            .container = tiles->set.container,
            .fine = nodes[0],
            .coarse = nodes[1],
            .count = count,
            .resolution = s->resolution,
            .size = box_terrain_size(s, level),
            .ix = t->shape.ix,
            .iz = t->shape.iz,
            .priority = priority,
            .lean = t->lean
        }, &t->shape);
        for (i = 0; i < count; i ++) {
            ecs_map_ensure(&tiles->ctx->textures, t->shape.rules[i])[0] = (ecs_map_val_t)tiles;
            if (t->shape.coarse_rules[i]) {
                ecs_map_ensure(&tiles->ctx->textures, t->shape.coarse_rules[i])[0] =
                    (ecs_map_val_t)tiles;
            }
        }

        box_terrain_tile_repoint(world, tiles, t);
    }

    return !same || before != t->stack.hash;
}

bool box_terrain_tile_restack(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    const TerrainPalette *palette,
    bool repalette,
    bool edited,
    bool submit)
{
    double window[4];
    bool touched = false;
    if (palette && edited) {
        box_terrain_tile_window(&tiles->settings, t, window);
        touched = box_terrain_areas_touch(palette, window);
    }

    bool changed = false;
    if (touched || repalette) {
        t->restack_pending = true;
        box_terrain_track_edit(tiles, t);
    }

    bool removed = palette && palette->areas && palette->areas->removed;
    if (t->restack_pending && (submit || repalette || removed)) {
        t->restack_pending = false;
        t->restacks ++;
        changed = box_terrain_tile_rules(world, tiles, t, (float)-t->distance);
    }

    return changed;
}

const box_terrain_stack_t* box_terrain_tile_stack(
    const ecs_world_t *world,
    const TerrainTile *tile)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, tile->terrain);
    const box_terrain_tile_t *t = tiles ? box_terrain_tileset_find(&tiles->set, tile->level,
        tile->ix, tile->iz) : NULL;

    return t && t->shape.texture == tile->texture && t->stack.hash == tile->stack
        ? &t->stack : NULL;
}

void box_terrain_tile_coarse(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    float priority)
{
    const box_terrain_settings_t *s = &tiles->settings;
    TextureGraphWindow window = ecs_get(world, t->shape.texture, TextureGraph)->window;
    int32_t coarse = box_terrain_coarse_texels(s->resolution);
    int32_t level = t->shape.level + 1;
    int32_t l = level > BOX_TERRAIN_LEVELS ? BOX_TERRAIN_LEVELS : level;
    t->shape.rough = ecs_new_w_pair(world, EcsChildOf, tiles->set.container);
    ecs_set(world, t->shape.rough, TextureGraph, {
        .output = s->height,
        .width = coarse,
        .height = coarse,
        .domain = DomainWorld,
        .window = window,
        .format = GraphFloat,
        .priority = priority
    });
    ecs_set(world, t->shape.rough, TextureReadback, { .keep = false });
    if (s->masks) {
        t->shape.coarse = ecs_new_w_pair(world, EcsChildOf, tiles->set.container);
        ecs_set(world, t->shape.coarse, TextureGraph, {
            .output = box_terrain_blur(world, tiles, level, s->masks, &tiles->filters[l],
                tiles->set.container),
            .width = coarse,
            .height = coarse,
            .domain = DomainWorld,
            .window = window,
            .format = GraphLinear,
            .priority = priority
        });
        ecs_get(world, t->shape.coarse, TextureEntry)->texture->base_only = true;
    }
}

/** Make a lean tile that is to draw whole: its rough heights, coarse masks, coarse rule images
 * and coarse chain, after which it waits until they are computed.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 */
static void box_terrain_tile_fatten(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    float priority = (float)-t->distance;
    t->lean = false;
    box_terrain_tile_coarse(world, tiles, t, priority);
    box_terrain_tile_rules(world, tiles, t, priority);
    box_terrain_tile_chain(world, tiles, t);
    box_terrain_tile_repoint(world, tiles, t);
    box_terrain_tile_own(tiles, t);
    ecs_set(world, t->shape.texture, TextureReadback, { .keep = false });
    t->computed = false;
    t->ready = false;
    t->measured = false;
    t->fresh = true;
    tiles->version ++;
}

void box_terrain_tiles_fatten(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles)
{
    box_terrain_tile_t **list = ecs_vec_first(&tiles->set.list);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&tiles->set.list); i ++) {
        if (list[i]->lean && list[i]->wanted && !list[i]->retained) {
            box_terrain_tile_fatten(world, tiles, list[i]);
        }
    }
}
