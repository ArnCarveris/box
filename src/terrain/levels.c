/**
 * @file terrain/levels.c
 * @brief The levels of the tiles of a Terrain: their ranges, the nodes the foci want, the levels
 * kept resident under finer tiles for GPU placement and the windows the renderer indexes them in.
 */

#include "modifier.h"
#include <math.h>

double box_terrain_level_range(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    double result = 0;
    if (tiles && tiles->made) {
        result = level >= tiles->settings.levels - 1 ? 1e30 :
            box_terrain_range(&tiles->settings, level);
    }

    return result;
}

const box_terrain_node_t* box_terrain_nodes(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    *count = tiles ? ecs_vec_count(&tiles->nodes) : 0;

    return tiles && *count ? ecs_vec_first(&tiles->nodes) : NULL;
}

box_terrain_tile_t* const* box_terrain_tiles(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    *count = tiles ? ecs_vec_count(&tiles->set.list) : 0;

    return tiles && *count ? ecs_vec_first(&tiles->set.list) : NULL;
}

void box_terrain_retain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    uint32_t levels)
{
    box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    if (tiles && tiles->retain != levels) {
        tiles->retain = levels;
        tiles->selected = false;
        tiles->dirty = true;
    }
}

uint32_t box_terrain_retained(
    const ecs_world_t *world,
    ecs_entity_t terrain)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);

    return tiles ? tiles->retain : 0;
}

void box_terrain_retain_reach(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level,
    double reach)
{
    box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    if (tiles && level >= 0 && level < BOX_TERRAIN_LEVELS && tiles->reach[level] != reach) {
        tiles->reach[level] = reach;
        tiles->selected = false;
        tiles->dirty = true;
    }
}

double box_terrain_retained_reach(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);

    return tiles && level >= 0 && level < BOX_TERRAIN_LEVELS ? tiles->reach[level] : 0.0;
}

bool box_terrain_window(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_window_t *out)
{
    const box_terrain_tiles_t *tiles = box_terrain_tiles_get(world, terrain);
    bool result = false;
    int32_t level, i, reach;
    ecs_os_memset_t(out, 0, box_terrain_window_t);
    if (!tiles || !tiles->made || !tiles->settings.height || !tiles->focus_count) {
        goto done;
    }

    const box_terrain_settings_t *s = &tiles->settings;
    reach = (int32_t)ceil(s->lod_distance / s->tile_size) + 2 + BOX_TERRAIN_WINDOW_MARGIN;
    out->levels = s->levels;
    out->cells = 2 * reach;
    out->cells = out->cells > BOX_TERRAIN_WINDOW_CELLS ? BOX_TERRAIN_WINDOW_CELLS : out->cells;
    out->resolution = s->resolution;
    out->focus_count = tiles->focus_count;
    out->tile_size = s->tile_size;
    out->extent = s->extent;
    out->extent_z = s->extent_z;
    for (i = 0; i < tiles->focus_count; i ++) {
        out->foci[i][0] = tiles->foci[i][0];
        out->foci[i][1] = tiles->foci[i][1];
    }

    for (level = 0; level < s->levels; level ++) {
        double size = box_terrain_size(s, level), range = box_terrain_range(s, level);
        double morph = box_terrain_morph(s, level), fc = tiles->foci[0][2];
        out->first[level][0] = (int32_t)floor(tiles->foci[0][0] / size) - out->cells / 2;
        out->first[level][1] = (int32_t)floor(tiles->foci[0][1] / size) - out->cells / 2;
        out->morph[level][0] = (float)sqrt(fmax(morph * morph - fc * fc, 0.0));
        out->morph[level][1] = (float)sqrt(fmax(range * range - fc * fc, 0.0));
    }

    result = true;
done:
    return result;
}
