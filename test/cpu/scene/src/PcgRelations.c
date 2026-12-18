/**
 * @file PcgRelations.c
 * @brief pcg relations: min and max distances to kinds placed by hand, by the same rule and by
 * other areas, strata that give the same result in any load order, groups that thin cycles of
 * min relations, cycle errors and invalidation when an object of a kind moves.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "texture.h"
#include "terrain.h"

/** Order two ids.
 *
 * @param a The first id
 * @param b The second id
 * @return Their order
 */
static int rel_id_cmp(
    const void *a,
    const void *b)
{
    uint64_t ia = *(const uint64_t*)a, ib = *(const uint64_t*)b;

    return (ia > ib) - (ia < ib);
}

void PcgRelations_min_distance(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t house = ecs_lookup(world, "RelHousePrefab");
    ecs_entity_t tree = ecs_lookup(world, "RelTreePrefab");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{120, 120}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RelHamlet"), .seed = 1, .chunk = 32 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_int(s->strata, 1);
    Position houses[512], trees[2048];
    int32_t nh = 0, nt = 0, i, k;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (ecs_has_pair(world, it.entities[i], EcsIsA, house)) {
                test_assert(nh < 512);
                test_assert(ecs_has_id(world, it.entities[i], ecs_lookup(world, "RelHouse")));
                houses[nh ++] = *p;
            } else if (ecs_has_pair(world, it.entities[i], EcsIsA, tree)) {
                test_assert(nt < 2048);
                trees[nt ++] = *p;
            }
        }
    }

    test_assert(nh > 20);
    test_assert(nt > 50);
    int32_t near = 0;
    for (i = 0; i < nt; i ++) {
        for (k = 0; k < nh; k ++) {
            double dx = trees[i].x - houses[k].x, dz = trees[i].z - houses[k].z;
            double d = sqrt(dx * dx + dz * dz);
            test_assert(d >= 7.0 - 1e-3);
            near += d < 9.0;
        }
    }

    test_assert(near > 0);

    ecs_entity_t trees_prod = ecs_lookup(world, "RelHamlet.trees");
    ecs_remove(world, trees_prod, PcgWhen);
    ecs_progress(world, 0);
    test_assert(ecs_get(world, area, PcgStatus)->instances > nh + nt);
    test_int(ecs_get(world, area, PcgStatus)->strata, 0);
    ecs_fini(world);
}

void PcgRelations_max_distance(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t stall = ecs_lookup(world, "RelStallPrefab");
    ecs_entity_t bench = ecs_lookup(world, "RelBenchPrefab");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{120, 120}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RelMarket"), .seed = 2, .chunk = 25 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    Position stalls[512], benches[4096];
    int32_t ns = 0, nb = 0, i, k;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (ecs_has_pair(world, it.entities[i], EcsIsA, stall)) {
                test_assert(ns < 512);
                stalls[ns ++] = *p;
            } else if (ecs_has_pair(world, it.entities[i], EcsIsA, bench)) {
                test_assert(nb < 4096);
                benches[nb ++] = *p;
            }
        }
    }

    test_assert(ns > 20);
    test_assert(nb > 100);
    for (i = 0; i < nb; i ++) {
        double nearest = 1e30;
        for (k = 0; k < ns; k ++) {
            double dx = benches[i].x - stalls[k].x, dz = benches[i].z - stalls[k].z;
            double d = sqrt(dx * dx + dz * dz);
            nearest = d < nearest ? d : nearest;
        }

        test_assert(nearest >= 1.0 - 1e-3);
        test_assert(nearest <= 4.0 + 1e-3);
    }

    test_assert(nb < ecs_get(world, area, PcgStatus)->candidates);
    ecs_fini(world);
}

