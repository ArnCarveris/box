/**
 * @file terrain/select.c
 * @brief Select terrain quadtree nodes around the active foci.
 */

#include "modifier.h"
#include <float.h>
#include <math.h>

/** Tiles the focus of a terrain wants at most */
#define BOX_TERRAIN_MAX_TILES (4096)

/** Get the distance from a focus to the rectangle of a node, its clearance inside it.
 *
 * @param s The settings
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @param focus The focus, x and z in the frame of the terrain and its clearance
 * @return Meters
 */
static double box_terrain_node_distance(
    const box_terrain_settings_t *s,
    int32_t level,
    int32_t ix,
    int32_t iz,
    const double focus[3])
{
    double size = box_terrain_size(s, level);
    double x0 = (double)ix * size, z0 = (double)iz * size;
    double dx = fmax(fmax(x0 - focus[0], focus[0] - (x0 + size)), 0.0);
    double dz = fmax(fmax(z0 - focus[1], focus[1] - (z0 + size)), 0.0);

    return sqrt(dx * dx + dz * dz + focus[2] * focus[2]);
}

/** Get the distance from the nearest focus to the rectangle of a node.
 *
 * @param s The settings
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @param foci The foci
 * @param count Number of foci
 * @return Meters, DBL_MAX without foci
 */
static double box_terrain_nearest(
    const box_terrain_settings_t *s,
    int32_t level,
    int32_t ix,
    int32_t iz,
    const double foci[][3],
    int32_t count)
{
    double result = DBL_MAX;
    int32_t i;
    for (i = 0; i < count; i ++) {
        result = fmin(result, box_terrain_node_distance(s, level, ix, iz, foci[i]));
    }

    return result;
}

/** Select the tiles of a node: the node itself, or the tiles of its four children while a focus
 * is within the range of the finer level.
 *
 * @param tiles The tiles, receive the nodes
 * @param s The settings
 * @param foci The foci
 * @param count Number of foci
 * @param level The level of the node
 * @param ix The column
 * @param iz The row
 */
static void box_terrain_select_node(
    box_terrain_tiles_t *tiles,
    const box_terrain_settings_t *s,
    const double foci[][3],
    int32_t count,
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    double distance;
    int32_t a, b;
    if (!box_terrain_overlaps(s->extent, box_terrain_size(s, level), ix, iz)) {
        goto done;
    }

    distance = box_terrain_nearest(s, level, ix, iz, foci, count);
    if (level > 0 && distance < box_terrain_range(s, level - 1) &&
        ecs_vec_count(&tiles->nodes) + 4 <= BOX_TERRAIN_MAX_TILES)
    {
        for (b = 0; b < 2; b ++) {
            for (a = 0; a < 2; a ++) {
                box_terrain_select_node(tiles, s, foci, count, level - 1, ix * 2 + a,
                    iz * 2 + b);
            }
        }

        if (tiles->retain & (1u << level)) {
            *ecs_vec_append_t(NULL, &tiles->nodes, box_terrain_node_t) = (box_terrain_node_t){
                .level = level, .ix = ix, .iz = iz, .distance = distance, .retained = true };
        }

        goto done;
    }

    *ecs_vec_append_t(NULL, &tiles->nodes, box_terrain_node_t) = (box_terrain_node_t){
        .level = level, .ix = ix, .iz = iz, .distance = distance };
done:
    return;
}

/** Move the nodes kept resident under finer nodes behind the nodes that draw, keeping the
 * order of each.
 *
 * @param tiles The tiles, with the nodes
 */
static void box_terrain_select_retained(
    box_terrain_tiles_t *tiles)
{
    box_terrain_node_t *nodes = ecs_vec_first(&tiles->nodes);
    int32_t count = ecs_vec_count(&tiles->nodes), i, n = 0, k = 0;
    box_terrain_node_t *sorted = ecs_os_malloc_n(box_terrain_node_t, count ? count : 1);
    for (i = 0; i < count; i ++) {
        n += !nodes[i].retained;
    }

    for (i = 0; i < count; i ++) {
        sorted[nodes[i].retained ? n + k ++ : i - k] = nodes[i];
    }

    if (count) {
        ecs_os_memcpy_n(nodes, sorted, box_terrain_node_t, count);
    }

    ecs_os_free(sorted);
}

/** Select the nodes of the retained levels within their reach of a focus along the ground that
 * the refinement around the foci did not select, kept resident without drawing.
 *
 * @param tiles The tiles, with the nodes of the refinement
 * @param s The settings
 * @param foci The foci
 * @param count Number of foci
 */
