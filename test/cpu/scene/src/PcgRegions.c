/**
 * @file PcgRegions.c
 * @brief pcg regions and stages: lots along a road that do not overlap and face it, Split,
 * Inset, Band and Along on them.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "terrain.h"
#include "modifier.h"

void PcgRegions_lots_no_overlap_face_road(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t house = ecs_lookup(world, "RgHouse");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgStreet"), .seed = 3 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_int(s->modifiers, 0);
    double px[64], pz[64];
    int32_t n = 0, sides[2] = {0}, i, k;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (!box_pcg_instance_id(world, e)) {
                continue;
            }

            test_assert(ecs_has_pair(world, e, EcsIsA, house));
            const Position *p = ecs_get(world, e, Position);
            const Rotation *r = ecs_get(world, e, Rotation);
            test_assert(n < 64);
            test_assert(fabs(p->x) < 30 && fabs(p->z) < 30);
            test_assert(fabs(p->z) > 4);
            double fx = sin(r->y), fz = cos(r->y);
            test_assert(fabs(fx) < 1e-3);
            test_assert(fz * (p->z > 0 ? -1.0 : 1.0) > 0.999);
            sides[p->z > 0] ++;
            px[n] = p->x;
            pz[n ++] = p->z;
        }
    }

    test_int(n, s->instances);
    test_assert(sides[0] >= 3);
    test_assert(sides[1] >= 3);
    for (i = 0; i < n; i ++) {
        for (k = i + 1; k < n; k ++) {
            if ((pz[i] > 0) == (pz[k] > 0)) {
                test_assert(fabs(px[i] - px[k]) >= 13 - 1e-3);
            }
        }
    }

    ecs_fini(world);
}

void PcgRegions_lots_chunk_independent(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t small = ecs_new(world), large = ecs_new(world);
    ecs_set(world, small, Position, {0, 0, 0});
    ecs_set(world, small, Rectangle, {{60, 60}});
    ecs_set(world, small, PcgArea, {
        .rule = ecs_lookup(world, "RgFencedLot"), .seed = 3, .chunk = 7 });
    ecs_set(world, large, Position, {0, 0, 0});
    ecs_set(world, large, Rectangle, {{60, 60}});
    ecs_set(world, large, PcgArea, {
        .rule = ecs_lookup(world, "RgFencedLot"), .seed = 3, .chunk = 64 });
    ecs_entity_t street = ecs_new(world), wide = ecs_new(world);
    ecs_set(world, street, Position, {0, 0, 0});
    ecs_set(world, street, Rectangle, {{60, 60}});
    ecs_set(world, street, PcgArea, { .rule = ecs_lookup(world, "RgStreet"), .seed = 5,
        .chunk = 9 });
    ecs_set(world, wide, Position, {0, 0, 0});
    ecs_set(world, wide, Rectangle, {{60, 60}});
    ecs_set(world, wide, PcgArea, { .rule = ecs_lookup(world, "RgStreet"), .seed = 5,
        .chunk = 100 });
    ecs_progress(world, 0);

    ecs_entity_t pairs[2][2] = { { small, large }, { street, wide } };
    int32_t p, i;
    for (p = 0; p < 2; p ++) {
        const PcgStatus *a = ecs_get(world, pairs[p][0], PcgStatus);
        const PcgStatus *b = ecs_get(world, pairs[p][1], PcgStatus);
        test_int(a->pending, 0);
        test_int(b->pending, 0);
        test_assert(a->instances > 3);
        test_int(a->instances, b->instances);
        ecs_iter_t it = ecs_children(world, pairs[p][0]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (!id) {
                    continue;
                }

                ecs_entity_t other = box_pcg_instance(world, pairs[p][1], id);
                test_assert(other != 0);
                const Position *pa = ecs_get(world, it.entities[i], Position);
                const Position *pb = ecs_get(world, other, Position);
                test_assert(fabs(pa->x - pb->x) < 1e-6 && fabs(pa->z - pb->z) < 1e-6);
            }
        }
    }

    ecs_fini(world);
}


void PcgRegions_mixed_stages_fail(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexConstant, {.value = {0, 0, 0, 0}});
    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Terrain, {.height = height, .tile_size = 16, .resolution = 17,
        .levels = 2, .budget = 1000});
    ecs_entity_t area = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{20, 20}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgMixed"), .seed = 1,
        .ground = terrain });
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, true);
    test_int(s->modifiers, 0);
    test_int(s->instances, 0);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            test_assert(!ecs_has(world, it.entities[i], TerrainModifier));
        }
    }

    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    test_assert(!mods || ecs_vec_count(&mods->list) == 0);
    ecs_fini(world);
}

void PcgRegions_along_fence_and_fit(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t post = ecs_lookup(world, "RgPost"), corner = ecs_lookup(world, "RgCorner");
    ecs_entity_t shed = ecs_lookup(world, "RgShed");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{20, 16}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgFencedLot"), .seed = 1,
        .chunk = 6 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    int32_t posts = 0, corners = 0, sheds = 0, edges[3] = {0}, i;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (!box_pcg_instance_id(world, e)) {
                continue;
            }

            const Position *p = ecs_get(world, e, Position);
            const Rotation *r = ecs_get(world, e, Rotation);
            const Scale *sc = ecs_get(world, e, Scale);
            double fx = sin(r->y), fz = cos(r->y);
            if (ecs_has_pair(world, e, EcsIsA, post)) {
                if (fabs(p->x - 9.5) < 1e-3) {
                    test_assert(fx < -0.999);
                    edges[0] ++;
                } else if (fabs(p->z - 7.5) < 1e-3) {
                    test_assert(fz < -0.999);
                    edges[1] ++;
                } else if (fabs(p->x + 9.5) < 1e-3) {
                    test_assert(fx > 0.999);
                    edges[2] ++;
                } else {
                    test_assert(false);
                }

                posts ++;
            } else if (ecs_has_pair(world, e, EcsIsA, corner)) {
                test_assert(fabs(fabs(p->x) - 9.5) < 1e-3);
                test_assert(fabs(p->z - 7.5) < 1e-3);
                test_assert(fz < 0 && fx * p->x < 0);
                corners ++;
            } else if (ecs_has_pair(world, e, EcsIsA, shed)) {
                test_assert(fabs(p->x) < 1e-6 && fabs(p->z) < 1e-6);
                test_assert(fz < -0.999);
                test_flt(sc->x, 12.0);
                test_flt(sc->z, 8.0);
                sheds ++;
            }
        }
    }

    test_int(edges[0], 8);
    test_int(edges[1], 10);
    test_int(edges[2], 8);
    test_int(posts, 26);
    test_int(corners, 2);
    test_int(sheds, 1);
    test_int(s->instances, 29);
    ecs_fini(world);
}

void PcgRegions_road_edit_moves_lots(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_regions.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t road = ecs_lookup(world, "rg_road");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RgStreet"), .seed = 3 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    int32_t before = s->instances, i;
    test_assert(before >= 6);
    ecs_set(world, road, Position, {0, 0, 5});
    ecs_progress(world, 0);
    s = ecs_get(world, area, PcgStatus);
    test_int(s->pending, 0);
    int32_t n = 0;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (!box_pcg_instance_id(world, e)) {
                continue;
            }

            const Position *p = ecs_get(world, e, Position);
            const Rotation *r = ecs_get(world, e, Rotation);
            test_assert(fabs(p->z - 5) > 4);
            test_assert(cos(r->y) * (p->z > 5 ? -1.0 : 1.0) > 0.999);
            n ++;
        }
    }

    test_int(n, s->instances);
    test_assert(n > 0);
    ecs_fini(world);
}