void PcgRelations_hand_placed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t house_kind = ecs_lookup(world, "RelHouse");
    ecs_entity_t stall_kind = ecs_lookup(world, "RelStall");
    ecs_entity_t tree = ecs_lookup(world, "RelTreePrefab");
    ecs_entity_t bench = ecs_lookup(world, "RelBenchPrefab");
    ecs_entity_t tagged = ecs_new(world);
    ecs_add_id(world, tagged, house_kind);
    ecs_set(world, tagged, Position, {5, 0, 5});
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, ecs_lookup(world, "RelHousePrefab"));
    ecs_set(world, inst, Position, {-15, 0, 12});
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {40, 0, 40});
    ecs_entity_t stall = ecs_new_w_parent(world, parent, NULL);
    ecs_add_id(world, stall, stall_kind);
    ecs_set(world, stall, Position, {-60, 0, -60});

    ecs_entity_t woods = ecs_new(world);
    ecs_set(world, woods, Position, {0, 0, 0});
    ecs_set(world, woods, Rectangle, {{60, 60}});
    ecs_set(world, woods, PcgArea, { .rule = ecs_lookup(world, "RelWoods"), .seed = 3 });
    ecs_entity_t square = ecs_new(world);
    ecs_set(world, square, Position, {0, 0, 0});
    ecs_set(world, square, Rectangle, {{60, 60}});
    ecs_set(world, square, PcgArea, { .rule = ecs_lookup(world, "RelBenches"), .seed = 3 });
    ecs_progress(world, 0);

    double hx[2] = {5, -15}, hz[2] = {5, 12};
    int32_t trees = 0, benches = 0, near = 0, i, k;
    ecs_iter_t it = ecs_children(world, woods);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (!ecs_has_pair(world, it.entities[i], EcsIsA, tree)) {
                continue;
            }

            for (k = 0; k < 2; k ++) {
                double d = sqrt((p->x - hx[k]) * (p->x - hx[k]) +
                    (p->z - hz[k]) * (p->z - hz[k]));
                test_assert(d >= 7.0 - 1e-3);
                near += d < 10.0;
            }

            trees ++;
        }
    }

    test_assert(trees > 50);
    test_assert(near > 0);
    it = ecs_children(world, square);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (ecs_has_pair(world, it.entities[i], EcsIsA, bench)) {
                double d = sqrt((p->x + 20) * (p->x + 20) + (p->z + 20) * (p->z + 20));
                test_assert(d <= 4.0 + 1e-3);
                benches ++;
            }
        }
    }

    test_assert(benches > 2);
    test_int(ecs_get(world, square, PcgStatus)->strata, 0);

    ecs_delete(world, stall);
    ecs_progress(world, 0);
    test_int(ecs_get(world, square, PcgStatus)->instances, 0);
    ecs_delete(world, tagged);
    ecs_delete(world, inst);
    ecs_progress(world, 0);
    test_assert(ecs_get(world, woods, PcgStatus)->instances > trees);
    ecs_fini(world);
}

void PcgRelations_cross_area(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t house = ecs_lookup(world, "RelHousePrefab");
    ecs_entity_t village = ecs_new(world);
    ecs_set(world, village, Position, {0, 0, 0});
    ecs_set(world, village, Rectangle, {{100, 100}});
    ecs_set(world, village, PcgArea, {
        .rule = ecs_lookup(world, "RelVillage"), .seed = 4, .chunk = 20 });
    ecs_entity_t woods = ecs_new(world);
    ecs_set(world, woods, Position, {30, 0, 0});
    ecs_set(world, woods, Rectangle, {{100, 100}});
    ecs_set(world, woods, PcgArea, {
        .rule = ecs_lookup(world, "RelWoods"), .seed = 4, .chunk = 32 });
    ecs_progress(world, 0);

    test_int(ecs_get(world, village, PcgStatus)->strata, 0);
    test_int(ecs_get(world, woods, PcgStatus)->strata, 1);
    test_int(ecs_get(world, woods, PcgStatus)->pending, 0);
    Position houses[512];
    int32_t nh = 0, trees = 0, near = 0, i, k;
    ecs_iter_t it = ecs_children(world, village);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (ecs_has_pair(world, it.entities[i], EcsIsA, house)) {
                test_assert(nh < 512);
                houses[nh ++] = *ecs_get(world, it.entities[i], Position);
            }
        }
    }

    test_assert(nh > 10);
    it = ecs_children(world, woods);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (!box_pcg_instance_id(world, it.entities[i])) {
                continue;
            }

            for (k = 0; k < nh; k ++) {
                double dx = p->x + 30 - houses[k].x, dz = p->z - houses[k].z;
                double d = sqrt(dx * dx + dz * dz);
                test_assert(d >= 7.0 - 1e-3);
                near += d < 9.0;
            }

            trees ++;
        }
    }

    test_assert(trees > 50);
    test_assert(near > 0);
    ecs_fini(world);
}