static void box_terrain_select_reach(
    box_terrain_tiles_t *tiles,
    const box_terrain_settings_t *s,
    const double foci[][3],
    int32_t count)
{
    const box_terrain_node_t *nodes = ecs_vec_first(&tiles->nodes);
    int32_t n = ecs_vec_count(&tiles->nodes), level, i, ix, iz;
    ecs_map_t have;
    ecs_map_init(&have, NULL);
    for (i = 0; i < n; i ++) {
        ecs_map_ensure(&have, box_terrain_key(nodes[i].level, nodes[i].ix, nodes[i].iz));
    }

    for (level = 0; level < s->levels && level < BOX_TERRAIN_LEVELS; level ++) {
        double reach = tiles->reach[level], size = box_terrain_size(s, level);
        if (!(tiles->retain & (1u << level)) || reach <= 0.0) {
            continue;
        }

        for (i = 0; i < count; i ++) {
            int32_t x0 = (int32_t)floor((foci[i][0] - reach) / size);
            int32_t x1 = (int32_t)floor((foci[i][0] + reach) / size);
            int32_t z0 = (int32_t)floor((foci[i][1] - reach) / size);
            int32_t z1 = (int32_t)floor((foci[i][1] + reach) / size);
            double flat[3] = { foci[i][0], foci[i][1], 0.0 };
            for (iz = z0; iz <= z1; iz ++) {
                for (ix = x0; ix <= x1; ix ++) {
                    uint64_t key = box_terrain_key(level, ix, iz);
                    if (box_terrain_node_distance(s, level, ix, iz, flat) >= reach ||
                        !box_terrain_overlaps(s->extent, size, ix, iz) ||
                        ecs_map_get(&have, key) ||
                        ecs_vec_count(&tiles->nodes) >= BOX_TERRAIN_MAX_TILES)
                    {
                        continue;
                    }

                    ecs_map_ensure(&have, key);
                    *ecs_vec_append_t(NULL, &tiles->nodes, box_terrain_node_t) =
                        (box_terrain_node_t){ .level = level, .ix = ix, .iz = iz,
                            .distance = box_terrain_nearest(s, level, ix, iz, foci, count),
                            .retained = true };
                }
            }
        }
    }

    ecs_map_fini(&have);
}

/** Select the tiles the foci want: the root nodes of the coarsest level within its range of a
 * focus (and inside the extent of a bounded terrain), refined around the foci, nearest first.
 *
 * @param tiles The tiles, receive the nodes and the root nodes
 * @param s The settings
 * @param foci The foci
 * @param count Number of foci
 */
void box_terrain_select(
    box_terrain_tiles_t *tiles,
    const box_terrain_settings_t *s,
    const double foci[][3],
    int32_t count)
{
    int32_t top = s->levels - 1, i, ix, iz;
    double size = box_terrain_size(s, top), range = box_terrain_range(s, top);
    ecs_vec_clear(&tiles->nodes);
    ecs_map_clear(&tiles->roots);
    for (i = 0; i < count; i ++) {
        double lo_x = foci[i][0] - range, hi_x = foci[i][0] + range;
        double lo_z = foci[i][1] - range, hi_z = foci[i][1] + range;
        if (s->extent > 0.0) {
            lo_x = fmax(lo_x, -s->extent);
            lo_z = fmax(lo_z, -s->extent_z);
            hi_x = fmin(hi_x, s->extent);
            hi_z = fmin(hi_z, s->extent_z);
        }

        if (lo_x > hi_x || lo_z > hi_z) {
            continue;
        }

        int32_t x0 = (int32_t)floor(lo_x / size), x1 = (int32_t)floor(hi_x / size);
        int32_t z0 = (int32_t)floor(lo_z / size), z1 = (int32_t)floor(hi_z / size);
        for (iz = z0; iz <= z1; iz ++) {
            for (ix = x0; ix <= x1; ix ++) {
                uint64_t key = box_terrain_key(top, ix, iz);
                if (ecs_map_get(&tiles->roots, key) ||
                    box_terrain_node_distance(s, top, ix, iz, foci[i]) >= range)
                {
                    continue;
                }

                ecs_map_insert(&tiles->roots, key, 1);
                box_terrain_select_node(tiles, s, foci, count, top, ix, iz);
            }
        }
    }

    box_terrain_select_reach(tiles, s, foci, count);
    if (ecs_vec_count(&tiles->nodes) > 1) {
        qsort(ecs_vec_first(&tiles->nodes), (size_t)ecs_vec_count(&tiles->nodes),
            sizeof(box_terrain_node_t), box_terrain_node_compare);
    }

    box_terrain_select_retained(tiles);
    tiles->selects ++;
}
