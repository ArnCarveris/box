/**
 * @file portal/place.c
 * @brief The place of a sector: the sectors that stand in the world together with it, which a
 * mirror, a reflection probe or a light bake of the sector shows and what is in it reaches.
 *
 * Those images are taken by position, without a traversal, so of the sectors that share a position
 * they may only show one: the sector itself, or the one nearest to it through portals.
 */

#include "portal.h"

/** Part of the volume of a sector another one takes up at least when they stand at one position */
#define BOX_PORTAL_PLACE_SHARED (0.5f)

/** Get the volume of the boxes of a sector, or what they share with the boxes of another.
 *
 * @param index The sector index
 * @param a A sector
 * @param b The other sector, a itself for its volume
 * @return The volume, taken at the rest of their mover
 */
static float box_portal_place_volume(
    const box_sector_index_t *index,
    const box_sector_t *a,
    const box_sector_t *b)
{
    const box_sector_box_t *boxes = ecs_vec_first_t(&index->rest_boxes, box_sector_box_t);
    float result = 0;
    int32_t i, j, k;

    for (i = a->box_first; i < a->box_first + a->box_count; i ++) {
        for (j = b->box_first; j < b->box_first + b->box_count; j ++) {
            float volume = a == b && i != j ? 0.0f : 1.0f;

            for (k = 0; k < 3; k ++) {
                volume *= glm_max(0.0f, glm_min(boxes[i].max[k], boxes[j].max[k]) -
                    glm_max(boxes[i].min[k], boxes[j].min[k]));
            }

            result += volume;
        }
    }

    return result;
}

/** Take a sector into a place unless it stands at the position of one that is in it.
 *
 * @param index The index
 * @param sector Index of the sector
 * @param out Per sector whether it is in the place, receives the sector
 * @return Whether the sector was added
 */
static bool box_portal_place_add(
    const box_portal_index_t *index,
    int32_t sector,
    bool *out)
{
    const box_portal_shared_t *shared = ecs_vec_first_t(&index->shared, box_portal_shared_t);
    int32_t i, count = ecs_vec_count(&index->shared);
    bool result = !out[sector];

    for (i = 0; i < count && result; i ++) {
        result = !((shared[i].a == sector && out[shared[i].b]) ||
            (shared[i].b == sector && out[shared[i].a]));
    }

    out[sector] |= result;

    return result;
}

uint32_t box_portal_place(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    bool *out)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    int32_t i, k, count = ecs_vec_count(&index->sector->sectors);
    bool apart = sectors[sector].apart;
    uint32_t result = 2166136261u;
    bool all = true;
    ecs_vec_t queue;

    ecs_os_memset_n(out, 0, bool, count);
    ecs_vec_init_t(NULL, &queue, int32_t, 0);
    out[sector] = true;
    *ecs_vec_append_t(NULL, &queue, int32_t) = sector;

    for (i = 0; i < ecs_vec_count(&queue); i ++) {
        int32_t at = *ecs_vec_get_t(&queue, int32_t, i);
        box_portal_links_t near = box_portal_sector_links(index, at);

        for (k = 0; k < near.count && (at || !apart); k ++) {
            const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t,
                links[near.first + k]);
            int32_t next = p->front == at ? p->back : p->front;

            if (p->scene == scene && (apart || !sectors[next].apart) &&
                box_portal_place_add(index, next, out))
            {
                *ecs_vec_append_t(NULL, &queue, int32_t) = next;
            }
        }
    }

    for (i = 0; i < count; i ++) {
        if (i && sectors[i].scene != scene) {
            out[i] = true;
        } else if (!apart && !sectors[i].apart) {
            box_portal_place_add(index, i, out);
        }

        if (!out[i]) {
            result = (result ^ (uint32_t)i) * 16777619u;
            all = false;
        }
    }

    ecs_vec_fini_t(NULL, &queue, int32_t);

    return all ? 0 : result | 1u;
}

bool box_portal_place_admits(
    const ecs_world_t *world,
    ecs_entity_t scene,
    int32_t sector,
    ecs_entity_t e)
{
    const box_portal_index_t *index = sector >= 0
        ? box_portal_index(ECS_CONST_CAST(ecs_world_t*, world))
        : NULL;
    int32_t count = index ? ecs_vec_count(&index->sector->sectors) : 0;
    uint32_t owner = index && sector < count
        ? box_sector_owner_code(index->sector, box_sector_owner(world, e))
        : 0;
    bool result = true;

    if (owner) {
        bool *held = ecs_os_calloc_n(bool, count);

        box_portal_place(index, scene, sector, held);
        result = box_portal_owner_seen(owner, held, count);
        ecs_os_free(held);
    }

    return result;
}

/** Check whether a sector lies in another one that a plain portal leads to from it, such as a
 * closet in the outline of a hall: they are beside each other, though they share a position.
 *
 * @param index The index, its links built
 * @param a A sector
 * @param b The other sector
 * @param shared Volume they share
 * @return Whether one is much larger than what they share and a portal joins them
 */
static bool box_portal_place_nested(
    const box_portal_index_t *index,
    int32_t a,
    int32_t b,
    float shared)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->rest_sectors, box_sector_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    box_portal_links_t near = box_portal_sector_links(index, a);
    bool result = false;
    int32_t i;

    for (i = 0; i < near.count && !result; i ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t,
            links[near.first + i]);

        result = p->front == b || p->back == b;
    }

    return result && shared < BOX_PORTAL_PLACE_SHARED * glm_max(
        box_portal_place_volume(index->sector, &sectors[a], &sectors[a]),
        box_portal_place_volume(index->sector, &sectors[b], &sectors[b]));
}

void box_portal_places_index(
    box_portal_index_t *index)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->rest_sectors, box_sector_t);
    int32_t a, b, count = ecs_vec_count(&index->sector->rest_sectors);
    ecs_vec_t flags;

    ecs_vec_clear(&index->shared);

    for (a = 1; a < count; a ++) {
        for (b = a + 1; b < count; b ++) {
            const box_sector_t *x = &sectors[a], *y = &sectors[b];
            float shared;

            if (!x->entity || !y->entity || x->scene != y->scene || x->mover != y->mover) {
                continue;
            }

            shared = box_portal_place_volume(index->sector, x, y);
            if (shared > 0 && shared >= BOX_PORTAL_PLACE_SHARED * glm_min(
                box_portal_place_volume(index->sector, x, x),
                box_portal_place_volume(index->sector, y, y)) &&
                !box_portal_place_nested(index, a, b, shared))
            {
                *ecs_vec_append_t(NULL, &index->shared, box_portal_shared_t) =
                    (box_portal_shared_t){ .a = a, .b = b };
            }
        }
    }

    ecs_vec_init_t(NULL, &flags, bool, count);
    ecs_vec_set_count_t(NULL, &flags, bool, count);
    ecs_vec_set_count_t(NULL, &index->placed, bool, count);
    ecs_os_memset_n(ecs_vec_first(&index->placed), true, bool, count);

    for (a = 1; a < count; a ++) {
        for (b = 1; b < a && sectors[b].scene != sectors[a].scene; b ++) { }

        if (b == a) {
            box_portal_place(index, sectors[a].scene, 0, ecs_vec_first_t(&flags, bool));
            for (b = a; b < count; b ++) {
                if (sectors[b].scene == sectors[a].scene) {
                    *ecs_vec_get_t(&index->placed, bool, b) = *ecs_vec_get_t(&flags, bool, b);
                }
            }
        }
    }

    ecs_vec_fini_t(NULL, &flags, bool);
}