void PcgRelations_same_in_any_load_order(void) {
    uint64_t *ids[3];
    int32_t counts[3] = {0}, w, i;
    for (w = 0; w < 3; w ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
        ecs_entity_t village = 0, woods = 0;
        if (w == 0) {
            woods = ecs_new(world);
            ecs_set(world, woods, Position, {0, 0, 0});
            ecs_set(world, woods, Rectangle, {{100, 100}});
            ecs_set(world, woods, PcgArea, {
                .rule = ecs_lookup(world, "RelWoods"), .seed = 5, .chunk = 16 });
            ecs_progress(world, 0);
        }

        village = ecs_new(world);
        ecs_set(world, village, Position, {0, 0, 0});
        ecs_set(world, village, Rectangle, {{100, 100}});
        ecs_set(world, village, PcgArea, {
            .rule = ecs_lookup(world, "RelVillage"), .seed = 5,
            .chunk = w == 0 ? 50 : w == 1 ? 13 : 100 });
        if (w == 2) {
            ecs_set(world, village, PcgArea, {
                .rule = ecs_lookup(world, "RelVillage"), .seed = 5, .chunk = 100,
                .budget_ms = 0.0001f });
        }

        ecs_progress(world, 0);
        if (w != 0) {
            woods = ecs_new(world);
            ecs_set(world, woods, Position, {0, 0, 0});
            ecs_set(world, woods, Rectangle, {{100, 100}});
            ecs_set(world, woods, PcgArea, {
                .rule = ecs_lookup(world, "RelWoods"), .seed = 5,
                .chunk = w == 1 ? 64 : 10, .budget_ms = w == 2 ? 0.0001f : 0 });
        }

        for (i = 0; i < 200; i ++) {
            ecs_progress(world, 0);
            if (!ecs_get(world, woods, PcgStatus)->pending &&
                !ecs_get(world, village, PcgStatus)->pending)
            {
                break;
            }
        }

        const PcgStatus *s = ecs_get(world, woods, PcgStatus);
        test_int(s->pending, 0);
        test_assert(s->instances > 50);
        ids[w] = ecs_os_malloc_n(uint64_t, s->instances);
        ecs_iter_t it = ecs_children(world, woods);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (id) {
                    test_assert(counts[w] < s->instances);
                    ids[w][counts[w] ++] = id;
                }
            }
        }

        test_int(counts[w], s->instances);
        qsort(ids[w], (size_t)counts[w], sizeof(uint64_t), rel_id_cmp);
        ecs_fini(world);
    }

    for (w = 1; w < 3; w ++) {
        test_int(counts[w], counts[0]);
        for (i = 0; i < counts[0]; i ++) {
            test_assert(ids[w][i] == ids[0][i]);
        }
    }

    for (w = 0; w < 3; w ++) {
        ecs_os_free(ids[w]);
    }
}

void PcgRelations_self_relation_thins(void) {
    uint64_t *ids[2];
    int32_t counts[2] = {0}, w, i, k;
    for (w = 0; w < 2; w ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
        ecs_entity_t area = ecs_new(world);
        ecs_set(world, area, Position, {0, 0, 0});
        ecs_set(world, area, Rectangle, {{60, 60}});
        ecs_set(world, area, PcgArea, {
            .rule = ecs_lookup(world, "RelGrove"), .seed = 6, .chunk = w ? 7 : 100 });
        ecs_progress(world, 0);

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->instances > 100);
        Position *pos = ecs_os_malloc_n(Position, s->instances);
        ids[w] = ecs_os_malloc_n(uint64_t, s->instances);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (id) {
                    pos[counts[w]] = *ecs_get(world, it.entities[i], Position);
                    ids[w][counts[w] ++] = id;
                }
            }
        }

        test_int(counts[w], s->instances);
        for (i = 0; i < counts[w]; i ++) {
            for (k = i + 1; k < counts[w]; k ++) {
                double dx = pos[i].x - pos[k].x, dz = pos[i].z - pos[k].z;
                test_assert(dx * dx + dz * dz >= 9.0 - 1e-3);
            }
        }

        test_assert(counts[w] * 9 * 2 > 60 * 60 / 4);
        qsort(ids[w], (size_t)counts[w], sizeof(uint64_t), rel_id_cmp);
        ecs_os_free(pos);
        ecs_fini(world);
    }

    test_int(counts[0], counts[1]);
    for (i = 0; i < counts[0]; i ++) {
        test_assert(ids[0][i] == ids[1][i]);
    }

    ecs_os_free(ids[0]);
    ecs_os_free(ids[1]);
}

