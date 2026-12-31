/**
 * @file portal/block.c
 * @brief Packs what a portal traversal saw into the block the cull pass tests instances against,
 * and the same test on the CPU.
 *
 * A block is a run of vec4, indexed from its first: a header (the sectors of the index, the entries
 * it holds, those of the outdoors), one vec4 per other sector at its index (its entries, none for a
 * sector of another scene), then BOX_PORTAL_BLOCK_PLANES planes per entry, its portal's last.
 *
 * A shape is tested against the sector or the two sectors of its owner code
 * (box_sector_owner_code).
 */

#include "portal.h"
#include <math.h>

/** Entries of the outdoors in a block at most; seen through more, the outdoors is seen whole */
#define BOX_PORTAL_BLOCK_OUTDOOR_ENTRIES (16)

/** Number of entries that stands for a sector seen with the frustum of the camera */
#define BOX_PORTAL_BLOCK_WHOLE (-1.0f)

/** The entries of one sector, or of the outdoors, of a traversal */
typedef struct box_portal_seen_t {
    int32_t count;          /**< Entries, at most the number kept */
    bool whole;             /**< It is seen with the frustum of the camera */
    int32_t entries[BOX_PORTAL_BLOCK_OUTDOOR_ENTRIES]; /**< Indices of the entries */
} box_portal_seen_t;

/** Collect the entries of a traversal that see one sector.
 *
 * @param vis The traversal
 * @param sector Index of the sector, 0 for the outdoors
 * @param max Entries to keep at most; a sector with more is seen whole
 * @param out Receives the entries
 */
static void box_portal_block_collect(
    const box_portal_vis_t *vis,
    int32_t sector,
    int32_t max,
    box_portal_seen_t *out)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    int32_t i, count = ecs_vec_count(&vis->entries);

    out->count = 0;
    out->whole = false;

    for (i = 0; i < count && !out->whole; i ++) {
        const box_portal_entry_t *e = &entries[i];

        if (e->sector != sector || e->sky_only) {
            continue;
        }

        if (e->whole || out->count == max) {
            out->whole = true;
        } else {
            out->entries[out->count ++] = i;
        }
    }
}

/** Append the planes of the entries of one sector and write where they are.
 *
 * @param vis The traversal
 * @param seen The entries of the sector
 * @param origin Origin the planes are made relative to, NULL for world space
 * @param out The block, appended to
 * @param first Index of the first vec4 of the block in out
 * @param slot Receives the first vec4 of the entries in x and their number in y
 */
static void box_portal_block_entries(
    const box_portal_vis_t *vis,
    const box_portal_seen_t *seen,
    const double *origin,
    ecs_vec_t *out,
    int32_t first,
    float *slot)
{
    int32_t i, k;

    slot[0] = (float)(ecs_vec_count(out) - first);
    slot[1] = seen->whole ? BOX_PORTAL_BLOCK_WHOLE : (float)seen->count;

    for (i = 0; i < seen->count && !seen->whole; i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(
            &vis->entries, box_portal_entry_t, seen->entries[i]);
        vec4 *planes = ecs_vec_grow_t(NULL, out, vec4, BOX_PORTAL_BLOCK_PLANES);

        for (k = 0; k < BOX_PORTAL_BLOCK_PLANES; k ++) {
            bool last = k == BOX_PORTAL_BLOCK_PLANES - 1;

            if (last || k < e->hull_count) {
                const float *n = e->planes[last ? e->hull_count : k];
                double w = (double)n[3];
                if (origin) {
                    w += (double)n[0] * origin[0] + (double)n[1] * origin[1] +
                        (double)n[2] * origin[2];
                }

                glm_vec4(ECS_CONST_CAST(float*, n), (float)w, planes[k]);
            } else {
                glm_vec4_copy((vec4){0, 0, 0, 1}, planes[k]);
            }
        }
    }
}

