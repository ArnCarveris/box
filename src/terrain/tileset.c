/**
 * @file terrain/tileset.c
 * @brief A set of tiles of a terrain keyed by node, made and dropped within a budget.
 */

#include "tileset.h"

uint64_t box_terrain_key(
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    return ((uint64_t)(level + 1) << 58) | ((uint64_t)((uint32_t)ix & 0x1FFFFFFFu) << 29) |
        (uint64_t)((uint32_t)iz & 0x1FFFFFFFu);
}

int box_terrain_node_compare(
    const void *a,
    const void *b)
{
    const box_terrain_node_t *na = a, *nb = b;

    return (na->distance > nb->distance) - (na->distance < nb->distance);
}

bool box_terrain_overlaps(
    double extent,
    double edge,
    int32_t ix,
    int32_t iz)
{
    double x0 = (double)ix * edge, z0 = (double)iz * edge;

    return extent <= 0.0 || (x0 < extent && x0 + edge > -extent && z0 < extent &&
        z0 + edge > -extent);
}

void box_terrain_tileset_init(
    box_terrain_tileset_t *set,
    const box_terrain_tileset_desc_t *desc)
{
    set->desc = desc;
    ecs_map_init(&set->map, NULL);
    ecs_vec_init_t(NULL, &set->list, void*, 0);
    ecs_vec_init_t(NULL, &set->keys, uint64_t, 0);
    set->container = 0;
}

void box_terrain_tileset_fini(
    box_terrain_tileset_t *set)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&set->list); i ++) {
        ecs_os_free(*ecs_vec_get_t(&set->list, void*, i));
    }

    ecs_vec_fini_t(NULL, &set->list, void*);
    ecs_vec_fini_t(NULL, &set->keys, uint64_t);
    ecs_map_fini(&set->map);
}

void* box_terrain_tileset_find(
    const box_terrain_tileset_t *set,
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    return ecs_map_get_deref(&set->map, void, box_terrain_key(level, ix, iz));
}

int32_t box_terrain_tileset_count(
    const box_terrain_tileset_t *set)
{
    return ecs_vec_count(&set->list);
}

void* box_terrain_tileset_get(
    const box_terrain_tileset_t *set,
    int32_t index)
{
    return *ecs_vec_get_t(&set->list, void*, index);
}

/** Drop a tile of a set.
 *
 * @param world The world
 * @param set The set
 * @param index Index of the tile
 * @param entities Whether to delete the texture entities
 */
static void box_terrain_tileset_remove(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    int32_t index,
    bool entities)
{
    void *tile = box_terrain_tileset_get(set, index);
    set->desc->drop(world, set, tile, entities);
    ecs_map_remove(&set->map, *ecs_vec_get_t(&set->keys, uint64_t, index));
    ecs_vec_remove_t(&set->list, void*, index);
    ecs_vec_remove_t(&set->keys, uint64_t, index);
    ecs_os_free(tile);
}

int32_t box_terrain_tileset_want(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    const box_terrain_node_t *nodes,
    int32_t count,
    int32_t limit,
    int32_t *made)
{
    int32_t i, missing = 0;
    *made = 0;
    for (i = 0; i < count; i ++) {
        const box_terrain_node_t *node = &nodes[i];
        uint64_t key = box_terrain_key(node->level, node->ix, node->iz);
        void *tile = ecs_map_get_deref(&set->map, void, key);
        if (!tile && *made < limit) {
            tile = set->desc->make(world, set, node);
            ecs_map_insert_ptr(&set->map, key, tile);
            *ecs_vec_append_t(NULL, &set->list, void*) = tile;
            *ecs_vec_append_t(NULL, &set->keys, uint64_t) = key;
            (*made) ++;
        }

        if (tile) {
            set->desc->want(tile, node);
        } else {
            missing ++;
        }
    }

    return missing;
}

int32_t box_terrain_tileset_drop(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    int32_t limit)
{
    int32_t i, drops = 0;
    for (i = ecs_vec_count(&set->list) - 1; i >= 0 && drops < limit; i --) {
        if (!set->desc->keep(set, box_terrain_tileset_get(set, i))) {
            box_terrain_tileset_remove(world, set, i, true);
            drops ++;
        }
    }

    return drops;
}

void box_terrain_tileset_clear(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    bool entities)
{
    while (ecs_vec_count(&set->list)) {
        box_terrain_tileset_remove(world, set, ecs_vec_count(&set->list) - 1, entities);
    }
}

bool box_terrain_tileset_contain(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    ecs_entity_t scene)
{
    bool result = !set->container || !ecs_is_alive(world, set->container);
    if (result) {
        box_terrain_tileset_clear(world, set, false);
        set->container = scene ? ecs_new_w_pair(world, EcsChildOf, scene) : ecs_new(world);
    }

    return result;
}

void box_terrain_tileset_release(
    ecs_world_t *world,
    box_terrain_tileset_t *set)
{
    box_terrain_tileset_clear(world, set, false);
    if (set->container && ecs_is_alive(world, set->container)) {
        ecs_delete(world, set->container);
    }

    set->container = 0;
}