void PcgRelations_two_groups_thin_apart(void) {
    uint64_t *ids[2];
    int32_t counts[2] = {0}, w, i, k;
    for (w = 0; w < 2; w ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
        ecs_entity_t oak = ecs_lookup(world, "RelOak");
        ecs_entity_t pine = ecs_lookup(world, "RelPine");
        ecs_entity_t area = ecs_new(world);
        ecs_set(world, area, Position, {0, 0, 0});
        ecs_set(world, area, Rectangle, {{60, 60}});
        ecs_set(world, area, PcgArea, {
            .rule = ecs_lookup(world, "RelStands"), .seed = 3, .chunk = w ? 7 : 100 });
        ecs_progress(world, 0);

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->instances > 100);
        Position *pos = ecs_os_malloc_n(Position, s->instances);
        bool *oaks = ecs_os_malloc_n(bool, s->instances);
        ids[w] = ecs_os_malloc_n(uint64_t, s->instances);
        int32_t oak_count = 0, pine_count = 0;
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (id) {
                    pos[counts[w]] = *ecs_get(world, it.entities[i], Position);
                    oaks[counts[w]] = ecs_has_id(world, it.entities[i], oak);
                    oak_count += oaks[counts[w]];
                    pine_count += ecs_has_id(world, it.entities[i], pine);
                    ids[w][counts[w] ++] = id;
                }
            }
        }

        test_int(counts[w], s->instances);
        test_int(oak_count + pine_count, counts[w]);
        test_assert(oak_count > 50);
        test_assert(pine_count > 50);
        for (i = 0; i < counts[w]; i ++) {
            for (k = i + 1; k < counts[w]; k ++) {
                double dx = pos[i].x - pos[k].x, dz = pos[i].z - pos[k].z;
                if (oaks[i] == oaks[k]) {
                    test_assert(dx * dx + dz * dz >= 9.0 - 1e-3);
                }
            }
        }

        qsort(ids[w], (size_t)counts[w], sizeof(uint64_t), rel_id_cmp);
        ecs_os_free(oaks);
        ecs_os_free(pos);
        ecs_fini(world);
    }

    test_int(counts[0], counts[1]);
    for (i = 0; i < counts[0]; i ++) {
        test_assert(ids[0][i] == ids[1][i]);
    }

    ecs_os_free(ids[0]);
    ecs_os_free(ids[1]);
}

void PcgRelations_cluster_self_relation(void) {
    uint64_t *ids[2];
    int32_t counts[2] = {0}, w, i, k;
    for (w = 0; w < 2; w ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
        ecs_entity_t area = ecs_new(world);
        ecs_set(world, area, Position, {0, 0, 0});
        ecs_set(world, area, Rectangle, {{60, 60}});
        ecs_set(world, area, PcgArea, {
            .rule = ecs_lookup(world, "RelGroves"), .seed = 12, .chunk = w ? 9 : 100 });
        ecs_progress(world, 0);

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->instances > 50);
        Position *pos = ecs_os_malloc_n(Position, s->instances);
        ids[w] = ecs_os_malloc_n(uint64_t, s->instances);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                uint64_t id = box_pcg_instance_id(world, it.entities[i]);
                if (id) {
                    pos[counts[w]] = *ecs_get(world, it.entities[i], Position);
                    ids[w][counts[w] ++] = id;
                }
            }
        }

        test_int(counts[w], s->instances);
        for (i = 0; i < counts[w]; i ++) {
            for (k = i + 1; k < counts[w]; k ++) {
                double dx = pos[i].x - pos[k].x, dz = pos[i].z - pos[k].z;
                test_assert(dx * dx + dz * dz >= 9.0 - 1e-3);
            }
        }

        qsort(ids[w], (size_t)counts[w], sizeof(uint64_t), rel_id_cmp);
        ecs_os_free(pos);
        ecs_fini(world);
    }

    test_int(counts[0], counts[1]);
    for (i = 0; i < counts[0]; i ++) {
        test_assert(ids[0][i] == ids[1][i]);
    }

    ecs_os_free(ids[0]);
    ecs_os_free(ids[1]);
}