bool box_portal_block_pack(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const double *origin,
    ecs_vec_t *out,
    int32_t max)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);
    int32_t sector_count = ecs_vec_count(&index->sector->sectors);
    int32_t first = ecs_vec_count(out), local_sectors = 0, i;
    vec4 header = {0, 0, 0, 0};
    box_portal_seen_t seen;
    bool result = !vis->truncated;

    for (i = 1; i < sector_count; i ++) {
        if (sectors[i].scene == vis->scene) {
            local_sectors ++;
        }
    }

    result = result && local_sectors > 0 && sector_count <= max;
    if (!result) {
        goto done;
    }

    ecs_os_memset_n(ecs_vec_grow_t(NULL, out, vec4, sector_count), 0, vec4, sector_count);

    for (i = 1; i < sector_count; i ++) {
        vec4 slot = {0, 0, 0, 0};
        if (sectors[i].scene != vis->scene) {
            continue;
        }

        box_portal_block_collect(vis, i, BOX_PORTAL_BLOCK_SECTOR_ENTRIES, &seen);
        box_portal_block_entries(vis, &seen, origin, out, first, slot);
        glm_vec4_copy(slot, *ecs_vec_get_t(out, vec4, first + i));
    }

    header[0] = (float)sector_count;
    box_portal_block_collect(vis, 0, BOX_PORTAL_BLOCK_OUTDOOR_ENTRIES, &seen);
    box_portal_block_entries(vis, &seen, origin, out, first, &header[2]);
    header[1] = (float)((ecs_vec_count(out) - first - sector_count) / BOX_PORTAL_BLOCK_PLANES);
    glm_vec4_copy(header, *ecs_vec_get_t(out, vec4, first));

    result = ecs_vec_count(out) - first <= max;
    if (!result) {
        ecs_vec_set_count_t(NULL, out, vec4, first);
    }
done:
    return result;
}

/** Check whether one of a run of entries of a block sees a box.
 *
 * @param block The block
 * @param slot The first vec4 of the entries in x and their number in y
 * @param center Center of the box
 * @param extent Half the size of the box
 * @return Whether the run is seen whole or the box is inside every plane of one of its entries
 */
static bool box_portal_block_entries_see(
    const vec4 *block,
    const float *slot,
    const float *center,
    const float *extent)
{
    int32_t first = (int32_t)slot[0], count = (int32_t)slot[1], i, k;
    bool result = slot[1] < 0;

    for (i = 0; i < count && !result; i ++) {
        const vec4 *planes = &block[first + i * BOX_PORTAL_BLOCK_PLANES];
        result = true;

        for (k = 0; k < BOX_PORTAL_BLOCK_PLANES && result; k ++) {
            const float *p = planes[k];
            float reach = fabsf(p[0]) * extent[0] + fabsf(p[1]) * extent[1] +
                fabsf(p[2]) * extent[2];

            result = p[0] * center[0] + p[1] * center[1] + p[2] * center[2] + p[3] + reach >= 0;
        }
    }

    return result;
}

/** Check whether the entries of one sector of a block see a box.
 *
 * @param block The block
 * @param sector Index of the sector, 0 for the outdoors
 * @param center Center of the box
 * @param extent Half the size of the box
 * @return Whether an entry of the sector sees the box, false for a sector the block does not hold
 */
static bool box_portal_block_sector_sees(
    const vec4 *block,
    int32_t sector,
    const float *center,
    const float *extent)
{
    bool result = false;

    if (sector == 0) {
        result = box_portal_block_entries_see(block, &block[0][2], center, extent);
    } else if (sector > 0 && sector < (int32_t)block[0][0]) {
        result = box_portal_block_entries_see(block, block[sector], center, extent);
    }

    return result;
}

bool box_portal_block_sees(
    const vec4 *block,
    uint32_t owner,
    const float *min,
    const float *max)
{
    int32_t first = (int32_t)(owner % BOX_SECTOR_OWNER_SECOND) - 1;
    int32_t second = (int32_t)(owner / BOX_SECTOR_OWNER_SECOND) - 1;
    vec3 center, extent;
    bool result = owner == 0;
    int32_t k;

    for (k = 0; k < 3; k ++) {
        center[k] = min[k] * 0.5f + max[k] * 0.5f;
        extent[k] = max[k] * 0.5f - min[k] * 0.5f;
    }

    if (!result && first >= 0) {
        result = box_portal_block_sector_sees(block, first, center, extent);
    }

    if (!result && second >= 0) {
        result = box_portal_block_sector_sees(block, second, center, extent);
    }

    return result;
}