void PcgRelations_min_cycle_thins_together(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t oak = ecs_lookup(world, "RelOakPrefab");
    ecs_entity_t pine = ecs_lookup(world, "RelPinePrefab");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{80, 80}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RelMixed"), .seed = 7, .chunk = 16 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    Position oaks[1024], pines[1024];
    int32_t no = 0, np = 0, i, k;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (ecs_has_pair(world, it.entities[i], EcsIsA, oak)) {
                test_assert(no < 1024);
                oaks[no ++] = *p;
            } else if (ecs_has_pair(world, it.entities[i], EcsIsA, pine)) {
                test_assert(np < 1024);
                pines[np ++] = *p;
            }
        }
    }

    test_assert(no > 50);
    test_assert(np > 10);
    test_assert(no > np);
    for (i = 0; i < no; i ++) {
        for (k = 0; k < np; k ++) {
            double dx = oaks[i].x - pines[k].x, dz = oaks[i].z - pines[k].z;
            test_assert(dx * dx + dz * dz >= 16.0 - 1e-3);
        }
    }

    ecs_fini(world);
}

void PcgRelations_max_cycle_fails(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t tree = ecs_lookup(world, "RelTreePrefab");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RelLoop"), .seed = 8 });
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, true);
    test_int(s->pending, 0);
    test_assert(s->instances > 10);
    int32_t i;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                test_assert(ecs_has_pair(world, it.entities[i], EcsIsA, tree));
            }
        }
    }

    ecs_entity_t wells = ecs_lookup(world, "RelLoop.wells");
    ecs_set(world, wells, PcgWhen, { .material_min = 0.5f, .field = -1, .chance = 1 });
    ecs_progress(world, 0);
    s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    test_int(s->strata, 1);
    bool well = false;
    it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            well |= ecs_has_pair(world, it.entities[i], EcsIsA,
                ecs_lookup(world, "RelWellPrefab"));
        }
    }

    test_bool(well, true);
    ecs_fini(world);
}

void PcgRelations_moved_object_invalidates_reach(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ECS_TAG(world, Marked);
    ecs_entity_t house = ecs_new(world);
    ecs_add_id(world, house, ecs_lookup(world, "RelHouse"));
    ecs_set(world, house, Position, {-70, 0, -70});
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{200, 200}});
    ecs_set(world, area, PcgArea, {
        .rule = ecs_lookup(world, "RelWoods"), .seed = 9, .chunk = 20 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_int(s->chunks, 121);
    test_int(s->pending, 0);
    int32_t evaluations = s->evaluations, count = s->instances, i, n = 0;
    ecs_entity_t *far = ecs_os_malloc_n(ecs_entity_t, count);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (box_pcg_instance_id(world, it.entities[i]) && p->x > -20) {
                far[n ++] = it.entities[i];
            }
        }
    }

    test_assert(n > 100);
    for (i = 0; i < n; i ++) {
        ecs_add(world, far[i], Marked);
    }

    ecs_set(world, house, Position, {-50, 0, -70});
    ecs_progress(world, 0);

    s = ecs_get(world, area, PcgStatus);
    test_assert(s->evaluations > evaluations);
    test_assert(s->evaluations - evaluations <= 8);
    test_int(s->pending, 0);
    for (i = 0; i < n; i ++) {
        test_assert(ecs_is_alive(world, far[i]));
        test_assert(ecs_has(world, far[i], Marked));
    }

    int32_t near_old = 0;
    it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (!box_pcg_instance_id(world, it.entities[i])) {
                continue;
            }

            double dx = p->x + 50, dz = p->z + 70;
            test_assert(dx * dx + dz * dz >= 49.0 - 1e-3);
            dx = p->x + 70;
            near_old += dx * dx + dz * dz < 49.0;
        }
    }

    test_assert(near_old > 0);
    evaluations = s->evaluations;
    ecs_progress(world, 0);
    test_int(ecs_get(world, area, PcgStatus)->evaluations, evaluations);
    ecs_os_free(far);
    ecs_fini(world);
}

void PcgRelations_place_kinds(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t marker = ecs_lookup(world, "RelMarker");
    ecs_entity_t stall_kind = ecs_lookup(world, "RelStall");
    ecs_entity_t markers = ecs_new(world);
    ecs_set(world, markers, Position, {0, 0, 0});
    ecs_set(world, markers, Rectangle, {{100, 100}});
    ecs_set(world, markers, PcgArea, { .rule = ecs_lookup(world, "RelMarkers"), .seed = 10 });
    ecs_entity_t square = ecs_new(world);
    ecs_set(world, square, Position, {0, 0, 0});
    ecs_set(world, square, Rectangle, {{100, 100}});
    ecs_set(world, square, PcgArea, { .rule = ecs_lookup(world, "RelBenches"), .seed = 10 });
    ecs_progress(world, 0);

    Position marks[256];
    int32_t nm = 0, nb = 0, i, k;
    ecs_iter_t it = ecs_children(world, markers);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (ecs_has_pair(world, it.entities[i], EcsIsA, marker)) {
                test_assert(ecs_owns_id(world, it.entities[i], stall_kind));
                test_assert(nm < 256);
                marks[nm ++] = *ecs_get(world, it.entities[i], Position);
            }
        }
    }

    test_assert(nm > 10);
    test_int(ecs_get(world, square, PcgStatus)->strata, 1);
    it = ecs_children(world, square);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            double nearest = 1e30;
            if (!box_pcg_instance_id(world, it.entities[i])) {
                continue;
            }

            for (k = 0; k < nm; k ++) {
                double dx = p->x - marks[k].x, dz = p->z - marks[k].z;
                double d = sqrt(dx * dx + dz * dz);
                nearest = d < nearest ? d : nearest;
            }

            test_assert(nearest <= 4.0 + 1e-3);
            nb ++;
        }
    }

    test_assert(nb > 50);
    ecs_fini(world);
}

void PcgRelations_area_kind(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_assert(ecs_script_run(world, "rel_road",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.terrain\n"
        "using box.world\n"
        "rel_road {\n"
        "  Position: {0, 0, 0}\n"
        "  Rectangle: {size: {10, 80}}\n"
        "  TerrainArea: {}\n"
        "}\n"
        "RelRoadside {\n"
        "  pcg.Rule\n"
        "  trees {\n"
        "    pcg.Scatter: {density: 4, spacing: 1, seed: 12, emit: RelTreePrefab}\n"
        "    pcg.When: {relations: [{kind: rel_road, min: 5}]}\n"
        "  }\n"
        "}\n", NULL) == 0);
    ecs_entity_t road = ecs_lookup(world, "rel_road");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, { .rule = ecs_lookup(world, "RelRoadside"), .seed = 11 });
    ecs_progress(world, 0);

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_bool(s->invalid, false);
    int32_t trees = 0, near = 0, i;
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (box_pcg_instance_id(world, it.entities[i])) {
                test_assert(fabs(p->x) >= 10.0 - 1e-3);
                near += fabs(p->x) < 12.0;
                trees ++;
            }
        }
    }

    test_assert(trees > 50);
    test_assert(near > 0);

    ecs_set(world, road, Position, {20, 0, 0});
    ecs_progress(world, 0);
    near = 0;
    it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (box_pcg_instance_id(world, it.entities[i])) {
                test_assert(fabs(p->x - 20) >= 10.0 - 1e-3);
                near += fabs(p->x) < 5.0;
            }
        }
    }

    test_assert(near > 0);
    ecs_fini(world);
}

void PcgRelations_moved_model_invalidates_reach(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "models",
        "using box.world\nusing box.transform\n"
        "template Block : pcg.Region {}\n"
        "Block west(footprint: pcg.rect(8, 8)) { Position: {-70, 0, -70} }\n"
        "Block middle(footprint: pcg.rect(8, 8)) { Position: {-30, 0, -30} }\n"
        "Block east(footprint: pcg.rect(8, 8)) { Position: {70, 0, 70} }\n"
        "prefab Tree {}\n"
        "pcg.Rule Forest {\n"
        "  pcg.Scatter: {density: 4, emit: Tree}\n"
        "  pcg.When: {relations: [{kind: Block, min: 2}]}\n"
        "}\n", NULL), 0);
    ecs_entity_t field = ecs_new(world);
    ecs_set(world, field, Rectangle, {{200, 200}});
    ecs_set(world, field, PcgArea, {.rule = ecs_lookup(world, "Forest"), .chunk = 20, .seed = 7});
    for (int i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }
    ecs_entity_t middle = ecs_lookup(world, "middle");
    const PcgStatus *s = ecs_get(world, field, PcgStatus);
    test_assert(s != NULL && s->instances > 0);
    int32_t first = s->evaluations;
    int32_t instances = s->instances;
    ecs_set(world, middle, Position, {30, 0, 30});
    ecs_progress(world, 0);
    s = ecs_get(world, field, PcgStatus);
    test_assert(s->evaluations > first);
    test_assert(s->evaluations - first <= 8);
    int32_t moved = s->evaluations;
    ecs_set(world, middle, Position, {-30, 0, -30});
    ecs_progress(world, 0);
    s = ecs_get(world, field, PcgStatus);
    test_int(s->instances, instances);
    test_assert(s->evaluations > moved);
    test_assert(s->evaluations - moved <= 8);
    int32_t restored = s->evaluations;
    ecs_delete(world, middle);
    ecs_progress(world, 0);
    s = ecs_get(world, field, PcgStatus);
    test_assert(s->evaluations > restored);
    test_assert(s->evaluations - restored <= 4);
    ecs_fini(world);
}

void PcgRelations_unrelated_area_relink(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "models",
        "using box.world\nusing box.transform\n"
        "template House : pcg.Region {}\n"
        "template Pond : pcg.Region {}\n"
        "House house(footprint: pcg.rect(8, 8)) { Position: {-70, 0, -70} }\n"
        "Pond pond(footprint: pcg.rect(8, 8)) { Position: {50, 0, 50} }\n"
        "prefab Tree {}\n"
        "pcg.Rule Forest {\n"
        "  pcg.Scatter: {density: 4, emit: Tree}\n"
        "  pcg.When: {relations: [{kind: House, min: 2}]}\n"
        "}\n"
        "pcg.Rule Bank {\n"
        "  pcg.Scatter: {density: 4, emit: Tree}\n"
        "  pcg.When: {relations: [{kind: Pond, min: 2}]}\n"
        "}\n", NULL), 0);
    ecs_entity_t field = ecs_new(world);
    ecs_set(world, field, Rectangle, {{200, 200}});
    ecs_set(world, field, PcgArea, {.rule = ecs_lookup(world, "Forest"), .chunk = 20});
    ecs_progress(world, 0);
    const PcgStatus first = *ecs_get(world, field, PcgStatus);
    test_assert(first.instances > 0);
    ecs_entity_t bank = ecs_new(world);
    ecs_set(world, bank, Rectangle, {{40, 40}});
    ecs_set(world, bank, PcgArea, {.rule = ecs_lookup(world, "Bank"), .chunk = 20});
    ecs_progress(world, 0);
    test_assert(ecs_get(world, bank, PcgStatus)->instances > 0);
    test_int(ecs_get(world, field, PcgStatus)->evaluations, first.evaluations);
    ecs_delete(world, bank);
    ecs_set(world, ecs_lookup(world, "house"), Position, {30, 0, 30});
    ecs_progress(world, 0);
    int32_t work = ecs_get(world, field, PcgStatus)->evaluations - first.evaluations;
    test_assert(work > 0 && work <= 8);
    ecs_fini(world);
}

void PcgRelations_additional_producer(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *path = box_app_locate("test/assets/world/pcg_relations.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t village = ecs_lookup(world, "RelVillage");
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {300, 0, 0});
    ecs_set(world, far, Rectangle, {{100, 100}});
    ecs_set(world, far, PcgArea, {.rule = village, .seed = 4, .chunk = 20});
    ecs_entity_t woods = ecs_new(world);
    ecs_set(world, woods, Rectangle, {{200, 200}});
    ecs_set(world, woods, PcgArea, {
        .rule = ecs_lookup(world, "RelWoods"), .seed = 4, .chunk = 20});
    ecs_progress(world, 0);
    const PcgStatus before = *ecs_get(world, woods, PcgStatus);
    test_assert(before.instances > 100);

    ecs_entity_t near = ecs_new(world);
    ecs_set(world, near, Rectangle, {{100, 100}});
    ecs_set(world, near, PcgArea, {.rule = village, .seed = 4, .chunk = 20});
    ecs_progress(world, 0);
    test_assert(ecs_get(world, near, PcgStatus)->instances > 10);
    const PcgStatus during = *ecs_get(world, woods, PcgStatus);
    test_assert(during.instances < before.instances);
    test_assert(during.evaluations - before.evaluations < before.evaluations);
    ecs_delete(world, near);
    ecs_progress(world, 0);
    const PcgStatus after = *ecs_get(world, woods, PcgStatus);
    test_int(after.instances, before.instances);
    test_assert(after.evaluations - during.evaluations < before.evaluations);
    ecs_fini(world);
}
